#include "sfm/lidar/ShapeFit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>

#include "sfm/ba/CpuParallel.h"
#include "sfm/geometry/LinAlg.h"
#include "sfm/lidar/KdForest.h"

namespace sfm::lidar {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxGrid = 1024;         // the widest image a hypothesis is given
constexpr float kNearSigma = 1.5f;     // cells a hit may be off by
constexpr float kWideSigma = 6.0f;     // cells over which chance is measured
constexpr size_t kSetPoints = 150000, kCloudPoints = 400000, kSettlePoints = 20000;
constexpr int kSettleSteps = 40;
constexpr double kSweepShare = 0.8;    // of the fit's time; settling takes the rest

struct C {
    float re = 0, im = 0;
};

// Radix-2 transform of n x n complex images in place, n a power of two.
class Fft2 {
public:
    explicit Fft2(int n) : n_(n), rev_((size_t)n), cs_((size_t)n / 2), sn_((size_t)n / 2) {
        int bits = 0;
        while ((1 << bits) < n) bits++;
        for (int i = 0; i < n; i++) {
            int r = 0;
            for (int b = 0; b < bits; b++)
                if (i >> b & 1) r |= 1 << (bits - 1 - b);
            rev_[(size_t)i] = r;
        }
        for (int i = 0; i < n / 2; i++) {
            cs_[(size_t)i] = (float)std::cos(2 * kPi * i / n);
            sn_[(size_t)i] = (float)std::sin(2 * kPi * i / n);
        }
    }

    // The inverse leaves the 1 / n^2 to the caller. `rows`: those not all zero going in.
    void run(C* a, bool inverse, const std::vector<char>* rows = nullptr) const {
        for (int r = 0; r < n_; r++)
            if (!rows || (*rows)[(size_t)r]) line(a + (size_t)r * n_, inverse);
        std::vector<C> col((size_t)n_);
        for (int c = 0; c < n_; c++) {
            for (int r = 0; r < n_; r++) col[(size_t)r] = a[(size_t)r * n_ + c];
            line(col.data(), inverse);
            for (int r = 0; r < n_; r++) a[(size_t)r * n_ + c] = col[(size_t)r];
        }
    }

private:
    void line(C* a, bool inverse) const {
        for (int i = 0; i < n_; i++)
            if (i < rev_[(size_t)i]) std::swap(a[i], a[rev_[(size_t)i]]);
        for (int len = 2; len <= n_; len <<= 1) {
            const int half = len / 2, step = n_ / len;
            for (int i = 0; i < n_; i += len)
                for (int k = 0; k < half; k++) {
                    const float wr = cs_[(size_t)(k * step)];
                    const float wi = inverse ? sn_[(size_t)(k * step)] : -sn_[(size_t)(k * step)];
                    C& p = a[i + k];
                    C& q = a[i + k + half];
                    const float vr = q.re * wr - q.im * wi, vi = q.re * wi + q.im * wr;
                    q = {p.re - vr, p.im - vi};
                    p = {p.re + vr, p.im + vi};
                }
        }
    }

    int n_;
    std::vector<int> rev_;
    std::vector<float> cs_, sn_;
};

// Every `stride`-th point by a hash of its index, so the pick is repeatable.
std::vector<Vec3> thinned(const std::vector<Vec3>& p, size_t want) {
    if (p.size() <= want) return p;
    std::vector<Vec3> out;
    out.reserve(want + want / 8);
    const uint64_t below = (uint64_t)((double)want / (double)p.size() * 18446744073709551615.0);
    for (size_t i = 0; i < p.size(); i++) {
        uint64_t x = i + 0x9E3779B97F4A7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        if ((x ^ (x >> 31)) <= below) out.push_back(p[i]);
    }
    return out;
}

double quantile(std::vector<double> v, double q) {
    if (v.empty()) return 0;
    const size_t k = std::min(v.size() - 1, (size_t)(q * (double)(v.size() - 1) + 0.5));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)k, v.end());
    return v[k];
}

// The lowest height holding a real share of the points: the ground, or a floor.
double groundHeight(const std::vector<Vec3>& p, double bin) {
    std::vector<double> z(p.size());
    for (size_t i = 0; i < p.size(); i++) z[i] = p[i].z;
    const double lo = quantile(z, 0.002), hi = quantile(z, 0.998);
    const int n = std::max(1, std::min(4096, (int)((hi - lo) / bin) + 1));
    std::vector<int> h((size_t)n, 0);
    for (double v : z) {
        const int k = (int)((v - lo) / bin);
        if (k >= 0 && k < n) h[(size_t)k]++;
    }
    const int most = *std::max_element(h.begin(), h.end());
    for (int k = 0; k < n; k++)
        if (h[(size_t)k] * 10 >= most * 3) return lo + (k + 0.5) * bin;
    return lo;
}

