#include "sfm/lidar/Loops.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>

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

// One submap as its keyframes left it, in the world the track has them in.
struct Place {
    std::vector<float> xyz, normal;   // a zero normal where the neighbours make no plane
    std::vector<Vec3> stood;          // where its keyframes stood
    KdTree tree;
    Vec3 centre{0, 0, 0};
};

std::shared_ptr<Place> buildPlace(const Track& track, const std::vector<Keyframe>& keys, size_t k0, size_t k1) {
    auto out = std::make_shared<Place>();
    Place& pl = *out;
    for (size_t k = k0; k < k1; k++) {
        const SweepState& s = track.sweeps[keys[k].sweep];
        pl.stood.push_back(s.p);
        for (size_t i = 0; i + 2 < keys[k].xyz.size(); i += 3) {
            const Vec3 x = mul(s.R, Vec3{keys[k].xyz[i], keys[k].xyz[i + 1], keys[k].xyz[i + 2]}) + s.p;
            for (double v : {x.x, x.y, x.z}) pl.xyz.push_back((float)v);
            pl.centre = pl.centre + x;
        }
    }
    const int n = (int)(pl.xyz.size() / 3), grain = 1024;
    if (n == 0) return out;
    pl.centre = pl.centre * (1.0 / n);
    pl.tree.build(pl.xyz.data(), 0, (uint32_t)n);
    pl.normal.assign(pl.xyz.size(), 0.0f);
    bacpu::Pool::get().run((n + grain - 1) / grain, [&](int task, int) {
        for (int i = task * grain; i < std::min(n, (task + 1) * grain); i++) {
            Nearest best(10, 0.6f * 0.6f);
            pl.tree.nearest(&pl.xyz[(size_t)i * 3], best, [](uint32_t) { return true; });
            if (best.count < 6) continue;
            double m[3] = {0, 0, 0}, S[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0}, w[3], V[9];
            for (int k = 0; k < best.count; k++)
                for (int c = 0; c < 3; c++) m[c] += pl.xyz[(size_t)best.id[k] * 3 + c];
            for (double& v : m) v /= best.count;
            for (int k = 0; k < best.count; k++) {
                double d[3];
                for (int c = 0; c < 3; c++) d[c] = pl.xyz[(size_t)best.id[k] * 3 + c] - m[c];
                for (int a = 0; a < 3; a++)
                    for (int b = 0; b < 3; b++) S[a * 3 + b] += d[a] * d[b];
            }
            jacobiEigenSymmetric(S, 3, w, V);
            int o[3] = {0, 1, 2};
            std::sort(o, o + 3, [&](int a, int b) { return w[a] < w[b]; });
            if (w[o[0]] > 0.05 * w[o[1]]) continue;
            for (int c = 0; c < 3; c++) pl.normal[(size_t)i * 3 + c] = (float)V[c * 3 + o[0]];
        }
    });
    return out;
}

// `b` turned by `R` about `centre` and then shifted lies on `a`.
struct Registration {
    bool ok = false;
    Mat3 R = mat3Identity();
    Vec3 shift{0, 0, 0}, centre{0, 0, 0};
    double info[36] = {};        // of (turn, shift)
    double rms = 0, overlap = 0;
    const char* why = "few points";   // it is not ok
};

