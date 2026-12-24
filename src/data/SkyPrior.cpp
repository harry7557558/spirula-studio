#include "data/SkyPrior.h"

#include "core/ColorSpace.h"
#include "core/HardwareThreads.h"
#include "core/Parallel.h"
#include "data/CameraMath.h"
#include "data/DatasetParser.h"
#include "data/DownscaleCache.h"
#include "external/stb_image.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>

namespace skyprior {
namespace {

using Vec3 = std::array<double, 3>;
constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxKeep = 64;
constexpr int kSmoothFace = 32;         // the average is taken on this cube, then interpolated
constexpr int kVigBins = 91;            // degrees off axis, 0..90
constexpr float kLogScale = 10000.0f;   // lightness is 2 ln(max(1, 10000 L)) / ln 10000 - 1

// Faces +X -X +Y -Y +Z -Z; u runs right and v down over [-1, 1].
Vec3 cube_dir(int face, double u, double v) {
    Vec3 d;
    switch (face) {
    case 0: d = {1, -v, -u}; break;
    case 1: d = {-1, -v, u}; break;
    case 2: d = {u, 1, v}; break;
    case 3: d = {u, -1, -v}; break;
    case 4: d = {u, -v, 1}; break;
    default: d = {-u, -v, -1}; break;
    }
    const double n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    return {d[0] / n, d[1] / n, d[2] / n};
}

int face_uv(const Vec3& d, double& u, double& v) {
    const double ax = std::abs(d[0]), ay = std::abs(d[1]), az = std::abs(d[2]);
    if (ax >= ay && ax >= az) {
        u = (d[0] > 0 ? -d[2] : d[2]) / ax;
        v = -d[1] / ax;
        return d[0] > 0 ? 0 : 1;
    }
    if (ay >= az) {
        u = d[0] / ay;
        v = (d[1] > 0 ? d[2] : -d[2]) / ay;
        return d[1] > 0 ? 2 : 3;
    }
    u = (d[2] > 0 ? d[0] : -d[0]) / az;
    v = -d[1] / az;
    return d[2] > 0 ? 4 : 5;
}

double corner_area(double a, double b) { return std::atan2(a * b, std::sqrt(a * a + b * b + 1)); }

double solid_angle(int n, int x, int y) {
    const double x0 = 2.0 * x / n - 1, x1 = 2.0 * (x + 1) / n - 1;
    const double y0 = 2.0 * y / n - 1, y1 = 2.0 * (y + 1) / n - 1;
    return std::abs(corner_area(x0, y0) - corner_area(x0, y1) - corner_area(x1, y0) +
                    corner_area(x1, y1));
}

float half_to_float(uint16_t h) {
    const uint32_t s = (uint32_t)(h & 0x8000u) << 16, e = (h >> 10) & 31, m = h & 1023;
    uint32_t f;
    if (e == 0) {
        if (m == 0) {
            f = s;
        } else {
            int k = -1;
            uint32_t mm = m;
            do { ++k; mm <<= 1; } while (!(mm & 1024));
            f = s | ((uint32_t)(127 - 15 - k) << 23) | ((mm & 1023) << 13);
        }
    } else if (e == 31) {
        f = s | 0x7f800000u | (m << 13);
    } else {
        f = s | ((e + 112) << 23) | (m << 13);
    }
    float out;
    std::memcpy(&out, &f, 4);
    return out;
}

uint16_t float_to_half(float x) {
    uint32_t f;
    std::memcpy(&f, &x, 4);
    const uint32_t s = (f >> 16) & 0x8000u;
    const int e = (int)((f >> 23) & 255) - 112;
    uint32_t m = f & 0x7fffffu;
    if (e <= 0) {
        if (e < -10) return (uint16_t)s;
        m |= 0x800000u;
        const int shift = 14 - e;
        return (uint16_t)(s | ((m + (1u << (shift - 1))) >> shift));
    }
    if (e >= 31) return (uint16_t)(s | 0x7c00u);
    const uint32_t h = s | ((uint32_t)e << 10) | (m >> 13);
    return (uint16_t)(h + ((m >> 12) & 1));
}

float srgb_to_linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float linear_to_srgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f;
}

// (log lightness, a, b) of an sRGB colour.
std::array<float, 3> feature(const float* srgb) {
    float c[3];
    for (int k = 0; k < 3; ++k) c[k] = srgb_to_linear(srgb[k]);
    const float l = std::cbrt(std::max(0.4122214708f * c[0] + 0.5363325363f * c[1] + 0.0514459929f * c[2], 0.0f));
    const float m = std::cbrt(std::max(0.2119034982f * c[0] + 0.6806995451f * c[1] + 0.1073969566f * c[2], 0.0f));
    const float s = std::cbrt(std::max(0.0883024619f * c[0] + 0.2817188376f * c[1] + 0.6299787005f * c[2], 0.0f));
    const float L = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
    return {2 * std::log(std::max(1.0f, kLogScale * L)) / std::log(kLogScale) - 1,
            1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
            0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}

void feature_to_srgb(const float* v, float* out) {
    const float L = std::exp((v[0] + 1) / 2 * std::log(kLogScale)) / kLogScale;
    const float l = L + 0.3963377774f * v[1] + 0.2158037573f * v[2];
    const float m = L - 0.1055613458f * v[1] - 0.0638541728f * v[2];
    const float s = L - 0.0894841775f * v[1] - 1.2914855480f * v[2];
    const float l3 = l * l * l, m3 = m * m * m, s3 = s * s * s;
    out[0] = linear_to_srgb(4.0767416621f * l3 - 3.3077115913f * m3 + 0.2309699292f * s3);
    out[1] = linear_to_srgb(-1.2684380046f * l3 + 2.6097574011f * m3 - 0.3413193965f * s3);
    out[2] = linear_to_srgb(-0.0041960863f * l3 - 0.7034186147f * m3 + 1.7076147010f * s3);
}

uint32_t pcg(uint32_t v) {
    const uint32_t s = v * 747796405u + 2891336453u;
    const uint32_t w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
    return (w >> 22u) ^ w;
}

// RGBA8 at the shrunk size; alpha 0 holds no data.
struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> px;
};

// Turned `turns` quarter turns clockwise.
void turn(std::vector<uint8_t>& px, int& w, int& h, int turns) {
    for (int t = 0; t < (turns & 3); ++t) {
        std::vector<uint8_t> out(px.size());
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                std::memcpy(&out[((size_t)x * h + (h - 1 - y)) * 4], &px[((size_t)y * w + x) * 4], 4);
        px.swap(out);
        std::swap(w, h);
    }
}

// From training's downscaled copy when there is one. A pixel with no data in
// all its sources, and each one next to it, is empty: that takes in a stitched
// panorama's ragged edge but keeps dark pixels in deep shadow.
Image read_image(const std::string& path, const std::string& image_dir, int s, int turns,
                 int want_w, int want_h, int black) {
    Image r;
    std::string file = path;
    int f = s;
    const std::string cached = dscache::path_for(path, image_dir, s);
    if (!cached.empty() && dscache::usable(cached, path, s)) {
        file = cached;
        f = 1;
    }
    int w = 0, h = 0, ch = 0;
    uint8_t* raw = stbi_load(file.c_str(), &w, &h, &ch, 4);
    if (!raw) return r;
    std::vector<uint8_t> full(raw, raw + (size_t)w * h * 4);
    stbi_image_free(raw);
    turn(full, w, h, turns);
    if (std::abs((double)w * want_h - (double)h * want_w) > 0.01 * (double)w * want_h) return r;
    const bool alpha = ch == 2 || ch == 4;
    r.w = w / f;
    r.h = h / f;
    if (r.w < 2 || r.h < 2) return Image{};
    r.px.assign((size_t)r.w * r.h * 4, 0);
    std::vector<uint8_t> hole((size_t)r.w * r.h, 0);
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            uint32_t sum[3] = {};
            int none = 0;
            for (int j = 0; j < f; ++j) {
                const uint8_t* src = &full[(((size_t)y * f + j) * w + (size_t)x * f) * 4];
                for (int i = 0; i < f; ++i, src += 4) {
                    if (alpha ? src[3] < 128 : (src[0] <= black && src[1] <= black && src[2] <= black)) ++none;
                    for (int c = 0; c < 3; ++c) sum[c] += src[c];
                }
            }
            uint8_t* o = &r.px[((size_t)y * r.w + x) * 4];
            for (int c = 0; c < 3; ++c) o[c] = (uint8_t)((sum[c] + f * f / 2) / (f * f));
            hole[(size_t)y * r.w + x] = none == f * f;
        }
    size_t valid = 0;
    for (int y = 0; y < r.h; ++y)
        for (int x = 0; x < r.w; ++x) {
            bool ok = true;
            for (int j = std::max(y - 1, 0); j <= std::min(y + 1, r.h - 1) && ok; ++j)
                for (int i = std::max(x - 1, 0); i <= std::min(x + 1, r.w - 1); ++i)
                    if (hole[(size_t)j * r.w + i]) { ok = false; break; }
            if (ok) { r.px[((size_t)y * r.w + x) * 4 + 3] = 255; ++valid; }
        }
    if (valid == 0) return Image{};
    return r;
}