// Directions (mod pi, half-degree bins) the upright planes of a point set face.
struct WallHist {
    std::vector<double> h = std::vector<double>(360, 0.0);
    int walls = 0;
    double peak = 0;   // the tallest bin over the mean
};

WallHist wallDirections(const std::vector<Vec3>& p) {
    WallHist out;
    if (p.size() < 64) return out;
    std::vector<float> xyz(p.size() * 3);
    for (size_t i = 0; i < p.size(); i++) {
        xyz[i * 3] = (float)p[i].x;
        xyz[i * 3 + 1] = (float)p[i].y;
        xyz[i * 3 + 2] = (float)p[i].z;
    }
    KdTree tree;
    tree.build(xyz.data(), 0, (uint32_t)p.size());
    const int n = (int)p.size(), grain = 2048;
    std::vector<float> dir((size_t)n, -1.0f);
    bacpu::Pool::get().run((n + grain - 1) / grain, [&](int task, int) {
        for (int i = task * grain; i < std::min(n, (task + 1) * grain); i++) {
            Nearest best(12, 1e30f);
            tree.nearest(&xyz[(size_t)i * 3], best, [](uint32_t) { return true; });
            if (best.count < 8) continue;
            double m[3] = {0, 0, 0}, S[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0}, w[3], V[9];
            for (int k = 0; k < best.count; k++)
                for (int c = 0; c < 3; c++) m[c] += xyz[(size_t)best.id[k] * 3 + c];
            for (double& v : m) v /= best.count;
            for (int k = 0; k < best.count; k++) {
                double d[3];
                for (int c = 0; c < 3; c++) d[c] = xyz[(size_t)best.id[k] * 3 + c] - m[c];
                for (int a = 0; a < 3; a++)
                    for (int b = 0; b < 3; b++) S[a * 3 + b] += d[a] * d[b];
            }
            jacobiEigenSymmetric(S, 3, w, V);
            int o[3] = {0, 1, 2};
            std::sort(o, o + 3, [&](int a, int b) { return w[a] < w[b]; });
            // A plane, standing upright.
            if (w[o[0]] > 0.1 * w[o[1]] || std::fabs(V[6 + o[0]]) > 0.3) continue;
            double a = std::atan2(V[3 + o[0]], V[o[0]]);
            a -= kPi * std::floor(a / kPi);
            dir[(size_t)i] = (float)a;
        }
    });
    std::vector<double> raw(360, 0.0);
    for (float a : dir)
        if (a >= 0) {
            raw[(size_t)std::min(359, (int)(a / kPi * 360.0))] += 1;
            out.walls++;
        }
    if (!out.walls) return out;
    // Smoothed around the circle, to a share of the walls.
    double sum = 0;
    for (int i = 0; i < 360; i++) {
        double v = 0;
        for (int d = -4; d <= 4; d++) v += raw[(size_t)((i + d + 360) % 360)] * std::exp(-0.5 * d * d / 2.25);
        out.h[(size_t)i] = v;
        sum += v;
    }
    for (double& v : out.h) v /= sum;
    out.peak = *std::max_element(out.h.begin(), out.h.end()) * 360.0;
    return out;
}

// The turns (mod pi) that lay one set's wall directions on the other's, and how well.
std::vector<double> wallYaws(const WallHist& a, const WallHist& b, double& match) {
    std::vector<double> f(360, 0.0);
    double na = 0, nb = 0;
    const double mean = 1.0 / 360.0;
    for (int i = 0; i < 360; i++) {
        na += (a.h[(size_t)i] - mean) * (a.h[(size_t)i] - mean);
        nb += (b.h[(size_t)i] - mean) * (b.h[(size_t)i] - mean);
    }
    for (int k = 0; k < 360; k++) {
        double s = 0;
        for (int i = 0; i < 360; i++) s += (a.h[(size_t)i] - mean) * (b.h[(size_t)((i + k) % 360)] - mean);
        f[(size_t)k] = s / (std::sqrt(na * nb) + 1e-18);
    }
    match = *std::max_element(f.begin(), f.end());
    std::vector<double> out;
    for (int pick = 0; pick < 4; pick++) {
        const int k = (int)(std::max_element(f.begin(), f.end()) - f.begin());
        if (f[(size_t)k] < 0.3) break;
        out.push_back(k * kPi / 360.0);
        for (int d = -8; d <= 8; d++) f[(size_t)((k + d + 360) % 360)] = -9;
    }
    return out;
}

// The set, centred, as cells per slab on a grid finer than any it is drawn at.
struct SetCells {
    Vec3 ctr;                               // level centre, and the ground's height
    double D = 0;                           // its width
    std::map<int, std::vector<float>> xy;   // per slab: x y x y ..., in its own unit
};

