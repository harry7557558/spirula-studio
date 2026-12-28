#include "sfm/lidar/Places.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Env.h"
#include "sfm/ba/CpuParallel.h"
#include "sfm/geometry/LinAlg.h"
#include "sfm/lidar/Dense.h"

namespace sfm::lidar {

namespace {

Mat3 aboutUp(double a) {
    const double c = std::cos(a), s = std::sin(a);
    return {c, -s, 0, s, c, 0, 0, 0, 1};
}

double middle(std::vector<float> v, double share) {
    if (v.empty()) return 0;
    const size_t k = std::min(v.size() - 1, (size_t)(share * (double)v.size()));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)k, v.end());
    return v[k];
}

// The cell a place is looked for in, seen from above: a corridor's is 0.2 m.
double cellOf(const Place& a, const Place& b) { return std::max(0.075 * std::min(a.depth, b.depth), a.grain); }

// How much higher `b` lies than the track has it, by the level surfaces of the
// two, floors and ceilings: within `reach` of `from`.
double heightOver(const Place& a, const Place& b, double from, double reach) {
    const double bin = std::max(0.05, 0.02 * a.depth);
    auto level = [](const Place& p, size_t i) { return std::fabs(p.normal[i * 3 + 2]) > 0.87f; };
    double lo = 1e30, hi = -1e30;
    for (size_t i = 0; i < a.xyz.size() / 3; i++)
        if (level(a, i)) {
            lo = std::min(lo, (double)a.xyz[i * 3 + 2]);
            hi = std::max(hi, (double)a.xyz[i * 3 + 2]);
        }
    if (hi < lo || hi - lo > 4000.0 * bin) return from;
    const int bins = (int)((hi - lo) / bin) + 3, span = std::min(400, (int)std::ceil(reach / bin));
    std::vector<int> seen((size_t)bins, 0);
    for (size_t i = 0; i < a.xyz.size() / 3; i++)
        if (level(a, i)) seen[(size_t)((a.xyz[i * 3 + 2] - lo) / bin) + 1]++;
    std::vector<double> score((size_t)(2 * span + 1), 0.0);
    int nb = 0;
    for (size_t i = 0; i < b.xyz.size() / 3; i++) {
        if (!level(b, i)) continue;
        nb++;
        const int at = (int)std::floor((b.xyz[i * 3 + 2] + from - lo) / bin) + 1;
        for (int o = std::max(-span, -at); o <= std::min(span, bins - 1 - at); o++) score[(size_t)(o + span)] += seen[(size_t)(at + o)];
    }
    if (nb < 100) return from;
    int best = span;
    for (int o = 0; o <= 2 * span; o++)
        if (score[(size_t)o] > score[(size_t)best]) best = o;
    // As it is, unless another height is clearly the better one.
    return from + (score[(size_t)best] > 1.3 * score[(size_t)span] ? (best - span) * bin : 0.0);
}

