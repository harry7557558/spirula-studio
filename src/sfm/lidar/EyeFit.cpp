#include "sfm/lidar/EyeFit.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "sfm/ba/CpuParallel.h"
#include "sfm/core/Pose.h"
#include "sfm/lidar/Dense.h"

namespace sfm::lidar {

namespace {

constexpr int kP = 10;   // the turn, the offset, the lag, the focal's log, two radial terms
constexpr int kTurn = 0, kArm = 3, kLag = 6, kFocal = 7, kRadial = 8;

// The LiDAR at one frame's time, and how it was moving: the lag shifts it along that.
struct Instant {
    Mat3 R = mat3Identity();
    Vec3 p, w, v;
};

struct Place {
    int instant = -1;
    Vec2 px;
    Vec3 n;
    double d = 0;
};

struct Seen {
    int place = 0, instant = 0;
    Vec2 px;
};

struct Model {
    Mat3 R = mat3Identity();
    Vec3 t;
    double lag = 0;
    Camera cam;
};

Model modelAt(const Eye& start, const double* x, bool lens) {
    Model m;
    m.R = mul(start.lens.R, so3Exp({x[kTurn], x[kTurn + 1], x[kTurn + 2]}));
    m.t = start.lens.t + Vec3{x[kArm], x[kArm + 1], x[kArm + 2]};
    m.lag = x[kLag];
    m.cam = start.lens.cam;
    if (lens) {
        const double s = std::exp(x[kFocal]);
        m.cam.fx *= s;
        m.cam.fy *= s;
        m.cam.k1 += x[kRadial];
        m.cam.k2 += x[kRadial + 1];
    }
    return m;
}

// Where the corner placed by `pl` shows in the frame at `at`, less where it
// was seen. False when the model puts it out of view.
bool residual(const Model& m, const Place& pl, const Instant& from, const Instant& at, const Vec2& seen,
              double r[2]) {
    const Mat3 Rf = mul(from.R, so3Exp(from.w * m.lag));
    const Vec3 of = from.p + from.v * m.lag + mul(Rf, m.t);
    const Vec3 dir = mul(Rf, mul(m.R, m.cam.bearing(pl.px).normalized()));
    const double facing = pl.n.dot(dir);
    if (std::fabs(facing) < 0.05) return false;
    const double s = -(pl.n.dot(of) + pl.d) / facing;
    if (!(s > 0.2) || s > 400.0) return false;
    const Vec3 X = of + dir * s;
    const Mat3 Ra = mul(at.R, so3Exp(at.w * m.lag));
    const Vec3 oa = at.p + at.v * m.lag + mul(Ra, m.t);
    const Vec3 q = mul(transpose(m.R), mul(transpose(Ra), X - oa));
    if (!m.cam.wideFov() && q.z < 0.05 * q.norm()) return false;
    const Vec2 px = m.cam.project(q);
    r[0] = px.x - seen.x;
    r[1] = px.y - seen.y;
    return std::isfinite(r[0]) && std::isfinite(r[1]);
}

double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
    return v[v.size() / 2];
}

}  // namespace

