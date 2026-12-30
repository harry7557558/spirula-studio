#include "data/SkyPrior.h"

#include "core/ColorSpace.h"
#include "core/HardwareThreads.h"
#include "core/Parallel.h"
#include "data/CameraMath.h"
#include "data/DatasetParser.h"
#include "data/DownscaleCache.h"
#include "data/SkyFirst.h"
#include "external/stb_image.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <random>

namespace skyprior {
namespace {

using Vec3 = std::array<double, 3>;
constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxKeep = 64;
constexpr int kSmoothFace = 32;         // the average is taken on this cube, then interpolated
constexpr double kSkyEdge = 3;         // sigma of the blend from sky to the rest, degrees
constexpr double kFullCover = 0.5;      // share of the window with support that counts as covered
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

// `im` without the pixels a mask file ignores, or that touch one. `background`
// gets the pixels it marks as such, left empty when there are none.
void apply_mask(Image& im, const std::string& file, int turns,
                const std::function<uint8_t(uint8_t)>& mask_class, std::vector<uint8_t>& background) {
    int w = 0, h = 0, ch = 0;
    uint8_t* raw = stbi_load(file.c_str(), &w, &h, &ch, 1);
    if (!raw) return;
    uint8_t of[256];
    for (int v = 0; v < 256; ++v) of[v] = mask_class((uint8_t)v);
    const int W = im.w, H = im.h, t = turns & 3;
    std::vector<uint8_t> cls((size_t)W * H);
    bool any = false;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            // The upright pixel's place in the file as stored.
            const double u = (x + 0.5) / W, v = (y + 0.5) / H;
            const double fu = t == 0 ? u : t == 1 ? v : t == 2 ? 1 - u : 1 - v;
            const double fv = t == 0 ? v : t == 1 ? 1 - u : t == 2 ? 1 - v : u;
            const uint8_t c = of[raw[(size_t)std::min((int)(fv * h), h - 1) * w + std::min((int)(fu * w), w - 1)]];
            cls[(size_t)y * W + x] = c;
            any = any || c == 2;
        }
    stbi_image_free(raw);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (int j = std::max(y - 1, 0); j <= std::min(y + 1, H - 1); ++j)
                for (int i = std::max(x - 1, 0); i <= std::min(x + 1, W - 1); ++i)
                    if (cls[(size_t)j * W + i] == 0) im.px[((size_t)y * W + x) * 4 + 3] = 0;
    if (!any) return;
    for (uint8_t& c : cls) c = c == 2;
    background = std::move(cls);
}

// `im` with only its sky, or only the rest, holding data; a band along the
// outline belongs to neither.
Image part_of(const Image& im, const std::vector<uint8_t>& sky, bool want_sky) {
    constexpr int R = 2;
    const int W = im.w, H = im.h;
    std::vector<uint8_t> row(sky.size());
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            bool other = false;
            for (int i = std::max(x - R, 0); i <= std::min(x + R, W - 1); ++i)
                other = other || (sky[(size_t)y * W + i] != 0) != want_sky;
            row[(size_t)y * W + x] = other;
        }
    Image out = im;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (int j = std::max(y - R, 0); j <= std::min(y + R, H - 1); ++j)
                if (row[(size_t)j * W + x]) { out.px[((size_t)y * W + x) * 4 + 3] = 0; break; }
    return out;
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
            s.support = total / n * s.views;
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

// A cube of colours whose faces carry one texel more on every side, so that
// interpolating within a face meets its neighbours without a seam.
struct Field {
    int face = 0;   // without the border
    std::vector<std::array<float, 3>> v;
};

// The medians under a Gaussian window of `sigma` radians, weighted by solid angle
// and by support up to one full view, sky and the rest apart. Where little of
// the window has support the average colour takes over, and it fills the gaps.
Field smooth_field(const std::vector<Stat>& st, int F, double sigma) {
    struct Source { float d[3], c[3], area, support; bool sky; };
    std::vector<Source> src;
    double mean[3] = {}, mean_w = 0;
    const int step = std::max(1, F / 64), n = F / step;
    for (int f = 0; f < 6; ++f)
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const int fx = x * step + step / 2, fy = y * step + step / 2;
                const Stat& s = st[((size_t)f * F + fy) * F + fx];
                const Vec3 d = cube_dir(f, 2.0 * (fx + 0.5) / F - 1, 2.0 * (fy + 0.5) / F - 1);
                src.push_back({{(float)d[0], (float)d[1], (float)d[2]}, {s.m[0], s.m[1], s.m[2]},
                               (float)solid_angle(n, x, y), std::min(s.support, 1.0f), s.sky});
                // What no photo looks at takes the average of what is not sky.
                if (s.views == 0 || s.sky) continue;
                float rgb[3];
                feature_to_srgb(s.m, rgb);
                const double w = (double)src.back().area * src.back().support;
                for (int k = 0; k < 3; ++k) mean[k] += w * rgb[k];
                mean_w += w;
            }
    if (mean_w == 0)
        for (const Source& s : src) {
            float rgb[3];
            feature_to_srgb(s.c, rgb);
            const double w = (double)s.area * s.support;
            for (int k = 0; k < 3; ++k) mean[k] += w * rgb[k];
            mean_w += w;
        }
    float fill_rgb[3];
    for (int k = 0; k < 3; ++k) fill_rgb[k] = (float)(mean_w > 0 ? mean[k] / mean_w : 0.5);
    const std::array<float, 3> fill = feature(fill_rgb);
    // 2 (1 - cos) is the squared chord, close to the squared angle.
    const float inv = (float)(1 / (sigma * sigma)), cut = (float)std::cos(3 * sigma);
    const double soft = std::min(kSkyEdge * kPi / 180, sigma);
    const float edge = (float)(1 / (soft * soft));
    constexpr int G = kSmoothFace, B = G + 2;
    Field g{G, std::vector<std::array<float, 3>>(6ull * B * B, fill)};
    spirula::parallel_for((int64_t)g.v.size(), [&](int64_t lo, int64_t hi) {
        for (int64_t t = lo; t < hi; ++t) {
            const int f = (int)(t / (B * B)), y = (int)(t / B % B), x = (int)(t % B);
            const Vec3 d = cube_dir(f, 2.0 * (x - 0.5) / G - 1, 2.0 * (y - 0.5) / G - 1);
            const float dx = (float)d[0], dy = (float)d[1], dz = (float)d[2];
            // [1] of the sky, [0] of the rest; `share` is the sky's near the direction.
            double window[2] = {}, sum[2] = {}, acc[2][3] = {}, share[2] = {};
            for (const Source& s : src) {
                const float dot = dx * s.d[0] + dy * s.d[1] + dz * s.d[2];
                if (dot < cut) continue;
                const float a = std::exp(-(1 - dot) * inv) * s.area, w = a * s.support;
                window[s.sky] += a;
                sum[s.sky] += w;
                for (int k = 0; k < 3; ++k) acc[s.sky][k] += w * s.c[k];
                share[s.sky] += std::exp(-(1 - dot) * edge) * s.area;
            }
            const double part = share[1] / std::max(share[0] + share[1], 1e-12);
            for (int q = 0; q < 2; ++q) {
                if (sum[q] <= 0) continue;
                const double c = std::min(sum[q] / window[q] / kFullCover, 1.0);
                const double trust = c * c * (3 - 2 * c) * (q ? part : 1 - part);
                for (int k = 0; k < 3; ++k)
                    g.v[(size_t)t][(size_t)k] += (float)(trust * (acc[q][k] / sum[q] - fill[(size_t)k]));
            }
        }
    }, (unsigned)spirula::omp_threads(), 64);
    return g;
}