// Where `b` best lies over `a` seen from above, by their upright surfaces
// alone: every turn within a few degrees and every shift within `reach`,
// a fifth of a metre apart. False when no place stands out.
bool coarsePlace(const Place& a, const Place& b, double reach, double& yaw, Vec3& shift) {
    constexpr double kCell = 0.2, kTurn = 0.013, kTurns = 4;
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
    if (hi[0] < lo[0]) return false;
    const int w = (int)((hi[0] - lo[0]) / kCell) + 3, h = (int)((hi[1] - lo[1]) / kCell) + 3;
    if ((int64_t)w * h > (int64_t)1 << 24) return false;
    std::vector<uint8_t> seen((size_t)w * h, 0);
    for (size_t i = 0; i < a.xyz.size() / 3; i++) {
        if (!upright(a, i)) continue;
        const int x = (int)((a.xyz[i * 3] - lo[0]) / kCell) + 1, y = (int)((a.xyz[i * 3 + 1] - lo[1]) / kCell) + 1;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) seen[(size_t)(y + dy) * w + (x + dx)] = 1;
    }
    std::vector<double> bx, by;
    for (size_t i = 0; i < b.xyz.size() / 3; i++)
        if (upright(b, i)) {
            bx.push_back(b.xyz[i * 3] - b.centre.x);
            by.push_back(b.xyz[i * 3 + 1] - b.centre.y);
        }
    const size_t stride = std::max<size_t>(1, bx.size() / 3000), nb = bx.size() / stride;
    if (nb < 300) return false;
    const int span = (int)std::ceil(reach / kCell), side = 2 * span + 1, turns = 2 * (int)kTurns + 1;
    std::vector<int> score((size_t)turns * side * side, 0);
    bacpu::Pool::get().run(turns, [&](int k, int) {
        const double ang = (k - kTurns) * kTurn, c = std::cos(ang), sn = std::sin(ang);
        int* out = &score[(size_t)k * side * side];
        for (size_t i = 0; i < nb; i++) {
            const double x = c * bx[i * stride] - sn * by[i * stride] + b.centre.x;
            const double y = sn * bx[i * stride] + c * by[i * stride] + b.centre.y;
            const int cx = (int)std::floor((x - lo[0]) / kCell) + 1, cy = (int)std::floor((y - lo[1]) / kCell) + 1;
            for (int j = -span; j <= span; j++) {
                const int yy = cy + j;
                if (yy < 0 || yy >= h) continue;
                const uint8_t* row = &seen[(size_t)yy * w];
                int* line = out + (size_t)(j + span) * side + span;
                for (int m = std::max(-span, -cx); m <= std::min(span, w - 1 - cx); m++) line[m] += row[cx + m];
            }
        }
    });
    size_t best = 0;
    for (size_t i = 1; i < score.size(); i++)
        if (score[i] > score[best]) best = i;
    const int bk = (int)(best / ((size_t)side * side)), bj = (int)(best / side % side), bm = (int)(best % side);
    // The best that is not the same place again, a metre or more off.
    int next = 0;
    for (size_t i = 0; i < score.size(); i++) {
        const int j = (int)(i / side % side) - bj, m = (int)(i % side) - bm;
        if (j * j + m * m >= 25) next = std::max(next, score[i]);
    }
    if (score[best] < 0.3 * nb || score[best] < 1.2 * next) return false;
    yaw = (bk - kTurns) * kTurn;
    shift = {(bm - span) * kCell, (bj - span) * kCell, 0};
    return true;
}