camhost::Camera camera_of(const ParsedDataset& ds, size_t i) {
    camhost::Camera c;
    c.model = ds.camera_models[i];
    c.tier = ds.camera_distortions[i];
    c.width = ds.widths[i];
    c.height = ds.heights[i];
    c.fx = ds.intrins[i * 4];
    c.fy = ds.intrins[i * 4 + 1];
    c.cx = ds.intrins[i * 4 + 2];
    c.cy = ds.intrins[i * 4 + 3];
    std::copy_n(ds.dist_coeffs.data() + i * 8, 8, c.dist);
    if (!ds.redistort.empty()) {
        c.source_model = ds.redistort[i].source_model;
        std::copy_n(ds.redistort[i].params, 16, c.source_params);
    }
    return c;
}

double off_axis(const double X[3]) { return std::atan2(std::hypot(X[0], X[1]), X[2]); }

// The widest angle off the axis the frame's border reaches.
double widest_angle(const camhost::Camera& c) {
    double widest = 0;
    for (int k = 0; k <= 64; ++k) {
        const double t = k / 64.0;
        const double border[4][2] = {{t * c.width, 0}, {t * c.width, (double)c.height},
                                     {0, t * c.height}, {(double)c.width, t * c.height}};
        for (const auto& px : border) {
            double ray[3];
            if (camhost::pixel_ray(c, px, ray)) widest = std::max(widest, off_axis(ray));
        }
    }
    return widest > 0 ? widest : kPi / 2;
}