// Where `b` may lie over `a` seen from above, by their upright surfaces, as far
// out as the guess allows: the best few places, some way apart from each other.
struct Spot {
    double yaw = 0;
    Vec3 shift{0, 0, 0};
};
std::vector<Spot> coarsePlaces(const Place& a, const Place& b, const Guess& g, const Vec3& start, double& cell) {
    // The guess's ellipse: x and y, then the turn about up on its own.
    const double sxx = g.unsure[21] + 1e-6, sxy = g.unsure[22], syy = g.unsure[28] + 1e-6, det = sxx * syy - sxy * sxy;
    const double reach_x = g.sigmas * std::sqrt(sxx), reach_y = g.sigmas * std::sqrt(syy);
    const double sturn = std::sqrt(g.unsure[14]) + 1e-6;
    // So many cells either way, coarser ones where that is not far enough.
    cell = std::max(cellOf(a, b), std::max(reach_x, reach_y) / 60.0);
    auto upright = [](const Place& p, size_t i) {
        const float* n = &p.normal[i * 3];
        return n[0] * n[0] + n[1] * n[1] > 0.75f;
    };
    double lo[2] = {1e30, 1e30}, hi[2] = {-1e30, -1e30};
    for (size_t i = 0; i < a.xyz.size() / 3; i++) {
        if (!upright(a, i)) continue;
        for (int c = 0; c < 2; c++) {
            lo[c] = std::min(lo[c], (double)a.xyz[i * 3 + c]);
            hi[c] = std::max(hi[c], (double)a.xyz[i * 3 + c]);
        }
    }
    if (hi[0] < lo[0]) return {};
    const double wide = (hi[0] - lo[0]) / cell + 3, high = (hi[1] - lo[1]) / cell + 3;
    if (wide * high > (double)(1 << 24)) return {};
    const int w = (int)wide, h = (int)high;
    std::vector<uint8_t> seen((size_t)w * h, 0);
    for (size_t i = 0; i < a.xyz.size() / 3; i++) {
        if (!upright(a, i)) continue;
        const int x = (int)((a.xyz[i * 3] - lo[0]) / cell) + 1, y = (int)((a.xyz[i * 3 + 1] - lo[1]) / cell) + 1;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) seen[(size_t)(y + dy) * w + (x + dx)] = 1;
    }
    std::vector<double> bx, by;
    for (size_t i = 0; i < b.xyz.size() / 3; i++)
        if (upright(b, i)) {
            const Vec3 arm = mul(g.R, Vec3{b.xyz[i * 3], b.xyz[i * 3 + 1], b.xyz[i * 3 + 2]} - b.centre);
            bx.push_back(arm.x);
            by.push_back(arm.y);
        }
    const double ox = b.centre.x + start.x, oy = b.centre.y + start.y;
    const size_t stride = std::max<size_t>(1, bx.size() / 3000), nb = bx.size() / stride;
    if (nb < 300) return {};
    // A step of the turn moves the cloud's far points by a cell.
    const double step = cell / std::max(b.radius, 4.0 * cell);
    const int half = std::min(30, std::max(1, (int)std::ceil(std::min(0.8, g.sigmas * sturn) / step)));
    const int span_x = std::max(1, (int)std::ceil(reach_x / cell)), span_y = std::max(1, (int)std::ceil(reach_y / cell));
    const int side = 2 * span_x + 1, tall = 2 * span_y + 1, turns = 2 * half + 1;
    std::vector<int> score((size_t)turns * side * tall, 0);
    bacpu::Pool::get().run(turns, [&](int k, int) {
        const double ang = (k - half) * step, c = std::cos(ang), sn = std::sin(ang);
        int* out = &score[(size_t)k * side * tall];
        for (size_t i = 0; i < nb; i++) {
            const double x = c * bx[i * stride] - sn * by[i * stride] + ox;
            const double y = sn * bx[i * stride] + c * by[i * stride] + oy;
            const int cx = (int)std::floor((x - lo[0]) / cell) + 1, cy = (int)std::floor((y - lo[1]) / cell) + 1;
            for (int j = -span_y; j <= span_y; j++) {
                const int yy = cy + j;
                if (yy < 0 || yy >= h) continue;
                const uint8_t* row = &seen[(size_t)yy * w];
                int* to = out + (size_t)(j + span_y) * side + span_x;
                for (int m = std::max(-span_x, -cx); m <= std::min(span_x, w - 1 - cx); m++) to[m] += row[cx + m];
            }
        }
    });
    // How far out each would have the track be, in sigmas squared.
    auto out_by = [&](int k, int j, int m) {
        const double x = m * cell, y = j * cell, t = k * step / sturn;
        return (syy * x * x - 2 * sxy * x * y + sxx * y * y) / det + t * t;
    };
    auto each = [&](auto&& visit) {
        size_t i = 0;
        for (int k = -half; k <= half; k++)
            for (int j = -span_y; j <= span_y; j++)
                for (int m = -span_x; m <= span_x; m++, i++) visit(score[i], k, j, m);
    };
    const double bound = g.sigmas * g.sigmas + 2.0;
    int top = 0;
    each([&](int v, int k, int j, int m) {
        if (v > top && out_by(k, j, m) <= bound) top = v;
    });
    const int least = std::max((int)(0.7 * top), (int)(0.3 * (double)nb));
    struct At {
        int v, k, j, m;
        double by;
    };
    std::vector<At> good;
    each([&](int v, int k, int j, int m) {
        if (v < least) return;
        const double by = out_by(k, j, m);
        if (by <= bound) good.push_back({v, k, j, m, by});
    });
    // Of two as good, the one the track is less out by.
    const double worth = 0.02 * top;
    std::sort(good.begin(), good.end(), [&](const At& x, const At& y) { return x.v - worth * x.by > y.v - worth * y.by; });
    std::vector<At> kept;
    for (const At& c : good) {
        if (kept.size() >= 10) break;
        const bool apart = std::all_of(kept.begin(), kept.end(), [&](const At& o) {
            const int dj = c.j - o.j, dm = c.m - o.m;
            return dj * dj + dm * dm >= 16;
        });
        if (apart) kept.push_back(c);
    }
    std::vector<Spot> out;
    for (const At& c : kept) out.push_back({c.k * step, {c.m * cell, c.j * cell, 0}});
    if (spirula::env("LIDAR_LOOP_LOG"))
        std::fprintf(stderr, "  looked within %.1f x %.1f m, %.1f deg, cells of %.2f m: %.0f%% at best, %zu places\n", reach_x,
                     reach_y, half * step * 57.29578, cell, 100.0 * top / (double)nb, out.size());
    return out;
}

}  // namespace