SetCells setCells(const std::vector<Vec3>& p, const ShapeOptions& opt) {
    SetCells out;
    std::vector<double> x(p.size()), y(p.size()), r(p.size());
    for (size_t i = 0; i < p.size(); i++) {
        x[i] = p[i].x;
        y[i] = p[i].y;
    }
    out.ctr.x = quantile(x, 0.5);
    out.ctr.y = quantile(y, 0.5);
    for (size_t i = 0; i < p.size(); i++) r[i] = std::hypot(p[i].x - out.ctr.x, p[i].y - out.ctr.y);
    out.D = 2.0 * quantile(r, 0.9);
    if (!(out.D > 0)) return out;
    out.ctr.z = groundHeight(p, out.D / 400.0);
    const double T = out.D / opt.slabs, cell = out.D / (3.0 * opt.span), reach = 0.65 * out.D;
    std::map<int, std::vector<uint64_t>> keys;
    for (const Vec3& v : p) {
        const double dx = v.x - out.ctr.x, dy = v.y - out.ctr.y;
        if (dx * dx + dy * dy >= reach * reach) continue;
        const int k = (int)std::floor((v.z - out.ctr.z - 0.25 * T) / T);
        if (k < 0 || k >= 4 * opt.slabs) continue;
        const uint64_t i = (uint64_t)(int64_t)std::floor(dx / cell + 65536.0);
        const uint64_t j = (uint64_t)(int64_t)std::floor(dy / cell + 65536.0);
        keys[k].push_back(i << 32 | j);
    }
    for (auto& [k, v] : keys) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        std::vector<float>& xy = out.xy[k];
        for (uint64_t key : v) {
            xy.push_back((float)(((double)(key >> 32) - 65536.0 + 0.5) * cell));
            xy.push_back((float)(((double)(key & 0xFFFFFFFFull) - 65536.0 + 0.5) * cell));
        }
    }
    return out;
}

// The cloud binned for one scale: per slab its occupancy blurred two ways, and
// the spectrum the set's is multiplied by.
struct CloudGrid {
    int n = 0, H = 0, W = 0;
    double g = 0, lo_x = 0, lo_y = 0;
    struct Slab {
        std::vector<float> hit, chance;   // n x n
        std::vector<C> spec;              // conj(F) * (hit's blur - chance's)
    };
    std::map<int, Slab> slabs;
};

struct CloudPoints {
    std::vector<float> x, y, h;   // h above its ground
    double lo_x = 0, lo_y = 0, hi_x = 0, hi_y = 0, ground = 0;
};

CloudPoints cloudPoints(const std::vector<Vec3>& p) {
    CloudPoints c;
    std::vector<double> x(p.size()), y(p.size());
    for (size_t i = 0; i < p.size(); i++) {
        x[i] = p[i].x;
        y[i] = p[i].y;
    }
    c.lo_x = quantile(x, 0.0005);
    c.hi_x = quantile(x, 0.9995);
    c.lo_y = quantile(y, 0.0005);
    c.hi_y = quantile(y, 0.9995);
    c.ground = groundHeight(p, std::max(0.05, std::max(c.hi_x - c.lo_x, c.hi_y - c.lo_y) / 400.0));
    for (const Vec3& v : p) {
        if (v.x < c.lo_x || v.x > c.hi_x || v.y < c.lo_y || v.y > c.hi_y) continue;
        c.x.push_back((float)v.x);
        c.y.push_back((float)v.y);
        c.h.push_back((float)(v.z - c.ground));
    }
    return c;
}

