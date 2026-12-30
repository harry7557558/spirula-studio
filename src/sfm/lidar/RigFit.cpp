#include "sfm/lidar/RigFit.h"

#include <algorithm>
#include <cmath>

#include "sfm/core/Pose.h"

namespace sfm::lidar {

namespace {

constexpr double kDeg = 180.0 / 3.14159265358979323846;

struct View {
    double t;
    Mat3 R;      // camera in its group's frame
    Vec3 c;
    int g;
    Mat3 Rl;     // the LiDAR at t + lag
    Vec3 pl;
    bool has = false;
};

// The rotation maximising trace(R^T M): Wahba's problem.
Mat3 wahba(const Mat3& M) {
    const Svd3 s = svd3(M);
    Mat3 D = mat3Identity();
    D[8] = det3(mul(s.U, transpose(s.V))) < 0 ? -1.0 : 1.0;
    return mul(mul(s.U, D), transpose(s.V));
}

Mat3 outer(const Vec3& a, const Vec3& b) {
    return {a.x * b.x, a.x * b.y, a.x * b.z, a.y * b.x, a.y * b.y, a.y * b.z, a.z * b.x, a.z * b.y, a.z * b.z};
}

double quantile(std::vector<double> v, double q) {
    if (v.empty()) return 0;
    const size_t k = std::min(v.size() - 1, (size_t)(q * (double)v.size()));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)k, v.end());
    return v[k];
}

double median(std::vector<double> v) { return quantile(std::move(v), 0.5); }

// Views of a reconstruction that folded or broke agree with nothing: a view
// counts once its turn is within this of its group's, radians.
constexpr double kTurnGate = 0.087;

void place(const PoseAt& lidar, std::vector<View>& views, double lag) {
    for (View& v : views) v.has = lidar(v.t + lag, v.Rl, v.pl);
}

// Symmetric positive definite solve in place; false when it is not.
bool solveSpd(int n, std::vector<double>& A, std::vector<double>& b) {
    for (int j = 0; j < n; j++) {
        double d = A[(size_t)(j * n + j)];
        for (int k = 0; k < j; k++) d -= A[(size_t)(j * n + k)] * A[(size_t)(j * n + k)];
        if (!(d > 1e-14)) return false;
        d = std::sqrt(d);
        A[(size_t)(j * n + j)] = d;
        for (int i = j + 1; i < n; i++) {
            double s = A[(size_t)(i * n + j)];
            for (int k = 0; k < j; k++) s -= A[(size_t)(i * n + k)] * A[(size_t)(j * n + k)];
            A[(size_t)(i * n + j)] = s / d;
        }
    }
    for (int i = 0; i < n; i++) {
        double s = b[(size_t)i];
        for (int k = 0; k < i; k++) s -= A[(size_t)(i * n + k)] * b[(size_t)k];
        b[(size_t)i] = s / A[(size_t)(i * n + i)];
    }
    for (int i = n - 1; i >= 0; i--) {
        double s = b[(size_t)i];
        for (int k = i + 1; k < n; k++) s -= A[(size_t)(k * n + i)] * b[(size_t)k];
        b[(size_t)i] = s / A[(size_t)(i * n + i)];
    }
    return true;
}

// How unlike the two's turns are from view to view, at a lag: needs no
// rotation between them, so it finds the lag first.
double turnCost(const PoseAt& lidar, std::vector<View>& views, double lag, int& used) {
    place(lidar, views, lag);
    double sum = 0;
    used = 0;
    for (size_t i = 0; i + 1 < views.size(); i++) {
        const View& a = views[i];
        const View& b = views[i + 1];
        if (a.g != b.g || !a.has || !b.has || b.t - a.t > 2.5) continue;
        const double tc = so3Log(mul(transpose(a.R), b.R)).norm();
        const double tl = so3Log(mul(transpose(a.Rl), b.Rl)).norm();
        sum += std::min(0.1, std::fabs(tc - tl));
        used++;
    }
    return used ? sum / used : 1e9;
}