struct Sample {
    uint16_t v[3];
    uint16_t theta;   // degrees off axis as a half; negative for panoramas
    float weight;
};

struct View {
    camhost::Camera cam;
    double R[9];        // world to camera, rows; x right, y down, z forward
    double widest = 0;
    bool wraps = false;
};

// One image into the stack. Each texel the image wholly covers takes its mean
// over 3 x 3 samples into a uniform reservoir of `keep`, weighted from 0 at the
// image's edge and widest angle to 1 a feather band inside.
void stack_image(const View& v, const Image& im, int image, const Params& p, std::vector<Sample>& samples,
                 std::vector<uint32_t>& counts) {
    const int F = p.face, K = p.keep;
    const int64_t T = 6ll * F * F;
    const double sx = (double)im.w / v.cam.width, sy = (double)im.h / v.cam.height;
    auto project = [&](const Vec3& d, double q[2]) {
        const double X[3] = {v.R[0] * d[0] + v.R[1] * d[1] + v.R[2] * d[2],
                             v.R[3] * d[0] + v.R[4] * d[1] + v.R[5] * d[2],
                             v.R[6] * d[0] + v.R[7] * d[1] + v.R[8] * d[2]};
        double px[2];
        if (!camhost::ray_in_frame(v.cam, X, px)) return false;
        q[0] = px[0] * sx;
        q[1] = px[1] * sy;
        return true;
    };
    auto texel = [&](int x, int y) { return &im.px[((size_t)y * im.w + x) * 4]; };
    // RGB in 0..1, false when a tap holds no data.
    auto bilinear = [&](const double q[2], float* rgb) {
        const double qx = q[0] - 0.5, qy = q[1] - 0.5;
        int x0 = (int)std::floor(qx), y0 = (int)std::floor(qy);
        const double fx = qx - x0, fy = qy - y0;
        int x1 = x0 + 1;
        const int y1 = std::min(y0 + 1, im.h - 1);
        if (v.wraps) {
            x0 = (x0 % im.w + im.w) % im.w;
            x1 = (x1 % im.w + im.w) % im.w;
        } else {
            x0 = std::max(x0, 0);
            x1 = std::min(x1, im.w - 1);
        }
        y0 = std::max(y0, 0);
        const uint8_t *a = texel(x0, y0), *b = texel(x1, y0), *c = texel(x0, y1), *d = texel(x1, y1);
        if (a[3] < 128 || b[3] < 128 || c[3] < 128 || d[3] < 128) return false;
        for (int k = 0; k < 3; ++k)
            rgb[k] = (float)(((1 - fx) * a[k] + fx * b[k]) * (1 - fy) + ((1 - fx) * c[k] + fx * d[k]) * fy) / 255;
        return true;
    };
    const double band = p.feather * (v.wraps ? im.h : std::min(im.w, im.h));
    spirula::parallel_for(T, [&](int64_t lo, int64_t hi) {
        for (int64_t t = lo; t < hi; ++t) {
            const int f = (int)(t / ((int64_t)F * F)), r = (int)(t % ((int64_t)F * F));
            const double tx = r % F, ty = r / F;
            const Vec3 centre = cube_dir(f, 2 * (tx + 0.5) / F - 1, 2 * (ty + 0.5) / F - 1);
            double q[2];
            if (!project(centre, q)) continue;
            float weight = 1;
            double theta = -1;
            if (p.feather > 0) {
                double e = std::min(q[1], im.h - q[1]) / band;
                if (!v.wraps) {
                    e = std::min(e, std::min(q[0], im.w - q[0]) / band);
                    const double X[3] = {v.R[0] * centre[0] + v.R[1] * centre[1] + v.R[2] * centre[2],
                                         v.R[3] * centre[0] + v.R[4] * centre[1] + v.R[5] * centre[2],
                                         v.R[6] * centre[0] + v.R[7] * centre[1] + v.R[8] * centre[2]};
                    theta = off_axis(X);
                    e = std::min(e, (v.widest - theta) / (p.feather * v.widest));
                }
                e = std::clamp(e, 0.0, 1.0);
                // A texel only edges see keeps a value, at a weight others outvote.
                weight = std::max((float)(e * e * (3 - 2 * e)), 1e-4f);
            }
            float sum[3] = {};
            bool ok = true;
            for (int j = 0; j < 3 && ok; ++j)
                for (int i = 0; i < 3 && ok; ++i) {
                    const Vec3 d = cube_dir(f, 2 * (tx + (i + 0.5) / 3) / F - 1, 2 * (ty + (j + 0.5) / 3) / F - 1);
                    float rgb[3];
                    ok = project(d, q) && q[1] >= 0.5 && q[1] <= im.h - 0.5 &&
                         (v.wraps || (q[0] >= 0.5 && q[0] <= im.w - 0.5)) && bilinear(q, rgb);
                    if (ok) for (int k = 0; k < 3; ++k) sum[k] += rgb[k] / 9;
                }
            if (!ok) continue;
            if (theta < 0 && !v.wraps) {
                const double X[3] = {v.R[0] * centre[0] + v.R[1] * centre[1] + v.R[2] * centre[2],
                                     v.R[3] * centre[0] + v.R[4] * centre[1] + v.R[5] * centre[2],
                                     v.R[6] * centre[0] + v.R[7] * centre[1] + v.R[8] * centre[2]};
                theta = off_axis(X);
            }
            const auto col = feature(sum);
            const uint32_t n = counts[(size_t)t];
            uint32_t slot = n;
            if (n >= (uint32_t)K) slot = pcg(n ^ pcg((uint32_t)t ^ pcg((uint32_t)image))) % (n + 1);
            if (slot < (uint32_t)K) {
                Sample& s = samples[(size_t)t * K + slot];
                for (int k = 0; k < 3; ++k) s.v[k] = float_to_half(col[k]);
                s.theta = float_to_half(v.wraps ? -1.0f : (float)(theta * 180 / kPi));
                s.weight = weight;
            }
            counts[(size_t)t] = n + 1;
        }
    }, (unsigned)spirula::omp_threads(), 1024);
}