// Only the slabs the set has points in (`wanted`) are kept.
bool cloudGrid(const CloudPoints& c, double g, double T, int set_cells,
               const std::map<int, std::vector<float>>& wanted, CloudGrid& out) {
    out.g = g;
    out.lo_x = c.lo_x - 2 * g;
    out.lo_y = c.lo_y - 2 * g;
    out.H = (int)std::ceil((c.hi_x - out.lo_x) / g) + 3;
    out.W = (int)std::ceil((c.hi_y - out.lo_y) / g) + 3;
    int n = 64;
    while (n < std::max(out.H, out.W) + set_cells + 4) n *= 2;
    if (n > kMaxGrid) return false;
    out.n = n;
    const size_t area = (size_t)n * n;
    std::map<int, std::vector<uint32_t>> cells;
    for (size_t i = 0; i < c.x.size(); i++) {
        const int k = (int)std::floor((c.h[i] - 0.25 * T) / T);
        if (k < 0 || !wanted.count(k)) continue;
        const int a = (int)((c.x[i] - out.lo_x) / g), b = (int)((c.y[i] - out.lo_y) / g);
        cells[k].push_back((uint32_t)(a * n + b));
    }
    // Both blurs as their frequency responses.
    std::vector<float> tight_r(area), wide_r(area);
    for (int a = 0; a < n; a++)
        for (int b = 0; b < n; b++) {
            const double fa = (a <= n / 2 ? a : a - n) / (double)n, fb = (b <= n / 2 ? b : b - n) / (double)n;
            const double q = -2.0 * kPi * kPi * (fa * fa + fb * fb);
            tight_r[(size_t)a * n + b] = (float)std::exp(q * kNearSigma * kNearSigma);
            wide_r[(size_t)a * n + b] = (float)std::exp(q * kWideSigma * kWideSigma);
        }
    const Fft2 fft(n);
    std::vector<C> work(area);
    const float norm = 1.0f / (float)area;
    for (auto& [k, v] : cells) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        if (v.size() < 4) continue;
        CloudGrid::Slab& s = out.slabs[k];
        s.spec.assign(area, C{});
        for (uint32_t at : v) s.spec[at].re = 1.0f;
        fft.run(s.spec.data(), false);
        auto blurred = [&](const std::vector<float>& response, std::vector<float>& img) {
            for (size_t i = 0; i < area; i++) work[i] = {s.spec[i].re * response[i], s.spec[i].im * response[i]};
            fft.run(work.data(), true);
            img.resize(area);
            for (size_t i = 0; i < area; i++) img[i] = work[i].re * norm;
        };
        blurred(tight_r, s.hit);
        blurred(wide_r, s.chance);
        for (size_t i = 0; i < area; i++) {
            const float w = tight_r[i] - wide_r[i];
            s.spec[i] = {s.spec[i].re * w, -s.spec[i].im * w};
        }
    }
    return !out.slabs.empty();
}

struct Hypothesis {
    double score = -1e30, s = 1, yaw = 0, tx = 0, ty = 0;   // x' = s Rz(yaw) (x - ctr) + t
};

// The best shift of the set, turned and scaled, on one cloud grid.
struct Scratch {
    std::vector<C> acc, img;
    std::vector<char> rows;
    std::vector<std::pair<int, std::vector<uint32_t>>> cells;   // per slab, a * n + b
};