// The lowest of a cost sampled on a grid, refined between its samples.
double argminGrid(const std::vector<double>& x, const std::vector<double>& y) {
    size_t best = 0;
    for (size_t i = 1; i < y.size(); i++)
        if (y[i] < y[best]) best = i;
    if (best == 0 || best + 1 >= y.size()) return x[best];
    const double a = y[best - 1], b = y[best], c = y[best + 1];
    const double den = a - 2 * b + c;
    const double off = den > 1e-12 ? 0.5 * (a - c) / den : 0.0;
    return x[best] + off * (x[best + 1] - x[best]);
}

struct Solved {
    bool ok = false;
    Mat3 R = mat3Identity();
    Vec3 t;
    int arm_axes = 0;
    std::vector<RigGroup> groups;
    std::vector<double> turn_err, place_err;   // per view; < 0 where its group is not placed
    std::vector<char> agrees;                  // per view: one the places were solved from
    std::vector<char> rotated;                 // per group: its frame's rotation was found
    int turns = 0, turns_shared = 0;           // turns between nearby views, and those the two made alike
};

// With the views' LiDAR poses in place: the rotation by hand-eye, each
// group's frame, then offset, sizes and places in one linear solve.
Solved solve(const std::vector<View>& views, int n_groups, const RigOptions& opt) {
    Solved out;
    const size_t n = views.size();
    out.groups.assign((size_t)n_groups, RigGroup());
    out.turn_err.assign(n, -1.0);
    out.place_err.assign(n, -1.0);
    out.rotated.assign((size_t)n_groups, 0);

    // ---- rotation: a = R b for the two's turns between a pair of views ----
    struct Pair {
        Vec3 a, b;
        double w;
    };
    std::vector<Pair> turns, moves;
    for (size_t i = 0; i < n; i++) {
        if (!views[i].has) continue;
        for (size_t step : {1, 2, 3, 5, 8}) {
            const size_t j = i + step;
            if (j >= n || views[j].g != views[i].g || !views[j].has || views[j].t - views[i].t > 6.0) continue;
            const Vec3 b = so3Log(mul(transpose(views[i].R), views[j].R));
            const Vec3 a = so3Log(mul(transpose(views[i].Rl), views[j].Rl));
            const double nb = b.norm(), na = a.norm();
            if (std::fabs(na - nb) > 0.3 * std::max(na, nb) + 0.02) continue;
            if (nb > 0.03 && nb < 2.5) {
                turns.push_back({a, b, 1.0});
            } else if (nb <= 0.05) {
                // Hardly turning: the two move the same way, each in its own frame.
                const Vec3 dl = mul(transpose(views[i].Rl), views[j].pl - views[i].pl);
                const Vec3 dc = mul(transpose(views[i].R), views[j].c - views[i].c);
                if (dl.norm() > 0.2 && dc.norm() > 1e-9) moves.push_back({dl.normalized(), dc.normalized(), 1.0});
            }
        }
    }
    Mat3 spread{};
    double weight = 0;
    for (const Pair& p : turns) {
        const Vec3 u = p.a.normalized();
        const Mat3 o = outer(u, u);
        for (size_t k = 0; k < 9; k++) spread[k] += o[k];
        weight += 1;
    }
    double axes[3] = {0, 0, 0};
    if (weight > 0) {
        std::vector<double> M(spread.begin(), spread.end()), w, V;
        for (double& v : M) v /= weight;
        jacobiEigenSymmetric(M, 3, w, V);
        std::sort(w.begin(), w.end());
        axes[0] = w[2], axes[1] = w[1], axes[2] = w[0];
    }
    // Turning about one axis only says nothing of the rotation about it: the
    // way the two move does.
    const bool one_axis = turns.size() < 6 || axes[1] < 0.03;
    Mat3 R = opt.given ? opt.R : mat3Identity();
    if (turns.size() >= 6 && (!one_axis || moves.size() >= 6)) {
        double sigma_t = 0.05, sigma_m = 0.3;
        for (int it = 0; it < 8; it++) {
            Mat3 M{};
            std::vector<double> et, em;
            for (const Pair& p : turns) {
                const double e = (p.a - mul(R, p.b)).norm();
                const double w = it == 0 ? 1.0 : 1.0 / (1.0 + (e / sigma_t) * (e / sigma_t));
                const Mat3 o = outer(p.a, p.b);
                for (size_t k = 0; k < 9; k++) M[k] += w * o[k];
                et.push_back(e);
            }
            if (one_axis)
                for (const Pair& p : moves) {
                    const double e = (p.a - mul(R, p.b)).norm();
                    const double w = it == 0 ? 0.05 : 0.05 / (1.0 + (e / sigma_m) * (e / sigma_m));
                    const Mat3 o = outer(p.a, p.b);
                    for (size_t k = 0; k < 9; k++) M[k] += w * o[k];
                    em.push_back(e);
                }
            R = wahba(M);
            if (it > 0) {
                sigma_t = std::max(0.005, 2.0 * quantile(et, 0.25));
                if (!em.empty()) sigma_m = std::max(0.05, 2.0 * quantile(em, 0.25));
            }
        }
    } else if (!opt.given) {
        return out;
    }
    out.R = R;
    // Turns between views seconds apart do not carry a visual track's drift.
    for (size_t i = 0; i < n; i++) {
        if (!views[i].has) continue;
        for (size_t step : {1, 2, 3, 5, 8}) {
            const size_t j = i + step;
            if (j >= n || views[j].g != views[i].g || !views[j].has || views[j].t - views[i].t > 6.0) continue;
            const Vec3 b = so3Log(mul(transpose(views[i].R), views[j].R));
            const Vec3 a = so3Log(mul(transpose(views[i].Rl), views[j].Rl));
            const double most = std::max(a.norm(), b.norm());
            if (most < 0.05 || most > 2.5) continue;
            out.turns++;
            out.turns_shared += (a - mul(R, b)).norm() < 0.25 * most + 0.02 ? 1 : 0;
        }
    }

    // ---- each group's frame in the LiDAR's world: the best-supported view's ----
    const Vec3 arm_prior = opt.given ? opt.t : Vec3{0, 0, 0};
    std::vector<char> use(n, 0);
    for (int g = 0; g < n_groups; g++) {
        RigGroup& G = out.groups[(size_t)g];
        std::vector<size_t> own;
        std::vector<Mat3> votes;
        for (size_t i = 0; i < n; i++) {
            if (views[i].g != g || !views[i].has) continue;
            own.push_back(i);
            votes.push_back(mul(mul(views[i].Rl, R), transpose(views[i].R)));
        }
        G.views = (int)own.size();
        if (own.size() < 3) continue;
        auto off = [&](const Mat3& A, const Mat3& B) { return so3Log(mul(transpose(A), B)).norm(); };
        size_t best = 0;
        int most = 0;
        for (size_t c = 0; c < own.size(); c += std::max<size_t>(1, own.size() / 48)) {
            int agree = 0;
            for (const Mat3& v : votes) agree += off(votes[c], v) < kTurnGate ? 1 : 0;
            if (agree > most) {
                most = agree;
                best = c;
            }
        }
        Mat3 Rs = votes[best];
        for (int it = 0; it < 3; it++) {
            Mat3 sum{};
            for (const Mat3& v : votes)
                if (off(Rs, v) < kTurnGate)
                    for (size_t k = 0; k < 9; k++) sum[k] += v[k];
            Rs = wahba(sum);
        }
        G.R = Rs;
        out.rotated[(size_t)g] = most >= 3;
        std::vector<size_t> turned;
        for (size_t k = 0; k < own.size(); k++)
            if (off(Rs, votes[k]) < kTurnGate) turned.push_back(own[k]);
        if (turned.size() < 3) continue;

        // Size and place by the pair of views most others agree with.
        std::vector<Vec3> q, p;
        Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
        for (size_t i : turned) {
            q.push_back(mul(Rs, views[i].c));
            p.push_back(views[i].pl + mul(views[i].Rl, arm_prior));
            lo = {std::min(lo.x, p.back().x), std::min(lo.y, p.back().y), std::min(lo.z, p.back().z)};
            hi = {std::max(hi.x, p.back().x), std::max(hi.y, p.back().y), std::max(hi.z, p.back().z)};
        }
        // An offset nobody gave may be a few decimetres.
        const double tol = std::max(opt.given ? 0.05 : 0.2, 0.03 * (hi - lo).norm());
        uint32_t seed = 12345u + (uint32_t)g;
        auto next = [&]() {
            seed = seed * 1664525u + 1013904223u;
            return (size_t)(seed >> 8) % q.size();
        };
        int support = 0;
        double bs = 1;
        Vec3 bt;
        for (int trial = 0; trial < 300; trial++) {
            const size_t i = next(), j = next();
            const double dp = (p[j] - p[i]).norm(), dq = (q[j] - q[i]).norm();
            if (i == j || dp < 2.0 * tol || dq < 1e-9) continue;
            const double sc = dp / dq;
            const Vec3 T = (p[i] + p[j]) * 0.5 - (q[i] + q[j]) * (0.5 * sc);
            int agree = 0;
            for (size_t k = 0; k < q.size(); k++) agree += (q[k] * sc + T - p[k]).norm() < tol ? 1 : 0;
            if (agree > support) {
                support = agree;
                bs = sc;
                bt = T;
            }
        }
        if (support < 3) continue;
        G.placed = true;
        G.s = bs;
        G.t = bt;
        for (size_t k = 0; k < q.size(); k++)
            if ((q[k] * bs + bt - p[k]).norm() < tol) use[turned[k]] = 1;
    }

    // ---- offset, sizes and places: p_l + R_l t = s (R_s c) + T ----
    std::vector<int> col((size_t)n_groups, -1);
    int unknowns = 3;
    for (int g = 0; g < n_groups; g++)
        if (out.groups[(size_t)g].placed) {
            col[(size_t)g] = unknowns;
            unknowns += 4;
        }
    auto rate = [&]() {
        for (size_t i = 0; i < n; i++) {
            const View& v = views[i];
            if (!v.has || !out.rotated[(size_t)v.g]) continue;
            const RigGroup& G = out.groups[(size_t)v.g];
            out.turn_err[i] = so3Log(mul(transpose(mul(v.Rl, out.R)), mul(G.R, v.R))).norm();
            if (G.placed) out.place_err[i] = (mul(G.R, v.c) * G.s + G.t - mul(v.Rl, out.t) - v.pl).norm();
        }
        out.agrees.assign(use.begin(), use.end());
        out.ok = true;
    };
    if (unknowns == 3) {
        rate();
        return out;
    }
    Vec3 arm = arm_prior;
    std::vector<double> x((size_t)unknowns, 0.0);
    // Directions of the offset the rig's turning does not resolve, held at the prior.
    std::vector<Vec3> held;
    bool probed = false;
    double sigma = 0.05;
    for (int it = 0; it < 6; it++) {
        std::vector<double> A((size_t)unknowns * unknowns, 0.0), b((size_t)unknowns, 0.0);
        std::vector<double> errs;
        int count = 0;
        for (size_t vi = 0; vi < n; vi++) {
            const View& v = views[vi];
            if (!use[vi]) continue;
            count++;
            const RigGroup& G = out.groups[(size_t)v.g];
            const Vec3 q = mul(G.R, v.c);
            const int cg = col[(size_t)v.g];
            double w = 1.0;
            if (it > 0) {
                const Vec3 e = q * x[(size_t)cg] + Vec3{x[(size_t)cg + 1], x[(size_t)cg + 2], x[(size_t)cg + 3]} -
                               mul(v.Rl, arm) - v.pl;
                errs.push_back(e.norm());
                w = 1.0 / (1.0 + (e.norm() / sigma) * (e.norm() / sigma));
            }
            // Rows of J for the three coordinates: [-R_l | q | I], target p_l.
            for (int r = 0; r < 3; r++) {
                double J[7];
                int at[7];
                for (int k = 0; k < 3; k++) {
                    J[k] = -v.Rl[(size_t)(r * 3 + k)];
                    at[k] = k;
                }
                J[3] = (&q.x)[r];
                at[3] = cg;
                for (int k = 0; k < 3; k++) {
                    J[4 + k] = k == r ? 1.0 : 0.0;
                    at[4 + k] = cg + 1 + k;
                }
                const double target = (&v.pl.x)[r];
                for (int a = 0; a < 7; a++) {
                    b[(size_t)at[a]] += w * J[a] * target;
                    for (int c = 0; c < 7; c++) A[(size_t)(at[a] * unknowns + at[c])] += w * J[a] * J[c];
                }
            }
        }
        // How well each direction of the offset is held, before the solve
        // overwrites A: its block less what the groups' sizes and places explain.
        if (!probed) {
            probed = true;
            const int m = unknowns - 3;
            std::vector<double> Hgg((size_t)m * m), Hgt((size_t)m * 3);
            for (int i = 0; i < m; i++) {
                for (int j = 0; j < m; j++) Hgg[(size_t)(i * m + j)] = A[(size_t)((i + 3) * unknowns + j + 3)];
                for (int j = 0; j < 3; j++) Hgt[(size_t)(i * 3 + j)] = A[(size_t)((i + 3) * unknowns + j)];
                Hgg[(size_t)(i * m + i)] += 1e-9;
            }
            Mat3 S{};
            for (int j = 0; j < 3; j++) {
                std::vector<double> L = Hgg, col_j((size_t)m);
                for (int i = 0; i < m; i++) col_j[(size_t)i] = Hgt[(size_t)(i * 3 + j)];
                if (!solveSpd(m, L, col_j)) {
                    for (RigGroup& G : out.groups) G.placed = false;
                    std::fill(use.begin(), use.end(), 0);
                    rate();
                    return out;
                }
                for (int i = 0; i < 3; i++) {
                    double dot = 0;
                    for (int k = 0; k < m; k++) dot += Hgt[(size_t)(k * 3 + i)] * col_j[(size_t)k];
                    S[(size_t)(i * 3 + j)] = A[(size_t)(i * unknowns + j)] - dot;
                }
            }
            std::vector<double> M(S.begin(), S.end()), w, V;
            jacobiEigenSymmetric(M, 3, w, V);
            // Per view, the square of how far (radians) the rig turned about
            // the axes across a direction: a tenth of a radian resolves it.
            for (int k = 0; k < 3; k++)
                if (w[(size_t)k] / std::max(1, count) < 0.01)
                    held.push_back(Vec3{V[(size_t)k], V[(size_t)(3 + k)], V[(size_t)(6 + k)]});
        }
        for (const Vec3& h : held) {
            const double stiff = 1e6 * std::max(1, count), goal = h.dot(arm_prior);
            for (int i = 0; i < 3; i++) {
                b[(size_t)i] += stiff * (&h.x)[i] * goal;
                for (int j = 0; j < 3; j++) A[(size_t)(i * unknowns + j)] += stiff * (&h.x)[i] * (&h.x)[j];
            }
        }
        for (int k = 0; k < unknowns; k++) A[(size_t)(k * unknowns + k)] += 1e-9;
        if (!solveSpd(unknowns, A, b)) {
            for (RigGroup& G : out.groups) G.placed = false;
            std::fill(use.begin(), use.end(), 0);
            rate();
            return out;
        }
        x = b;
        arm = {x[0], x[1], x[2]};
        if (!errs.empty()) sigma = std::max(0.01, 1.5 * median(errs));
    }
    out.t = arm;
    out.arm_axes = 3 - (int)held.size();
    for (int g = 0; g < n_groups; g++) {
        RigGroup& G = out.groups[(size_t)g];
        if (col[(size_t)g] < 0) continue;
        G.s = x[(size_t)col[(size_t)g]];
        G.t = {x[(size_t)col[(size_t)g] + 1], x[(size_t)col[(size_t)g] + 2], x[(size_t)col[(size_t)g] + 3]};
        if (!(G.s > 1e-9)) G.placed = false;
    }
    for (size_t i = 0; i < n; i++)
        if (use[i] && !out.groups[(size_t)views[i].g].placed) use[i] = 0;
    rate();
    return out;
}

}  // namespace