EyeFit solveEye(const PoseAt& lidar, const Eye& start, const std::vector<Sighting>& sightings,
                const std::vector<Placement>& placements, const EyeFitOptions& opt, const Eye* held) {
    EyeFit out;
    out.eye = start;
    // The frames' instants, by the time each sighting carries.
    std::unordered_map<double, int> instant_of;
    std::vector<Instant> instants;
    auto instant = [&](double t) {
        const auto it = instant_of.find(t);
        if (it != instant_of.end()) return it->second;
        Instant in;
        Mat3 Ra, Rb;
        Vec3 pa, pb;
        const double h = 0.01;
        int id = -1;
        if (lidar(t, in.R, in.p) && lidar(t - h, Ra, pa) && lidar(t + h, Rb, pb)) {
            in.w = so3Log(mul(transpose(Ra), Rb)) * (0.5 / h);
            in.v = (pb - pa) * (0.5 / h);
            id = (int)instants.size();
            instants.push_back(in);
        }
        instant_of.emplace(t, id);
        return id;
    };
    std::unordered_map<uint32_t, int> place_of;
    std::vector<Place> places;
    for (const Placement& p : placements) {
        Place pl;
        pl.instant = instant(p.t);
        if (pl.instant < 0) continue;
        pl.px = {p.x, p.y};
        pl.n = {p.n[0], p.n[1], p.n[2]};
        pl.d = p.d;
        place_of.emplace(p.corner, (int)places.size());
        places.push_back(pl);
    }
    std::vector<Seen> seen;
    for (const Sighting& s : sightings) {
        const auto it = place_of.find(s.corner);
        if (it == place_of.end()) continue;
        const int in = instant(s.t);
        if (in < 0 || in == places[(size_t)it->second].instant) continue;
        seen.push_back({it->second, in, {s.x, s.y}});
    }
    if (seen.size() > (size_t)opt.most) {
        const double step = (double)seen.size() / opt.most;
        std::vector<Seen> fewer;
        for (double at = 0; (size_t)at < seen.size(); at += step) fewer.push_back(seen[(size_t)at]);
        seen.swap(fewer);
    }
    const int n = (int)seen.size();
    out.sightings = n;
    if (n < 50) return out;

    const bool lens = opt.lens && !start.lens.cam.isSpherical();
    Eye base = start;
    if (lens && base.lens.cam.model == CamModel::SimplePinhole) base.lens.cam.model = CamModel::Radial;
    const int free = lens ? kP : kFocal;
    // What a stretch does not show stays put: the camera by the LiDAR, the
    // rest as `held` has it. Sightings of one corner are not as many
    // measurements, so the holds weigh as fifty of them do.
    const double hold[kP] = {0.3, 0.3, 0.3, 0.3, 0.3, 0.3, 0.3, 0.3, 1.0, 1.0};
    const Eye& to = held ? *held : start;
    double rest[kP] = {};
    {
        const Vec3 turn = so3Log(mul(transpose(base.lens.R), to.lens.R));
        const double r[kP] = {turn.x, turn.y, turn.z, -base.lens.t.x, -base.lens.t.y, -base.lens.t.z,
                              to.lag - start.lag, std::log(to.lens.cam.fx / base.lens.cam.fx),
                              to.lens.cam.k1 - base.lens.cam.k1, to.lens.cam.k2 - base.lens.cam.k2};
        std::copy(r, r + kP, rest);
    }
    const double weigh = std::max(1.0, n / 50.0);
    auto off = [&](const double* at, int a) { return (at[a] - rest[a]) / hold[a]; };
    // The offset along the line left open, in units of how firmly it is held at none.
    const bool lined = opt.open.dot(opt.open) > 0.5;
    const double line_hold = 0.02;
    auto along = [&](const double* at) {
        return opt.open.dot(base.lens.t + Vec3{at[kArm], at[kArm + 1], at[kArm + 2]}) / line_hold;
    };
    const double step[kP] = {1e-4, 1e-4, 1e-4, 1e-3, 1e-3, 1e-3, 1e-4, 1e-4, 1e-4, 1e-4};
    double x[kP] = {};
    double scale = 2.0;   // pixels: where a residual stops counting as noise
    const double lost = std::log(1.0 + 100.0);   // what an unseen sighting costs, in scale^2

    auto each = [&](const Model& m, int i, double r[2]) {
        const Seen& s = seen[(size_t)i];
        const Place& pl = places[(size_t)s.place];
        return residual(m, pl, instants[(size_t)pl.instant], instants[(size_t)s.instant], s.px, r);
    };
    auto cost = [&](const double* at) {
        const Model m = modelAt(base, at, lens);
        const int grain = 256, tasks = (n + grain - 1) / grain;
        std::vector<double> part((size_t)tasks, 0.0);
        bacpu::Pool::get().run(tasks, [&](int task, int) {
            double sum = 0;
            for (int i = task * grain; i < std::min(n, (task + 1) * grain); i++) {
                double r[2];
                sum += each(m, i, r) ? std::log(1.0 + (r[0] * r[0] + r[1] * r[1]) / (scale * scale)) : lost;
            }
            part[(size_t)task] = sum;
        });
        double sum = 0;
        for (double v : part) sum += v;
        for (int a = 0; a < free; a++) sum += weigh * off(at, a) * off(at, a) / (scale * scale);
        if (lined) sum += weigh * along(at) * along(at) / (scale * scale);
        return sum * scale * scale;
    };
    auto normal = [&](const double* at, double* A, double* b) {
        Model plus[kP], minus[kP];
        for (int a = 0; a < free; a++) {
            double y[kP];
            std::copy(at, at + kP, y);
            y[a] = at[a] + step[a];
            plus[a] = modelAt(base, y, lens);
            y[a] = at[a] - step[a];
            minus[a] = modelAt(base, y, lens);
        }
        const Model m = modelAt(base, at, lens);
        const int grain = 256, tasks = (n + grain - 1) / grain;
        std::vector<double> As((size_t)tasks * kP * kP, 0.0), bs((size_t)tasks * kP, 0.0);
        bacpu::Pool::get().run(tasks, [&](int task, int) {
            double* At = As.data() + (size_t)task * kP * kP;
            double* bt = bs.data() + (size_t)task * kP;
            for (int i = task * grain; i < std::min(n, (task + 1) * grain); i++) {
                double r[2], J[2][kP];
                if (!each(m, i, r)) continue;
                bool whole = true;
                for (int a = 0; a < free && whole; a++) {
                    double hi[2], lo[2];
                    whole = each(plus[a], i, hi) && each(minus[a], i, lo);
                    for (int c = 0; c < 2 && whole; c++) J[c][a] = (hi[c] - lo[c]) / (2.0 * step[a]);
                }
                if (!whole) continue;
                const double w = 1.0 / (1.0 + (r[0] * r[0] + r[1] * r[1]) / (scale * scale));
                for (int c = 0; c < 2; c++)
                    for (int a = 0; a < free; a++) {
                        bt[a] -= w * J[c][a] * r[c];
                        for (int k = a; k < free; k++) At[a * kP + k] += w * J[c][a] * J[c][k];
                    }
            }
        });
        std::fill(A, A + kP * kP, 0.0);
        std::fill(b, b + kP, 0.0);
        for (int task = 0; task < tasks; task++)
            for (int a = 0; a < free; a++) {
                b[a] += bs[(size_t)task * kP + a];
                for (int k = a; k < free; k++) A[a * kP + k] += As[(size_t)task * kP * kP + a * kP + k];
            }
        for (int a = 0; a < free; a++) {
            A[a * kP + a] += weigh / (hold[a] * hold[a]);
            b[a] -= weigh * off(at, a) / hold[a];
        }
        const double u[3] = {opt.open.x, opt.open.y, opt.open.z};
        for (int a = 0; lined && a < 3; a++) {
            b[kArm + a] -= weigh * along(at) * u[a] / line_hold;
            for (int k = a; k < 3; k++) A[(kArm + a) * kP + kArm + k] += weigh * u[a] * u[k] / (line_hold * line_hold);
        }
        for (int a = 0; a < free; a++)
            for (int k = a + 1; k < free; k++) A[k * kP + a] = A[a * kP + k];
    };
    auto errors = [&](const double* at) {
        const Model m = modelAt(base, at, lens);
        std::vector<double> e;
        for (int i = 0; i < n; i++) {
            double r[2];
            if (each(m, i, r)) e.push_back(std::hypot(r[0], r[1]));
        }
        return e;
    };

    double A[kP * kP], b[kP], damp = 1e-3;
    double now = cost(x);
    for (int it = 0; it < 40; it++) {
        // The scale follows the residuals down, so that the last steps weigh what fits.
        if (it == 4 || it == 10) {
            scale = std::min(2.0, std::max(0.7, 2.0 * median(errors(x))));
            now = cost(x);
        }
        normal(x, A, b);
        bool moved = false;
        for (int tries = 0; tries < 8 && !moved; tries++) {
            std::vector<double> L((size_t)free * free);
            double d[kP];
            for (int a = 0; a < free; a++) {
                d[a] = b[a];
                for (int k = 0; k < free; k++) L[(size_t)(a * free + k)] = A[a * kP + k];
                L[(size_t)(a * free + a)] *= 1.0 + damp;
            }
            if (cholesky(free, L.data())) {
                cholSolve(free, L.data(), d);
                double y[kP] = {};
                for (int a = 0; a < free; a++) y[a] = x[a] + d[a];
                const double then = cost(y);
                if (then < now) {
                    const double gain = now - then;
                    std::copy(y, y + kP, x);
                    now = then;
                    damp = std::max(1e-6, damp * 0.3);
                    moved = true;
                    if (gain < 1e-6 * now && it > 10) it = 1000;
                    continue;
                }
            }
            damp *= 5.0;
        }
        if (!moved) break;
    }

    const Model m = modelAt(base, x, lens);
    out.eye = base;
    out.eye.lens.R = m.R;
    out.eye.lens.t = m.t;
    out.eye.lens.cam = m.cam;
    out.eye.lag = start.lag + m.lag;
    std::vector<double> e = errors(x);
    out.error_px = median(e);
    for (double v : e) out.held += v < 2.0 ? 1 : 0;
    // How well each is pinned, from the curvature the sightings gave it.
    normal(x, A, b);
    std::vector<double> H((size_t)free * free), inv((size_t)free * free);
    for (int a = 0; a < free; a++)
        for (int k = 0; k < free; k++) H[(size_t)(a * free + k)] = A[a * kP + k];
    const double noise = std::max(0.5, 1.4826 * out.error_px);
    if (spdInverse(free, H.data(), inv.data())) {
        auto weakest = [&](int first) {
            double C[9], w[3], V[9];
            for (int a = 0; a < 3; a++)
                for (int k = 0; k < 3; k++) C[a * 3 + k] = inv[(size_t)((first + a) * free + first + k)];
            jacobiEigenSymmetric(C, 3, w, V);
            return noise * std::sqrt(std::max({w[0], w[1], w[2], 0.0}));
        };
        out.turn_sigma = weakest(kTurn);
        out.arm_sigma = weakest(kArm);
        out.lag_sigma = noise * std::sqrt(std::max(0.0, inv[(size_t)(kLag * free + kLag)]));
    }
    out.ok = out.held >= 300 && out.held * 2 >= n && out.error_px < 2.0;
    return out;
}