// The value where the weight below first passes half the total.
float weighted_median(float* v, float* w, int n, float total) {
    for (int i = 1; i < n; ++i) {
        const float x = v[i], y = w[i];
        int j = i - 1;
        while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; w[j + 1] = w[j]; --j; }
        v[j + 1] = x;
        w[j + 1] = y;
    }
    float acc = 0;
    for (int i = 0; i < n; ++i)
        if ((acc += w[i]) > 0.5f * total) return v[i];
    return v[n - 1];
}

// Per texel: median (3), agreement, views.
struct Stat {
    float m[3] = {};
    float agree = 0;
    uint32_t views = 0, kept = 0;
};

// `lift`, when set, is subtracted from each sample's lightness by its angle off axis.
std::vector<Stat> stats(const std::vector<Sample>& samples, const std::vector<uint32_t>& counts, const Params& p,
                        const std::vector<float>* lift) {
    const int K = p.keep;
    std::vector<Stat> st(counts.size());
    spirula::parallel_for((int64_t)counts.size(), [&](int64_t lo, int64_t hi) {
        float c[3][kMaxKeep], wt[kMaxKeep], v[kMaxKeep], u[kMaxKeep];
        for (int64_t t = lo; t < hi; ++t) {
            const int n = (int)std::min<uint32_t>(counts[(size_t)t], (uint32_t)K);
            Stat& s = st[(size_t)t];
            s.views = counts[(size_t)t];
            s.kept = (uint32_t)n;
            if (n == 0) continue;
            float total = 0;
            for (int i = 0; i < n; ++i) {
                const Sample& q = samples[(size_t)t * K + i];
                for (int k = 0; k < 3; ++k) c[k][i] = half_to_float(q.v[k]);
                const float th = half_to_float(q.theta);
                if (lift && th >= 0) {
                    const int b = std::min((int)th, kVigBins - 2);
                    const float fr = std::clamp(th - b, 0.0f, 1.0f);
                    c[0][i] -= (1 - fr) * (*lift)[(size_t)b] + fr * (*lift)[(size_t)b + 1];
                }
                wt[i] = q.weight;
                total += wt[i];
            }
            for (int k = 0; k < 3; ++k) {
                std::copy_n(c[k], n, v);
                std::copy_n(wt, n, u);
                s.m[k] = weighted_median(v, u, n, total);
            }
            float agree = 0;
            for (int i = 0; i < n; ++i)
                if (std::abs(c[0][i] - s.m[0]) + std::abs(c[1][i] - s.m[1]) + std::abs(c[2][i] - s.m[2]) < p.tau)
                    agree += wt[i];
            s.agree = agree / total;
        }
    }, (unsigned)spirula::omp_threads(), 256);
    return st;
}

