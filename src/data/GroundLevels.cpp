// Finding the ground (data/GroundLevels.h): a height most tiles have points at,
// each tile's lowest clear layer there, then one tilt with few levels by RANSAC.

#include "data/GroundLevels.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>

namespace dsparse {
namespace {

using P3 = std::array<double, 3>;
using P2 = std::array<double, 2>;

double quantile(std::vector<double> v, double q) {
    if (v.empty()) return 0;
    const auto k = (std::ptrdiff_t)(std::clamp(q, 0.0, 1.0) * (double)(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[(size_t)k];
}

// A separable Gaussian over nx x ny values, zero past them.
std::vector<double> blur(const std::vector<double>& a, int nx, int ny, double sigma) {
    const int r = (int)(4 * sigma + 0.5);
    if (r < 1) return a;
    std::vector<double> w((size_t)r + 1), t(a.size(), 0.0), out(a.size(), 0.0);
    double sum = 0;
    for (int k = 0; k <= r; k++) sum += (k ? 2 : 1) * (w[(size_t)k] = std::exp(-0.5 * k * k / (sigma * sigma)));
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < ny; j++)
            for (int k = std::max(-r, -j); k <= std::min(r, ny - 1 - j); k++)
                t[(size_t)i * ny + j] += w[(size_t)std::abs(k)] / sum * a[(size_t)i * ny + j + k];
    for (int i = 0; i < nx; i++)
        for (int k = std::max(-r, -i); k <= std::min(r, nx - 1 - i); k++)
            for (int j = 0; j < ny; j++)
                out[(size_t)i * ny + j] += w[(size_t)std::abs(k)] / sum * t[(size_t)(i + k) * ny + j];
    return out;
}

struct Fit {
    P2 g{0, 0};               // per tile
    std::vector<double> levels;
    std::vector<int> of;      // a tile's level, -1 for none
    double score = -1;
};

// Heights many tiles share: the fullest band first, each at least 4% of the tiles.
void split_levels(const std::vector<double>& h, double gate, double reach, Fit& f) {
    f.levels.clear();
    f.of.assign(h.size(), -1);
    std::vector<uint8_t> left(h.size(), 1);
    std::vector<double> s;
    while (f.levels.size() < 5) {
        s.clear();
        for (size_t i = 0; i < h.size(); i++)
            if (left[i]) s.push_back(h[i]);
        std::sort(s.begin(), s.end());
        size_t best = 0, at = 0;
        for (size_t a = 0, b = 0; a < s.size(); a++) {
            while (b < s.size() && s[b] <= s[a] + 2 * gate) b++;
            if (b - a > best) best = b - a, at = a;
        }
        if ((double)best < std::max(4.0, 0.04 * (double)h.size())) break;
        const double mid = 0.5 * (s[at] + s[at + best - 1]);
        const double z = std::accumulate(s.begin() + (std::ptrdiff_t)at, s.begin() + (std::ptrdiff_t)(at + best), 0.0) / (double)best;
        bool take = f.levels.empty() || std::fabs(z - f.levels[0]) <= reach;
        for (double l : f.levels) take &= std::fabs(z - l) > 1.5 * gate;
        for (size_t i = 0; i < h.size(); i++) {
            if (!left[i] || std::fabs(h[i] - mid) > 1.001 * gate) continue;
            left[i] = 0;
            if (take) f.of[i] = (int)f.levels.size();
        }
        if (take) f.levels.push_back(z);
    }
}

// One tilt for the tiles, at (xy) with heights h, and as few levels as explain them.
Fit fit_levels(const std::vector<P2>& xy, const std::vector<double>& h, double gate, double reach,
               double steepest, double spread) {
    std::mt19937_64 rng(0);
    std::uniform_int_distribution<size_t> pick(0, h.size() - 1);
    std::vector<double> r(h.size());
    auto split = [&](Fit& f) {
        for (size_t i = 0; i < h.size(); i++) r[i] = h[i] - xy[i][0] * f.g[0] - xy[i][1] * f.g[1];
        split_levels(r, gate, reach, f);
    };
    Fit best;
    for (int it = 0; it < 600; it++) {
        const size_t a = pick(rng), b = pick(rng), c = pick(rng);
        const double ux = xy[b][0] - xy[a][0], uy = xy[b][1] - xy[a][1], vx = xy[c][0] - xy[a][0], vy = xy[c][1] - xy[a][1];
        const double det = ux * vy - uy * vx, hu = h[b] - h[a], hv = h[c] - h[a];
        if (std::fabs(det) < spread) continue;
        Fit f;
        f.g = {(hu * vy - hv * uy) / det, (hv * ux - hu * vx) / det};
        if (std::hypot(f.g[0], f.g[1]) > steepest) continue;
        split(f);
        if (f.levels.empty()) continue;
        // Another level has to earn its place.
        f.score = (double)(h.size() - (size_t)std::count(f.of.begin(), f.of.end(), -1)) -
                  0.06 * (double)h.size() * (double)(f.levels.size() - 1);
        if (f.score > best.score) best = std::move(f);
    }
    if (best.levels.empty()) return best;
    // Least squares: each level's tiles about their own mean share the tilt.
    for (int it = 0; it < 4 && !best.levels.empty(); it++) {
        double xx = 0, xw = 0, ww = 0, xh = 0, wh = 0;
        for (int l = 0; l < (int)best.levels.size(); l++) {
            double m[3] = {0, 0, 0}, n = 0;
            for (size_t i = 0; i < h.size(); i++)
                if (best.of[i] == l) m[0] += xy[i][0], m[1] += xy[i][1], m[2] += h[i], n++;
            for (size_t i = 0; i < h.size(); i++) {
                if (best.of[i] != l) continue;
                const double x = xy[i][0] - m[0] / n, y = xy[i][1] - m[1] / n, z = h[i] - m[2] / n;
                xx += x * x, xw += x * y, ww += y * y, xh += x * z, wh += y * z;
            }
        }
        const double det = xx * ww - xw * xw;
        if (!(det > 1e-9)) break;
        best.g = {(xh * ww - wh * xw) / det, (wh * xx - xh * xw) / det};
        split(best);
    }
    return best;
}

}  // namespace

GroundLevels find_ground(const std::vector<uint8_t>& plan, int nx, int ny, const std::vector<P3>& photos,
                         const std::vector<P3>& points, const std::vector<GroundSplat>* splats) {
    GroundLevels out;
    int i0 = nx, i1 = -1, j0 = ny, j1 = -1;
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < ny; j++)
            if (plan[(size_t)i * ny + j]) i0 = std::min(i0, i), i1 = std::max(i1, i), j0 = std::min(j0, j), j1 = std::max(j1, j);
    if (i1 < 0 || photos.empty()) return out;
    const double lo[2] = {(double)i0, (double)j0}, ext = std::max(i1 - i0, j1 - j0) + 1.0;
    std::vector<double> heights;
    for (const auto& p : photos) heights.push_back(p[2]);
    const double cam = quantile(heights, 0.5);