Hypothesis bestShift(const SetCells& set, const CloudGrid& grid, const Fft2& fft, double s, double yaw,
                     Scratch& w) {
    Hypothesis out;
    out.s = s;
    out.yaw = yaw;
    const int n = grid.n;
    const size_t area = (size_t)n * n;
    const double c = std::cos(yaw) * s / grid.g, sn = std::sin(yaw) * s / grid.g;
    // Its box in cells, so every slab is drawn from one corner.
    double lo_a = 1e30, lo_b = 1e30, hi_a = -1e30, hi_b = -1e30;
    for (const auto& [k, xy] : set.xy)
        for (size_t i = 0; i < xy.size(); i += 2) {
            const double a = c * xy[i] - sn * xy[i + 1], b = sn * xy[i] + c * xy[i + 1];
            lo_a = std::min(lo_a, a);
            hi_a = std::max(hi_a, a);
            lo_b = std::min(lo_b, b);
            hi_b = std::max(hi_b, b);
        }
    const int ma = (int)(hi_a - lo_a) + 1, mb = (int)(hi_b - lo_b) + 1;
    if (ma + grid.H > n || mb + grid.W > n) return out;
    w.acc.assign(area, C{});
    w.cells.clear();
    int64_t total = 0;
    for (const auto& [k, xy] : set.xy) {
        std::vector<uint32_t> at;
        at.reserve(xy.size() / 2);
        for (size_t i = 0; i < xy.size(); i += 2) {
            const int a = (int)(c * xy[i] - sn * xy[i + 1] - lo_a), b = (int)(sn * xy[i] + c * xy[i + 1] - lo_b);
            at.push_back((uint32_t)(a * n + b));
        }
        std::sort(at.begin(), at.end());
        at.erase(std::unique(at.begin(), at.end()), at.end());
        total += (int64_t)at.size();
        const auto slab = grid.slabs.find(k);
        if (slab != grid.slabs.end()) {
            w.img.assign(area, C{});
            w.rows.assign((size_t)n, 0);
            for (uint32_t i : at) {
                w.img[i].re = 1.0f;
                w.rows[i / (uint32_t)n] = 1;
            }
            fft.run(w.img.data(), false, &w.rows);
            const std::vector<C>& f = slab->second.spec;
            for (size_t i = 0; i < area; i++) {
                w.acc[i].re += w.img[i].re * f[i].re - w.img[i].im * f[i].im;
                w.acc[i].im += w.img[i].re * f[i].im + w.img[i].im * f[i].re;
            }
        }
        w.cells.emplace_back(k, std::move(at));
    }
    if (total < 20) return out;
    fft.run(w.acc.data(), true);
    // Entry d of the field is the shift -d; only shifts that keep the set on the cloud's image.
    auto shift_of = [&](int d, int m) { return d <= m ? -d : n - d; };
    struct Peak {
        float v;
        int da, db;
    };
    Peak peaks[4];
    int found = 0;
    for (int pick = 0; pick < 4; pick++) {
        Peak best{-1e30f, 0, 0};
        auto scan = [&](int a0, int a1) {
            for (int a = a0; a < a1; a++) {
                bool by = false;
                for (int q = 0; q < found; q++) by = by || std::abs(a - peaks[q].da) <= 3;
                auto row = [&](int b0, int b1) {
                    for (int b = b0; b < b1; b++) {
                        const float v = w.acc[(size_t)a * n + b].re;
                        if (v <= best.v) continue;
                        bool taken = false;
                        for (int q = 0; q < found && by && !taken; q++)
                            taken = std::abs(a - peaks[q].da) <= 3 && std::abs(b - peaks[q].db) <= 3;
                        if (!taken) best = {v, a, b};
                    }
                };
                row(0, mb + 1);
                row(n - grid.W + 1, n);
            }
        };
        scan(0, ma + 1);
        scan(n - grid.H + 1, n);
        if (best.v <= -1e29f) break;
        peaks[found++] = best;
    }
    // Each by how far past chance its hits are, the set's cells counted where they land.
    for (int q = 0; q < found; q++) {
        const int ta = shift_of(peaks[q].da, ma), tb = shift_of(peaks[q].db, mb);
        double hit = 0, chance = 0;
        for (const auto& [k, at] : w.cells) {
            const auto slab = grid.slabs.find(k);
            if (slab == grid.slabs.end()) continue;
            for (uint32_t i : at) {
                const int a = (int)(i / (uint32_t)n) + ta, b = (int)(i % (uint32_t)n) + tb;
                if (a < 0 || b < 0 || a >= n || b >= n) continue;
                hit += slab->second.hit[(size_t)a * n + b];
                chance += slab->second.chance[(size_t)a * n + b];
            }
        }
        hit /= (double)total;
        chance = std::min(0.999, std::max(1e-3, chance / (double)total));
        const double z = std::sqrt((double)total) * (hit - chance) / std::sqrt(chance * (1.0 - chance) + 0.01);
        if (z > out.score) {
            out.score = z;
            out.tx = grid.lo_x + (ta - lo_a) * grid.g;
            out.ty = grid.lo_y + (tb - lo_b) * grid.g;
        }
    }
    return out;
}

Sim3 simOf(const Hypothesis& h, const SetCells& set, double lift) {
    Sim3 T;
    T.scale = h.s;
    const double c = std::cos(h.yaw), s = std::sin(h.yaw);
    T.R = {c, -s, 0, s, c, 0, 0, 0, 1};
    T.t = Vec3{h.tx, h.ty, lift} - mul(T.R, Vec3{set.ctr.x, set.ctr.y, set.ctr.z}) * h.s;
    return T;
}

// The similarity (or rigid move) taking a onto b, least squares.
bool fitSimilarity(const std::vector<Vec3>& a, const std::vector<Vec3>& b, bool scaled, Sim3& out) {
    if (a.size() < 8) return false;
    Vec3 ma{0, 0, 0}, mb{0, 0, 0};
    for (size_t i = 0; i < a.size(); i++) {
        ma = ma + a[i];
        mb = mb + b[i];
    }
    const double inv = 1.0 / (double)a.size();
    ma = ma * inv;
    mb = mb * inv;
    Mat3 M{};
    double var = 0;
    for (size_t i = 0; i < a.size(); i++) {
        const Vec3 p = a[i] - ma, q = b[i] - mb;
        const double pv[3] = {p.x, p.y, p.z}, qv[3] = {q.x, q.y, q.z};
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) M[(size_t)(r * 3 + c)] += qv[r] * pv[c];
        var += p.x * p.x + p.y * p.y + p.z * p.z;
    }
    if (!(var > 0)) return false;
    const Svd3 sv = svd3(M);
    Mat3 D = mat3Identity();
    D[8] = det3(mul(sv.U, transpose(sv.V))) < 0 ? -1.0 : 1.0;
    out.R = mul(mul(sv.U, D), transpose(sv.V));
    out.scale = scaled ? (sv.s.x + sv.s.y + D[8] * sv.s.z) / var : 1.0;
    if (!(out.scale > 0)) return false;
    out.t = mb - mul(out.R, ma) * out.scale;
    return true;
}

struct Surface {
    std::vector<float> xyz;
    KdTree tree;