// `loose` is the sweeps' own fit to the map: a registration is no tighter.
Registration registerPlaces(const Place& a, const Place& b, double reach, double loose, const LoopOptions& opt) {
    Registration out;
    out.centre = b.centre;
    const int nb = (int)(b.xyz.size() / 3);
    const int stride = std::max(1, nb / 6000), n = nb / stride, grain = 256;
    if (n < 400 || a.xyz.size() < 1200) return out;
    const int tasks = (n + grain - 1) / grain;
    struct Sum {
        double H[36] = {}, g[6] = {}, sse = 0;
        int pairs = 0;
    };
    struct Fit {
        bool ok = false;
        Mat3 R = mat3Identity();
        Vec3 t{0, 0, 0};
        Sum sum;
    };
    // Planes of `a` under points of `b`, from a start; the reach closes in as it settles.
    auto settle = [&](Mat3 R, Vec3 t, double r) {
        Fit f;
        for (int it = 0; it < 40; it++) {
            std::vector<Sum> part((size_t)tasks);
            bacpu::Pool::get().run(tasks, [&](int task, int) {
                Sum& s = part[(size_t)task];
                for (int i = task * grain; i < std::min(n, (task + 1) * grain); i++) {
                    const float* x = &b.xyz[(size_t)i * stride * 3];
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
                    const double w = std::fabs(e) <= 0.05 ? 1.0 : 0.05 / std::fabs(e);
                    const Vec3 lever = arm.cross(nrm);
                    const double J[6] = {lever.x, lever.y, lever.z, nrm.x, nrm.y, nrm.z};
                    for (int u = 0; u < 6; u++) {
                        s.g[u] += w * J[u] * e;
                        for (int v = 0; v < 6; v++) s.H[u * 6 + v] += w * J[u] * J[v];
                    }
                    s.sse += e * e;
                    s.pairs++;
                }
            });
            f.sum = Sum();
            for (const Sum& s : part) {
                for (int u = 0; u < 36; u++) f.sum.H[u] += s.H[u];
                for (int u = 0; u < 6; u++) f.sum.g[u] += s.g[u];
                f.sum.sse += s.sse;
                f.sum.pairs += s.pairs;
            }
            if (f.sum.pairs < 200) return f;
            double L[36], d[6];
            for (int u = 0; u < 36; u++) L[u] = f.sum.H[u];
            for (int u = 0; u < 6; u++) {
                L[u * 6 + u] += 1e-3 * f.sum.pairs;
                d[u] = -f.sum.g[u];
            }
            if (!cholesky(6, L)) return f;
            cholSolve(6, L, d);
            R = mul(so3Exp(Vec3{d[0], d[1], d[2]}), R);
            t = t + Vec3{d[3], d[4], d[5]};
            const bool still = Vec3{d[0], d[1], d[2]}.norm() < 1e-5 && Vec3{d[3], d[4], d[5]}.norm() < 1e-4;
            if (still && r <= 0.2) break;
            r = std::max(0.2, 0.8 * r);
        }
        f.R = R;
        f.t = t;
        f.ok = true;
        return f;
    };
    // Further out than the planes can pull it in from, the place is looked for first.
    double yaw0 = 0, gate = std::max(0.4, reach);
    Vec3 t0{0, 0, 0};
    if (reach > 0.6) {
        out.why = "no one place stands out";
        if (!coarsePlace(a, b, reach, yaw0, t0)) return out;
        gate = 0.6;
    }
    const Fit fit = settle(aboutUp(yaw0), t0, gate);
    out.why = "nothing under it";
    if (!fit.ok) return out;
    const Sum& all = fit.sum;
    out.R = fit.R;
    out.shift = fit.t;
    out.rms = std::sqrt(all.sse / all.pairs);
    out.overlap = (double)all.pairs / n;
    out.why = "little shared, or loose";
    if (all.pairs < 300 || out.overlap < 0.15 || out.rms > std::max(0.05, 2.0 * loose)) return out;
    out.why = "walls all one way";
    // Walls all one way (a corridor) say nothing of where along them: no loop.
    const double hxx = all.H[21] / all.pairs, hxy = all.H[22] / all.pairs, hyy = all.H[28] / all.pairs;
    const double mean = 0.5 * (hxx + hyy), gap = std::sqrt(0.25 * (hxx - hyy) * (hxx - hyy) + hxy * hxy);
    if (mean - gap < 0.04) return out;
    // Started off to either side along the weakest way, it must settle in the
    // same place: where the walls repeat, it does not.
    const double tilt = 0.5 * std::atan2(2 * hxy, hxx - hyy) + 1.5707963267948966;
    const Vec3 weak{std::cos(tilt), std::sin(tilt), 0};
    out.why = "settles elsewhere from another start";
    for (double side : {-1.0, 1.0}) {
        const Fit other = settle(fit.R, fit.t + weak * (side * 0.25), 0.5);
        if (!other.ok || so3Log(mul(other.R, transpose(fit.R))).norm() > 0.003 || (other.t - fit.t).norm() > 0.05)
            return out;
    }
    // What the planes pin down, no surer than the floors.
    const double sigma = std::max(out.rms, 0.02);
    double M[36], C[36];
    for (int u = 0; u < 36; u++) M[u] = all.H[u] / (50.0 * sigma * sigma);
    for (int u = 0; u < 6; u++) M[u * 6 + u] += 1e-2;
    if (!spdInverse(6, M, C)) return out;
    for (int u = 0; u < 3; u++) C[u * 6 + u] += opt.sigma_turn * opt.sigma_turn;
    for (int u = 3; u < 6; u++) C[u * 6 + u] += opt.sigma_shift * opt.sigma_shift;
    if (!spdInverse(6, C, out.info)) return out;
    out.ok = true;
    out.why = "";
    return out;
}

struct Edge {
    int a = 0, b = 0;
    Registration reg;
};

