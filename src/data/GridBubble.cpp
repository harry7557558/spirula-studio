// The grid Bubble (data/GridBubble.h): rating viewpoints by view support,
// carving solid cells from sightlines, and the grid built from both.

#include "data/GridBubble.h"

#include "core/DistanceTransform.h"
#include "core/Parallel.h"
#include "data/DatasetParser.h"
#include "data/Json.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <sstream>
#include <thread>
#include <unordered_set>

namespace dsparse {
namespace {

struct Ball {
    double c[3] = {0, 0, 0};
    double r = 0;
};

// The cameras' hull scaled about its centroid, plus `margin` times the 60th
// percentile point-to-camera distance, covered by at most 64 balls: where
// viewpoints are sampled. Empty without two cameras and some points.
inline std::vector<Ball> camera_balls(const std::vector<double>& cams,
                                                  const std::vector<double>& points,
                                                  double scale = 1.25, double margin = 0.1) {
    std::vector<Ball> out;
    const size_t n = cams.size() / 3, np = points.size() / 3;
    if (n < 2 || np == 0) return out;
    auto cam = [&](size_t i) { return &cams[i * 3]; };
    double c0[3] = {0, 0, 0};
    for (size_t i = 0; i < n; ++i)
        for (int a = 0; a < 3; ++a) c0[a] += cam(i)[a] / (double)n;

    std::vector<double> depth;
    const size_t stride = std::max<size_t>(1, np / 20000);
    for (size_t i = 0; i < np; i += stride) {
        double best = INFINITY;
        for (size_t j = 0; j < n; ++j) {
            double d = 0;
            for (int a = 0; a < 3; ++a) d += (points[i*3+a] - cam(j)[a]) * (points[i*3+a] - cam(j)[a]);
            best = std::min(best, d);
        }
        depth.push_back(std::sqrt(best));
    }
    std::nth_element(depth.begin(), depth.begin() + depth.size() * 6 / 10, depth.end());
    const double grow = margin * depth[depth.size() * 6 / 10];
    scale = std::max(scale, 1.0);

    // The scaled hull as 256 support planes; sdist is <= 0 inside it.
    const int kDirs = 256;
    std::vector<double> dirs(kDirs * 3), support(kDirs);
    for (int k = 0; k < kDirs; ++k) {
        const double z = 1.0 - 2.0 * (k + 0.5) / kDirs;
        const double r = std::sqrt(std::max(0.0, 1.0 - z * z)), az = 2.39996323 * k;
        double* d = &dirs[k * 3];
        d[0] = r * std::cos(az); d[1] = r * std::sin(az); d[2] = z;
        double h = -INFINITY;
        for (size_t j = 0; j < n; ++j) h = std::max(h, d[0]*cam(j)[0] + d[1]*cam(j)[1] + d[2]*cam(j)[2]);
        const double hc = d[0]*c0[0] + d[1]*c0[1] + d[2]*c0[2];
        support[k] = hc + scale * (h - hc);
    }
    auto sdist = [&](const double p[3]) {
        double s = -INFINITY;
        for (int k = 0; k < kDirs; ++k)
            s = std::max(s, dirs[k*3]*p[0] + dirs[k*3+1]*p[1] + dirs[k*3+2]*p[2] - support[k]);
        return s;
    };

    // Candidates: the cameras and random averages of 2 to 4 of them.
    std::mt19937 rng(9001u);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    std::vector<Ball> cand;
    for (size_t j = 0; j < n; ++j) cand.push_back({{cam(j)[0], cam(j)[1], cam(j)[2]}, 0});
    for (int m = 2; m <= 4; ++m)
        for (int i = 0; i < 1024; ++i) {
            double w[4], ws = 0, p[3] = {0, 0, 0};
            for (int j = 0; j < m; ++j) { w[j] = -std::log(std::max(uni(rng), 1e-7)); ws += w[j]; }
            for (int j = 0; j < m; ++j) {
                const double* c = cam(rng() % n);
                for (int a = 0; a < 3; ++a) p[a] += w[j] / ws * c[a];
            }
            cand.push_back({{p[0], p[1], p[2]}, 0});
        }
    for (Ball& b : cand) b.r = grow - sdist(b.c);

    // Samples of the volume, then a greedy cover with incremental gains.
    double lo[3], hi[3];
    for (int a = 0; a < 3; ++a) { lo[a] = INFINITY; hi[a] = -INFINITY; }
    for (size_t j = 0; j < n; ++j)
        for (int a = 0; a < 3; ++a) { lo[a] = std::min(lo[a], cam(j)[a]); hi[a] = std::max(hi[a], cam(j)[a]); }
    for (int a = 0; a < 3; ++a) {
        const double ext = scale * (hi[a] - lo[a]) + grow;
        lo[a] -= ext; hi[a] += ext;
    }
    std::vector<double> samp;
    for (int i = 0; i < 400000 && samp.size() < 8000 * 3; ++i) {
        double p[3];
        for (int a = 0; a < 3; ++a) p[a] = lo[a] + (hi[a] - lo[a]) * uni(rng);
        if (sdist(p) <= grow) samp.insert(samp.end(), p, p + 3);
    }
    const size_t nc = cand.size(), ns = samp.size() / 3;
    std::vector<uint8_t> hit(nc * ns);
    std::vector<int32_t> gain(nc, 0);
    for (size_t j = 0; j < nc; ++j)
        for (size_t i = 0; i < ns; ++i) {
            double d = 0;
            for (int a = 0; a < 3; ++a) d += (samp[i*3+a] - cand[j].c[a]) * (samp[i*3+a] - cand[j].c[a]);
            hit[j * ns + i] = cand[j].r > 0 && d <= cand[j].r * cand[j].r;
            gain[j] += hit[j * ns + i];
        }
    std::vector<uint8_t> covered(ns, 0);
    while (out.size() < 64) {
        const size_t j = size_t(std::max_element(gain.begin(), gain.end()) - gain.begin());
        if (gain[j] <= 0) break;
        out.push_back(cand[j]);
        for (size_t i = 0; i < ns; ++i)
            if (hit[j * ns + i] && !covered[i]) {
                covered[i] = 1;
                for (size_t k = 0; k < nc; ++k) gain[k] -= hit[k * ns + i];
            }
    }
    return out;
}


using V3 = std::array<double, 3>;
constexpr double kPi = 3.14159265358979323846;
constexpr float kInf = std::numeric_limits<float>::infinity();

unsigned workers() { return std::max(1u, std::thread::hardware_concurrency()); }

double dot3(const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double norm(const V3& a) { return std::sqrt(dot3(a.data(), a.data())); }
V3 cross(const V3& a, const V3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
V3 unit(const V3& a) {
    const double n = norm(a);
    return n > 1e-300 ? V3{a[0] / n, a[1] / n, a[2] / n} : V3{0, 0, 0};
}

void say(std::vector<std::string>* log, const char* fmt, ...) {
    if (!log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log->push_back(buf);
}

// About n of the points, one per occupied voxel, so the surface is sampled evenly.
std::vector<V3> voxel_thin(const std::vector<V3>& X, size_t n, std::mt19937_64& rng) {
    if (X.size() <= n) return X;
    V3 lo = X[0], hi = X[0];
    for (const auto& x : X)
        for (int a = 0; a < 3; a++) lo[a] = std::min(lo[a], x[a]), hi[a] = std::max(hi[a], x[a]);
    const double ext = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], 1e-12});
    auto key = [&](const V3& x, double size, uint64_t& k) {
        uint64_t q[3];
        for (int a = 0; a < 3; a++) {
            const double g = std::floor((x[a] - lo[a]) / size);
            if (g >= (double)(1 << 21)) return false;
            q[a] = (uint64_t)g;
        }
        k = q[0] | (q[1] << 21) | (q[2] << 42);
        return true;
    };
    auto count = [&](double size) {
        std::unordered_set<uint64_t> seen;
        seen.reserve(X.size());
        uint64_t k;
        for (const auto& x : X) {
            if (!key(x, size, k)) return X.size();
            seen.insert(k);
        }
        return seen.size();
    };
    double l = std::log(ext * 1e-7), h = std::log(ext), size = ext;
    for (int it = 0; it < 30; it++) {
        size = std::exp(0.5 * (l + h));
        const size_t m = count(size);
        if (std::fabs((double)m - (double)n) < 0.05 * (double)n) break;
        (m < n ? h : l) = std::log(size);
    }
    std::vector<size_t> order(X.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::shuffle(order.begin(), order.end(), rng);
    std::unordered_set<uint64_t> taken;
    std::vector<V3> out;
    uint64_t k;
    for (size_t i : order)
        if (key(X[i], size, k) && taken.insert(k).second) out.push_back(X[i]);
    return out;
}

// Where world point x falls in photo c: pixel, and range from its centre.
bool project(const BubbleCamera& c, const V3& x, double& u, double& v, double& range) {
    const V3 d = sub(x, {c.c[0], c.c[1], c.c[2]});
    const double cx = dot3(c.r, d.data()), cy = dot3(c.r + 3, d.data()), cz = dot3(c.r + 6, d.data());
    range = norm(d);
    if (c.model == 3) {  // equirectangular: the whole sphere is in frame
        u = (std::atan2(cx, cz) / (2 * kPi) + 0.5) * c.width;
        v = (std::atan2(cy, std::hypot(cx, cz)) / kPi + 0.5) * c.height;
    } else if (c.model == 1 || c.model == 2) {
        const double rho = std::hypot(cx, cy), th = std::atan2(rho, cz);
        const double r = c.model == 1 ? th : 2.0 * std::sin(0.5 * th);
        const double s = rho > 1e-12 ? r / rho : 0.0;
        u = c.cx + c.fx * cx * s;
        v = c.cy + c.fy * cy * s;
    } else {
        if (cz <= 1e-9) return false;
        u = c.fx * cx / cz + c.cx;
        v = c.fy * cy / cz + c.cy;
    }
    return u >= 0 && u < c.width && v >= 0 && v < c.height;
}

// The unit direction, world frame, of pixel (u, v) of photo c.
bool unproject(const BubbleCamera& c, double u, double v, V3& out) {
    double d[3];
    if (c.model == 3) {
        const double lon = (u / c.width - 0.5) * 2 * kPi, lat = (v / c.height - 0.5) * kPi;
        d[0] = std::cos(lat) * std::sin(lon), d[1] = std::sin(lat), d[2] = std::cos(lat) * std::cos(lon);
    } else {
        const double x = (u - c.cx) / c.fx, y = (v - c.cy) / c.fy;
        if (c.model == 1 || c.model == 2) {
            const double r = std::hypot(x, y);
            const double th = c.model == 1 ? r : 2.0 * std::asin(std::min(0.5 * r, 1.0));
            const double s = r > 1e-12 ? std::sin(th) / r : 1.0;
            d[0] = x * s, d[1] = y * s, d[2] = std::cos(th);
        } else {
            d[0] = x, d[1] = y, d[2] = 1;
        }
    }
    const double n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(n > 0)) return false;
    // Rows of r are the camera's axes, so the world direction is r^T d.
    for (int a = 0; a < 3; a++) out[a] = (c.r[a] * d[0] + c.r[3 + a] * d[1] + c.r[6 + a] * d[2]) / n;
    return true;
}

double half_fov(const BubbleCamera& c) {
    if (c.model == 3) return kPi / 2;
    const double r = 0.5 * c.width / std::max(c.fx, 1e-9);
    if (c.model == 1) return std::min(r, kPi / 2);
    if (c.model == 2) return std::min(2.0 * std::asin(std::min(0.5 * r, 1.0)), kPi / 2);
    return std::atan(r);
}

// A photo's coarse depth map: the nearest occluder per cell, 96 on the long side.
struct DepthMap {
    int gw = 0, gh = 0;
    double cell = 1;
    std::vector<float> z;
    void build(const BubbleCamera& c, const std::vector<V3>& O) {
        cell = std::max(c.width, c.height) / 96.0;
        gw = (int)std::ceil(c.width / cell), gh = (int)std::ceil(c.height / cell);
        z.assign((size_t)gw * gh, kInf);
        double u, v, r;
        for (const auto& o : O)
            if (project(c, o, u, v, r)) {
                float& s = z[at(u, v)];
                s = std::min(s, (float)r);
            }
    }
    size_t at(double u, double v) const {
        const int i = std::clamp((int)(u / cell), 0, gw - 1), j = std::clamp((int)(v / cell), 0, gh - 1);
        return (size_t)j * gw + i;
    }
    bool sees(const BubbleCamera& c, const V3& x) const {
        double u, v, r;
        return project(c, x, u, v, r) && r <= z[at(u, v)] * 1.05;
    }
};

// The same around a viewpoint, over the whole sphere, 128 x 64.
int sphere_cell(const V3& d) {
    const double lon = (std::atan2(d[1], d[0]) + kPi) / (2 * kPi);
    const double lat = std::acos(std::clamp(d[2], -1.0, 1.0)) / kPi;
    return std::clamp((int)(lat * 64), 0, 63) * 128 + std::clamp((int)(lon * 128), 0, 127);
}

std::vector<V3> fibonacci(int n) {
    std::vector<V3> out((size_t)n);
    for (int k = 0; k < n; k++) {
        const double z = 1 - 2 * (k + 0.5) / n, r = std::sqrt(std::max(0.0, 1 - z * z));
        const double a = 2.39996323 * k;
        out[(size_t)k] = {r * std::cos(a), r * std::sin(a), z};
    }
    return out;
}

// A grid of cells, C order, and the shapes the build works with.
struct Grid {
    int n[3];
    int64_t size() const { return (int64_t)n[0] * n[1] * n[2]; }
    int64_t at(int i, int j, int k) const { return ((int64_t)i * n[1] + j) * n[2] + k; }
    void ijk(int64_t c, int& i, int& j, int& k) const {
        k = (int)(c % n[2]);
        j = (int)((c / n[2]) % n[1]);
        i = (int)(c / ((int64_t)n[1] * n[2]));
    }
};
using Mask = std::vector<uint8_t>;

// Squared distance, in cells, from each cell to the nearest set one.
std::vector<float> sq_dist_to(const Grid& g, const Mask& set) {
    std::vector<float> d(set.size());
    for (size_t c = 0; c < set.size(); c++) d[c] = set[c] ? 0.0f : kInf;
    for (int ax = 0; ax < 3; ax++) {
        const int len = g.n[ax];
        const int64_t stride = ax == 0 ? (int64_t)g.n[1] * g.n[2] : ax == 1 ? g.n[2] : 1;
        const int64_t lines = g.size() / len;
        spirula::parallel_for(lines, [&](int64_t lo, int64_t hi) {
            std::vector<float> f((size_t)len), out((size_t)len);
            std::vector<int> v((size_t)len);
            std::vector<double> z((size_t)len + 1);
            for (int64_t l = lo; l < hi; l++) {
                // Line l's first cell: l counted over the other two axes.
                int64_t base;
                if (ax == 0) base = l;
                else if (ax == 1) base = (l / g.n[2]) * (int64_t)g.n[1] * g.n[2] + l % g.n[2];
                else base = l * g.n[2];
                for (int q = 0; q < len; q++) f[(size_t)q] = d[(size_t)(base + q * stride)];
                edt::dt_1d_squared(f.data(), out.data(), len, v.data(), z.data());
                for (int q = 0; q < len; q++) d[(size_t)(base + q * stride)] = out[(size_t)q];
            }
        }, workers(), 64);
    }
    return d;
}

// Outside on the grid's faces, so the surface closes where the grid ends.
void clear_border(const Grid& g, Mask& m) {
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++)
                if (i == 0 || j == 0 || k == 0 || i == g.n[0] - 1 || j == g.n[1] - 1 || k == g.n[2] - 1)
                    m[(size_t)g.at(i, j, k)] = 0;
}

Mask dilate(const Grid& g, const Mask& m, double r) {
    const auto d = sq_dist_to(g, m);
    Mask out(m.size());
    for (size_t c = 0; c < m.size(); c++) out[c] = d[c] <= r * r + 1e-9;
    return out;
}

// Erosion with everything past the grid unset, as scipy's binary_erosion has it.
Mask erode(const Grid& g, const Mask& m, double r) {
    const int p = (int)std::ceil(r) + 1;
    Grid G{{g.n[0] + 2 * p, g.n[1] + 2 * p, g.n[2] + 2 * p}};
    Mask out_set((size_t)G.size(), 1);
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++) out_set[(size_t)G.at(i + p, j + p, k + p)] = !m[(size_t)g.at(i, j, k)];
    const Mask grown = dilate(G, out_set, r);
    Mask out(m.size());
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++) out[(size_t)g.at(i, j, k)] = !grown[(size_t)G.at(i + p, j + p, k + p)];
    return out;
}