    explicit Surface(const std::vector<Vec3>& p) : xyz(p.size() * 3) {
        for (size_t i = 0; i < p.size(); i++) {
            xyz[i * 3] = (float)p[i].x;
            xyz[i * 3 + 1] = (float)p[i].y;
            xyz[i * 3 + 2] = (float)p[i].z;
        }
        tree.build(xyz.data(), 0, (uint32_t)p.size());
    }
    // The nearest point within r, or false.
    bool nearest(const Vec3& q, double r, Vec3& at, double& d) const {
        const float f[3] = {(float)q.x, (float)q.y, (float)q.z};
        Nearest best(1, (float)(r * r));
        tree.nearest(f, best, [](uint32_t) { return true; });
        if (!best.count) return false;
        const float* p = &xyz[(size_t)best.id[0] * 3];
        at = {p[0], p[1], p[2]};
        d = std::sqrt((double)best.d2[0]);
        return true;
    }
};

// One placement settled on the cloud: its height, then a trimmed fit of points to points.
ShapePlacement settle(const std::vector<Vec3>& sample, const Surface& cloud, Sim3 T, double score, double tol,
                      double slab, bool scaled, const std::function<void(int, const Sim3&)>& watch) {
    const int n = (int)sample.size();
    auto within = [&](const Sim3& at, double r, int stride) {
        int count = 0;
        for (int i = 0; i < n; i += stride) {
            Vec3 p;
            double d;
            count += cloud.nearest(transformPoint(at, sample[(size_t)i]), r, p, d);
        }
        return count;
    };
    {
        double best_lift = 0;
        int best = -1;
        for (double lift = -2 * slab; lift <= 2 * slab; lift += tol) {
            Sim3 at = T;
            at.t.z += lift;
            const int c = within(at, 3 * tol, 10);
            if (c > best) {
                best = c;
                best_lift = lift;
            }
        }
        T.t.z += best_lift;
    }
    watch(0, T);
    double r = 8 * tol;
    for (int it = 0; it < kSettleSteps; it++) {
        std::vector<Vec3> a((size_t)n), b((size_t)n);
        std::vector<char> ok((size_t)n, 0);
        bacpu::Pool::get().run((n + 511) / 512, [&](int task, int) {
            for (int i = task * 512; i < std::min(n, (task + 1) * 512); i++) {
                double d;
                a[(size_t)i] = transformPoint(T, sample[(size_t)i]);
                ok[(size_t)i] = cloud.nearest(a[(size_t)i], r, b[(size_t)i], d);
            }
        });
        std::vector<Vec3> from, to;
        for (int i = 0; i < n; i++)
            if (ok[(size_t)i]) {
                from.push_back(a[(size_t)i]);
                to.push_back(b[(size_t)i]);
            }
        Sim3 step;
        if (from.size() < 50 || !fitSimilarity(from, to, scaled, step)) break;
        T = composeSim3(step, T);
        r = std::max(r * 0.85, (it < 20 ? 2.0 : 0.5) * tol);
        watch(it + 1, T);
    }
    ShapePlacement out;
    out.T = T;
    out.score = score;
    std::vector<double> d((size_t)n, 1e30);
    bacpu::Pool::get().run((n + 511) / 512, [&](int task, int) {
        for (int i = task * 512; i < std::min(n, (task + 1) * 512); i++) {
            Vec3 p;
            cloud.nearest(transformPoint(T, sample[(size_t)i]), 50 * tol, p, d[(size_t)i]);
        }
    });
    int on = 0, tight = 0;
    for (double v : d) {
        on += v <= tol;
        tight += v <= 0.25 * tol;
    }
    out.on_surface = n ? (double)on / n : 0;
    out.tight = n ? (double)tight / n : 0;
    out.median = quantile(d, 0.5);
    return out;
}

}  // namespace