// A coarse cube of directions, to reckon with what photos cover.
constexpr int kCoarse = 12, kCoarseDirs = 6 * kCoarse * kCoarse;
Vec3 coarse_dir(int d) {
    constexpr int G = kCoarse;
    return cube_dir(d / (G * G), 2 * (d % G + 0.5) / G - 1, 2 * (d / G % G + 0.5) / G - 1);
}
std::vector<float> coarse_area() {
    std::vector<float> a((size_t)kCoarseDirs);
    for (int d = 0; d < kCoarseDirs; ++d)
        a[(size_t)d] = (float)solid_angle(kCoarse, d % kCoarse, d / kCoarse % kCoarse);
    return a;
}

bool pixel_along(const View& v, const Vec3& w, double px[2]) {
    const double* R = v.R;
    const double X[3] = {R[0] * w[0] + R[1] * w[1] + R[2] * w[2],
                         R[3] * w[0] + R[4] * w[1] + R[5] * w[2],
                         R[6] * w[0] + R[7] * w[1] + R[8] * w[2]};
    return camhost::ray_in_frame(v.cam, X, px);
}

// The coarse directions each photo covers.
std::vector<std::vector<uint16_t>> coverage(const std::vector<View>& views) {
    std::vector<std::vector<uint16_t>> sees(views.size());
    spirula::parallel_for((int64_t)views.size(), [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; ++i)
            for (int d = 0; d < kCoarseDirs; ++d) {
                double px[2];
                if (pixel_along(views[(size_t)i], coarse_dir(d), px)) sees[(size_t)i].push_back((uint16_t)d);
            }
    }, (unsigned)spirula::omp_threads());
    return sees;
}