// 26-connected pieces: a label a cell (0 outside the mask) and their count.
std::vector<int> label(const Grid& g, const Mask& m, int& count) {
    std::vector<int> lab(m.size(), 0);
    count = 0;
    std::vector<int64_t> stack;
    for (int64_t s = 0; s < g.size(); s++) {
        if (!m[(size_t)s] || lab[(size_t)s]) continue;
        lab[(size_t)s] = ++count;
        stack.push_back(s);
        while (!stack.empty()) {
            const int64_t c = stack.back();
            stack.pop_back();
            int i, j, k;
            g.ijk(c, i, j, k);
            for (int di = -1; di <= 1; di++)
                for (int dj = -1; dj <= 1; dj++)
                    for (int dk = -1; dk <= 1; dk++) {
                        const int a = i + di, b = j + dj, e = k + dk;
                        if (a < 0 || b < 0 || e < 0 || a >= g.n[0] || b >= g.n[1] || e >= g.n[2]) continue;
                        const int64_t q = g.at(a, b, e);
                        if (m[(size_t)q] && !lab[(size_t)q]) {
                            lab[(size_t)q] = count;
                            stack.push_back(q);
                        }
                    }
        }
    }
    return lab;
}

// A separable Gaussian, sigma in cells, zero past the grid, cut at 4 sigma.
void gaussian(const Grid& g, std::vector<double>& a, double sigma) {
    if (!(sigma > 0)) return;
    const int rad = (int)(4.0 * sigma + 0.5);
    std::vector<double> w((size_t)(2 * rad + 1));
    double sum = 0;
    for (int t = -rad; t <= rad; t++) sum += w[(size_t)(t + rad)] = std::exp(-0.5 * t * t / (sigma * sigma));
    for (auto& x : w) x /= sum;
    for (int ax = 0; ax < 3; ax++) {
        const int len = g.n[ax];
        const int64_t stride = ax == 0 ? (int64_t)g.n[1] * g.n[2] : ax == 1 ? g.n[2] : 1;
        const int64_t lines = g.size() / len;
        spirula::parallel_for(lines, [&](int64_t lo, int64_t hi) {
            std::vector<double> f((size_t)len);
            for (int64_t l = lo; l < hi; l++) {
                int64_t base;
                if (ax == 0) base = l;
                else if (ax == 1) base = (l / g.n[2]) * (int64_t)g.n[1] * g.n[2] + l % g.n[2];
                else base = l * g.n[2];
                for (int q = 0; q < len; q++) f[(size_t)q] = a[(size_t)(base + q * stride)];
                for (int q = 0; q < len; q++) {
                    double s = 0;
                    for (int t = std::max(-rad, -q); t <= std::min(rad, len - 1 - q); t++)
                        s += w[(size_t)(t + rad)] * f[(size_t)(q + t)];
                    a[(size_t)(base + q * stride)] = s;
                }
            }
        }, workers(), 64);
    }
}

}  // namespace

