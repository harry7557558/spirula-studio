#include "sfm/lidar/LidarSlam.h"

#include <algorithm>
#include <chrono>
#include <cmath>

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

// Up from the whole recording rather than as the filter ended with it. Between
// three sweeps a second apart the IMU's change of speed is what it read, less
// its bias, plus gravity's pull: solved for the last two over every such three.
Vec3 upOver(const Track& track, const std::vector<ImuSample>& imu, const Vec3& fallback) {
    const size_t n = track.sweeps.size();
    if (n < 40 || imu.size() < 100) return fallback;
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
    auto imuAt = [&](size_t k) { return track.sweeps[k].p + mul(track.sweeps[k].R, last.p_imu); };
    // Unknowns: gravity, then the bias in the LiDAR's axes, held near none.
    double N[36] = {0}, rhs[6] = {0};
    for (int i = 3; i < 6; i++) N[i * 6 + i] = 1.0 / (0.3 * 0.3);
    const double weight = 1.0 / (0.01 * 0.01);
    int rows = 0;
    for (size_t k = stride; k + stride < n; k += std::max<size_t>(1, stride / 2)) {
        const double ta = track.sweeps[k - stride].t1, tb = track.sweeps[k].t1, tc = track.sweeps[k + stride].t1;
        const double h1 = tb - ta, h2 = tc - tb;
        if (h1 < 0.2 || h2 < 0.2 || h1 > 3.0 || h2 > 3.0) continue;
        Vec3 sum{0, 0, 0};
        double M[9] = {0}, covered = 0;
        auto it = std::lower_bound(read.begin(), read.end(), ta, [](const Reading& r, double t) { return r.t < t; });
        for (; it != read.end() && it->t < tc; ++it) {
            const double w = (it->t < tb ? (it->t - ta) / h1 : (tc - it->t) / h2) * it->dt;
            sum = sum + it->f * w;
            for (int i = 0; i < 9; i++) M[i] += it->R[(size_t)i] * w;
            covered += w;
        }
        if (std::fabs(covered - 0.5 * (h1 + h2)) > 0.02 * (h1 + h2)) continue;
        const Vec3 d = (imuAt(k + stride) - imuAt(k)) * (1.0 / h2) - (imuAt(k) - imuAt(k - stride)) * (1.0 / h1) - sum;
        const double y[3] = {d.x, d.y, d.z};
        double A[18] = {0};
        for (int r = 0; r < 3; r++) {
            A[r * 6 + r] = covered;
            for (int c = 0; c < 3; c++) A[r * 6 + 3 + c] = -M[r * 3 + c];
        }
        for (int r = 0; r < 3; r++)
            for (int i = 0; i < 6; i++) {
                rhs[i] += weight * A[r * 6 + i] * y[r];
                for (int j = 0; j < 6; j++) N[i * 6 + j] += weight * A[r * 6 + i] * A[r * 6 + j];
            }
        rows++;
    }
    if (rows < 8 || !cholesky(6, N)) return fallback;
    cholSolve(6, N, rhs);
    const Vec3 g{rhs[0], rhs[1], rhs[2]};
    if (std::fabs(g.norm() - 9.81) > 0.5) return fallback;
    return g.normalized() * -1.0;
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

bool runLidarSlam(const SweepSource& source, const std::vector<ImuSample>& imu,
                  double total_seconds, const SlamOptions& opt, const SlamSinks& sinks,
                  SlamResult& out, std::string& error) {
    out = SlamResult();
    error.clear();
    auto cancelled = [&] { return sinks.cancel && sinks.cancel->load(); };

    // ---- how the IMU is mounted, from a stretch followed without it ----
    const double t_follow = now_s();
    OdometryOptions follow = opt.odometry;
    std::vector<ImuSample> shifted;
    double lag0 = 0;
    if (opt.find_mount && imu.size() >= 100) {
        Odometry alone(opt.odometry, {});
        double turned = 0;
        Mat3 last = mat3Identity();
        // Enough to tell: a full turn's worth, or two minutes.
        SweepJoiner join(opt.join_below, opt.sweep_seconds, [&](Sweep& s) {
            if (cancelled()) return false;
            if (!alone.add(s)) return true;
            const std::vector<SweepState>& done = alone.track().sweeps;
            turned += so3Log(mul(transpose(last), done.back().R)).norm();
            last = done.back().R;
            return !(done.size() >= 1200 || (done.size() >= 150 && turned > 8.0));
        });
        std::string stopped;
        if (!source([&](Sweep& s) { return join.add(s); }, stopped) && !stopped.empty()) {
            error = stopped;
            return false;
        }
        if (cancelled()) {
            error = "cancelled";
            return false;
        }
        const ImuMount mount = fitImuMount(alone.track(), imu);
        // A built-in IMU is square to its LiDAR: left as it is.
        if (mount.ok && so3Log(mount.R).norm() > 0.1) {
            follow.R_imu = mount.R;
            follow.turn_sigma = 0.05;
            follow.arm_sigma = 0.15;
            out.stats.mount_deg = so3Log(mount.R).norm() * 57.29577951308232;
        }
        if (mount.ok && std::fabs(mount.lag) > 0.03) {
            lag0 = mount.lag;
            shifted = imu;
            for (ImuSample& s : shifted) s.t -= lag0;
        }
    }

    out.stats.mount_seconds = now_s() - t_follow;

    // ---- following ----
    Odometry odo(follow, shifted.empty() ? imu : shifted);
    double first_t = 0;
    bool any = false;
    {
        SweepJoiner join(opt.join_below, opt.sweep_seconds, [&](Sweep& s) {
            if (cancelled()) return false;
            if (!any) {
                first_t = s.t0;
                any = true;
            }
            odo.add(s);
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
        if (s.tracked && s.matched > 0) rms.push_back(s.rms);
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
    st.drift = track.imu ? track.sweeps.back().drift : 0.0;

    // +Z up: against gravity, as the whole recording has it.
    if (track.imu) rotateTrack(track, turnTo(upOver(track, shifted.empty() ? imu : shifted, odo.up()), Vec3{0, 0, 1}));
    st.follow_seconds = now_s() - t_follow - st.mount_seconds;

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
        st.loop_moved = track.closed_p.empty() ? 0.0 : ls.moved;
        st.loop_seconds = now_s() - t_loops;
    }

    // ---- the cloud ----
    if (opt.dense) {
        const double t_cloud = now_s();
        DenseCloud cloud(opt.cloud);
        std::vector<float> body, range, world, inten;
        std::vector<uint32_t> src;
        SweepJoiner join(opt.join_below, opt.sweep_seconds, [&](Sweep& s) {
            if (cancelled()) return false;
            const double t1 = s.t0 + s.span;
            const int k = track.sweepAt(t1);
            if (k < 0 || std::fabs(track.sweeps[(size_t)k].t1 - t1) > 1e-6) return true;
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
            if (sinks.progress) sinks.progress(1, s.t0 - first_t, total_seconds);
            return true;
        });
        const bool ok = source([&](Sweep& s) { return join.add(s); }, error);
        if (!ok || (!join.flush() && cancelled())) {
            if (error.empty()) error = "cancelled";
            return false;
        }
        cloud.finish(opt.min_sweeps, out.xyz, out.intensity);
        st.cloud_points = out.intensity.size();
        st.cloud_seconds = now_s() - t_cloud;
    }
    out.track = std::move(track);
    return true;
}

}  // namespace sfm::lidar