// The lenses' falloff in lightness by degree off axis: each sample against
// its texel's median, median per degree, measured from the frame's average.
// Twice, the second on corrected samples.
std::vector<float> fit_vignetting(const std::vector<Sample>& samples, const std::vector<uint32_t>& counts,
                                  const Params& p, std::vector<Stat>& st) {
    const int K = p.keep;
    constexpr int kBuckets = 2000;   // differences in [-1, 1)
    std::vector<float> vig(kVigBins, 0.0f);
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<uint32_t> hist((size_t)kVigBins * kBuckets, 0);
        for (size_t t = 0; t < counts.size(); ++t) {
            if (st[t].kept < 8) continue;
            for (uint32_t i = 0; i < st[t].kept; ++i) {
                const Sample& q = samples[t * K + i];
                const float th = half_to_float(q.theta);
                if (th < 0) continue;
                const int b0 = std::min((int)th, kVigBins - 2);
                const float fr = std::clamp(th - b0, 0.0f, 1.0f);
                const float L = half_to_float(q.v[0]) - ((1 - fr) * vig[(size_t)b0] + fr * vig[(size_t)b0 + 1]);
                const int b = std::clamp((int)((L - st[t].m[0] + 1) * kBuckets / 2), 0, kBuckets - 1);
                hist[(size_t)std::min((int)th, kVigBins - 1) * kBuckets + b]++;
            }
        }
        std::vector<double> med(kVigBins, NAN);
        double ref = 0, nref = 0;
        for (int k = 0; k < kVigBins; ++k) {
            const uint32_t* h = &hist[(size_t)k * kBuckets];
            uint64_t total = 0;
            for (int b = 0; b < kBuckets; ++b) total += h[b];
            if (total < 2000) continue;
            uint64_t acc = 0;
            int b = 0;
            while ((acc += h[b]) <= total / 2) ++b;
            med[(size_t)k] = (b + 0.5) * 2.0 / kBuckets - 1;
            ref += med[(size_t)k] * (double)total;
            nref += (double)total;
        }
        if (nref == 0) break;
        ref /= nref;
        // Gaps take the nearest measured degree; then a 5-degree running mean.
        std::vector<double> r(kVigBins);
        for (int k = 0; k < kVigBins; ++k) {
            int j = k;
            for (int s = 0; s < kVigBins && std::isnan(med[(size_t)j]); ++s)
                j = k - s - 1 >= 0 && !std::isnan(med[(size_t)(k - s - 1)]) ? k - s - 1 : std::min(k + s + 1, kVigBins - 1);
            r[(size_t)k] = std::isnan(med[(size_t)j]) ? 0 : med[(size_t)j] - ref;
        }
        for (int k = 0; k < kVigBins; ++k) {
            double sum = 0, cnt = 0;
            for (int j = std::max(0, k - 2); j <= std::min(kVigBins - 1, k + 2); ++j) { sum += r[(size_t)j]; ++cnt; }
            vig[(size_t)k] += (float)(sum / cnt);
        }
        st = stats(samples, counts, p, &vig);
    }
    return vig;
}