GridBubble build_grid_bubble(const std::vector<BubbleCamera>& cams, const std::vector<double>& points,
                             const double up_in[3], const GridBubbleParams& p,
                             std::vector<std::string>* log) {
    GridBubble out;
    const size_t nc = cams.size();
    if (nc < 2 || points.size() < 3) return out;
    std::mt19937_64 rng(p.seed);

    std::vector<V3> C(nc), allX(points.size() / 3);
    for (size_t i = 0; i < nc; i++) C[i] = {cams[i].c[0], cams[i].c[1], cams[i].c[2]};
    for (size_t i = 0; i < allX.size(); i++) allX[i] = {points[3 * i], points[3 * i + 1], points[3 * i + 2]};
    V3 c0{0, 0, 0};
    for (const auto& c : C)
        for (int a = 0; a < 3; a++) c0[a] += c[a] / (double)nc;
    std::vector<double> nn(nc, INFINITY), rad(nc);
    for (size_t i = 0; i < nc; i++) rad[i] = norm(sub(C[i], c0));
    auto median = [](std::vector<double> v) {
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        return v[v.size() / 2];
    };
    const double spread = median(rad);
    // The nearest other position: a rig's lenses share one.
    const double same = 1e-6 * std::max(spread, 1e-12);
    spirula::parallel_for((int64_t)nc, [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; i++)
            for (size_t j = 0; j < nc; j++) {
                const double d = norm(sub(C[(size_t)i], C[j]));
                if (d > same) nn[(size_t)i] = std::min(nn[(size_t)i], d);
            }
    }, workers(), 16);
    for (auto& d : nn)
        if (!std::isfinite(d)) d = spread;
    const double spacing = median(nn);
    const double w_far = p.far_spread * spread + *std::max_element(rad.begin(), rad.end());
    std::vector<double> fovs(nc);
    for (size_t i = 0; i < nc; i++) fovs[i] = half_fov(cams[i]);
    const double cos_fov = std::cos(median(fovs));

    const std::vector<V3> X = voxel_thin(allX, (size_t)p.points, rng);
    const std::vector<V3> O = voxel_thin(allX, (size_t)p.occluders, rng);
    say(log, "%zu cameras, spacing %.3g; %zu scored points, %zu occluders", nc, spacing, X.size(), O.size());

    // Each scored point's observers: the photos whose frames hold it, unoccluded,
    // as unit rays from each photo to it.
    std::vector<std::vector<int>> seen_by(nc);
    spirula::parallel_for((int64_t)nc, [&](int64_t lo, int64_t hi) {
        DepthMap zb;
        for (int64_t k = lo; k < hi; k++) {
            zb.build(cams[(size_t)k], O);
            for (size_t i = 0; i < X.size(); i++)
                if (zb.sees(cams[(size_t)k], X[i])) seen_by[(size_t)k].push_back((int)i);
        }
    }, workers());
    std::vector<int64_t> off(X.size() + 1, 0);
    for (const auto& s : seen_by)
        for (int i : s) off[(size_t)i + 1]++;
    for (size_t i = 0; i < X.size(); i++) off[i + 1] += off[i];
    std::vector<float> U((size_t)off.back() * 3);
    {
        std::vector<int64_t> fill(off.begin(), off.end() - 1);
        for (size_t k = 0; k < nc; k++)
            for (int i : seen_by[k]) {
                const V3 d = unit(sub(X[(size_t)i], C[k]));
                float* u = &U[(size_t)fill[(size_t)i]++ * 3];
                u[0] = (float)d[0], u[1] = (float)d[1], u[2] = (float)d[2];
            }
    }

    // Viewpoints, sampled in and just past the cameras' hull, and the photos' own.
    std::vector<double> cflat, pflat;
    for (const auto& c : C) cflat.insert(cflat.end(), c.begin(), c.end());
    for (const auto& x : allX) pflat.insert(pflat.end(), x.begin(), x.end());
    const auto hull = camera_balls(cflat, pflat);
    const double pad = spacing;
    auto gap = [&](const V3& q) {
        double best = INFINITY;
        for (const auto& b : hull) best = std::min(best, norm(sub(q, {b.c[0], b.c[1], b.c[2]})) - b.r);
        return best;
    };
    V3 blo{INFINITY, INFINITY, INFINITY}, bhi{-INFINITY, -INFINITY, -INFINITY};
    for (const auto& b : hull)
        for (int a = 0; a < 3; a++) blo[a] = std::min(blo[a], b.c[a] - b.r - pad), bhi[a] = std::max(bhi[a], b.c[a] + b.r + pad);
    std::vector<V3> P;
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    for (int64_t tries = 0; !hull.empty() && (int)P.size() < p.views && tries < 1000LL * p.views; tries++) {
        const V3 q{blo[0] + uni(rng) * (bhi[0] - blo[0]), blo[1] + uni(rng) * (bhi[1] - blo[1]),
                   blo[2] + uni(rng) * (bhi[2] - blo[2])};
        if (gap(q) <= pad) P.push_back(q);
    }
    P.insert(P.end(), C.begin(), C.end());

    // Rate each: good when most of its scored views have the photos' support.
    const auto D = fibonacci(p.dirs);
    const double cos_obs = std::cos(p.angle * kPi / 180), cos_wide = std::cos(p.surround_widest * kPi / 180);
    const double max_gap = p.surround_gap * kPi / 180;
    auto supported = [&](size_t i, const V3& v) {
        int close = 0;
        for (int64_t o = off[i]; o < off[i + 1]; o++) {
            const float* u = &U[(size_t)o * 3];
            close += u[0] * v[0] + u[1] * v[1] + u[2] * v[2] >= cos_obs;
        }
        if (close >= p.min_obs) return true;
        // Or observers on every side of the ray: no gap wider than surround_gap.
        const V3 e1 = unit(cross(v, std::fabs(v[0]) < 0.9 ? V3{1, 0, 0} : V3{0, 1, 0})), e2 = cross(v, e1);
        double az[512];
        int n = 0;
        for (int64_t o = off[i]; o < off[i + 1] && n < 512; o++) {
            const float* u = &U[(size_t)o * 3];
            if (u[0] * v[0] + u[1] * v[1] + u[2] * v[2] < cos_wide) continue;
            az[n++] = std::atan2(u[0] * e2[0] + u[1] * e2[1] + u[2] * e2[2], u[0] * e1[0] + u[1] * e1[1] + u[2] * e1[2]);
        }
        if (n < 3) return false;
        std::sort(az, az + n);
        double big = 2 * kPi - (az[n - 1] - az[0]);
        for (int t = 1; t < n; t++) big = std::max(big, az[t] - az[t - 1]);
        return big <= max_gap;
    };
    std::vector<uint8_t> good(P.size(), 0);
    spirula::parallel_for((int64_t)P.size(), [&](int64_t lo, int64_t hi) {
        std::vector<float> zb(64 * 128);
        std::vector<double> tot(D.size()), sup(D.size());
        std::vector<int> cnt(D.size());
        for (int64_t t = lo; t < hi; t++) {
            const V3& q = P[(size_t)t];
            std::fill(zb.begin(), zb.end(), kInf);
            for (const auto& o : O) {
                const V3 d = sub(o, q);
                const double r = norm(d);
                if (r > 0) {
                    float& z = zb[(size_t)sphere_cell({d[0] / r, d[1] / r, d[2] / r})];
                    z = std::min(z, (float)r);
                }
            }
            std::fill(tot.begin(), tot.end(), 0.0);
            std::fill(sup.begin(), sup.end(), 0.0);
            std::fill(cnt.begin(), cnt.end(), 0);
            for (size_t i = 0; i < X.size(); i++) {
                const V3 d = sub(X[i], q);
                const double r = norm(d);
                if (!(r > 1e-9) || r > w_far) continue;
                const V3 v{d[0] / r, d[1] / r, d[2] / r};
                if (r > zb[(size_t)sphere_cell(v)] * 1.05) continue;
                const double w = 1.0 / (r * r);
                int ok = -1;
                for (size_t k = 0; k < D.size(); k++) {
                    if (dot3(v.data(), D[k].data()) < cos_fov) continue;
                    if (ok < 0) ok = supported(i, v);
                    tot[k] += w, sup[k] += w * ok, cnt[k]++;
                }
            }
            int scored = 0, fine = 0;
            for (size_t k = 0; k < D.size(); k++) {
                if (cnt[k] < p.min_pts || !(tot[k] > 0)) continue;
                scored++;
                fine += sup[k] / tot[k] >= p.bad;
            }
            good[(size_t)t] = scored > 0 && fine >= p.good_share * scored;
        }
    }, workers(), 8);
    const size_t n_good = (size_t)std::count(good.begin(), good.end(), 1);
    say(log, "%zu viewpoints rated, %.0f%% good", P.size(), 100.0 * n_good / std::max<size_t>(P.size(), 1));

    // The grid, aligned with the up, covering the viewpoints.
    V3 up = unit({up_in[0], up_in[1], up_in[2]});
    if (norm(up) == 0) up = {0, 0, 1};
    const V3 e1 = unit(cross(up, std::fabs(up[0]) < 0.9 ? V3{1, 0, 0} : V3{0, 1, 0})), e2 = cross(up, e1);
    const V3 E[3] = {e1, e2, up};
    auto to_grid = [&](const V3& x) { return V3{dot3(E[0].data(), x.data()), dot3(E[1].data(), x.data()), dot3(E[2].data(), x.data())}; };
    V3 lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
    std::vector<V3> Pg(P.size());
    for (size_t i = 0; i < P.size(); i++) {
        Pg[i] = to_grid(P[i]);
        for (int a = 0; a < 3; a++) lo[a] = std::min(lo[a], Pg[i][a]), hi[a] = std::max(hi[a], Pg[i][a]);
    }
    const double cell = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}) / p.cells;
    if (!(cell > 0)) return out;
    Grid g{{(int)std::ceil((hi[0] - lo[0]) / cell) + 1, (int)std::ceil((hi[1] - lo[1]) / cell) + 1,
            (int)std::ceil((hi[2] - lo[2]) / cell) + 1}};
    const size_t N = (size_t)g.size();
    auto cell_of = [&](const V3& xg, int* ijk) {
        for (int a = 0; a < 3; a++) ijk[a] = std::clamp((int)((xg[a] - lo[a]) / cell), 0, g.n[a] - 1);
        return g.at(ijk[0], ijk[1], ijk[2]);
    };
    say(log, "grid %d x %d x %d, cell %.3g", g.n[0], g.n[1], g.n[2], cell);

    // The field: the smoothed share of good viewpoints; none near is bad.
    std::vector<double> hit(N, 0.0), gd(N, 0.0);
    for (size_t i = 0; i < P.size(); i++) {
        int ijk[3];
        const int64_t c = cell_of(Pg[i], ijk);
        hit[(size_t)c] += 1;
        gd[(size_t)c] += good[i];
    }
    const double box = (hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]);
    const double vs = std::cbrt(box / (double)P.size());
    gaussian(g, hit, vs / cell);
    gaussian(g, gd, vs / cell);
    const double expect = (double)P.size() * cell * cell * cell / box;
    std::vector<double> field(N);
    for (size_t c = 0; c < N; c++) field[c] = hit[c] > 0.2 * expect ? gd[c] / std::max(hit[c], 1e-12) : 0.0;

    // Solid cells: sightlines from the photos end in them more than they pass.
    std::vector<std::atomic<uint32_t>> ends(N), passes(N);
    for (size_t c = 0; c < N; c++) ends[c] = 0, passes[c] = 0;
    spirula::parallel_for((int64_t)nc, [&](int64_t klo, int64_t khi) {
        DepthMap zb;
        for (int64_t k = klo; k < khi; k++) {
            zb.build(cams[(size_t)k], O);
            const V3 a = to_grid(C[(size_t)k]);
            const V3 ag{(a[0] - lo[0]) / cell, (a[1] - lo[1]) / cell, (a[2] - lo[2]) / cell};
            for (const auto& o : O) {
                if (!zb.sees(cams[(size_t)k], o)) continue;
                const V3 b = to_grid(o);
                const V3 bg{(b[0] - lo[0]) / cell, (b[1] - lo[1]) / cell, (b[2] - lo[2]) / cell};
                bool in = true;
                for (int t = 0; t < 3; t++) in &= bg[t] >= 0 && bg[t] < g.n[t];
                if (in) ends[(size_t)g.at((int)bg[0], (int)bg[1], (int)bg[2])].fetch_add(2, std::memory_order_relaxed);
                // Half a cell a step, from the photo to 1.5 cells short of the point.
                const V3 d = sub(bg, ag);
                const double L = norm(d);
                double t0 = 0, t1 = L - 1.5;
                for (int t = 0; t < 3 && t0 < t1; t++) {
                    if (std::fabs(d[t]) < 1e-12) {
                        if (ag[t] < 0 || ag[t] >= g.n[t]) t1 = -1;
                        continue;
                    }
                    double s0 = (0 - ag[t]) / d[t] * L, s1 = (g.n[t] - ag[t]) / d[t] * L;
                    if (s0 > s1) std::swap(s0, s1);
                    t0 = std::max(t0, s0), t1 = std::min(t1, s1);
                }
                for (double s = std::ceil(t0 / 0.5) * 0.5; s < t1; s += 0.5) {
                    int ijk[3];
                    bool ok = true;
                    for (int t = 0; t < 3; t++) {
                        ijk[t] = (int)std::floor(ag[t] + d[t] * s / L);
                        ok &= ijk[t] >= 0 && ijk[t] < g.n[t];
                    }
                    if (ok) passes[(size_t)g.at(ijk[0], ijk[1], ijk[2])].fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    }, workers());
    Mask solid(N, 0);
    for (size_t c = 0; c < N; c++) {
        const double e = ends[c] * 0.5, s = passes[c] * 0.5;
        solid[c] = e + s >= p.seen && e >= p.seen && e > p.solid * (e + s);
    }
    {
        Mask lone(N, 0);
        for (int64_t c = 0; c < g.size(); c++) {
            if (!solid[(size_t)c]) continue;
            int i, j, k, n = 0;
            g.ijk(c, i, j, k);
            for (int a = std::max(i - 1, 0); a <= std::min(i + 1, g.n[0] - 1); a++)
                for (int b = std::max(j - 1, 0); b <= std::min(j + 1, g.n[1] - 1); b++)
                    for (int e = std::max(k - 1, 0); e <= std::min(k + 1, g.n[2] - 1); e++) n += solid[(size_t)g.at(a, b, e)];
            lone[(size_t)c] = n <= 1;
        }
        for (size_t c = 0; c < N; c++) solid[c] &= !lone[c];
    }
    std::vector<std::array<int, 3>> cam(nc);
    Mask stood(N, 0);
    for (size_t i = 0; i < nc; i++) stood[(size_t)cell_of(to_grid(C[i]), cam[i].data())] = 1;
    {   // Not where a photo was taken from: a cube half a spacing about each.
        const int r = std::max((int)std::lround(0.5 * spacing / cell), 1);
        for (const auto& c : cam)
            for (int a = std::max(c[0] - r, 0); a <= std::min(c[0] + r, g.n[0] - 1); a++)
                for (int b = std::max(c[1] - r, 0); b <= std::min(c[1] + r, g.n[1] - 1); b++)
                    for (int e = std::max(c[2] - r, 0); e <= std::min(c[2] + r, g.n[2] - 1); e++) solid[(size_t)g.at(a, b, e)] = 0;
    }
    const Mask& blocked = solid;
    say(log, "solid cells %.2f%%", 100.0 * std::count(solid.begin(), solid.end(), 1) / (double)N);

    // Inside: where good viewpoints reach keep, smoothed, with room about each camera.
    for (size_t c = 0; c < N; c++)
        if (blocked[c]) field[c] = 0;
    Mask inside(N);
    for (size_t c = 0; c < N; c++) inside[c] = field[c] >= p.keep;
    const double rs = p.smooth * spacing / cell;
    if (rs >= 1) inside = dilate(g, erode(g, inside, rs), rs);
    if (p.around > 0) {
        // The photographer's walk: each photo joined to its nearest few within
        // `walk` spacings, where no solid cell lies between, then thickened.
        Mask path = stood;
        std::vector<V3> Cc(nc);
        for (size_t i = 0; i < nc; i++) {
            const V3 a = to_grid(C[i]);
            for (int t = 0; t < 3; t++) Cc[i][t] = (a[t] - lo[t]) / cell;
        }
        const double reach = p.walk * spacing;
        for (size_t i = 0; i < nc; i++) {
            std::vector<std::pair<double, size_t>> nbrs;
            for (size_t j = 0; j < nc; j++) {
                const double d = norm(sub(C[i], C[j]));
                if (j != i && d > same && d <= reach) nbrs.push_back({d, j});
            }
            const size_t k = std::min<size_t>(nbrs.size(), 4);
            std::partial_sort(nbrs.begin(), nbrs.begin() + (std::ptrdiff_t)k, nbrs.end());
            for (size_t m = 0; m < k; m++) {
                const V3 d = sub(Cc[nbrs[m].second], Cc[i]);
                const double L = norm(d);
                std::vector<int64_t> cells;
                bool clear = true;
                for (double s = 0; s <= L && clear; s += 0.5) {
                    int ijk[3];
                    for (int t = 0; t < 3; t++) ijk[t] = std::clamp((int)std::floor(Cc[i][t] + d[t] * s / L), 0, g.n[t] - 1);
                    const int64_t c = g.at(ijk[0], ijk[1], ijk[2]);
                    clear = !blocked[(size_t)c];
                    cells.push_back(c);
                }
                if (clear)
                    for (int64_t c : cells) path[(size_t)c] = 1;
            }
        }
        const Mask by_cams = dilate(g, path, p.around * spacing / cell);
        for (size_t c = 0; c < N; c++) inside[c] |= by_cams[c];
    }
    // Closed after the walk is added, so its tube and the rest meet smoothly.
    if (rs >= 1) inside = erode(g, dilate(g, inside, rs), rs);
    for (size_t c = 0; c < N; c++) inside[c] &= !blocked[c];
    // Only pieces holding cameras are kept, each as it is: joining them opens
    // doorways, which is left to the pass after training.
    {
        int count;
        const auto lab = label(g, inside, count);
        std::vector<uint8_t> has((size_t)count + 1, 0);
        for (const auto& c : cam) has[(size_t)lab[(size_t)g.at(c[0], c[1], c[2])]] = 1;
        has[0] = 0;
        int pieces = 0;
        for (int k = 1; k <= count; k++) pieces += has[(size_t)k];
        for (size_t c = 0; c < N; c++) inside[c] = lab[c] && has[(size_t)lab[c]];
        say(log, "%d pieces hold cameras", pieces);
    }
    clear_border(g, inside);

    Mask outside(N);
    for (size_t c = 0; c < N; c++) outside[c] = !inside[c];
    const auto to_in = sq_dist_to(g, inside), to_out = sq_dist_to(g, outside);
    out.sdf.resize(N);
    int64_t vol = 0, cams_in = 0;
    for (size_t c = 0; c < N; c++) {
        const float a = std::isfinite(to_in[c]) ? std::sqrt(to_in[c]) : 0.0f;
        const float b = std::isfinite(to_out[c]) ? std::sqrt(to_out[c]) : 0.0f;
        out.sdf[c] = (float)((a - b) * cell);
        vol += inside[c];
    }
    for (const auto& c : cam) cams_in += inside[(size_t)g.at(c[0], c[1], c[2])];
    say(log, "volume %.4g; cameras inside %lld/%zu", (double)vol * cell * cell * cell, (long long)cams_in, nc);
    for (int a = 0; a < 3; a++) {
        out.n[a] = g.n[a];
        out.origin[a] = lo[a];
        out.up[a] = up[a];
        for (int b = 0; b < 3; b++) out.axes[a * 3 + b] = E[a][b];
    }
    out.cell = cell;
    return out;
}

BubbleDepth points_depth(const BubbleCamera& c, const std::vector<double>& pts, int long_side) {
    BubbleDepth d;
    const double k = long_side / (double)std::max({c.width, c.height, 1});
    d.w = std::max(1, (int)std::lround(c.width * k)), d.h = std::max(1, (int)std::lround(c.height * k));
    d.range.assign((size_t)d.w * d.h, INFINITY);
    double u, v, r;
    for (size_t i = 0; i + 2 < pts.size(); i += 3)
        if (project(c, {pts[i], pts[i + 1], pts[i + 2]}, u, v, r)) {
            const int x = std::min((int)(u * k), d.w - 1), y = std::min((int)(v * k), d.h - 1);
            float& s = d.range[(size_t)y * d.w + x];
            s = std::min(s, (float)r);
        }
    return d;
}

double depth_agreement(const std::vector<BubbleDepth>& a, const std::vector<BubbleDepth>& b) {
    int64_t both = 0, alike = 0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); i++) {
        if (a[i].w != b[i].w || a[i].range.size() != b[i].range.size()) continue;
        for (size_t p = 0; p < a[i].range.size(); p++) {
            const float x = a[i].range[p], y = b[i].range[p];
            if (!std::isfinite(x) || !std::isfinite(y) || !(x > 0) || !(y > 0)) continue;
            both++, alike += std::max(x, y) < 1.1f * std::min(x, y);
        }
    }
    return both < 1000 ? -1.0 : (double)alike / (double)both;
}