RigFit fitRig(const PoseAt& lidar, const std::vector<RigView>& in, const RigOptions& opt) {
    RigFit fit;
    if (in.size() < 6) return fit;
    std::vector<View> views;
    int n_groups = 0;
    for (const RigView& v : in) {
        views.push_back({v.t, v.R, v.c, v.group, mat3Identity(), {}, false});
        n_groups = std::max(n_groups, v.group + 1);
    }
    std::stable_sort(views.begin(), views.end(), [](const View& a, const View& b) {
        return a.g != b.g ? a.g < b.g : a.t < b.t;
    });

    // ---- the lag, coarsely: where the two's turns from view to view agree ----
    double lag = 0;
    {
        std::vector<double> xs, ys;
        int used = 0, most = 0;
        for (double l = -opt.max_lag; l <= opt.max_lag + 1e-9; l += 0.01) {
            xs.push_back(l);
            ys.push_back(turnCost(lidar, views, l, used));
            most = std::max(most, used);
        }
        const double lo = *std::min_element(ys.begin(), ys.end());
        const double hi = median(ys);
        // A cost with no clear low says nothing: the clocks are taken to agree.
        if (most >= 6 && lo < 0.7 * hi) lag = argminGrid(xs, ys);
    }
    place(lidar, views, lag);
    Solved s = solve(views, n_groups, opt);
    if (!s.ok) return fit;

    // ---- the lag again, by the fit's own turn error ----
    {
        std::vector<double> xs, ys;
        for (double l = lag - 0.06; l <= lag + 0.06 + 1e-9; l += 0.004) {
            place(lidar, views, l);
            double sum = 0;
            int used = 0;
            for (const View& v : views) {
                if (!v.has || !s.rotated[(size_t)v.g]) continue;
                sum += std::min(kTurnGate, so3Log(mul(transpose(mul(v.Rl, s.R)),
                                                      mul(s.groups[(size_t)v.g].R, v.R))).norm());
                used++;
            }
            xs.push_back(l);
            ys.push_back(used ? sum / used : 1e9);
        }
        const double lo = *std::min_element(ys.begin(), ys.end());
        const double hi = *std::max_element(ys.begin(), ys.end());
        if (lo < 0.9 * hi) lag = argminGrid(xs, ys);
        place(lidar, views, lag);
        const Solved again = solve(views, n_groups, opt);
        if (again.ok) s = again;
    }

    fit.R = s.R;
    fit.t = s.t;
    fit.lag = lag;
    fit.arm_axes = s.arm_axes;
    fit.groups = s.groups;
    std::vector<double> te, pe, all;
    Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    int turned = 0;
    for (size_t i = 0; i < views.size(); i++) {
        fit.views += views[i].has ? 1 : 0;
        if (s.turn_err[i] < 0) continue;
        all.push_back(s.turn_err[i]);
        turned += s.turn_err[i] < 0.14 ? 1 : 0;
        if (!s.agrees[i]) continue;
        te.push_back(s.turn_err[i]);
        pe.push_back(s.place_err[i]);
        fit.inliers++;
        fit.groups[(size_t)views[i].g].inliers++;
        const Vec3& p = views[i].pl;
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    if (fit.views < 6 || all.empty()) return fit;
    fit.turn_err_deg = median(te.empty() ? all : te) * kDeg;
    fit.turn_all_deg = median(all) * kDeg;
    fit.turned = turned;
    fit.turns = s.turns;
    fit.turns_shared = s.turns_shared;
    fit.place_err_m = median(pe);
    fit.extent_m = te.empty() ? 0 : (hi - lo).norm();
    // Agreeing: a quarter of the views or more turned and placed as the LiDAR
    // was (a reconstruction may be sound in part). By turns alone: two views in
    // three in their group's frame, or three in five of the turns seconds apart.
    fit.ok = fit.inliers >= std::max(8, fit.views / 4) && fit.turn_err_deg < 2.0 &&
             fit.place_err_m < std::max(0.05, 0.02 * fit.extent_m);
    fit.turns_agree = fit.ok || (median(all) * kDeg < 6.0 && turned * 3 >= fit.views * 2) ||
                      (fit.turns >= 20 && fit.turns_shared * 5 >= fit.turns * 3);
    return fit;
}

bool rigCameraAt(const PoseAt& lidar, const RigFit& fit, double t, Mat3& R, Vec3& c) {
    Mat3 Rl;
    Vec3 pl;
    if (!lidar(t + fit.lag, Rl, pl)) return false;
    R = mul(Rl, fit.R);
    c = pl + mul(Rl, fit.t);
    return true;
}

}  // namespace sfm::lidar