// Each submap's turn and shift (about and of its own first pose), so that
// neighbours agree where they meet and loops where they were registered.
// `level`: the tracks' up is the IMU's, and a submap's tilt stays near it.
bool solveGraph(const std::vector<Vec3>& at, const std::vector<double>& length, const std::vector<Edge>& edges,
                bool level, std::vector<Vec3>& turn, std::vector<Vec3>& shift) {
    constexpr int K = 6;
    const int n = (int)at.size(), N = K * n;
    turn.assign((size_t)n, Vec3{0, 0, 0});
    shift.assign((size_t)n, Vec3{0, 0, 0});
    std::vector<double> H, g;
    for (int it = 0; it < 8; it++) {
        H.assign((size_t)N * N, 0.0);
        g.assign((size_t)N, 0.0);
        // r (turn, shift) with Jacobians Ja, Jb over nodes a, b, weighted by W.
        auto add = [&](int a, int b, const double* r, const double* Ja, const double* Jb, const double* W) {
            const double* J[2] = {Ja, Jb};
            const int node[2] = {a, b};
            double WJ[2][K * K], Wr[K];
            for (int u = 0; u < K; u++) {
                Wr[u] = 0;
                for (int v = 0; v < K; v++) Wr[u] += W[u * K + v] * r[v];
            }
            for (int k = 0; k < 2; k++)
                for (int u = 0; u < K; u++)
                    for (int v = 0; v < K; v++) {
                        double s = 0;
                        for (int m = 0; m < K; m++) s += W[u * K + m] * J[k][m * K + v];
                        WJ[k][u * K + v] = s;
                    }
            for (int k = 0; k < 2; k++)
                for (int u = 0; u < K; u++) {
                    double s = 0;
                    for (int m = 0; m < K; m++) s += J[k][m * K + u] * Wr[m];
                    g[(size_t)node[k] * K + u] += s;
                    for (int l = 0; l < 2; l++)
                        for (int v = 0; v < K; v++) {
                            double h = 0;
                            for (int m = 0; m < K; m++) h += J[k][m * K + u] * WJ[l][m * K + v];
                            H[((size_t)node[k] * K + u) * N + (size_t)node[l] * K + v] += h;
                        }
                }
        };
        // d(turn, where a lever ends) / d(the node's turn and shift), signed.
        auto jacobian = [](double sign, const Vec3& l, double* J) {
            for (int u = 0; u < K * K; u++) J[u] = 0;
            for (int u = 0; u < K; u++) J[u * K + u] = sign;
            const double cross[9] = {0, l.z, -l.y, -l.z, 0, l.x, l.y, -l.x, 0};
            for (int u = 0; u < 3; u++)
                for (int v = 0; v < 3; v++) J[(3 + u) * K + v] = sign * cross[u * 3 + v];
        };
        auto residual = [](const Vec3& dr, const Vec3& dt, double* r) {
            r[0] = dr.x; r[1] = dr.y; r[2] = dr.z;
            r[3] = dt.x; r[4] = dt.y; r[5] = dt.z;
        };
        for (int s = 0; s + 1 < n; s++) {
            // Where s+1 begins, both must put the same.
            const Vec3 lever = mul(so3Exp(turn[(size_t)s]), at[(size_t)s + 1] - at[(size_t)s]);
            double r[K], W[K * K] = {}, Ja[K * K], Jb[K * K];
            residual(turn[(size_t)s] - turn[(size_t)s + 1],
                     lever + at[(size_t)s] + shift[(size_t)s] - at[(size_t)s + 1] - shift[(size_t)s + 1], r);
            const double st = 0.01 + 0.005 * length[(size_t)s], sy = 0.001 + 0.0005 * length[(size_t)s];
            for (int u = 0; u < 3; u++) W[u * K + u] = 1.0 / (sy * sy);
            for (int u = 3; u < K; u++) W[u * K + u] = 1.0 / (st * st);
            jacobian(1.0, lever, Ja);
            jacobian(-1.0, Vec3{0, 0, 0}, Jb);
            add(s, s + 1, r, Ja, Jb, W);
        }
        for (const Edge& e : edges) {
            const Vec3 la = mul(so3Exp(turn[(size_t)e.a]), e.reg.centre + e.reg.shift - at[(size_t)e.a]);
            const Vec3 lb = mul(so3Exp(turn[(size_t)e.b]), e.reg.centre - at[(size_t)e.b]);
            double r[K], W[K * K], Ja[K * K], Jb[K * K];
            residual(turn[(size_t)e.b] - turn[(size_t)e.a] - so3Log(e.reg.R),
                     (lb + at[(size_t)e.b] + shift[(size_t)e.b]) - (la + at[(size_t)e.a] + shift[(size_t)e.a]), r);
            // A registration the others contradict counts for little.
            double m2 = 0;
            for (int u = 0; u < K; u++)
                for (int v = 0; v < K; v++) m2 += r[u] * e.reg.info[u * K + v] * r[v];
            const double w = it == 0 ? 1.0 : 1.0 / (1.0 + m2 / 36.0);
            for (int u = 0; u < K * K; u++) W[u] = w * e.reg.info[u];
            jacobian(-1.0, la, Ja);
            jacobian(1.0, lb, Jb);
            add(e.a, e.b, r, Ja, Jb, W);
        }
        // The IMU saw which way is down all along: a submap tilts little.
        const double tilt = level ? 1.0 / (0.003 * 0.003) : 0.0;
        for (int s = 0; s < n; s++) {
            const double th[2] = {turn[(size_t)s].x, turn[(size_t)s].y};
            for (int u = 0; u < 2; u++) {
                H[((size_t)s * K + u) * N + (size_t)s * K + u] += tilt;
                g[(size_t)s * K + u] += tilt * th[u];
            }
        }
        // The first submap stays where it is.
        for (int u = 0; u < K; u++) H[(size_t)u * N + u] += 1e12;
        for (int u = 0; u < N; u++) {
            H[(size_t)u * N + u] += 1e-9;
            g[(size_t)u] = -g[(size_t)u];
        }
        if (!cholesky(N, H.data())) return false;
        cholSolve(N, H.data(), g.data());
        double step = 0;
        for (int s = 0; s < n; s++) {
            const double* d = &g[(size_t)s * K];
            turn[(size_t)s] = turn[(size_t)s] + Vec3{d[0], d[1], d[2]};
            shift[(size_t)s] = shift[(size_t)s] + Vec3{d[3], d[4], d[5]};
            for (int u = 0; u < K; u++) step = std::max(step, std::fabs(d[u]));
        }
        if (it >= 2 && step < 1e-5) break;
    }
    return true;
}

}  // namespace