ShapeFit fitShape(const std::vector<Vec3>& set_in, const std::vector<Vec3>& cloud_in, const ShapeOptions& opt) {
    ShapeFit fit;
    if (set_in.size() < 200 || cloud_in.size() < 1000) return fit;
    auto cancelled = [&] { return opt.cancel && opt.cancel->load(); };
    const std::vector<Vec3> set_p = thinned(set_in, kSetPoints), cloud_p = thinned(cloud_in, kCloudPoints);
    const SetCells set = setCells(set_p, opt);
    if (!(set.D > 0) || set.xy.empty()) return fit;
    const CloudPoints cloud = cloudPoints(cloud_p);
    if (cloud.x.size() < 1000) return fit;

    // ---- yaw: the walls' directions where both have them, else every angle ----
    std::vector<double> yaws;
    {
        const WallHist a = wallDirections(set_p), b = wallDirections(thinned(cloud_p, kCloudPoints / 2));
        double match = 0;
        const std::vector<double> turns = wallYaws(a, b, match);
        if (a.walls > 300 && a.peak > 4 && b.peak > 4 && match > 0.5) {
            for (double t : turns) {
                yaws.push_back(t);
                yaws.push_back(t + kPi);
            }
            fit.by_walls = true;
        }
    }
    if (cancelled()) return fit;

    // ---- every scale, every yaw ----
    const double cloud_ext = std::max(cloud.hi_x - cloud.lo_x, cloud.hi_y - cloud.lo_y);
    // Unknown, the set is anything from a quarter of the cloud's width to 2.5 times it.
    const bool known = opt.scale_lo > 0 && opt.scale_hi >= opt.scale_lo;
    const double s_lo = known ? opt.scale_lo : 0.25 * cloud_ext / set.D;
    const double s_hi = known ? opt.scale_hi : 2.5 * cloud_ext / set.D;
    std::vector<double> scales;
    for (double s = s_lo; s <= s_hi * 1.0001; s *= 1.04) scales.push_back(s);
    if (scales.size() > 1) {
        // Centred on the range rather than hanging off its low end.
        const double slack = std::sqrt(s_hi / scales.back());
        for (double& s : scales) s *= slack;
    }
    const int workers = bacpu::Pool::get().width();
    std::vector<Scratch> scratch((size_t)std::max(1, workers));
    // Every yaw of `turns` (or all of them, a rim cell apart) at each of `at`, `span` cells wide.
    auto sweep = [&](const std::vector<double>& at, const std::vector<double>& turns, int span, double from,
                     double to, std::vector<Hypothesis>& out) {
        size_t nth = 0;
        std::vector<double> every;
        for (double t = 0; turns.empty() && t < 2 * kPi; t += 4.0 / span) every.push_back(t);
        const std::vector<double>& yy = turns.empty() ? every : turns;
        for (double s : at) {
            if (cancelled()) return false;
            nth++;
            // The cell follows the set, but no finer than the cloud's image allows.
            const double g = std::max(s * set.D / span, cloud_ext / (kMaxGrid - 1.3 * span - 16));
            if (s * set.D / g < 24) continue;
            CloudGrid grid;
            if (!cloudGrid(cloud, g, s * set.D / opt.slabs, (int)(1.3 * s * set.D / g) + 2, set.xy, grid)) continue;
            const Fft2 fft(grid.n);
            std::vector<Hypothesis> found(yy.size());
            bacpu::Pool::get().run((int)yy.size(), [&](int task, int tid) {
                found[(size_t)task] = bestShift(set, grid, fft, s, yy[(size_t)task], scratch[(size_t)tid]);
            });
            Hypothesis best;
            for (const Hypothesis& h : found) {
                if (h.score > -1e29) out.push_back(h);
                if (h.score > best.score) best = h;
            }
            if (!opt.watch || best.score <= -1e29) continue;
            ShapeStep step;
            step.T = simOf(best, set, cloud.ground);
            step.done = from + (to - from) * ((double)nth / (double)at.size());
            opt.watch(step);
        }
        return true;
    };
    std::vector<Hypothesis> all;
    double swept = 0;
    if (yaws.empty() && scales.size() > 12) {
        // Every angle at every scale is the long way round: at half the cells
        // first, then whole only at the scales that came out ahead.
        std::vector<Hypothesis> coarse;
        swept = 0.5 * kSweepShare;
        if (!sweep(scales, yaws, opt.span / 2, 0.0, swept, coarse)) return fit;
        fit.hypotheses += (int)coarse.size();
        std::sort(coarse.begin(), coarse.end(),
                  [](const Hypothesis& a, const Hypothesis& b) { return a.score > b.score; });
        std::vector<char> take(scales.size(), 0);
        int ahead = 0;
        for (const Hypothesis& h : coarse) {
            size_t k = 0;
            while (k + 1 < scales.size() && scales[k] < h.s * 0.999) k++;
            if (take[k] == 2) continue;
            take[k] = 2;
            if (k > 0 && !take[k - 1]) take[k - 1] = 1;
            if (k + 1 < scales.size() && !take[k + 1]) take[k + 1] = 1;
            if (++ahead >= 3) break;
        }
        std::vector<double> kept;
        for (size_t k = 0; k < scales.size(); k++)
            if (take[k]) kept.push_back(scales[k]);
        scales.swap(kept);
    }
    if (!sweep(scales, yaws, opt.span, swept, kSweepShare, all)) return fit;
    fit.hypotheses += (int)all.size();
    if (all.empty()) return fit;
    std::sort(all.begin(), all.end(), [](const Hypothesis& a, const Hypothesis& b) { return a.score > b.score; });

    // ---- the best few that are different places, settled on the surface ----
    std::vector<Hypothesis> top;
    for (const Hypothesis& h : all) {
        bool same = false;
        for (const Hypothesis& t : top) {
            double turn = std::fabs(h.yaw - t.yaw);
            turn = std::min(turn, 2 * kPi - turn);
            // Where each puts the set's centre and rim.
            const double moved = std::hypot(h.tx - t.tx, h.ty - t.ty) + 0.5 * set.D * t.s * turn;
            same = same || (std::fabs(std::log(h.s / t.s)) < 0.1 && moved < 0.1 * set.D * t.s);
        }
        if (same) continue;
        top.push_back(h);
        if ((int)top.size() >= opt.verify) break;
    }
    const Surface surface(cloud_p);
    const std::vector<Vec3> sample = thinned(set_p, kSettlePoints);
    const bool scaled = s_hi > s_lo * 1.001;
    int nth = 0;
    for (const Hypothesis& h : top) {
        if (cancelled()) return fit;
        nth++;
        const double tol = 0.004 * h.s * set.D;
        const auto watch = [&](int it, const Sim3& T) {
            if (!opt.watch) return;
            const double here = (nth - 1 + (double)it / kSettleSteps) / (double)top.size();
            opt.watch({true, T, nth, (int)top.size(), it, kSweepShare + (1.0 - kSweepShare) * here});
        };
        ShapePlacement p = settle(sample, surface, simOf(h, set, cloud.ground), h.score, tol,
                                  h.s * set.D / opt.slabs, scaled, watch);
        // Two starts that settled in one place are one placement.
        bool same = false;
        for (ShapePlacement& q : fit.tried) {
            double moved = 0;
            for (size_t i = 0; i < sample.size(); i += 97)
                moved = std::max(moved, (transformPoint(p.T, sample[i]) - transformPoint(q.T, sample[i])).norm());
            if (moved > 6 * tol) continue;
            same = true;
            if (p.on_surface > q.on_surface) q = p;
        }
        if (!same) fit.tried.push_back(p);
    }
    std::sort(fit.tried.begin(), fit.tried.end(), [](const ShapePlacement& a, const ShapePlacement& b) {
        return a.on_surface * a.score > b.on_surface * b.score;
    });
    const ShapePlacement& best = fit.tried.front();
    fit.T = best.T;
    fit.tolerance = 0.004 * best.T.scale * set.D;
    const double next = fit.tried.size() > 1 ? fit.tried[1].on_surface * fit.tried[1].score : 0;
    // A round or repeating place puts as much of the set near a surface wherever
    // it is turned; what sits closely on it then tells the placements apart.
    double next_tight = 0;
    for (size_t i = 1; i < fit.tried.size(); i++)
        next_tight = std::max(next_tight, fit.tried[i].tight * fit.tried[i].score);
    const bool ahead = best.on_surface * best.score >= 1.3 * next ||
                       (best.tight >= 0.05 && best.tight * best.score >= 1.5 * next_tight);
    fit.ok = best.on_surface >= 0.35 && best.score >= 8 && ahead;
    return fit;
}