// Which way is up: the mean of the cameras' own, or zero when they disagree.
Vec3 mean_up(const std::vector<View>& views) {
    Vec3 up{};
    for (const View& v : views) for (size_t k = 0; k < 3; ++k) up[k] -= v.R[3 + k] / (double)views.size();
    const double n = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    if (n < 0.3) return {};
    return {up[0] / n, up[1] / n, up[2] / n};
}

// Indices of photos that give each direction `target` views where there are
// that many, the most useful first; the farther from those taken, the better.
// The `taken` ones are read already and count toward it.
std::vector<int> pick_views(const std::vector<std::vector<uint16_t>>& sees,
                            const std::vector<std::array<double, 3>>& at, int target,
                            std::vector<uint8_t> taken) {
    const int N = (int)sees.size();
    const std::vector<float> area = coarse_area();
    std::vector<int> need((size_t)kCoarseDirs, target), out;
    std::vector<double> gap((size_t)N, INFINITY);
    for (int j = 0; j < N; ++j) {
        if (!taken[(size_t)j]) continue;
        for (const uint16_t d : sees[(size_t)j]) --need[d];
        for (int i = 0; i < N; ++i) {
            const auto &a = at[(size_t)i], &b = at[(size_t)j];
            gap[(size_t)i] = std::min(gap[(size_t)i], std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]));
        }
    }
    for (;;) {
        double far_ = 0;
        for (int i = 0; i < N; ++i)
            if (!taken[(size_t)i] && std::isfinite(gap[(size_t)i])) far_ = std::max(far_, gap[(size_t)i]);
        int best = -1;
        double top = 0;
        for (int i = 0; i < N; ++i) {
            if (taken[(size_t)i]) continue;
            double gain = 0;
            for (const uint16_t d : sees[(size_t)i])
                if (need[d] > 0) gain += area[d];
            if (far_ > 0) gain *= 0.1 + gap[(size_t)i] / far_;
            if (gain > top) { top = gain; best = i; }
        }
        if (best < 0) return out;
        taken[(size_t)best] = 1;
        out.push_back(best);
        for (const uint16_t d : sees[(size_t)best]) --need[d];
        for (int i = 0; i < N; ++i) {
            const auto &a = at[(size_t)i], &b = at[(size_t)best];
            gap[(size_t)i] = std::min(gap[(size_t)i], std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]));
        }
    }
}

}  // namespace

// A dataset direction in the axes the image is laid out by.
static Vec3 image_axes(const Vec3& d, bool y_up) {
    return y_up ? Vec3{-d[0], d[2], -d[1]} : d;
}