GridBubble refine_grid_bubble(const GridBubble& pre, const std::vector<BubbleCamera>& cams,
                              const std::vector<BubbleDepth>& depths, const GridRefineParams& p,
                              std::vector<std::string>* log) {
    const size_t nc = cams.size();
    if (pre.empty() || nc < 2 || depths.size() != nc) return pre;
    const Grid g{{pre.n[0], pre.n[1], pre.n[2]}};
    const size_t N = (size_t)g.size();
    const double cell = pre.cell;
    auto to_g = [&](const V3& x) {
        V3 r;
        for (int a = 0; a < 3; a++) r[a] = (dot3(pre.axes + 3 * a, x.data()) - pre.origin[a]) / cell;
        return r;
    };
    std::vector<V3> C(nc);
    for (size_t i = 0; i < nc; i++) C[i] = {cams[i].c[0], cams[i].c[1], cams[i].c[2]};
    double spread = 0;
    for (const auto& c : C) spread = std::max(spread, norm(sub(c, C[0])));
    const double same = 1e-6 * std::max(spread, 1e-12);
    std::vector<double> nn(nc, INFINITY);
    spirula::parallel_for((int64_t)nc, [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; i++)
            for (size_t j = 0; j < nc; j++) {
                const double d = norm(sub(C[(size_t)i], C[j]));
                if (d > same) nn[(size_t)i] = std::min(nn[(size_t)i], d);
            }
    }, workers(), 16);
    std::nth_element(nn.begin(), nn.begin() + (std::ptrdiff_t)(nc / 2), nn.end());
    const double spacing = std::isfinite(nn[nc / 2]) ? nn[nc / 2] : cell;

    // A sightline per pixel to the first surface: cells crossed are free, the
    // last hit. Short ones, the surer, are also counted apart to decide alone.
    std::vector<std::atomic<uint32_t>> ends(N), passes(N), close_ends(N), close_passes(N);
    for (size_t c = 0; c < N; c++) ends[c] = 0, passes[c] = 0, close_ends[c] = 0, close_passes[c] = 0;
    const double close_r = p.close * spacing / cell;   // in cells
    std::atomic<int64_t> rays{0};
    spirula::parallel_for((int64_t)nc, [&](int64_t klo, int64_t khi) {
        for (int64_t k = klo; k < khi; k++) {
            const BubbleCamera& cam = cams[(size_t)k];
            const BubbleDepth& dm = depths[(size_t)k];
            if (dm.w <= 0 || dm.range.size() != (size_t)dm.w * dm.h) continue;
            const double sx = cam.width / (double)dm.w, sy = cam.height / (double)dm.h;
            const V3 ag = to_g(C[(size_t)k]);
            int64_t n = 0;
            for (int y = 0; y < dm.h; y++)
                for (int x = 0; x < dm.w; x++) {
                    const float range = dm.range[(size_t)y * dm.w + x];
                    V3 dir;
                    if (!std::isfinite(range) || range <= 0 || !unproject(cam, (x + 0.5) * sx, (y + 0.5) * sy, dir))
                        continue;
                    n++;
                    V3 end;
                    for (int t = 0; t < 3; t++) end[t] = C[(size_t)k][t] + range * dir[t];
                    const V3 bg = to_g(end);
                    bool in = true;
                    for (int t = 0; t < 3; t++) in &= bg[t] >= 0 && bg[t] < g.n[t];
                    const V3 d = sub(bg, ag);
                    const double L = norm(d);
                    if (in) {
                        const size_t e = (size_t)g.at((int)bg[0], (int)bg[1], (int)bg[2]);
                        ends[e].fetch_add(1, std::memory_order_relaxed);
                        if (L <= close_r) close_ends[e].fetch_add(1, std::memory_order_relaxed);
                    }
                    double t0 = 0, t1 = L - 1.5;
                    for (int t = 0; t < 3 && t0 < t1; t++) {
                        if (std::fabs(d[t]) < 1e-12) {
                            if (ag[t] < 0 || ag[t] >= g.n[t]) t1 = -1;
                            continue;
                        }
                        double s0 = (0 - ag[t]) / d[t] * L, s1 = (g.n[t] - ag[t]) / d[t] * L;
                        if (s0 > s1) std::swap(s0, s1);
                        t0 = std::max(t0, s0), t1 = std::min(t1, s1);
                    }
                    int64_t last = -1;
                    for (double s = std::ceil(t0 / 0.5) * 0.5; s < t1; s += 0.5) {
                        int ijk[3];
                        bool ok = true;
                        for (int t = 0; t < 3; t++) {
                            ijk[t] = (int)std::floor(ag[t] + d[t] * s / L);
                            ok &= ijk[t] >= 0 && ijk[t] < g.n[t];
                        }
                        if (!ok) continue;
                        const int64_t c = g.at(ijk[0], ijk[1], ijk[2]);
                        if (c != last) {
                            passes[(size_t)c].fetch_add(1, std::memory_order_relaxed);
                            if (s <= close_r) close_passes[(size_t)c].fetch_add(1, std::memory_order_relaxed);
                        }
                        last = c;
                    }
                }
            rays += n;
        }
    }, workers());
    say(log, "refine: %lld sightlines from %zu photos, spacing %.3g", (long long)rays.load(), nc, spacing);

    Mask clear(N, 0), fill(N, 0), pre_in(N, 0), stood(N, 0);
    for (const auto& c : C) {
        const V3 a = to_g(c);
        int ijk[3];
        for (int t = 0; t < 3; t++) ijk[t] = std::clamp((int)a[t], 0, g.n[t] - 1);
        stood[(size_t)g.at(ijk[0], ijk[1], ijk[2])] = 1;
    }
    // Room about each camera, even where a splat sits close, but not over the floor.
    Mask by_cams = dilate(g, stood, std::max(0.5 * spacing / cell, 1.0));
    Mask solid(N, 0);
    for (size_t c = 0; c < N; c++) {
        double e = ends[c], s = passes[c];
        if (close_ends[c] + close_passes[c] >= p.close_count) e = close_ends[c], s = close_passes[c];
        solid[c] = e >= p.seen && e > p.solid * (e + s);
    }
    // Photos taken in stations (groups linked within 6 spacings, 8 or more a
    // group) are joined, each station to its nearest few in clear sight.
    Mask links(N, 0);
    double station_gap = 0;
    {
        std::vector<size_t> root(nc);
        std::iota(root.begin(), root.end(), size_t{0});
        std::function<size_t(size_t)> find = [&](size_t i) { return root[i] == i ? i : root[i] = find(root[i]); };
        for (size_t i = 0; i < nc; i++)
            for (size_t j = i + 1; j < nc; j++)
                if (norm(sub(C[i], C[j])) <= 6 * spacing) root[find(i)] = find(j);
        std::map<size_t, std::vector<size_t>> groups;
        for (size_t i = 0; i < nc; i++) groups[find(i)].push_back(i);
        std::vector<size_t> sizes;
        std::vector<V3> centre;
        for (const auto& [r, m] : groups) {
            sizes.push_back(m.size());
            V3 c{0, 0, 0};
            for (size_t i : m)
                for (int a = 0; a < 3; a++) c[a] += C[i][a] / m.size();
            centre.push_back(c);
        }
        std::nth_element(sizes.begin(), sizes.begin() + (std::ptrdiff_t)(sizes.size() / 2), sizes.end());
        const size_t ns = centre.size();
        if (ns >= 2 && sizes[sizes.size() / 2] >= 8) {
            std::vector<double> nearest(ns, INFINITY);
            for (size_t i = 0; i < ns; i++)
                for (size_t j = 0; j < ns; j++)
                    if (j != i) nearest[i] = std::min(nearest[i], norm(sub(centre[i], centre[j])));
            std::vector<double> sorted = nearest;
            std::nth_element(sorted.begin(), sorted.begin() + (std::ptrdiff_t)(ns / 2), sorted.end());
            station_gap = sorted[ns / 2];
            for (size_t i = 0; i < ns; i++) {
                std::vector<std::pair<double, size_t>> by;
                for (size_t j = 0; j < ns; j++)
                    if (j != i && norm(sub(centre[i], centre[j])) <= 2 * station_gap)
                        by.push_back({norm(sub(centre[i], centre[j])), j});
                std::sort(by.begin(), by.end());
                for (size_t m = 0; m < std::min<size_t>(by.size(), 3); m++) {
                    const V3 a = to_g(centre[i]), b = to_g(centre[by[m].second]);
                    const V3 d = sub(b, a);
                    const double L = norm(d);
                    std::vector<int64_t> cells;
                    bool ok = true;
                    for (double t = 0; t <= L && ok; t += 0.5) {
                        int ijk[3];
                        for (int k = 0; k < 3; k++) ijk[k] = std::clamp((int)std::floor(a[k] + d[k] * t / L), 0, g.n[k] - 1);
                        const int64_t c = g.at(ijk[0], ijk[1], ijk[2]);
                        ok = !solid[(size_t)c];
                        cells.push_back(c);
                    }
                    if (!ok) continue;
                    for (int64_t c : cells) links[(size_t)c] = 1;
                }
            }
            say(log, "refine: %zu stations, %.3g apart", ns, station_gap);
        }
    }
    // The floor: in each column along up, the top of the lowest solid with free
    // space over it, median-filtered. The Bubble keeps its clearance above it even
    // where grass or the like leaves few solid cells.
    std::vector<int> floor_k;
    int ua = -1, us = 1;
    {
        const V3 up = unit({pre.up[0], pre.up[1], pre.up[2]});
        double best = 0.95;
        for (int a = 0; a < 3; a++) {
            const double c = dot3(&pre.axes[a * 3], up.data());
            if (std::fabs(c) > best) best = std::fabs(c), ua = a, us = c > 0 ? 1 : -1;
        }
    }
    if (ua >= 0) {
        const int a1 = (ua + 1) % 3, a2 = (ua + 2) % 3, nu = g.n[ua];
        auto cell_at = [&](int i, int j, int h) {
            int ijk[3];
            ijk[a1] = i, ijk[a2] = j, ijk[ua] = us > 0 ? h : nu - 1 - h;
            return (size_t)g.at(ijk[0], ijk[1], ijk[2]);
        };
        std::vector<int> raw((size_t)g.n[a1] * g.n[a2], -1);
        for (int i = 0; i < g.n[a1]; i++)
            for (int j = 0; j < g.n[a2]; j++)
                for (int h = 0; h + 3 < nu; h++) {
                    if (!solid[cell_at(i, j, h)]) continue;
                    bool over = true;
                    for (int d = 1; d <= 3; d++) {
                        const size_t c = cell_at(i, j, h + d);
                        over &= !solid[c] && passes[c] >= p.free;
                    }
                    if (over) {
                        raw[(size_t)i * g.n[a2] + j] = h;
                        break;
                    }
                }
        floor_k.assign(raw.size(), -1);
        const int r = std::max(2, (int)std::lround(p.smooth * spacing / cell));
        for (int i = 0; i < g.n[a1]; i++)
            for (int j = 0; j < g.n[a2]; j++) {
                std::vector<int> v;
                for (int di = -r; di <= r; di++)
                    for (int dj = -r; dj <= r; dj++) {
                        const int ii = i + di, jj = j + dj;
                        if (ii >= 0 && jj >= 0 && ii < g.n[a1] && jj < g.n[a2] && raw[(size_t)ii * g.n[a2] + jj] >= 0)
                            v.push_back(raw[(size_t)ii * g.n[a2] + jj]);
                    }
                if (v.size() * 4 < (size_t)(2 * r + 1) * (2 * r + 1)) continue;
                std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
                const int f = v[v.size() / 2];
                floor_k[(size_t)i * g.n[a2] + j] = f;
            }
        // Small gaps in it, where little was seen, take their neighbours' floor.
        for (int pass = 0; pass < 4 * r; pass++) {
            std::vector<int> next = floor_k;
            for (int i = 0; i < g.n[a1]; i++)
                for (int j = 0; j < g.n[a2]; j++) {
                    if (floor_k[(size_t)i * g.n[a2] + j] >= 0) continue;
                    std::vector<int> v;
                    for (int di = -1; di <= 1; di++)
                        for (int dj = -1; dj <= 1; dj++) {
                            const int ii = i + di, jj = j + dj;
                            if (ii >= 0 && jj >= 0 && ii < g.n[a1] && jj < g.n[a2] && floor_k[(size_t)ii * g.n[a2] + jj] >= 0)
                                v.push_back(floor_k[(size_t)ii * g.n[a2] + jj]);
                        }
                    if (v.size() < 3) continue;
                    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
                    next[(size_t)i * g.n[a2] + j] = v[v.size() / 2];
                }
            floor_k.swap(next);
        }
        // A dip below the floor around, as a reflection makes, is raised to it.
        {
            const int R = 4 * r;
            std::vector<int> raised = floor_k;
            for (int i = 0; i < g.n[a1]; i++)
                for (int j = 0; j < g.n[a2]; j++) {
                    if (floor_k[(size_t)i * g.n[a2] + j] < 0) continue;
                    std::vector<int> v;
                    for (int di = -R; di <= R; di += 2)
                        for (int dj = -R; dj <= R; dj += 2) {
                            const int ii = i + di, jj = j + dj;
                            if (ii >= 0 && jj >= 0 && ii < g.n[a1] && jj < g.n[a2] && floor_k[(size_t)ii * g.n[a2] + jj] >= 0)
                                v.push_back(floor_k[(size_t)ii * g.n[a2] + jj]);
                        }
                    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
                    raised[(size_t)i * g.n[a2] + j] = std::max(floor_k[(size_t)i * g.n[a2] + j], v[v.size() / 2] - 1);
                }
            floor_k.swap(raised);
        }
        int found = 0;
        for (int f : floor_k) found += f >= 0;
        say(log, "refine: floor under %.0f%% of the columns", 100.0 * found / (double)floor_k.size());
    }
    const auto to_solid = sq_dist_to(g, solid);
    Mask first(N);
    for (size_t c = 0; c < N; c++) first[c] = pre.sdf[c] < 0;
    // Grown near the first Bubble, and between stations along the links.
    Mask within = dilate(g, first, p.grow * spacing / cell);
    if (station_gap > 0) {
        const Mask along = dilate(g, links, 0.25 * station_gap / cell);
        for (size_t c = 0; c < N; c++) within[c] |= along[c];
    }
    const double margin = std::max(p.clearance * spacing / cell, 1.0);
    for (size_t c = 0; c < N; c++) {
        clear[c] = to_solid[c] >= margin * margin;
        if (ua >= 0) {
            int ijk[3];
            g.ijk((int64_t)c, ijk[0], ijk[1], ijk[2]);
            const int f = floor_k[(size_t)ijk[(ua + 1) % 3] * g.n[(ua + 2) % 3] + ijk[(ua + 2) % 3]];
            const int h = us > 0 ? ijk[ua] : g.n[ua] - 1 - ijk[ua];
            if (f >= 0 && h <= f + margin) clear[c] = by_cams[c] = 0;
        }
        fill[c] = passes[c] >= p.free && clear[c] && within[c];
        // The first Bubble only where some sightline reached: never behind a
        // floor or a wall the photos only saw from the front.
        pre_in[c] = pre.sdf[c] < 0 && ((clear[c] && passes[c] > 0) || by_cams[c]);
    }
    say(log, "refine: solid %.2f%%, free and clear %.2f%%", 100.0 * std::count(solid.begin(), solid.end(), 1) / (double)N,
        100.0 * std::count(fill.begin(), fill.end(), 1) / (double)N);
    // Opened to drop thin threads of sightlines, joined to the first Bubble
    // less what lies too near a splat, then closed: one smooth surface.
    const double rs = p.smooth * spacing / cell;
    if (rs >= 1) fill = dilate(g, erode(g, fill, rs), rs);
    Mask inside(N);
    for (size_t c = 0; c < N; c++) inside[c] = fill[c] | pre_in[c];
    if (rs >= 1) inside = erode(g, dilate(g, inside, rs), rs);
    for (size_t c = 0; c < N; c++) inside[c] &= (clear[c] && passes[c] > 0) | by_cams[c];
    {
        int count;
        const auto lab = label(g, inside, count);
        std::vector<uint8_t> has((size_t)count + 1, 0);
        for (size_t c = 0; c < N; c++)
            if (stood[c]) has[(size_t)lab[c]] = 1;
        has[0] = 0;
        for (size_t c = 0; c < N; c++) inside[c] = lab[c] && has[(size_t)lab[c]];
    }

    clear_border(g, inside);
    GridBubble out = pre;
    out.step = 0;
    Mask outside(N);
    int64_t vol = 0, was = 0;
    for (size_t c = 0; c < N; c++) outside[c] = !inside[c], vol += inside[c], was += pre.sdf[c] < 0;
    const auto to_in = sq_dist_to(g, inside), to_out = sq_dist_to(g, outside);
    for (size_t c = 0; c < N; c++) {
        const float a = std::isfinite(to_in[c]) ? std::sqrt(to_in[c]) : 0.0f;
        const float b = std::isfinite(to_out[c]) ? std::sqrt(to_out[c]) : 0.0f;
        out.sdf[c] = (float)((a - b) * cell);
    }
    say(log, "refine: volume %.4g, was %.4g", (double)vol * cell * cell * cell, (double)was * cell * cell * cell);
    return out;
}