    // The points under the photos, about them in plan.
    std::vector<P3> P;
    for (const auto& p : points) {
        const double x = p[0] - lo[0], y = p[1] - lo[1];
        if (x < 0 || y < 0 || x >= ext || y >= ext || p[2] >= cam || p[0] >= nx || p[1] >= ny) continue;
        if (plan[(size_t)p[0] * ny + (size_t)p[1]]) P.push_back(p);
    }
    if (P.size() < 30) return out;
    const int Q = std::clamp((int)std::sqrt((double)P.size() / 12), 6, 64);
    const size_t Q2 = (size_t)Q * Q;
    const double ts = ext / Q;
    auto tile_of = [&](double x, double y) {
        return (size_t)std::clamp((int)((x - lo[0]) / ts), 0, Q - 1) * Q + std::clamp((int)((y - lo[1]) / ts), 0, Q - 1);
    };
    std::vector<size_t> tid(P.size());
    std::vector<double> depth(P.size());
    for (size_t i = 0; i < P.size(); i++) tid[i] = tile_of(P[i][0], P[i][1]), depth[i] = cam - P[i][2];

    // The height below the photos that most tiles have points at, less those that
    // have points under it.
    double H = 0, most = -INFINITY;
    {
        const double a = std::max(1.0, quantile(depth, 0.02)), b = std::max(quantile(depth, 0.999), a);
        std::vector<int> on(Q2), under(Q2);
        for (int k = 0; k < 160; k++) {
            const double h = a * std::pow(b / a, k / 159.0);
            std::fill(on.begin(), on.end(), 0), std::fill(under.begin(), under.end(), 0);
            for (size_t i = 0; i < P.size(); i++)
                on[tid[i]] += std::fabs(depth[i] - h) <= 0.1 * h, under[tid[i]] += depth[i] > 1.15 * h;
            double s = 0;
            for (size_t t = 0; t < Q2; t++)
                s += (on[t] >= 3 && under[t] <= 0.25 * on[t]) - 0.5 * (under[t] >= 3 && under[t] > on[t]);
            if (s > most) most = s, H = h;
        }
    }
    const double z0 = cam - H, band = 0.5 * H, bin = 0.02 * H, tol = 0.06 * H;