EyeFit fitEye(const Track& track, const OdometryMap& map, const Spacing& spacing, const Eye& start,
              const std::vector<EyeFrame>& frames, const EyeFitOptions& opt) {
    const PoseAt lidar = [&](double t, Mat3& R, Vec3& p) { return track.poseAt(t, R, p); };
    EyeFit fit;
    fit.eye = start;
    // Frames `from` to `to` looked at with `eye`, and one solve over them.
    auto look = [&](const Eye& eye, size_t from, size_t to, const EyeFitOptions& how) {
        SightOptions so;
        so.log = true;
        Sight sight({eye}, so);
        for (size_t i = from; i < to; i++) {
            if (frames[i].grey.size() != (size_t)eye.lens.cam.width * (size_t)eye.lens.cam.height) continue;
            if (frames[i].cut) sight.cut();
            sight.push(0, frames[i].index, frames[i].stamp, frames[i].grey.data());
            sight.survey(track, map, spacing);
        }
        return solveEye(lidar, eye, sight.sightings(), sight.placements(), how, &start);
    };
    auto rounds = [&](const EyeFitOptions& how, int count) {
        for (int round = 0; round < count; round++) {
            const EyeFit next = look(fit.eye, 0, frames.size(), how);
            if (next.sightings < 50) break;
            fit = next;
            // The picture's usable part follows the lens.
            slam::buildLensMask(fit.eye.lens);
        }
    };
    rounds(opt, std::max(1, opt.rounds));
    if (!fit.ok || !opt.twice) return fit;
    // An answer the stretch really gives, either half of it gives too: one
    // that slid along what the pictures leave open lands elsewhere each time.
    const size_t half = frames.size() / 2;
    Vec3 apart;
    bool both = false;
    auto halves = [&](const EyeFitOptions& how) {
        const EyeFit a = look(fit.eye, 0, half, how), b = look(fit.eye, half, frames.size(), how);
        apart = a.eye.lens.t - b.eye.lens.t;
        both = std::min(a.held, b.held) >= 150;
        fit.halves_arm = apart.norm();
        fit.halves_turn = so3Log(mul(transpose(a.eye.lens.R), b.eye.lens.R)).norm();
        fit.halves_focal = std::fabs(std::log(a.eye.lens.cam.fx / b.eye.lens.cam.fx));
        fit.halves_lag = b.eye.lag - a.eye.lag;
    };
    halves(opt);
    const double arm_most = 0.15;
    auto rest_agrees = [&] { return both && fit.halves_turn < 0.02 && fit.halves_focal < 0.03; };
    // Agreed on all but how far along one line the camera sits (a level walk
    // says little of how high): that is left at none, and the rest must agree.
    if (rest_agrees() && fit.halves_arm >= arm_most && opt.open.dot(opt.open) < 0.5) {
        EyeFitOptions how = opt;
        how.open = apart.normalized();
        rounds(how, 2);
        halves(how);
        fit.open = how.open;
    }
    fit.ok = fit.ok && rest_agrees() && fit.halves_arm < arm_most;
    return fit;
}

}  // namespace sfm::lidar