std::vector<BubbleCamera> bubble_cameras(const ::ParsedDataset& ds) {
    std::vector<BubbleCamera> out((size_t)ds.num_cameras);
    for (int64_t i = 0; i < ds.num_cameras; i++) {
        const float* m = &ds.c2w[(size_t)i * 12];
        BubbleCamera& c = out[(size_t)i];
        // c2w columns are right, up, back (OpenGL); the rows wanted are right, down, forward.
        for (int a = 0; a < 3; a++) {
            c.c[a] = m[a * 4 + 3] + ds.center[(size_t)a];
            c.r[a] = m[a * 4 + 0];
            c.r[3 + a] = -m[a * 4 + 1];
            c.r[6 + a] = -m[a * 4 + 2];
        }
        const float* k = &ds.intrins[(size_t)i * 4];
        c.fx = k[0], c.fy = k[1], c.cx = k[2], c.cy = k[3];
        c.width = ds.widths[(size_t)i], c.height = ds.heights[(size_t)i];
        c.model = i < (int64_t)ds.camera_models.size() ? ds.camera_models[(size_t)i] : 0;
    }
    return out;
}

std::vector<double> bubble_points(const ::ParsedDataset& ds) {
    std::vector<double> out(ds.points.xyz.size());
    for (size_t i = 0; i < out.size(); i++) out[i] = ds.points.xyz[i] + ds.center[i % 3];
    return out;
}