std::shared_ptr<Place> buildPlace(const Track& track, const std::vector<Keyframe>& keys, size_t k0, size_t k1) {
    auto out = std::make_shared<Place>();
    Place& pl = *out;
    std::vector<float> depths;
    for (size_t k = k0; k < k1; k++) {
        const Mat3 R = track.sweepR(keys[k].sweep);
        const Vec3 p = track.sweepP(keys[k].sweep);
        depths.push_back(track.sweeps[keys[k].sweep].scale);
        for (size_t i = 0; i + 2 < keys[k].xyz.size(); i += 3) {
            const Vec3 x = mul(R, Vec3{keys[k].xyz[i], keys[k].xyz[i + 1], keys[k].xyz[i + 2]}) + p;
            for (double v : {x.x, x.y, x.z}) pl.xyz.push_back((float)v);
            pl.centre = pl.centre + x;
        }
    }
    const int n = (int)(pl.xyz.size() / 3), grain = 1024, tasks = (n + grain - 1) / grain;
    if (n == 0) return out;
    pl.centre = pl.centre * (1.0 / n);
    pl.depth = std::max(1e-3, middle(depths, 0.5));
    std::vector<float> arm((size_t)n), gap((size_t)n);
    for (int i = 0; i < n; i++)
        arm[(size_t)i] = (float)(Vec3{pl.xyz[(size_t)i * 3], pl.xyz[(size_t)i * 3 + 1], pl.xyz[(size_t)i * 3 + 2]} - pl.centre).norm();
    pl.radius = middle(arm, 0.9);
    pl.tree.build(pl.xyz.data(), 0, (uint32_t)n);
    pl.normal.assign(pl.xyz.size(), 0.0f);
    std::vector<Nearest> best((size_t)n, Nearest(10, (float)(0.25 * pl.depth * pl.depth)));
    bacpu::Pool::get().run(tasks, [&](int task, int) {
        for (int i = task * grain; i < std::min(n, (task + 1) * grain); i++) {
            Nearest& b = best[(size_t)i];
            pl.tree.nearest(&pl.xyz[(size_t)i * 3], b, [](uint32_t) { return true; });
            gap[(size_t)i] = std::sqrt(b.count == 10 ? b.d2[9] : b.bound);
        }
    });
    pl.grain = std::max(1e-3, middle(gap, 0.5));
    // A plane through ten neighbours, where they are as near as the others' are.
    const float reach2 = (float)(9.0 * pl.grain * pl.grain);
    bacpu::Pool::get().run(tasks, [&](int task, int) {
        for (int i = task * grain; i < std::min(n, (task + 1) * grain); i++) {
            Nearest& b = best[(size_t)i];
            while (b.count && b.d2[b.count - 1] > reach2) b.count--;
            if (b.count < 6) continue;
            double m[3] = {0, 0, 0}, S[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0}, w[3], V[9];
            for (int k = 0; k < b.count; k++)
                for (int c = 0; c < 3; c++) m[c] += pl.xyz[(size_t)b.id[k] * 3 + c];
            for (double& v : m) v /= b.count;
            for (int k = 0; k < b.count; k++) {
                double d[3];
                for (int c = 0; c < 3; c++) d[c] = pl.xyz[(size_t)b.id[k] * 3 + c] - m[c];
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 3; c++) S[r * 3 + c] += d[r] * d[c];
            }
            jacobiEigenSymmetric(S, 3, w, V);
            int o[3] = {0, 1, 2};
            std::sort(o, o + 3, [&](int x, int y) { return w[x] < w[y]; });
            if (w[o[0]] > 0.05 * w[o[1]]) continue;
            for (int c = 0; c < 3; c++) pl.normal[(size_t)i * 3 + c] = (float)V[c * 3 + o[0]];
        }
    });
    return out;
}