// A colour per texel of a cube, in the working space.
struct Field {
    int face = 0;
    std::vector<std::array<float, 3>> v;
    std::vector<uint8_t> seen;
};

Field median_field(const std::vector<Stat>& st, int F) {
    Field g{F, {}, {}};
    g.v.resize(st.size());
    g.seen.resize(st.size());
    for (size_t t = 0; t < st.size(); ++t) {
        g.v[t] = {st[t].m[0], st[t].m[1], st[t].m[2]};
        g.seen[t] = st[t].views > 0;
    }
    return g;
}

// The medians under a Gaussian window of `sigma` radians, weighted by solid
// angle, from about 64 x 64 of each face. Fills gaps narrower than 3 sigma.
Field smooth_field(const std::vector<Stat>& st, int F, double sigma) {
    struct Source { float d[3], c[3], area; };
    std::vector<Source> src;
    const int step = std::max(1, F / 64), n = F / step;
    for (int f = 0; f < 6; ++f)
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const int fx = x * step + step / 2, fy = y * step + step / 2;
                const Stat& s = st[((size_t)f * F + fy) * F + fx];
                if (s.views == 0) continue;
                const Vec3 d = cube_dir(f, 2.0 * (fx + 0.5) / F - 1, 2.0 * (fy + 0.5) / F - 1);
                src.push_back({{(float)d[0], (float)d[1], (float)d[2]}, {s.m[0], s.m[1], s.m[2]},
                               (float)solid_angle(n, x, y)});
            }
    // 2 (1 - cos) is the squared chord, close to the squared angle.
    const float inv = (float)(1 / (sigma * sigma)), cut = (float)std::cos(3 * sigma);
    const int G = kSmoothFace;
    const int64_t T = 6ll * G * G;
    Field g{G, std::vector<std::array<float, 3>>((size_t)T), std::vector<uint8_t>((size_t)T, 0)};
    spirula::parallel_for(T, [&](int64_t lo, int64_t hi) {
        for (int64_t t = lo; t < hi; ++t) {
            const int f = (int)(t / (G * G)), y = (int)(t / G % G), x = (int)(t % G);
            const Vec3 d = cube_dir(f, 2.0 * (x + 0.5) / G - 1, 2.0 * (y + 0.5) / G - 1);
            const float dx = (float)d[0], dy = (float)d[1], dz = (float)d[2];
            double sum = 0, acc[3] = {};
            for (const Source& s : src) {
                const float dot = dx * s.d[0] + dy * s.d[1] + dz * s.d[2];
                if (dot < cut) continue;
                const float w = std::exp(-(1 - dot) * inv) * s.area;
                sum += w;
                for (int k = 0; k < 3; ++k) acc[k] += w * s.c[k];
            }
            if (sum <= 0) continue;
            for (int k = 0; k < 3; ++k) g.v[(size_t)t][(size_t)k] = (float)(acc[k] / sum);
            g.seen[(size_t)t] = 1;
        }
    }, (unsigned)spirula::omp_threads(), 64);
    return g;
}

}  // namespace

