#include "sfm/lidar/LidarSlam.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "core/Env.h"
#include "i18n/catalog/Lidar.h"
#include "sfm/core/Pose.h"
#include "sfm/lidar/Dense.h"
#include "sfm/lidar/DenseCloud.h"
#include "sfm/lidar/ImuMount.h"
#include "sfm/lidar/Loops.h"

namespace sfm::lidar {

namespace {

double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Short messages joined into sweeps of about `seconds`.
class SweepJoiner {
public:
    SweepJoiner(double below, double seconds, SweepSink sink)
        : below_(below), seconds_(seconds), sink_(std::move(sink)) {}

    bool add(Sweep& s) {
        if (s.points.empty()) return true;
        if (held_.points.empty() && s.span >= below_) return sink_(s);
        if (held_.points.empty()) {
            held_ = std::move(s);
        } else {
            // A message that does not follow on (a gap, a step back) starts anew.
            const double lag = s.t0 - (held_.t0 + held_.span);
            if (lag < -0.5 * seconds_ || lag > seconds_) {
                if (!flush()) return false;
                held_ = std::move(s);
            } else {
                const float shift = (float)(s.t0 - held_.t0);
                for (Point q : s.points) {
                    q.t += shift;
                    held_.points.push_back(q);
                }
                held_.span = std::max(held_.span, s.t0 + s.span - held_.t0);
            }
        }
        return held_.span >= 0.9 * seconds_ ? flush() : true;
    }
    bool flush() {
        if (held_.points.empty()) return true;
        Sweep out = std::move(held_);
        held_ = Sweep();
        return sink_(out);
    }

private:
    double below_, seconds_;
    SweepSink sink_;
    Sweep held_;
};

Mat3 turnTo(const Vec3& a, const Vec3& b) {
    const Vec3 axis = a.cross(b);
    const double s = axis.norm(), c = a.dot(b);
    if (s < 1e-9) return mat3Identity();
    return so3Exp(axis * (std::atan2(s, c) / s));
}

// Between three sweeps a second apart the IMU's change of speed is what it
// read, less its bias, plus gravity's pull: one row for every such three.
struct PullRow {
    double t = 0, covered = 0;   // the middle sweep's end, and the seconds weighed
    Vec3 d;                      // the change of speed the readings leave over, world
    double M[9] = {0};           // what a bias in the LiDAR's axes takes off it
};

std::vector<PullRow> pullRows(const Track& track, const std::vector<ImuSample>& imu) {
    std::vector<PullRow> rows;
    const size_t n = track.sweeps.size();
    if (n < 40 || imu.size() < 100) return rows;
    const SweepState& last = track.sweeps.back();
    struct Reading {
        double t, dt;
        Vec3 f;
        Mat3 R;
    };
    std::vector<Reading> read;
    read.reserve(imu.size());
    size_t at = 0;
    for (size_t j = 1; j + 1 < imu.size(); j++) {
        // On the LiDAR's clock, by the lag the nearest sweep found.
        while (at + 1 < n && track.sweeps[at + 1].t1 + track.sweeps[at + 1].lag <= imu[j].t) at++;
        Reading r;
        r.t = imu[j].t - track.sweeps[at].lag;
        r.dt = std::min(0.05, 0.5 * (imu[j + 1].t - imu[j - 1].t));
        Vec3 p;
        if (!track.poseAt(r.t, r.R, p)) continue;
        r.f = mul(r.R, mul(last.R_imu, imu[j].a));
        read.push_back(r);
    }
    const double period = (last.t1 - track.sweeps.front().t1) / (double)(n - 1);
    const size_t stride = (size_t)std::max(2.0, std::round(1.0 / std::max(1e-3, period)));
    auto imuAt = [&](size_t k) { return track.sweepP(k) + mul(track.sweepR(k), last.p_imu); };
    for (size_t k = stride; k + stride < n; k += std::max<size_t>(1, stride / 2)) {
        const double ta = track.sweeps[k - stride].t1, tb = track.sweeps[k].t1, tc = track.sweeps[k + stride].t1;
        const double h1 = tb - ta, h2 = tc - tb;
        if (h1 < 0.2 || h2 < 0.2 || h1 > 3.0 || h2 > 3.0) continue;
        PullRow row;
        row.t = tb;
        Vec3 sum{0, 0, 0};
        auto it = std::lower_bound(read.begin(), read.end(), ta, [](const Reading& r, double t) { return r.t < t; });
        for (; it != read.end() && it->t < tc; ++it) {
            const double w = (it->t < tb ? (it->t - ta) / h1 : (tc - it->t) / h2) * it->dt;
            sum = sum + it->f * w;
            for (int i = 0; i < 9; i++) row.M[i] += it->R[(size_t)i] * w;
            row.covered += w;
        }
        if (std::fabs(row.covered - 0.5 * (h1 + h2)) > 0.02 * (h1 + h2)) continue;
        row.d = (imuAt(k + stride) - imuAt(k)) * (1.0 / h2) - (imuAt(k) - imuAt(k - stride)) * (1.0 / h1) - sum;
        rows.push_back(row);
    }
    return rows;
}

// Gravity in the track's world from the whole recording rather than as the
// filter ended with it: solved with the IMU's bias over every row.
Vec3 pullOver(const Track& track, const std::vector<ImuSample>& imu, const Vec3& fallback) {
    const std::vector<PullRow> rows = pullRows(track, imu);
    // Unknowns: gravity, then the bias in the LiDAR's axes, held near none.
    double N[36] = {0}, rhs[6] = {0};
    for (int i = 3; i < 6; i++) N[i * 6 + i] = 1.0 / (0.3 * 0.3);
    const double weight = 1.0 / (0.01 * 0.01);
    for (const PullRow& row : rows) {
        const double y[3] = {row.d.x, row.d.y, row.d.z};
        double A[18] = {0};
        for (int r = 0; r < 3; r++) {
            A[r * 6 + r] = row.covered;
            for (int c = 0; c < 3; c++) A[r * 6 + 3 + c] = -row.M[r * 3 + c];
        }
        for (int r = 0; r < 3; r++)
            for (int i = 0; i < 6; i++) {
                rhs[i] += weight * A[r * 6 + i] * y[r];
                for (int j = 0; j < 6; j++) N[i * 6 + j] += weight * A[r * 6 + i] * A[r * 6 + j];
            }
    }
    if (rows.size() < 8 || !cholesky(6, N)) return fallback;
    cholSolve(6, N, rhs);
    const Vec3 g{rhs[0], rhs[1], rhs[2]};
    if (std::fabs(g.norm() - 9.81) > 0.5) return fallback;
    return g;
}

// How the track's up leans from the accelerometer's along the recording, in a
// world already level over all of it: the rows again, with gravity's
// direction free at knots some seconds apart and one bias throughout.
Lean leanOver(const Track& track, const std::vector<ImuSample>& imu, double pull) {
    Lean out;
    const std::vector<PullRow> rows = pullRows(track, imu);
    if (rows.size() < 40) return out;
    const double t0 = rows.front().t, span = rows.back().t - t0;
    const double gap = std::max(8.0, span / 300.0);
    const int K = (int)std::floor(span / gap) + 2, n = 3 + 2 * K;
    // A lean wanders this much a root second; the bias is held near none.
    const double walk = 0.0035, weight = 1.0 / (0.01 * 0.01);
    struct Entry {
        int col[5] = {0, 1, 2, -1, -1};
        double v[5] = {0, 0, 0, 0, 0}, y = 0;
    };
    auto entry = [&](const PullRow& row, int a) {
        Entry e;
        for (int c = 0; c < 3; c++) e.v[c] = -row.M[a * 3 + c];
        e.y = a == 0 ? row.d.x : a == 1 ? row.d.y : row.d.z + pull * row.covered;
        if (a == 2) return e;
        const double at = (row.t - t0) / gap;
        const int k = std::min(K - 2, (int)at);
        e.col[3] = 3 + 2 * k + a;
        e.col[4] = e.col[3] + 2;
        e.v[3] = -pull * row.covered * (1 - (at - k));
        e.v[4] = -pull * row.covered * (at - k);
        return e;
    };
    std::vector<double> N, w(rows.size(), 1.0), sol, miss(rows.size());
    auto solve = [&] {
        N.assign((size_t)n * n, 0.0);
        sol.assign((size_t)n, 0.0);
        for (int i = 0; i < 3; i++) N[(size_t)i * n + i] = 1.0 / (0.3 * 0.3);
        for (int k = 0; k < K; k++)
            for (int c = 0; c < 2; c++) {
                const int i = 3 + 2 * k + c;
                N[(size_t)i * n + i] += 1.0 / (0.1 * 0.1);
                if (k + 1 == K) continue;
                const double s = 1.0 / (walk * walk * gap);
                N[(size_t)i * n + i] += s;
                N[(size_t)(i + 2) * n + i + 2] += s;
                N[(size_t)i * n + i + 2] -= s;
                N[(size_t)(i + 2) * n + i] -= s;
            }
        for (size_t r = 0; r < rows.size(); r++)
            for (int a = 0; a < 3; a++) {
                const Entry e = entry(rows[r], a);
                for (int i = 0; i < 5; i++) {
                    if (e.col[i] < 0) continue;
                    sol[(size_t)e.col[i]] += weight * w[r] * e.v[i] * e.y;
                    for (int j = 0; j < 5; j++)
                        if (e.col[j] >= 0) N[(size_t)e.col[i] * n + e.col[j]] += weight * w[r] * e.v[i] * e.v[j];
                }
            }
        std::vector<double> L = N;
        if (!cholesky(n, L.data())) return false;
        cholSolve(n, L.data(), sol.data());
        return true;
    };
    // What the rows miss by, squared; and the weighted mean of it per number.
    auto missed = [&] {
        double sse = 0, sum = 0;
        for (size_t r = 0; r < rows.size(); r++) {
            miss[r] = 0;
            for (int a = 0; a < 3; a++) {
                const Entry e = entry(rows[r], a);
                double left = e.y;
                for (int i = 0; i < 5; i++)
                    if (e.col[i] >= 0) left -= e.v[i] * sol[(size_t)e.col[i]];
                miss[r] += left * left;
            }
            sse += w[r] * miss[r];
            sum += w[r];
        }
        return sse / std::max(1e-9, 3.0 * sum);
    };
    if (!solve()) return out;
    for (int round = 0; round < 2; round++) {
        // Rows a jolt spoiled count for little the next time round.
        missed();
        std::vector<double> sorted = miss;
        std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
        const double c2 = 9.0 * std::max(1e-12, sorted[sorted.size() / 2]);
        for (size_t r = 0; r < rows.size(); r++) w[r] = 1.0 / (1.0 + miss[r] / c2);
        if (!solve()) return out;
    }
    const double left = missed();
    std::vector<double> C((size_t)n * n);
    if (!spdInverse(n, N.data(), C.data())) return out;
    // Rows share readings four deep: as sure as a quarter of them would be.
    const double loose = 4.0 * std::max(1.0, left * weight);
    for (int k = 0; k < K; k++) {
        const int i = 3 + 2 * k;
        out.t.push_back(t0 + k * gap);
        out.x.push_back(sol[(size_t)i]);
        out.y.push_back(sol[(size_t)i + 1]);
        out.sigma.push_back(std::sqrt(loose * std::max(C[(size_t)i * n + i], C[(size_t)(i + 1) * n + i + 1])));
    }
    // SS_LIDAR_LEVEL_LOG=1: the lean knot by knot, and the bias that went with it.
    if (spirula::env("LIDAR_LEVEL_LOG")) {
        std::fprintf(stderr, "lean: %zu rows, %d knots %.1f s apart, left %.4f m/s, bias %.3f %.3f %.3f\n", rows.size(), K,
                     gap, std::sqrt(left), sol[0], sol[1], sol[2]);
        for (int k = 0; k < K; k++)
            std::fprintf(stderr, "lean %7.1f s: %+.3f %+.3f deg, sure to %.3f\n", out.t[(size_t)k] - track.begin(),
                         out.x[(size_t)k] * 57.29578, out.y[(size_t)k] * 57.29578, out.sigma[(size_t)k] * 57.29578);
    }
    return out;
}

}  // namespace

void rotateTrack(Track& track, const Mat3& L) {
    for (SweepState& s : track.sweeps) {
        s.R = mul(L, s.R);
        s.p = mul(L, s.p);
        s.v = mul(L, s.v);
        s.g = mul(L, s.g);
        s.fix_p = mul(L, s.fix_p);
    }
    for (MotionSample& m : track.motion) {
        m.R = mul(L, m.R);
        m.p = mul(L, m.p);
        m.v = mul(L, m.v);
        m.a = mul(L, m.a);
    }
    for (Mat3& R : track.closed_R) R = mul(L, R);
    for (Vec3& p : track.closed_p) p = mul(L, p);
}

bool followStart(const SweepSource& source, const std::vector<ImuSample>& imu, const SlamOptions& opt,
                 double least_seconds, const SlamSinks& sinks, Prelude& out, std::string& error) {
    out = Prelude();
    error.clear();
    const double t_begin = now_s();
    auto cancelled = [&] { return sinks.cancel && sinks.cancel->load(); };
    static const std::vector<ImuSample> none;
    const bool has_imu = imu.size() >= 100;
    out.odometry = opt.odometry;
    // Enough to tell: a full turn's worth past the least, or two minutes.
    const double least = std::max(15.0, least_seconds), most = std::max(120.0, least_seconds);
    const int passes = has_imu && !opt.mount_given ? 2 : 1;
    int pass = 0;
    double span = 0;
    // The start through `odo`: the first time decides how long it is.
    auto follow = [&](Odometry& odo) {
        const bool decide = pass == 0;
        double first = 0, turned = 0;
        bool any = false;
        Mat3 last = mat3Identity();
        SweepJoiner join(opt.join_below, opt.sweep_seconds, [&](Sweep& s) {
            if (cancelled()) return false;
            if (!any) {
                first = s.t0;
                any = true;
            }
            const double in = s.t0 + s.span - first;
            if (!decide && in > span + 1e-6) return false;
            if (odo.add(s)) {
                const SweepState& done = odo.track().sweeps.back();
                turned += so3Log(mul(transpose(last), done.R)).norm();
                last = done.R;
                if (sinks.start_sweep) sinks.start_sweep(odo);
            }
            if (sinks.progress)
                sinks.progress(2, pass + std::min(1.0, in / (decide ? most : std::max(span, 1.0))), passes);
            if (!decide) return true;
            span = in;
            return !((in >= least && turned > 8.0) || in >= most);
        });
        std::string stopped;
        if (!source([&](Sweep& s) { return join.add(s); }, stopped) && !stopped.empty()) {
            error = stopped;
            return false;
        }
        if (cancelled()) error = "cancelled";
        pass++;
        return !cancelled();
    };

    // ---- how the IMU is turned, where nothing says: by the LiDAR's own turns ----
    if (has_imu && !opt.mount_given) {
        Odometry alone(opt.odometry, none);
        if (!follow(alone)) return false;
        const ImuMount mount = fitImuMount(alone.track(), imu);
        if (mount.ok) {
            out.odometry.R_imu = mount.R;
            out.mount_found = true;
            if (std::fabs(mount.lag) > 0.03) out.lag = mount.lag;
        }
        out.odometry.turn_sigma = 0.03;
        out.odometry.arm_sigma = 0.15;
    }

    // ---- the start again with the IMU: where it sits, and the lag ----
    out.imu = has_imu ? imu : none;
    for (ImuSample& s : out.imu) s.t -= out.lag;
    out.stretch = std::make_unique<Odometry>(out.odometry, out.imu);
    if (!follow(*out.stretch)) return false;
    if (has_imu && out.stretch->track().sweeps.size() >= 30) {
        double lag = 0, turn_sigma = 0, arm_sigma = 0, lag_sigma = 0;
        out.stretch->mount(out.odometry.R_imu, out.odometry.p_imu, lag, turn_sigma, arm_sigma, lag_sigma);
        // Twice as unsure as the start left it: the whole run reads the start again.
        out.odometry.turn_sigma = std::min(out.odometry.turn_sigma, std::max(0.002, 2.0 * turn_sigma));
        out.odometry.arm_sigma = std::min(out.odometry.arm_sigma, std::max(0.005, 2.0 * arm_sigma));
        out.odometry.lag_sigma = std::min(out.odometry.lag_sigma, std::max(0.001, 2.0 * lag_sigma));
        out.lag += lag;
    }
    out.seconds = span;
    out.took = now_s() - t_begin;
    return true;
}

bool runLidarSlam(const SweepSource& source, const std::vector<ImuSample>& imu,
                  double total_seconds, const SlamOptions& opt, const SlamSinks& sinks,
                  SlamResult& out, std::string& error, const Prelude* start) {
    out = SlamResult();
    error.clear();
    auto cancelled = [&] { return sinks.cancel && sinks.cancel->load(); };

    // ---- the start: how the IMU sits on the LiDAR ----
    OdometryOptions follow = opt.odometry;
    std::vector<ImuSample> shifted;
    double lag0 = 0;
    {
        Prelude own;
        if (!start && imu.size() >= 100) {
            if (!followStart(source, imu, opt, 0.0, sinks, own, error)) return false;
            start = &own;
        }
        if (start) {
            follow = start->odometry;
            lag0 = start->lag;
            out.stats.mount_found = start->mount_found;
            out.stats.mount_seconds = start->took;
        }
        if (lag0 != 0) {
            shifted = imu;
            for (ImuSample& s : shifted) s.t -= lag0;
        }
    }

    // ---- following ----
    const double t_run = now_s();
    Odometry odo(follow, shifted.empty() ? imu : shifted);
    odo.setRider(sinks.rider);
    double first_t = 0;
    bool any = false;
    {
        SweepJoiner join(opt.join_below, opt.sweep_seconds, [&](Sweep& s) {
            if (cancelled()) return false;
            if (!any) {
                first_t = s.t0;
                any = true;
            }
            if (sinks.before_sweep) sinks.before_sweep(s.t0 + s.span);
            odo.add(s);
            if (sinks.after_sweep) sinks.after_sweep(odo);
            if (sinks.progress) sinks.progress(0, s.t0 - first_t, total_seconds);
            return true;
        });
        const bool ok = source([&](Sweep& s) { return join.add(s); }, error);
        if (!ok) {
            if (error.empty()) error = "cancelled";
            return false;
        }
        if (!join.flush() && cancelled()) {
            error = "cancelled";
            return false;
        }
    }
    odo.setRider(nullptr);
    if (sinks.followed && !sinks.followed(odo)) {
        error = "given up";
        return false;
    }
    Track& track = odo.track();
    if (track.sweeps.size() < 2) {
        error = spirula::i18n::msg::lidar::slam_lost.get();
        return false;
    }
    SlamStats& st = out.stats;
    st.sweeps = (int)track.sweeps.size();
    std::vector<float> rms;
    for (const SweepState& s : track.sweeps) {
        st.tracked += s.tracked ? 1 : 0;
        st.sighted += s.sighted;
        if (s.tracked && s.matched > 0) rms.push_back(s.rms);
    }
    if (st.tracked < 2 || st.tracked < st.sweeps - st.tracked) {
        error = spirula::i18n::msg::lidar::slam_lost.get();
        return false;
    }
    if (!rms.empty()) {
        std::nth_element(rms.begin(), rms.begin() + rms.size() / 2, rms.end());
        st.rms = rms[rms.size() / 2];
    }
    st.path = track.sweeps.back().path;
    st.duration = track.end() - track.begin();
    st.submaps = (int)odo.map().submaps.size();
    st.map_points = odo.map().size();
    st.gravity = track.imu ? track.sweeps.back().g.norm() : 0.0;
    st.lag = track.imu ? lag0 + track.sweeps.back().lag : 0.0;
    if (track.imu) {
        st.mount_deg = so3Log(track.sweeps.back().R_imu).norm() * 57.29577951308232;
        st.arm = track.sweeps.back().p_imu;
    }
    st.drift = track.imu ? track.sweeps.back().drift : 0.0;

    // +Z up: against gravity, as the whole recording has it.
    Lean lean;
    if (track.imu) {
        const std::vector<ImuSample>& read = shifted.empty() ? imu : shifted;
        const Vec3 pull = pullOver(track, read, odo.up() * -9.81);
        rotateTrack(track, turnTo(pull.normalized() * -1.0, Vec3{0, 0, 1}));
        if (opt.level) lean = leanOver(track, read, pull.norm());
    }
    st.follow_seconds = now_s() - t_run;

    if (!lean.t.empty()) st.levelled = levelTrack(track, odo.map().submaps, lean, sinks.cancel);
    if (cancelled()) {
        error = "cancelled";
        return false;
    }

    // ---- the places it came back to ----
    if (opt.loops) {
        const double t_loops = now_s();
        LoopOptions lo = opt.closing;
        lo.cancel = sinks.cancel;
        const LoopStats ls = closeLoops(track, odo.map().submaps, odo.keys(), lo);
        if (cancelled()) {
            error = "cancelled";
            return false;
        }
        st.loops = ls.closed;
        st.loops_tried = ls.tried;
        st.loop_shift = ls.worst_shift;
        st.loop_turn = ls.worst_turn;
        st.loop_moved = ls.moved >= 0.01 ? ls.moved : 0.0;
        st.loop_seconds = now_s() - t_loops;
    }

    // ---- the cloud ----
    if (opt.dense) {
        const double t_cloud = now_s();
        if (sinks.closed) sinks.closed(track);
        DenseCloud cloud(opt.cloud);
        std::vector<float> body, range, world, inten;
        std::vector<uint32_t> src;
        SweepJoiner join(opt.join_below, opt.sweep_seconds, [&](Sweep& s) {
            if (cancelled()) return false;
            const double t1 = s.t0 + s.span;
            const int k = track.sweepAt(t1);
            if (k < 0 || std::fabs(track.sweeps[(size_t)k].t1 - t1) > 1e-6) return true;
            if (sinks.progress) sinks.progress(1, s.t0 - first_t, total_seconds);
            if (!track.sweeps[(size_t)k].tracked) return true;
            Odometry::deskew(s, track, k, true, opt.odometry.blind, body, range, &src);
            const Mat3 R = track.sweepR((size_t)k);
            const Vec3 p = track.sweepP((size_t)k);
            const size_t n = range.size();
            world.resize(n * 3);
            inten.resize(n);
            for (size_t i = 0; i < n; i++) {
                const Vec3 x = mul(R, Vec3{body[i * 3], body[i * 3 + 1], body[i * 3 + 2]}) + p;
                world[i * 3] = (float)x.x;
                world[i * 3 + 1] = (float)x.y;
                world[i * 3 + 2] = (float)x.z;
                inten[i] = s.points[src[i]].intensity;
            }
            cloud.add(world.data(), range.data(), inten.data(), (uint32_t)n, (uint32_t)k);
            if (sinks.laid) sinks.laid(track, (size_t)k, world.data(), inten.data(), n);
            return true;
        });
        const bool ok = source([&](Sweep& s) { return join.add(s); }, error);
        if (!ok || (!join.flush() && cancelled())) {
            if (error.empty()) error = "cancelled";
            return false;
        }
        cloud.finish(opt.min_sweeps, out.xyz, out.intensity);
        if (out.intensity.empty()) {
            error = spirula::i18n::msg::lidar::err_no_points.get();
            return false;
        }
        st.cloud_points = out.intensity.size();
        st.cloud_seconds = now_s() - t_cloud;
    }
    out.track = std::move(track);
    return true;
}

}  // namespace sfm::lidar