Result build(const ParsedDataset& ds, const std::string& image_dir, const Params& p_in) {
    const auto t0 = std::chrono::steady_clock::now();
    Params p = p_in;
    p.keep = std::clamp(p.keep, 1, kMaxKeep);
    const int F = p.face, K = p.keep;
    const size_t T = 6ull * F * F;
    Result res;
    if (ds.train_indices.empty() || F < 2) return res;

    std::vector<View> views(ds.train_indices.size());
    std::vector<std::array<double, 3>> at(views.size());
    size_t max_px = 1;
    for (size_t k = 0; k < views.size(); ++k) {
        const size_t i = (size_t)ds.train_indices[k];
        View& v = views[k];
        v.cam = camera_of(ds, i);
        v.wraps = camhost::full_longitude(v.cam);
        if (!v.wraps) v.widest = widest_angle(v.cam);
        // c2w columns are right, up and back (OpenGL); the rows below are
        // right, down and forward.
        const float* m = &ds.c2w[i * 12];
        for (int c = 0; c < 3; ++c) {
            v.R[c] = m[c * 4];
            v.R[3 + c] = -m[c * 4 + 1];
            v.R[6 + c] = -m[c * 4 + 2];
            at[k][(size_t)c] = m[c * 4 + 3];
        }
        max_px = std::max(max_px, (size_t)v.cam.width * v.cam.height);
    }
    std::vector<Sample> samples(T * K), sky_samples;
    std::vector<uint32_t> counts(T, 0), sky_counts;
    Params sky_p = p;
    sky_p.keep = std::min(K, 32);
    // Decoded a few at a time in parallel, about 2 GB of full images at once.
    const int B = (int)std::clamp<size_t>(2000000000ull / (max_px * 4), 1, 16);
    std::atomic<int> read{0};
    std::atomic<bool> stop{false};
    int planned = 0;
    Params::Stage stage = Params::Stage::Read;
    bool finding = p.find_sky != nullptr;
    const std::vector<std::vector<uint16_t>> sees = coverage(views);
    std::vector<uint8_t> taken(views.size(), 0);

    // Stacks photos, their sky apart from the rest where it is known: from a
    // mask file, or with `search` from find_sky. `done` gets each searched photo.
    using Searched = std::function<void(int pick, const Image& im, const std::vector<uint8_t>& sky)>;
    auto stack = [&](const std::vector<int>& picks, bool search, const Searched& done) {
        const int N = (int)picks.size();
        for (int b0 = 0; b0 < N && !stop; b0 += B) {
            const int nb = std::min(B, N - b0);
            std::vector<Image> batch((size_t)nb);
            std::vector<std::vector<uint8_t>> sky((size_t)nb);
            spirula::parallel_for(nb, [&](int64_t lo, int64_t hi) {
                for (int64_t k = lo; k < hi && !stop; ++k) {
                    const size_t i = (size_t)ds.train_indices[(size_t)picks[(size_t)(b0 + k)]];
                    const int turns = i < ds.exif_quarter_turns.size() ? ds.exif_quarter_turns[i] : 0;
                    Image& im = batch[(size_t)k];
                    im = read_image(ds.image_filenames[i], image_dir, p.shrink, turns, ds.widths[i],
                                    ds.heights[i], p.black);
                    if (p.mask_class && !im.px.empty() && i < ds.mask_filenames.size() && !ds.mask_filenames[i].empty())
                        apply_mask(im, ds.mask_filenames[i], turns, p.mask_class, sky[(size_t)k]);
                    if (!search && p.progress && !p.progress(stage, ++read, planned)) stop = true;
                }
            }, (unsigned)spirula::omp_threads());
            for (int k = 0; k < nb && !stop; ++k) {
                const int pick = picks[(size_t)(b0 + k)];
                Image& im = batch[(size_t)k];
                std::vector<uint8_t>& s = sky[(size_t)k];
                taken[(size_t)pick] = 1;
                const bool ok = !im.px.empty();
                if (search && ok && s.empty() && finding) {
                    finding = p.find_sky(im.px.data(), im.w, im.h, s) && s.size() == (size_t)im.w * im.h;
                    if (!finding) s.clear();
                }
                if (search && p.progress && !p.progress(stage, ++read, planned)) stop = true;
                if (!ok) { ++res.left_out; continue; }
                ++res.images;
                const int id = ds.train_indices[(size_t)pick];
                const View& v = views[(size_t)pick];
                const bool some = std::any_of(s.begin(), s.end(), [](uint8_t c) { return c != 0; });
                res.sky_searched += search;
                res.sky_found += some;
                if (done) done(pick, im, s);
                if (!some) { stack_image(v, im, id, p, samples, counts); continue; }
                if (sky_samples.empty()) {
                    sky_samples.resize(T * (size_t)sky_p.keep);
                    sky_counts.assign(T, 0);
                }
                stack_image(v, part_of(im, s, true), id, sky_p, sky_samples, sky_counts);
                stack_image(v, part_of(im, s, false), id, p, samples, counts);
            }
        }
    };

    const Vec3 up = mean_up(views);
    const bool has_up = up != Vec3{};
    if (finding && has_up) {
        std::vector<std::vector<uint16_t>> high(views.size());
        std::vector<Vec3> dir((size_t)kCoarseDirs);
        std::vector<uint8_t> is_high((size_t)kCoarseDirs);
        for (int d = 0; d < kCoarseDirs; ++d) {
            const Vec3 w = dir[(size_t)d] = coarse_dir(d);
            // A photo that stays lower than this shows next to no sky.
            is_high[(size_t)d] = w[0] * up[0] + w[1] * up[1] + w[2] * up[2] > std::sin(10 * kPi / 180);
        }
        int able = 0;
        for (size_t i = 0; i < views.size(); ++i) {
            for (const uint16_t d : sees[i]) if (is_high[d]) high[i].push_back(d);
            able += !high[i].empty();
        }
        planned = std::min(able, p.sky_photos);
        stage = Params::Stage::Search;
        stop = p.progress && !p.progress(stage, 0, planned);
        SkyPicker picker(high, coarse_area(), at, p.sky_photos);
        while (!stop && finding) {
            const std::vector<int> picks = picker.next();
            if (picks.empty()) break;
            stack(picks, true, [&](int pick, const Image& im, const std::vector<uint8_t>& sky) {
                std::vector<uint16_t> in;
                const View& v = views[(size_t)pick];
                for (const uint16_t d : high[(size_t)pick]) {
                    double px[2];
                    if (sky.empty() || !pixel_along(v, dir[d], px)) continue;
                    const int x = std::clamp((int)(px[0] * im.w / v.cam.width), 0, im.w - 1);
                    const int y = std::clamp((int)(px[1] * im.h / v.cam.height), 0, im.h - 1);
                    if (sky[(size_t)y * im.w + x]) in.push_back(d);
                }
                picker.searched(pick, in);
            });
        }
    }
    std::vector<int> picks;
    if (p.views > 0) picks = pick_views(sees, at, p.views, taken);
    else for (size_t k = 0; k < views.size(); ++k) if (!taken[k]) picks.push_back((int)k);
    planned = (int)picks.size();
    stage = read > 0 ? Params::Stage::More : Params::Stage::Read;
    read = 0;
    if (!stop && p.progress && !p.progress(stage, 0, planned)) stop = true;
    stack(picks, false, nullptr);
    if (stop) return Result{};
    if (res.images == 0) return res;

    std::vector<Stat> st = stats(samples, counts, p, nullptr);
    std::vector<float> lift;
    if (p.vignette) lift = fit_vignetting(samples, counts, p, st);
    samples = {};
    if (!sky_samples.empty()) {
        const std::vector<Stat> sky = stats(sky_samples, sky_counts, sky_p, lift.empty() ? nullptr : &lift);
        sky_samples = {};
        std::vector<Dir> dirs(T);
        std::vector<float> area(T);
        for (size_t t = 0; t < T; ++t) {
            const int r = (int)(t % ((size_t)F * F));
            dirs[t] = cube_dir((int)(t / ((size_t)F * F)), 2 * (r % F + 0.5) / F - 1, 2 * (r / F + 0.5) / F - 1);
            area[t] = (float)solid_angle(F, r % F, r / F);
        }
        if (has_up) res.sky_seen = sky_first(st, sky, dirs, area, up, p.lower);
        // Too little sky to go by, or no telling up: whatever is seen most.
        for (size_t t = 0; t < T && res.sky_seen == 0; ++t)
            if (sky[t].views > st[t].views) st[t] = sky[t];
    }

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

    const Field field = smooth_field(st, F, p.smooth * kPi / 180);
    const int S = field.face, B2 = S + 2;

    // Equirectangular, laid out as background.webp with the same `y_up`.
    res.y_up = p.y_up;
    res.width = std::max(p.width, 2);
    res.height = res.width / 2;
    res.rgb.resize((size_t)res.width * res.height * 3);
    spirula::parallel_for(res.height, [&](int64_t lo, int64_t hi) {
        for (int64_t py = lo; py < hi; ++py)
            for (int px = 0; px < res.width; ++px) {
                const double lat = (0.5 - (py + 0.5) / res.height) * kPi;
                const double lon = ((px + 0.5) / res.width - 0.5) * 2 * kPi;
                const Vec3 e = {std::cos(lat) * std::sin(lon), std::sin(lat), std::cos(lat) * std::cos(lon)};
                double u, v;
                const int f = face_uv(p.y_up ? Vec3{-e[0], -e[2], e[1]} : e, u, v);
                const double x = (u + 1) * 0.5 * S + 0.5, y = (v + 1) * 0.5 * S + 0.5;
                const int x0 = std::min((int)x, S), y0 = std::min((int)y, S);
                const float fx = (float)(x - x0), fy = (float)(y - y0);
                const auto* tap = &field.v[((size_t)f * B2 + y0) * B2 + x0];
                float m[3], rgb[3];
                for (int k = 0; k < 3; ++k)
                    m[k] = (1 - fy) * ((1 - fx) * tap[0][k] + fx * tap[1][k]) +
                           fy * ((1 - fx) * tap[B2][k] + fx * tap[B2 + 1][k]);
                feature_to_srgb(m, rgb);
                for (int k = 0; k < 3; ++k)
                    res.rgb[((size_t)py * res.width + px) * 3 + k] =
                        (uint8_t)std::clamp(rgb[k] * 255.0f + 0.5f, 0.0f, 255.0f);
            }
    }, (unsigned)spirula::omp_threads());
    res.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

std::vector<float> colors_along(const Result& r, const float* dirs, int n, int transfer,
                                bool is_linear) {
    std::vector<float> out(3 * (size_t)n, 0.0f);
    if (r.rgb.empty()) return out;
    for (int k = 0; k < n; ++k) {
        const Vec3 d = image_axes({dirs[3 * k], dirs[3 * k + 1], dirs[3 * k + 2]}, r.y_up);
        const double lon = std::atan2(d[0], d[2]), lat = std::atan2(d[1], std::hypot(d[0], d[2]));
        // The nearest pixel will do: the map is smooth over many of them.
        const int x = std::clamp((int)((lon / (2 * kPi) + 0.5) * r.width), 0, r.width - 1);
        const int y = std::clamp((int)((0.5 - lat / kPi) * r.height), 0, r.height - 1);
        const uint8_t* s = &r.rgb[((size_t)y * r.width + x) * 3];
        for (int c = 0; c < 3; ++c)
            out[3 * (size_t)k + c] = colorspace::display_to_working(
                s[c] / 255.0f, (colorspace::Transfer)transfer, is_linear) - 0.5f;
    }
    return out;
}

}  // namespace skyprior