    // Each tile's lowest clear layer.
    const int nb = 2 * (int)(band / bin) + 2;
    std::vector<int> hist(Q2 * nb, 0);
    for (size_t i = 0; i < P.size(); i++) {
        const double e = P[i][2] - z0;
        if (std::fabs(e) < band) hist[tid[i] * nb + (size_t)((e + band) / bin)]++;
    }
    std::vector<double> layer(Q2, NAN);
    for (size_t t = 0; t < Q2; t++) {
        const int* c = &hist[t * nb];
        int top = 0;
        for (int b = 0; b + 2 < nb; b++) top = std::max(top, c[b] + c[b + 1] + c[b + 2]);
        for (int b = 0; top >= 3 && b + 2 < nb && std::isnan(layer[t]); b++)
            if (c[b] + c[b + 1] + c[b + 2] >= std::max(3.0, 0.5 * top)) layer[t] = (b + 1.5) * bin - band;
    }
    // Trained: the mean height of the splats about that layer, where enough lie there.
    if (splats) {
        std::vector<double> area(Q2, 0), sum(Q2, 0);
        for (const auto& s : *splats) {
            const double x = s.x[0] - lo[0], y = s.x[1] - lo[1], e = s.x[2] - z0;
            if (x < 0 || y < 0 || x >= ext || y >= ext || s.size > 4 * ts) continue;
            const size_t t = tile_of(s.x[0], s.x[1]);
            if (std::fabs(e - layer[t]) <= tol) area[t] += s.area, sum[t] += s.area * e;
        }
        for (size_t t = 0; t < Q2; t++) layer[t] = area[t] >= 0.1 * ts * ts ? sum[t] / area[t] : NAN;
    }
    std::vector<size_t> cand;
    std::vector<P2> mid;
    std::vector<double> h;
    for (size_t t = 0; t < Q2; t++)
        if (std::isfinite(layer[t]))
            cand.push_back(t), mid.push_back({(double)(t / Q) + 0.5 - 0.5 * Q, (double)(t % Q) + 0.5 - 0.5 * Q}), h.push_back(layer[t]);
    if (cand.size() < 8) return out;
    const double gate = 0.02 * H, reach = 0.2 * H;
    const Fit f = fit_levels(mid, h, gate, reach, 0.2 * ts, (Q / 12.0) * (Q / 12.0));
    if (f.levels.empty()) return out;

    out.tiles = Q, out.tile = ts, out.lo[0] = lo[0], out.lo[1] = lo[1];
    out.z = z0 + f.levels[0];
    for (int a = 0; a < 2; a++) out.slope[a] = f.g[(size_t)a] / ts;
    for (double l : f.levels) out.levels.push_back(l - f.levels[0]);
    auto over_main = [&](const P3& p) {
        return p[2] - out.z - (p[0] - lo[0] - 0.5 * ext) * out.slope[0] - (p[1] - lo[1] - 0.5 * ext) * out.slope[1];
    };
    heights.clear();
    for (const auto& p : photos) heights.push_back(over_main(p));
    out.eye = quantile(heights, 0.5);