Result build(const ParsedDataset& ds, const std::string& image_dir, const Params& p_in) {
    const auto t0 = std::chrono::steady_clock::now();
    Params p = p_in;
    p.keep = std::clamp(p.keep, 1, kMaxKeep);
    const int F = p.face, K = p.keep;
    const size_t T = 6ull * F * F;
    Result res;
    const int N = (int)ds.num_cameras;
    if (N <= 0 || F < 2) return res;

    std::vector<View> views((size_t)N);
    size_t max_px = 1;
    for (int i = 0; i < N; ++i) {
        View& v = views[(size_t)i];
        v.cam = camera_of(ds, (size_t)i);
        v.wraps = camhost::full_longitude(v.cam);
        if (!v.wraps) v.widest = widest_angle(v.cam);
        // c2w columns are right, up and back (OpenGL); the rows below are
        // right, down and forward.
        const float* m = &ds.c2w[(size_t)i * 12];
        for (int k = 0; k < 3; ++k) {
            v.R[k] = m[k * 4];
            v.R[3 + k] = -m[k * 4 + 1];
            v.R[6 + k] = -m[k * 4 + 2];
        }
        max_px = std::max(max_px, (size_t)v.cam.width * v.cam.height);
    }

    std::vector<Sample> samples(T * K);
    std::vector<uint32_t> counts(T, 0);
    // Decoded a few at a time in parallel, about 2 GB of full images at once.
    const int B = (int)std::clamp<size_t>(2000000000ull / (max_px * 4), 1, 16);
    for (int b0 = 0; b0 < N; b0 += B) {
        const int nb = std::min(B, N - b0);
        std::vector<Image> batch((size_t)nb);
        spirula::parallel_for(nb, [&](int64_t lo, int64_t hi) {
            for (int64_t k = lo; k < hi; ++k) {
                const size_t i = (size_t)(b0 + k);
                const int turns = i < ds.exif_quarter_turns.size() ? ds.exif_quarter_turns[i] : 0;
                batch[(size_t)k] = read_image(ds.image_filenames[i], image_dir, p.shrink, turns, ds.widths[i],
                                              ds.heights[i], p.black);
            }
        }, (unsigned)spirula::omp_threads());
        for (int k = 0; k < nb; ++k) {
            if (batch[(size_t)k].px.empty()) { ++res.left_out; continue; }
            stack_image(views[(size_t)(b0 + k)], batch[(size_t)k], b0 + k, p, samples, counts);
            ++res.images;
        }
    }
    if (res.images == 0) return res;

    std::vector<Stat> st = stats(samples, counts, p, nullptr);
    if (p.vignette) fit_vignetting(samples, counts, p, st);
    samples = {};

    double seen = 0, agree = 0;
    for (size_t t = 0; t < T; ++t) {
        if (st[t].views == 0) continue;
        const int r = (int)(t % ((size_t)F * F));
        const double w = solid_angle(F, r % F, r / F);
        seen += w;
        agree += w * st[t].agree;
    }
    res.seen = seen / (4 * kPi);
    res.agreement = seen > 0 ? agree / seen : 0;

    const Field field = p.smooth > 0 ? smooth_field(st, F, p.smooth * kPi / 180) : median_field(st, F);
    const int S = field.face;

    // Equirectangular in the dataset frame: longitude atan2(x, z) across,
    // latitude atan2(y, sqrt(x^2 + z^2)) down, as background.webp.
    res.width = std::max(p.width, 2);
    res.height = res.width / 2;
    res.rgba.assign((size_t)res.width * res.height * 4, 0);
    spirula::parallel_for(res.height, [&](int64_t lo, int64_t hi) {
        for (int64_t py = lo; py < hi; ++py)
            for (int px = 0; px < res.width; ++px) {
                const double lat = (0.5 - (py + 0.5) / res.height) * kPi;
                const double lon = ((px + 0.5) / res.width - 0.5) * 2 * kPi;
                const Vec3 d = {std::cos(lat) * std::sin(lon), std::sin(lat), std::cos(lat) * std::cos(lon)};
                double u, v;
                const int f = face_uv(d, u, v);
                const double x = std::clamp((u + 1) * 0.5 * S - 0.5, 0.0, S - 1.0);
                const double y = std::clamp((v + 1) * 0.5 * S - 0.5, 0.0, S - 1.0);
                const int x0 = std::min((int)x, S - 2), y0 = std::min((int)y, S - 2);
                const double fx = x - x0, fy = y - y0;
                const size_t base = (size_t)f * S * S;
                const size_t tap[4] = {base + (size_t)y0 * S + x0, base + (size_t)y0 * S + x0 + 1,
                                       base + (size_t)(y0 + 1) * S + x0, base + (size_t)(y0 + 1) * S + x0 + 1};
                const double w[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
                double total = 0, acc[3] = {};
                for (int q = 0; q < 4; ++q) {
                    if (!field.seen[tap[q]] || w[q] <= 0) continue;
                    total += w[q];
                    for (int k = 0; k < 3; ++k) acc[k] += w[q] * field.v[tap[q]][(size_t)k];
                }
                if (total <= 0) continue;
                const float m[3] = {(float)(acc[0] / total), (float)(acc[1] / total), (float)(acc[2] / total)};
                float rgb[3];
                feature_to_srgb(m, rgb);
                uint8_t* o = &res.rgba[((size_t)py * res.width + px) * 4];
                for (int k = 0; k < 3; ++k) o[k] = (uint8_t)std::clamp(rgb[k] * 255.0f + 0.5f, 0.0f, 255.0f);
                o[3] = 255;
            }
    }, (unsigned)spirula::omp_threads());
    res.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

std::vector<float> colors_along(const Result& r, const float* dirs, int n, int transfer,
                                bool is_linear) {
    std::vector<float> out(3 * (size_t)n, 0.0f);
    if (r.rgba.empty()) return out;
    std::vector<uint8_t> hit((size_t)n, 0);
    double mean[3] = {};
    int hits = 0;
    for (int k = 0; k < n; ++k) {
        const float* d = dirs + 3 * (size_t)k;
        const double lon = std::atan2(d[0], d[2]), lat = std::atan2(d[1], std::hypot(d[0], d[2]));
        // The nearest pixel will do: the map is smooth over many of them.
        const int x = std::clamp((int)((lon / (2 * kPi) + 0.5) * r.width), 0, r.width - 1);
        const int y = std::clamp((int)((0.5 - lat / kPi) * r.height), 0, r.height - 1);
        const uint8_t* s = &r.rgba[((size_t)y * r.width + x) * 4];
        if (s[3] < 128) continue;
        hit[(size_t)k] = 1;
        ++hits;
        for (int c = 0; c < 3; ++c) {
            const float v = colorspace::display_to_working(
                s[c] / 255.0f, (colorspace::Transfer)transfer, is_linear) - 0.5f;
            out[3 * (size_t)k + c] = v;
            mean[c] += v;
        }
    }
    for (int k = 0; k < n && hits > 0; ++k)
        for (int c = 0; c < 3 && !hit[(size_t)k]; ++c)
            out[3 * (size_t)k + c] = (float)(mean[c] / hits);
    return out;
}

}  // namespace skyprior