std::string grid_bubble_bin(const GridBubble& g) {
    const double step = g.cell / 16;
    std::ostringstream h;
    h.precision(17);
    auto vec = [&](const double* v) { h << "[" << v[0] << ", " << v[1] << ", " << v[2] << "]"; };
    h << "{\"format\": \"spirula-bubble-grid\", \"version\": 1, \"shape\": [" << g.n[0] << ", " << g.n[1]
      << ", " << g.n[2] << "], \"origin\": ";
    vec(g.origin);
    h << ", \"axes\": [";
    for (int a = 0; a < 3; a++) {
        if (a) h << ", ";
        vec(g.axes + 3 * a);
    }
    h << "], \"cell\": " << g.cell << ", \"step\": " << step << ", \"up\": ";
    vec(g.up);
    h << "}\n";
    std::string s = h.str();
    s.reserve(s.size() + g.sdf.size());
    for (float v : g.sdf) s.push_back((char)(int8_t)std::clamp((int)std::lround(v / step), -127, 127));
    return s;
}

bool write_grid_bubble(const std::filesystem::path& path, const GridBubble& g) {
    if (g.empty()) return false;
    const std::string s = grid_bubble_bin(g);
    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f.write(s.data(), (std::streamsize)s.size())) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    return !ec;
}