Registration registerPlaces(const Place& a, const Place& b, const Guess& g, const std::atomic<bool>* cancel) {
    Registration out;
    out.centre = b.centre;
    const int nb = (int)(b.xyz.size() / 3);
    const int stride = std::max(1, nb / 6000), n = nb / stride, grain = 256;
    if (n < 400 || a.xyz.size() < 1200) return out;
    // A settled fit pairs points this near: past the clouds' own spacing, within a cell.
    const double grip = std::min(cellOf(a, b), 3.0 * std::max(a.grain, b.grain));
    const double knee = std::max(0.05, 1.5 * g.fit);
    struct Sum {
        double H[36] = {}, g[6] = {}, sse = 0;
        int pairs = 0, on = 0;   // `on` a surface, to within what the sweeps' own fit leaves
    };
    struct Fit {
        bool ok = false;
        Mat3 R = mat3Identity();
        Vec3 t{0, 0, 0};
        Sum sum;
    };
    // Planes of `a` under points of `b`, from a start; the reach closes in as it
    // settles. `thin`: by one point in so many, to tell several places apart.
    auto settle = [&](Mat3 R, Vec3 t, double r, int thin = 1) {
        const int m = n / thin, tasks = (m + grain - 1) / grain;
        Fit f;
        for (int it = 0; it < 40; it++) {
            if (cancel && cancel->load()) return f;
            std::vector<Sum> part((size_t)tasks);
            bacpu::Pool::get().run(tasks, [&](int task, int) {
                Sum& s = part[(size_t)task];
                for (int i = task * grain; i < std::min(m, (task + 1) * grain); i++) {
                    const float* x = &b.xyz[(size_t)i * thin * stride * 3];
                    const Vec3 arm = mul(R, Vec3{x[0], x[1], x[2]} - out.centre);
                    const Vec3 y = arm + out.centre + t;
                    const float q[3] = {(float)y.x, (float)y.y, (float)y.z};
                    Nearest best(1, (float)(r * r));
                    a.tree.nearest(q, best, [](uint32_t) { return true; });
                    if (!best.count) continue;
                    const float* nf = &a.normal[(size_t)best.id[0] * 3];
                    const Vec3 nrm{nf[0], nf[1], nf[2]};
                    if (nrm.dot(nrm) < 0.5) continue;
                    const float* af = &a.xyz[(size_t)best.id[0] * 3];
                    const double e = nrm.dot(y - Vec3{af[0], af[1], af[2]});
                    const double w = std::fabs(e) <= knee ? 1.0 : knee / std::fabs(e);
                    const Vec3 lever = arm.cross(nrm);
                    const double J[6] = {lever.x, lever.y, lever.z, nrm.x, nrm.y, nrm.z};
                    for (int u = 0; u < 6; u++) {
                        s.g[u] += w * J[u] * e;
                        for (int v = 0; v < 6; v++) s.H[u * 6 + v] += w * J[u] * J[v];
                    }
                    s.sse += std::min(e * e, 9.0 * knee * knee);
                    s.pairs++;
                    s.on += std::fabs(e) <= knee ? 1 : 0;
                }
            });
            f.sum = Sum();
            for (const Sum& s : part) {
                for (int u = 0; u < 36; u++) f.sum.H[u] += s.H[u];
                for (int u = 0; u < 6; u++) f.sum.g[u] += s.g[u];
                f.sum.sse += s.sse;
                f.sum.pairs += s.pairs;
                f.sum.on += s.on;
            }
            if (f.sum.pairs * thin < 200) return f;
            double L[36], d[6];
            for (int u = 0; u < 36; u++) L[u] = f.sum.H[u];
            for (int u = 0; u < 6; u++) {
                L[u * 6 + u] += 1e-3 * f.sum.pairs * (u < 3 ? b.radius * b.radius * 0.01 : 1.0);
                d[u] = -f.sum.g[u];
            }
            if (!cholesky(6, L)) return f;
            cholSolve(6, L, d);
            const Vec3 dr{d[0], d[1], d[2]}, dt{d[3], d[4], d[5]};
            R = mul(so3Exp(dr), R);
            t = t + dt;
            if (dr.norm() * b.radius < 1e-3 * grip && dt.norm() < 5e-4 * grip && r <= grip) break;
            r = std::max(grip, 0.8 * r);
        }
        f.R = R;
        f.t = t;
        f.ok = true;
        return f;
    };
    // What a settled fit is worth; `ok` with why not otherwise. `line`, when
    // the search could not tell where on it the place lies; `most`, its rms.
    auto judge = [&](const Fit& fit, const Vec3& line, double most) {
        Registration reg = out;
        reg.why = "nothing under it";
        if (!fit.ok) return reg;
        const Sum& all = fit.sum;
        reg.R = fit.R;
        reg.shift = fit.t;
        reg.rms = std::sqrt(all.sse / all.pairs);
        reg.overlap = (double)all.pairs / n;
        reg.why = "little shared, or loose";
        if (all.pairs < 300 || reg.overlap < 0.15 * g.core || reg.rms > most) return reg;
        const double hxx = all.H[21] / all.pairs, hxy = all.H[22] / all.pairs, hyy = all.H[28] / all.pairs;
        const double mean = 0.5 * (hxx + hyy), gap = std::sqrt(0.25 * (hxx - hyy) * (hxx - hyy) + hxy * hxy);
        const double tilt = 0.5 * std::atan2(2 * hxy, hxx - hyy) + 1.5707963267948966;
        reg.weak = {std::cos(tilt), std::sin(tilt), 0};
        reg.partial = mean - gap < 0.04;
        if (!reg.partial && line.dot(line) > 0.5) {
            reg.partial = true;
            reg.weak = line;
        }
        // Hardly a wall any way, as from the air: what little there is, roofs and
        // slopes, holds it if it comes back to one place from every side.
        const bool flat = reg.partial && mean + gap < 0.15 && line.dot(line) < 0.5;
        if (flat) reg.partial = false;
        reg.why = "no walls";
        if (reg.partial && (mean + gap < 0.15 || reg.overlap < 0.3 * g.core)) return reg;
        // Started off to either side along the weakest way, it must settle in the
        // same place: where the walls repeat, it does not.
        reg.why = "settles elsewhere from another start";
        const double same = std::max(0.25 * grip, 1.5 * g.fit), back = flat ? std::max(0.05 * grip, 1.5 * g.fit) : same;
        const Vec3 sideways{-reg.weak.y, reg.weak.x, 0};
        for (int k = 0; k < (flat ? 4 : 2); k++) {
            const Vec3 way = (k < 2 ? reg.weak : sideways) * (k % 2 ? 1.25 * grip : -1.25 * grip);
            const Fit other = settle(fit.R, fit.t + way, 2.5 * grip);
            const Vec3 off = reg.across(other.t - fit.t);
            if (!other.ok || so3Log(mul(other.R, transpose(fit.R))).norm() * b.radius > same || off.norm() > back) return reg;
        }
        // What the planes pin down, no surer than the sweeps' own fit.
        const double sigma = std::max(reg.rms, 0.7 * g.fit), floor_turn = 0.7 * g.fit / b.radius;
        Block6 M, C;
        for (size_t u = 0; u < 36; u++) M[u] = all.H[u] / (50.0 * sigma * sigma);
        for (size_t u = 0; u < 6; u++) M[u * 7] += u < 3 ? 1e-2 : 0.1 / (a.depth * a.depth);
        reg.why = "not solved";
        if (!spdInverse(6, M.data(), C.data())) return reg;
        for (size_t u = 0; u < 6; u++) C[u * 7] += u < 3 ? floor_turn * floor_turn : 0.49 * g.fit * g.fit;
        if (!spdInverse(6, C.data(), reg.info.data())) return reg;
        if (reg.partial) {
            const double w[6] = {0, 0, 0, reg.weak.x, reg.weak.y, 0};
            double Iw[6], wIw = 0;
            for (int u = 0; u < 6; u++) {
                Iw[u] = 0;
                for (int v = 0; v < 6; v++) Iw[u] += reg.info[(size_t)(u * 6 + v)] * w[v];
                wIw += w[u] * Iw[u];
            }
            for (int u = 0; u < 6; u++)
                for (int v = 0; v < 6; v++)
                    reg.info[(size_t)(u * 6 + v)] += -Iw[u] * w[v] - w[u] * Iw[v] + w[u] * w[v] * wIw;
        }
        // Further out than the track can be: somewhere that only looks alike.
        reg.why = "further than the track can be out";
        const Vec3 off = reg.across(fit.t - g.shift), turned = so3Log(mul(fit.R, transpose(g.R)));
        double S[9], Si[9];
        for (int u = 0; u < 3; u++)
            for (int v = 0; v < 3; v++)
                S[u * 3 + v] = g.unsure[(size_t)((u + 3) * 6 + v + 3)] + (u == v ? same * same / 9.0 : 0.0) +
                               (reg.partial ? 1e6 * (&reg.weak.x)[u] * (&reg.weak.x)[v] : 0.0);
        if (!spdInverse(3, S, Si)) return reg;
        double m2 = 0, sigmas = 0;
        for (int u = 0; u < 3; u++) {
            for (int v = 0; v < 3; v++) m2 += (&off.x)[u] * Si[u * 3 + v] * (&off.x)[v];
            const double s2 = g.unsure[(size_t)(u * 7)] + floor_turn * floor_turn + 1e-6;
            sigmas = std::max(sigmas, std::fabs((&turned.x)[u]) / std::sqrt(s2));
        }
        if (m2 > g.sigmas * g.sigmas || sigmas > g.sigmas) return reg;
        reg.ok = true;
        reg.why = "";
        return reg;
    };
    // As the track has them first: what it had right is not looked for elsewhere.
    const double reach = g.sigmas * std::sqrt(std::max(g.unsure[21], g.unsure[28]));
    const double rise = g.level ? heightOver(a, b, g.shift.z, g.sigmas * std::sqrt(g.unsure[35])) : g.shift.z;
    const Vec3 start{g.shift.x, g.shift.y, rise};
    const double wide = 3.0 * grip;
    const Fit first = settle(g.R, start, wide);
    const Registration here = judge(first, Vec3{0, 0, 0}, std::max(0.05, 2.0 * g.fit));
    const bool all_seen = reach <= wide && g.sigmas * std::sqrt(g.unsure[14]) * b.radius <= wide;
    if ((cancel && cancel->load()) || (here.ok && !here.partial && here.overlap >= 0.4) || all_seen || !g.level) return here;
    // Further out than the planes can pull it in from, the place is looked for:
    // each it may be is fitted, and the best of the fits has to stand alone.
    const int thin = std::max(1, n / 1500);
    double cell = 0;
    std::vector<Fit> fits;
    for (const Spot& spot : coarsePlaces(a, b, g, start, cell)) {
        fits.push_back(settle(mul(aboutUp(spot.yaw), g.R), start + spot.shift, std::max(wide, 2.0 * cell), thin));
        if (!fits.back().ok) fits.pop_back();
    }
    std::sort(fits.begin(), fits.end(), [](const Fit& x, const Fit& y) { return x.sum.on > y.sum.on; });
    // Where the track has it, when that explains about as much as any other.
    const bool stays = first.ok && (fits.empty() || first.sum.on * 1.2 > fits[0].sum.on * thin);
    if (stays && here.ok) return here;
    if (fits.empty()) return here;
    const Fit best = stays ? first : settle(fits[0].R, fits[0].t, 2.0 * grip);
    if (!best.ok) return here;
    int rivals = 0;
    bool lined = true;
    Vec3 line{0, 0, 0};
    for (const Fit& other : fits) {
        if (other.sum.on * thin * 1.2 <= best.sum.on) break;
        const Vec3 off = other.t - best.t;
        const double apart = std::hypot(off.x, off.y);
        if (apart < 2.0 * grip) continue;
        rivals++;
        // Others as good are fine on one line through it, along walls all one way.
        const Vec3 way{off.x / apart, off.y / apart, 0};
        if (line.dot(line) < 0.5) line = way;
        else if (std::fabs(way.x * line.y - way.y * line.x) * apart > 2.0 * grip) lined = false;
    }
    // Found far from where the track has it, it has to fit as the sweeps do.
    Registration there = out;
    there.why = "as good somewhere else";
    if (lined) there = judge(best, line, std::max(0.04, 1.5 * g.fit));
    if (spirula::env("LIDAR_LOOP_LOG"))
        std::fprintf(stderr, "  rise %+.2f; here %.0f%% %.3f m (%s); there %.0f%% %.3f m (%s)%s, %d as good, shift %+.2f %+.2f %+.2f, "
                     "turn %+.2f deg, weak %+.2f %+.2f\n", rise - g.shift.z, 100 * here.overlap, here.rms, here.why,
                     100 * there.overlap, there.rms, there.why, there.partial ? " one way" : "", rivals,
                     there.shift.x - g.shift.x, there.shift.y - g.shift.y, there.shift.z - g.shift.z,
                     so3Log(mul(there.R, transpose(g.R))).z * 57.29578, there.weak.x, there.weak.y);
    return there;
}

}  // namespace sfm::lidar