double settleRigid(const std::vector<Vec3>& set_in, const std::vector<Vec3>& cloud_in, double reach, double least,
                   Sim3& T, const std::function<void(int, const Sim3&)>& watch) {
    const std::vector<Vec3> sample = thinned(set_in, 2 * kSettlePoints);
    const Surface cloud(thinned(cloud_in, kCloudPoints));
    const int n = (int)sample.size();
    if (n < 200) return 0;
    Sim3 at = T;
    double r = reach, share = 0;
    for (int it = 0; it < 40; it++) {
        std::vector<Vec3> a((size_t)n), b((size_t)n);
        std::vector<char> ok((size_t)n, 0);
        bacpu::Pool::get().run((n + 511) / 512, [&](int task, int) {
            for (int i = task * 512; i < std::min(n, (task + 1) * 512); i++) {
                double d;
                a[(size_t)i] = transformPoint(at, sample[(size_t)i]);
                ok[(size_t)i] = cloud.nearest(a[(size_t)i], r, b[(size_t)i], d);
            }
        });
        std::vector<Vec3> from, to;
        for (int i = 0; i < n; i++)
            if (ok[(size_t)i]) {
                from.push_back(a[(size_t)i]);
                to.push_back(b[(size_t)i]);
            }
        share = (double)from.size() / n;
        Sim3 step;
        if (share < least || !fitSimilarity(from, to, false, step)) return share;
        at = composeSim3(step, at);
        r = std::max(r * 0.9, 0.25 * reach);
        if (watch) watch(it + 1, at);
    }
    T = at;
    return share;
}

}  // namespace sfm::lidar