GridBubble read_grid_bubble(const std::filesystem::path& path) {
    GridBubble g;
    std::ifstream f(path, std::ios::binary);
    std::string line;
    if (!f || !std::getline(f, line)) return g;
    JsonValue h;
    try {
        h = json_parse(line);
    } catch (const std::exception&) {
        return g;
    }
    const JsonValue* fmt = h.find("format");
    if (!fmt || fmt->as_string() != "spirula-bubble-grid") return g;
    auto vec = [](const JsonValue* v, double* out) {
        if (!v || !v->is_array() || v->arr.size() != 3) return false;
        for (int a = 0; a < 3; a++) out[a] = v->arr[(size_t)a].as_double(NAN);
        return std::isfinite(out[0] + out[1] + out[2]);
    };
    double shape[3];
    const JsonValue* axes = h.find("axes");
    if (!vec(h.find("shape"), shape) || !vec(h.find("origin"), g.origin) || !axes ||
        !axes->is_array() || axes->arr.size() != 3)
        return g;
    for (int a = 0; a < 3; a++)
        if (!vec(&axes->arr[(size_t)a], g.axes + 3 * a)) return g;
    if (!vec(h.find("up"), g.up)) g.up[0] = 0, g.up[1] = 0, g.up[2] = 1;
    g.cell = h.get_double("cell", 0.0);
    const double step = g.step = h.get_double("step", 0.0);
    size_t n = 1;
    for (int a = 0; a < 3; a++) {
        if (!(shape[a] >= 2 && shape[a] < 1e5)) return g;
        g.n[a] = (int)shape[a];
        n *= (size_t)g.n[a];
    }
    if (!(g.cell > 0) || !(step > 0)) return g;
    std::vector<int8_t> q(n);
    if (!f.read(reinterpret_cast<char*>(q.data()), (std::streamsize)n)) return g;
    g.sdf.resize(n);
    for (size_t c = 0; c < n; c++) g.sdf[c] = (float)(q[c] * step);
    return g;
}