    // A tile takes its level; trained ones off every level keep their own height.
    out.offset.assign(Q2, NAN);
    for (size_t i = 0; i < cand.size(); i++) {
        const double own = h[i] - mid[i][0] * f.g[0] - mid[i][1] * f.g[1] - f.levels[0];
        if (f.of[i] >= 0) out.offset[cand[i]] = out.levels[(size_t)f.of[i]];
        else if (splats && std::fabs(own) <= reach) out.offset[cand[i]] = own;
    }
    std::vector<double> has(Q2), use(Q2, 0);
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < ny; j++)
            if (plan[(size_t)i * ny + j]) use[tile_of(i + 0.5, j + 0.5)] += 1 / (ts * ts);
    for (size_t t = 0; t < Q2; t++) has[t] = std::isfinite(out.offset[t]), use[t] = use[t] > 0.3;
    // Measured: with a height of its own and some neighbours', or ringed by them.
    const double sg = 0.4 * std::max(out.eye, 0.0) / ts;
    const auto hs = blur(has, Q, Q, sg), us = blur(use, Q, Q, sg);
    out.measured.resize(Q2);
    for (size_t t = 0; t < Q2; t++) {
        const double part = hs[t] / std::max(us[t], 1e-6);
        out.measured[t] = (has[t] > 0 && part > 0.25) || (use[t] > 0 && part > 0.5);
    }
    // The rest carry the nearest height on.
    const auto own = out.offset;
    for (size_t t = 0; t < Q2; t++) {
        if (std::isfinite(own[t])) continue;
        double best = INFINITY;
        for (size_t u = 0; u < Q2; u++) {
            if (!std::isfinite(own[u])) continue;
            const double di = (double)(t / Q) - (double)(u / Q), dj = (double)(t % Q) - (double)(u % Q);
            if (di * di + dj * dj < best) best = di * di + dj * dj, out.offset[t] = own[u];
        }
    }
    std::vector<std::vector<double>> lower(Q2);
    std::vector<int> about(Q2, 0);
    std::vector<double> surface;
    for (const auto& p : points) {
        const double x = p[0] - lo[0], y = p[1] - lo[1];
        if (x < 0 || y < 0 || x >= ext || y >= ext) continue;
        const size_t t = tile_of(p[0], p[1]);
        const double e = over_main(p) - out.offset[t];
        about[t] += e < 0.5 * out.eye;
        if (e < -0.1 * out.eye && e > -2 * out.eye) lower[t].push_back(e);
        if (has[t] > 0 && std::fabs(e) <= tol) surface.push_back(e);
    }
    for (size_t t = 0; t < Q2; t++)
        if (!out.measured[t] && lower[t].size() >= 5 && (double)lower[t].size() > 0.3 * about[t])
            out.offset[t] += quantile(lower[t], 0.1);

    out.above = 0.02 * H;
    if (splats) {
        std::vector<std::pair<double, double>> e;
        double all = 0;
        for (const auto& s : *splats) {
            const double x = s.x[0] - lo[0], y = s.x[1] - lo[1];
            if (x < 0 || y < 0 || x >= ext || y >= ext || s.size > 4 * ts) continue;
            const size_t t = tile_of(s.x[0], s.x[1]);
            const double r = over_main(s.x) - out.offset[t];
            if (has[t] > 0 && std::fabs(r) <= tol) e.push_back({r, s.area}), all += s.area;
        }
        std::sort(e.begin(), e.end());
        double sum = 0, top = 0;
        for (const auto& [r, a] : e)
            if ((sum += a) >= 0.9 * all) {
                top = r;
                break;
            }
        out.above = std::max(top, quantile(surface, 0.5));
    }
    return out;
}

std::vector<double> ground_top(const GroundLevels& g, int nx, int ny, bool measured_only) {
    const size_t n = (size_t)nx * ny;
    std::vector<double> on(n, 0), off(n, 0), out(n, -INFINITY);
    if (g.empty()) return out;
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < ny; j++) {
            const double x = (i + 0.5 - g.lo[0]) / g.tile, y = (j + 0.5 - g.lo[1]) / g.tile;
            if (x < 0 || y < 0 || x >= g.tiles || y >= g.tiles) continue;
            const size_t t = (size_t)x * g.tiles + (size_t)y, c = (size_t)i * ny + j;
            if (measured_only && !g.measured[t]) continue;
            on[c] = 1, off[c] = g.offset[t];
        }
    const auto w = blur(on, nx, ny, 1), s = blur(off, nx, ny, 1);
    const double half = 0.5 * g.tiles * g.tile;
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < ny; j++) {
            const size_t c = (size_t)i * ny + j;
            if (on[c] > 0)
                out[c] = g.z + (i + 0.5 - g.lo[0] - half) * g.slope[0] + (j + 0.5 - g.lo[1] - half) * g.slope[1] +
                         std::max(off[c], s[c] / w[c]) + g.above;
        }
    return out;
}

}  // namespace dsparse