LoopStats closeLoops(Track& track, const std::vector<OdometryMap::Submap>& submaps,
                     const std::vector<Keyframe>& keys, const LoopOptions& opt) {
    LoopStats st;
    const int n = (int)submaps.size();
    if (n < 3 || keys.empty()) return st;
    // Without an IMU nothing says which way is up, and a place is looked for
    // only as far as its planes alone can pull it in from.
    const bool level = track.upright;
    auto cancelled = [&] { return opt.cancel && opt.cancel->load(); };

    // Each submap's keyframes, and where they stood.
    std::vector<size_t> key0((size_t)n + 1, keys.size());
    for (size_t k = keys.size(); k-- > 0;) key0[(size_t)track.sweeps[keys[k].sweep].submap] = k;
    for (int s = n - 1; s >= 0; s--) key0[(size_t)s] = std::min(key0[(size_t)s], key0[(size_t)s + 1]);
    std::vector<Vec3> at((size_t)n);
    std::vector<double> length((size_t)n, 0.0);
    for (int s = 0; s < n; s++) {
        at[(size_t)s] = track.sweeps[submaps[(size_t)s].first_sweep].p;
        const double end = s + 1 < n ? submaps[(size_t)s + 1].path : track.sweeps.back().path;
        length[(size_t)s] = std::max(0.0, end - submaps[(size_t)s].path);
    }
    std::vector<float> fits;
    for (const SweepState& s : track.sweeps)
        if (s.tracked && s.matched > 0) fits.push_back(s.rms);
    if (!fits.empty()) std::nth_element(fits.begin(), fits.begin() + fits.size() / 2, fits.end());
    const double loose = fits.empty() ? 0.03 : fits[fits.size() / 2];
    std::map<int, std::shared_ptr<Place>> places;
    auto place = [&](int s) {
        auto it = places.find(s);
        if (it != places.end()) return it->second;
        if (places.size() > 48) places.erase(places.begin());
        return places[s] = buildPlace(track, keys, key0[(size_t)s], key0[(size_t)s + 1]);
    };

    std::vector<Edge> edges;
    for (int b = 2; b < n; b++) {
        if (cancelled()) return st;
        std::vector<std::pair<double, int>> cand;
        for (int a = 0; a + 1 < b; a++) {
            const double between = submaps[(size_t)b].path - submaps[(size_t)a + 1].path;
            if (between < opt.min_path) continue;
            double nearest = 1e30;
            for (size_t i = key0[(size_t)a]; i < key0[(size_t)a + 1]; i++)
                for (size_t j = key0[(size_t)b]; j < key0[(size_t)b + 1]; j++)
                    nearest = std::min(nearest, (track.sweeps[keys[i].sweep].p - track.sweeps[keys[j].sweep].p).norm());
            // Near enough for the two to have seen the same walls.
            if (nearest <= 4.0 + 1.0 + opt.drift * between) cand.push_back({nearest, a});
        }
        std::sort(cand.begin(), cand.end());
        std::vector<int> taken;
        for (const auto& [d, a] : cand) {
            if ((int)taken.size() >= opt.per_submap) break;
            if (std::any_of(taken.begin(), taken.end(), [&](int o) { return std::abs(o - a) <= 1; })) continue;
            taken.push_back(a);
            const double between = submaps[(size_t)b].path - submaps[(size_t)a + 1].path;
            const std::shared_ptr<Place> pa = place(a), pb = place(b);
            const double reach = level ? std::min(6.0, 0.4 + opt.drift * between) : 0.6;
            const Registration reg = registerPlaces(*pa, *pb, reach, loose, opt);
            const double turned = so3Log(reg.R).norm();
            st.tried++;
            // SS_LIDAR_LOOP_LOG=1: each registration tried, and why it was not taken.
            if (spirula::env("LIDAR_LOOP_LOG"))
                std::fprintf(stderr, "loop %d-%d: %.0f m between, %.1f m apart; shared %.0f%%, rms %.3f m, shift %.3f m, "
                             "turn %.3f deg%s%s\n", a, b, between, d, 100 * reg.overlap, reg.rms, reg.shift.norm(),
                             turned * 57.29578, reg.ok ? "" : "; not taken: ", reg.why);
            if (!reg.ok) continue;
            st.closed++;
            st.worst_shift = std::max(st.worst_shift, reg.shift.norm());
            st.worst_turn = std::max(st.worst_turn, turned);
            edges.push_back({a, b, reg});
        }
    }
    // Places that already agree to within the sweeps' own fit confirm the
    // track; moving it by what they differ would only add their noise to it.
    if (st.worst_shift < std::max(0.05, 1.5 * loose) && st.worst_turn < 0.006) return st;

    std::vector<Vec3> turn, shift;
    if (!solveGraph(at, length, edges, level, turn, shift)) return st;

    // Each sweep goes with its submap at the submap's start and with the next
    // one at its end, so what the graph could not reconcile is spread between.
    std::vector<Mat3> closed_R(track.sweeps.size());
    std::vector<Vec3> closed_p(track.sweeps.size());
    for (size_t k = 0; k < track.sweeps.size(); k++) {
        const SweepState& sw = track.sweeps[k];
        const size_t s = (size_t)std::min(n - 1, std::max(0, sw.submap));
        const size_t e = std::min(s + 1, (size_t)n - 1);
        const double t0 = track.sweeps[submaps[s].first_sweep].t1, t1 = track.sweeps[submaps[e].first_sweep].t1;
        const double w = t1 > t0 ? std::min(1.0, std::max(0.0, (sw.t1 - t0) / (t1 - t0))) : 0.0;
        const Vec3 pa = mul(so3Exp(turn[s]), sw.p - at[s]) + at[s] + shift[s];
        const Vec3 pb = mul(so3Exp(turn[e]), sw.p - at[e]) + at[e] + shift[e];
        closed_p[k] = pa + (pb - pa) * w;
        closed_R[k] = mul(so3Exp(turn[s] + (turn[e] - turn[s]) * w), sw.R);
        st.moved = std::max(st.moved, (closed_p[k] - sw.p).norm());
    }
    if (st.moved >= 0.01) {
        track.closed_R = std::move(closed_R);
        track.closed_p = std::move(closed_p);
    }
    return st;
}

}  // namespace sfm::lidar