double grid_distance(const GridBubble& g, const double x[3]) {
    double beyond = 0, f[3];
    int i0[3];
    for (int a = 0; a < 3; a++) {
        const double t = (dot3(g.axes + 3 * a, x) - g.origin[a]) / g.cell - 0.5;
        const double c = std::clamp(t, 0.0, (double)(g.n[a] - 1));
        beyond += (t - c) * (t - c);
        i0[a] = std::min((int)std::floor(c), g.n[a] - 2);
        f[a] = c - i0[a];
    }
    double d = 0;
    for (int c = 0; c < 8; c++) {
        const int o[3] = {c >> 2 & 1, c >> 1 & 1, c & 1};
        double w = 1;
        for (int a = 0; a < 3; a++) w *= o[a] ? f[a] : 1 - f[a];
        if (w > 0)
            d += w * g.sdf[((size_t)(i0[0] + o[0]) * g.n[1] + (size_t)(i0[1] + o[1])) * g.n[2] + (size_t)(i0[2] + o[2])];
    }
    return d + std::sqrt(beyond) * g.cell;
}

bool keep_in_grid(const GridBubble& g, double x[3]) {
    if (g.empty()) return false;
    double d = grid_distance(g, x);
    if (d <= 0) return false;
    // Down the gradient (central differences half a cell apart) onto the boundary.
    for (int it = 0; it < 4 && d > 0; it++) {
        const double h = 0.5 * g.cell;
        double grad[3], n = 0;
        for (int a = 0; a < 3; a++) {
            double p[3] = {x[0], x[1], x[2]}, m[3] = {x[0], x[1], x[2]};
            p[a] += h, m[a] -= h;
            grad[a] = (grid_distance(g, p) - grid_distance(g, m)) / (2 * h);
            n += grad[a] * grad[a];
        }
        n = std::sqrt(n);
        if (n < 1e-9) break;
        for (int a = 0; a < 3; a++) x[a] -= grad[a] / n * (d + 1e-3 * g.cell);
        d = grid_distance(g, x);
    }
    if (d <= 0) return true;
    // Where the stored distance has run out and is flat: the nearest inside cell's centre.
    double gi[3], best = INFINITY;
    for (int a = 0; a < 3; a++) gi[a] = (dot3(g.axes + 3 * a, x) - g.origin[a]) / g.cell - 0.5;
    int c[3] = {-1, -1, -1};
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++) {
                if (g.sdf[((size_t)i * g.n[1] + j) * g.n[2] + k] >= 0) continue;
                const double e = (i - gi[0]) * (i - gi[0]) + (j - gi[1]) * (j - gi[1]) + (k - gi[2]) * (k - gi[2]);
                if (e < best) best = e, c[0] = i, c[1] = j, c[2] = k;
            }
    if (c[0] < 0) return true;
    for (int t = 0; t < 3; t++) {
        x[t] = 0;
        for (int a = 0; a < 3; a++) x[t] += g.axes[3 * a + t] * (g.origin[a] + (c[a] + 0.5) * g.cell);
    }
    return true;
}

bool sweep_in_grid(const GridBubble& g, const double from[3], double x[3]) {
    if (g.empty()) return false;
    double a[3] = {from[0], from[1], from[2]}, b[3] = {x[0], x[1], x[2]};
    auto gap = [](const double* p, const double* q) {
        return std::sqrt((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]));
    };
    if (grid_distance(g, a) > 0) return keep_in_grid(g, x);
    for (int pass = 0; pass < 2; pass++) {
        const int n = std::clamp((int)std::ceil(gap(a, b) / (0.5 * g.cell)), 1, 4000);
        double last[3] = {a[0], a[1], a[2]}, out[3];
        bool hit = false;
        for (int s = 1; s <= n && !hit; s++) {
            double q[3];
            for (int k = 0; k < 3; k++) q[k] = a[k] + (b[k] - a[k]) * s / n;
            if (grid_distance(g, q) > 0) hit = true, std::copy(q, q + 3, out);
            else std::copy(q, q + 3, last);
        }
        if (!hit) {
            std::copy(b, b + 3, x);
            return pass > 0;
        }
        // The rest of the move, less its part into the boundary, from the last point inside.
        const double h = 0.5 * g.cell;
        double nrm[3], len = 0, into = 0;
        for (int k = 0; k < 3; k++) {
            double p[3] = {out[0], out[1], out[2]}, m[3] = {out[0], out[1], out[2]};
            p[k] += h, m[k] -= h;
            nrm[k] = grid_distance(g, p) - grid_distance(g, m);
            len += nrm[k] * nrm[k];
        }
        len = std::sqrt(len);
        double rest[3];
        for (int k = 0; k < 3; k++) rest[k] = b[k] - last[k], into += len > 0 ? rest[k] * nrm[k] / len : 0;
        std::copy(last, last + 3, a);
        for (int k = 0; k < 3; k++) b[k] = last[k] + rest[k] - (len > 0 && into > 0 ? into * nrm[k] / len : rest[k]);
        if (pass == 1) std::copy(last, last + 3, x);
    }
    return true;
}

bool brake_in_grid(const GridBubble& g, const double from[3], double x[3], double dt) {
    if (g.empty() || !(dt > 0)) return false;
    const double m[3] = {x[0] - from[0], x[1] - from[1], x[2] - from[2]};
    const double len = std::sqrt(dot3(m, m));
    if (len < 1e-12 || grid_distance(g, from) > 0) return false;
    const double ahead = std::clamp(len / dt * 0.4, 3 * g.cell, 80 * g.cell), h = 0.5 * g.cell;
    double s0 = 0, d0 = grid_distance(g, from), clear = -1, hit[3] = {};
    for (double s = h; s <= ahead + 1e-9 && clear < 0; s += h) {
        double q[3];
        for (int k = 0; k < 3; k++) q[k] = from[k] + m[k] / len * s;
        const double d = grid_distance(g, q);
        if (d > 0) clear = s0 + (s - s0) * -d0 / (d - d0), std::copy(q, q + 3, hit);
        s0 = s, d0 = d;
    }
    if (clear < 0) return false;
    double nrm[3];
    for (int k = 0; k < 3; k++) {
        double p[3] = {hit[0], hit[1], hit[2]}, q[3] = {hit[0], hit[1], hit[2]};
        p[k] += h, q[k] -= h;
        nrm[k] = grid_distance(g, p) - grid_distance(g, q);
    }
    const double n = std::sqrt(dot3(nrm, nrm));
    const double into = n > 0 ? dot3(m, nrm) / n : 0;
    if (into <= 0) return false;
    const double keep = std::max(0.05, clear / ahead);
    for (int k = 0; k < 3; k++) x[k] -= (1 - keep) * into * nrm[k] / n;
    return true;
}

bool grid_center(const GridBubble& g, double c[3]) {
    double s[3] = {0, 0, 0};
    int64_t cnt = 0;
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++)
                if (g.sdf[((size_t)i * g.n[1] + j) * g.n[2] + k] < 0) s[0] += i, s[1] += j, s[2] += k, cnt++;
    if (!cnt) return false;
    double gc[3];
    for (int a = 0; a < 3; a++) gc[a] = g.origin[a] + (s[a] / (double)cnt + 0.5) * g.cell;
    for (int a = 0; a < 3; a++) c[a] = g.axes[a] * gc[0] + g.axes[3 + a] * gc[1] + g.axes[6 + a] * gc[2];
    return true;
}

}  // namespace dsparse
