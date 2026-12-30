#include "sfm/lidar/Odometry.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "sfm/ba/CpuParallel.h"
#include "sfm/lidar/Dense.h"

namespace sfm::lidar {

namespace {

constexpr int N = 25;
constexpr int kTh = 0, kP = 3, kV = 6, kBg = 9, kBa = 12, kG = 15, kPhi = 18, kArm = 21, kLag = 24;
// The states a return's residual depends on: the pose and the clocks' lag.
constexpr int kSeen = 7;
constexpr int kSeenAt[kSeen] = {kTh, kTh + 1, kTh + 2, kP, kP + 1, kP + 2, kLag};
constexpr double kGravity = 9.80665;

Vec3 at3(const double* v, int i) { return {v[i], v[i + 1], v[i + 2]}; }

void addBlock(double* F, int r, int c, const Mat3& M, double s) {
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) F[(r + i) * N + c + j] += M[(size_t)(i * 3 + j)] * s;
}

// The rotation taking unit `a` to unit `b` by the shortest turn.
Mat3 turnTo(const Vec3& a, const Vec3& b) {
    const Vec3 axis = a.cross(b);
    const double s = axis.norm(), c = a.dot(b);
    if (s < 1e-9) {
        if (c > 0) return mat3Identity();
        // Opposite: half a turn about anything perpendicular.
        const Vec3 other = std::fabs(a.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        return so3Exp(a.cross(other).normalized() * 3.14159265358979323846);
    }
    return so3Exp(axis * (std::atan2(s, c) / s));
}

}  // namespace

// ============================================================================
// Track
// ============================================================================

int Track::sweepAt(double t) const {
    if (sweeps.empty() || t < sweeps.front().t0 - 1e-6 || t > sweeps.back().t1 + 1e-6) return -1;
    size_t lo = 0, hi = sweeps.size() - 1;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (sweeps[mid].t1 < t) lo = mid + 1;
        else hi = mid;
    }
    return (int)lo;
}

void Track::predicted(int k, double t, Mat3& R, Vec3& p) const {
    const SweepState& s = sweeps[(size_t)k];
    const MotionSample* m = motion.data() + s.motion;
    const uint32_t n = s.motions;
    // Before this sweep's own interval the sweep before it knows better.
    if (t < m[0].t && k > 0) {
        const SweepState& b = sweeps[(size_t)k - 1];
        const double start = motion[b.motion].t;
        predicted(k - 1, t, R, p);
        const double f = b.t1 > start ? std::min(1.0, std::max(0.0, (t - start) / (b.t1 - start))) : 1.0;
        R = mul(R, so3Exp(b.fix_r * f));
        p = p + b.fix_p * f;
        return;
    }
    uint32_t lo = 0, hi = n - 1;
    while (lo + 1 < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if (m[mid].t <= t) lo = mid;
        else hi = mid;
    }
    const MotionSample& a = m[lo];
    const MotionSample& b = m[std::min(lo + 1, n - 1)];
    const double tau = std::min(std::max(t, m[0].t), m[n - 1].t) - a.t;
    R = mul(a.R, so3Exp(b.w * tau));
    p = a.p + a.v * tau + b.a * (0.5 * tau * tau);
}

bool Track::poseAt(double t, Mat3& R, Vec3& p) const {
    const int k = sweepAt(t);
    if (k < 0) return false;
    const SweepState& s = sweeps[(size_t)k];
    const double start = motion[s.motion].t;
    const double f = s.t1 > start ? std::min(1.0, std::max(0.0, (t - start) / (s.t1 - start))) : 1.0;
    predicted(k, t, R, p);
    if (t >= start) {
        R = mul(R, so3Exp(s.fix_r * f));
        p = p + s.fix_p * f;
    }
    if (closed_R.empty()) return true;
    // What closing loops did to this sweep's end, and to the one before.
    auto delta = [&](size_t i, Mat3& dR, Vec3& dt) {
        dR = mul(closed_R[i], transpose(sweeps[i].R));
        dt = closed_p[i] - mul(dR, sweeps[i].p);
    };
    Mat3 dR;
    Vec3 dt;
    delta((size_t)k, dR, dt);
    if (k > 0 && f < 1.0) {
        Mat3 aR;
        Vec3 at;
        delta((size_t)k - 1, aR, at);
        dR = mul(aR, so3Exp(so3Log(mul(transpose(aR), dR)) * f));
        dt = at + (dt - at) * f;
    }
    R = mul(dR, R);
    p = mul(dR, p) + dt;
    return true;
}

// ============================================================================
// Un-skewing
// ============================================================================

void Odometry::deskew(const Sweep& sweep, const Track& track, int k, bool final_poses,
                      double blind, std::vector<float>& xyz, std::vector<float>& range,
                      std::vector<uint32_t>* source) {
    xyz.clear();
    range.clear();
    if (source) source->clear();
    const size_t n = sweep.points.size();
    xyz.reserve(n * 3);
    range.reserve(n);
    auto pose = [&](double t, Mat3& R, Vec3& p) {
        if (final_poses) {
            if (!track.poseAt(t, R, p)) {
                R = track.sweepR((size_t)k);
                p = track.sweepP((size_t)k);
            }
        } else {
            track.predicted(k, t, R, p);
        }
    };
    const double t1 = sweep.t0 + sweep.span;
    Mat3 Re;
    Vec3 pe;
    pose(t1, Re, pe);
    const Mat3 Ret = transpose(Re);
    // Poses a millisecond apart, in the last instant's frame; between two the
    // turn is first order (under 0.1 mm at 10 m and 5 rad/s).
    const int cells = std::max(1, (int)std::ceil(sweep.span / 1e-3));
    const double dt = sweep.span > 0 ? sweep.span / cells : 1.0;
    struct Knot {
        Mat3 R;
        Vec3 p;
    };
    std::vector<Knot> knots((size_t)cells + 1);
    for (int i = 0; i <= cells; i++) {
        Mat3 R;
        Vec3 p;
        pose(sweep.t0 + i * dt, R, p);
        knots[(size_t)i].R = mul(Ret, R);
        knots[(size_t)i].p = mul(Ret, p - pe);
    }
    std::vector<Vec3> turn((size_t)cells), move((size_t)cells);
    for (int i = 0; i < cells; i++) {
        turn[(size_t)i] = so3Log(mul(transpose(knots[(size_t)i].R), knots[(size_t)i + 1].R));
        move[(size_t)i] = knots[(size_t)i + 1].p - knots[(size_t)i].p;
    }
    const double blind2 = blind * blind;
    for (size_t i = 0; i < n; i++) {
        const Point& q = sweep.points[i];
        const double r2 = (double)q.x * q.x + (double)q.y * q.y + (double)q.z * q.z;
        if (!(r2 >= blind2) || !std::isfinite(r2)) continue;
        const Vec3 xl{q.x, q.y, q.z};
        const double u = sweep.span > 0 ? std::min(std::max((double)q.t / dt, 0.0), (double)cells) : 0.0;
        const int c = std::min((int)u, cells - 1);
        const double f = u - c;
        const Knot& kn = knots[(size_t)c];
        const Vec3 th = turn[(size_t)c] * f;
        const Vec3 x = mul(kn.R, xl + th.cross(xl)) + kn.p + move[(size_t)c] * f;
        xyz.push_back((float)x.x);
        xyz.push_back((float)x.y);
        xyz.push_back((float)x.z);
        range.push_back((float)std::sqrt(r2));
        if (source) source->push_back((uint32_t)i);
    }
}

// ============================================================================
// The filter
// ============================================================================

Odometry::Odometry(const OdometryOptions& opt, const std::vector<ImuSample>& imu)
    : opt_(opt), imu_(imu), has_imu_(imu.size() >= 16) {
    thin_.share = 2.0f * opt_.map.share;
    track_.imu = has_imu_;
    track_.upright = has_imu_;
    gate_boost_ = has_imu_ ? 1.0 : 4.0;
}

void Odometry::imuAt(double t, Vec3& w, Vec3& a) {
    if (!has_imu_) {
        w = a = Vec3{0, 0, 0};
        return;
    }
    while (imu_at_ + 1 < imu_.size() && imu_[imu_at_ + 1].t <= t) imu_at_++;
    while (imu_at_ > 0 && imu_[imu_at_].t > t) imu_at_--;
    const ImuSample& s0 = imu_[imu_at_];
    if (imu_at_ + 1 >= imu_.size() || t <= s0.t) {
        w = s0.w;
        a = s0.a;
        return;
    }
    const ImuSample& s1 = imu_[imu_at_ + 1];
    // Across a gap the last reading stands.
    const double f = s1.t - s0.t < 0.1 ? (t - s0.t) / (s1.t - s0.t) : 0.0;
    w = s0.w + (s1.w - s0.w) * f;
    a = s0.a + (s1.a - s0.a) * f;
}

void Odometry::initialise(double t) {
    x_ = State();
    x_.t = t;
    x_.R_imu = opt_.R_imu;
    x_.p_imu = opt_.p_imu;
    rate_before_t_ = -1;
    auto diag = [&](int at, double var) {
        for (int i = 0; i < 3; i++) x_.P[(at + i) * N + at + i] = var;
    };
    diag(kTh, 1e-8);   // the world frame is this pose: nothing to be unsure of
    diag(kP, 1e-8);
    if (!has_imu_) {
        // The rate rides in the gyro bias (w = -bg) and nothing accelerates.
        diag(kV, 9.0);
        diag(kBg, 1.0);
        return;
    }
    // Up and the gyro's bias from the readings about the first sweep.
    Vec3 sw, sa, sw2, sa2;
    int n = 0;
    for (const ImuSample& s : imu_) {
        if (s.t < t - 0.5) continue;
        if (s.t > t + 0.1 && n >= 8) break;
        sw = sw + s.w;
        sa = sa + s.a;
        sw2 = sw2 + Vec3{s.w.x * s.w.x, s.w.y * s.w.y, s.w.z * s.w.z};
        sa2 = sa2 + Vec3{s.a.x * s.a.x, s.a.y * s.a.y, s.a.z * s.a.z};
        n++;
    }
    const Vec3 mw = sw * (1.0 / n), ma = sa * (1.0 / n);
    const double var_w = (sw2.x + sw2.y + sw2.z) / n - mw.dot(mw);
    const double var_a = (sa2.x + sa2.y + sa2.z) / n - ma.dot(ma);
    const bool still = var_w < 0.03 * 0.03 && var_a < 0.5 * 0.5 && mw.norm() < 0.1 &&
                       std::fabs(ma.norm() - kGravity) < 1.0;
    if (ma.norm() > 1.0) x_.R = turnTo(mul(x_.R_imu, ma).normalized(), Vec3{0, 0, 1});
    x_.g = {0, 0, -kGravity};
    if (still) x_.bg = mw;
    diag(kV, still ? 0.02 * 0.02 : 1.0);
    diag(kBg, still ? 2e-3 * 2e-3 : 0.02 * 0.02);
    diag(kBa, 0.1 * 0.1);
    diag(kPhi, opt_.turn_sigma * opt_.turn_sigma);
    diag(kArm, opt_.arm_sigma * opt_.arm_sigma);
    x_.P[kLag * N + kLag] = opt_.lag_sigma * opt_.lag_sigma;
    // Moving, the mean specific force is not up: gravity stays open sideways.
    const double side = still ? 0.1 : 1.5;
    x_.P[(kG + 0) * N + kG + 0] = side * side;
    x_.P[(kG + 1) * N + kG + 1] = side * side;
    x_.P[(kG + 2) * N + kG + 2] = 0.2 * 0.2;
}

void Odometry::pushMotion(const Vec3& w, const Vec3& a) {
    track_.motion.push_back({x_.t - x_.lag, x_.R, x_.p, x_.v, w, a});
}

// One IMU reading's worth of motion. The state is the LiDAR's: the IMU's rate
// is turned into its frame, and its acceleration is brought from where the
// IMU sits to the LiDAR's origin (the turn's centripetal and tangential parts).
void Odometry::step(double dt, const Vec3& w_meas, const Vec3& a_meas) {
    const Vec3 wi = w_meas - x_.bg;
    const Vec3 ai = a_meas - x_.ba;
    const Vec3 w = mul(x_.R_imu, wi);
    const Vec3 f = mul(x_.R_imu, ai);
    Vec3 alpha{0, 0, 0};
    const double mid = x_.t + 0.5 * dt;
    if (rate_before_t_ >= 0 && mid - rate_before_t_ > 1e-4 && mid - rate_before_t_ < 0.05)
        alpha = mul(x_.R_imu, (w_meas - rate_before_) * (1.0 / (mid - rate_before_t_)));
    rate_before_ = w_meas;
    rate_before_t_ = mid;
    const Mat3 Wx = crossMatrix(w);
    Mat3 lever = mul(Wx, Wx);
    const Mat3 Ax = crossMatrix(alpha);
    for (size_t i = 0; i < 9; i++) lever[i] += Ax[i];
    const Vec3 fl = f - mul(lever, x_.p_imu);
    const Vec3 acc = mul(x_.R, fl) + x_.g;

    std::vector<double> F((size_t)N * N, 0.0), FP((size_t)N * N);
    for (int i = 0; i < N; i++) F[(size_t)(i * N + i)] = 1.0;
    const Mat3 I = mat3Identity();
    const Mat3 back = so3Exp(w * -dt);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) F[(size_t)((kTh + i) * N + kTh + j)] = back[(size_t)(i * 3 + j)];
    addBlock(F.data(), kTh, kBg, x_.R_imu, -dt);
    addBlock(F.data(), kTh, kPhi, mul(x_.R_imu, crossMatrix(wi)), -dt);
    addBlock(F.data(), kP, kV, I, dt);
    addBlock(F.data(), kV, kTh, mul(x_.R, crossMatrix(fl)), -dt);
    addBlock(F.data(), kV, kBa, mul(x_.R, x_.R_imu), -dt);
    addBlock(F.data(), kV, kG, I, dt);
    addBlock(F.data(), kV, kPhi, mul(mul(x_.R, x_.R_imu), crossMatrix(ai)), -dt);
    addBlock(F.data(), kV, kArm, mul(x_.R, lever), -dt);

    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++) {
            double s = 0;
            for (int k = 0; k < N; k++) s += F[(size_t)(i * N + k)] * x_.P[k * N + j];
            FP[(size_t)(i * N + j)] = s;
        }
    for (int i = 0; i < N; i++)
        for (int j = i; j < N; j++) {
            double s = 0;
            for (int k = 0; k < N; k++) s += FP[(size_t)(i * N + k)] * F[(size_t)(j * N + k)];
            x_.P[i * N + j] = x_.P[j * N + i] = s;
        }
    const double qg = has_imu_ ? opt_.gyro_noise * opt_.gyro_noise : 0.0;
    const double qa = has_imu_ ? opt_.accel_noise * opt_.accel_noise : 1.0;
    const double qbg = has_imu_ ? opt_.gyro_walk * opt_.gyro_walk : 1.0;
    const double qba = has_imu_ ? opt_.accel_walk * opt_.accel_walk : 0.0;
    for (int i = 0; i < 3; i++) {
        x_.P[(kTh + i) * N + kTh + i] += qg * dt;
        x_.P[(kV + i) * N + kV + i] += qa * dt;
        x_.P[(kBg + i) * N + kBg + i] += qbg * dt;
        x_.P[(kBa + i) * N + kBa + i] += qba * dt;
    }
    if (has_imu_) x_.P[kLag * N + kLag] += opt_.lag_walk * opt_.lag_walk * dt;

    x_.p = x_.p + x_.v * dt + acc * (0.5 * dt * dt);
    x_.v = x_.v + acc * dt;
    x_.R = mul(x_.R, so3Exp(w * dt));
    x_.t += dt;
    pushMotion(w, acc);
}

void Odometry::propagate(double t_end) {
    while (x_.t < t_end - 1e-9) {
        double next = std::min(t_end, x_.t + (has_imu_ ? 0.02 : 0.01));
        if (has_imu_) {
            while (imu_at_ + 1 < imu_.size() && imu_[imu_at_ + 1].t <= x_.t + 1e-9) imu_at_++;
            if (imu_at_ + 1 < imu_.size() && imu_[imu_at_ + 1].t > x_.t)
                next = std::min(next, imu_[imu_at_ + 1].t);
        }
        const double dt = next - x_.t;
        Vec3 w, a;
        imuAt(x_.t + 0.5 * dt, w, a);
        step(dt, w, a);
    }
}

bool mapPlane(const OdometryMap& map, const float q[3], float reach, const std::vector<uint8_t>* eligible,
              float n[3], float& d, float& nearest2) {
    Nearest best(5, reach * reach);
    if (eligible && !eligible->empty())
        map.forest.nearest(q, best, [&](uint32_t id) { return (*eligible)[map.submap[id]] != 0; });
    else
        map.forest.nearest(q, best);
    nearest2 = best.count ? best.d2[0] : -1.0f;
    if (best.count < 5) return false;
    double c[3] = {0, 0, 0};
    for (int k = 0; k < 5; k++)
        for (int a = 0; a < 3; a++) c[a] += map.xyz[(size_t)best.id[k] * 3 + a];
    for (double& v : c) v /= 5.0;
    double C[9] = {};
    for (int k = 0; k < 5; k++) {
        double e[3];
        for (int a = 0; a < 3; a++) e[a] = map.xyz[(size_t)best.id[k] * 3 + a] - c[a];
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++) C[a * 3 + b] += e[a] * e[b] / 5.0;
    }
    double w[3], V[9];
    jacobiEigenSymmetric(C, 3, w, V);
    int o[3] = {0, 1, 2};
    std::sort(o, o + 3, [&](int a, int b) { return w[a] < w[b]; });
    const double thick = std::sqrt(std::max(0.0, w[o[0]]));
    const double mid = std::sqrt(std::max(0.0, w[o[1]])), wide = std::sqrt(std::max(0.0, w[o[2]]));
    // A surface: thin against its extent, and not five points in a row.
    if (thick > 0.06 || thick > 0.3 * mid || mid < 0.15 * wide) return false;
    for (int a = 0; a < 3; a++) n[a] = (float)V[a * 3 + o[0]];
    d = -(float)(n[0] * c[0] + n[1] * c[1] + n[2] * c[2]);
    return true;
}

void Odometry::findPlanes(const std::vector<float>& pts, const std::vector<float>& range,
                          const Mat3& R, const Vec3& p, std::vector<Plane>& planes) const {
    const int n = (int)range.size();
    planes.assign((size_t)n, Plane());
    if (n == 0) return;
    const int grain = 64;
    bacpu::Pool::get().run((n + grain - 1) / grain, [&](int task, int) {
        const int lo = task * grain, hi = std::min(n, lo + grain);
        for (int i = lo; i < hi; i++) {
            const Vec3 xw = mul(R, Vec3{pts[(size_t)i * 3], pts[(size_t)i * 3 + 1], pts[(size_t)i * 3 + 2]}) + p;
            const float q[3] = {(float)xw.x, (float)xw.y, (float)xw.z};
            const float reach = std::min(3.0f, std::max(1.0f, 4.0f * opt_.map.at(range[(size_t)i])));
            Plane& pl = planes[(size_t)i];
            pl.ok = mapPlane(map_, q, reach, &eligible_, pl.n, pl.d, pl.nearest2);
        }
    });
}

bool Odometry::fit(const std::vector<float>& pts, const std::vector<float>& range, const Vec3& rate,
                   std::vector<Plane>& planes, SweepState& out) {
    const size_t n = range.size();
    const State prior = x_;
    std::vector<double> Pinv((size_t)N * N), A((size_t)N * N), Lw((size_t)N * N);
    {
        std::vector<double> Preg(prior.P, prior.P + N * N);
        for (int i = 0; i < N; i++) Preg[(size_t)(i * N + i)] += 1e-12;
        if (!spdInverse(N, Preg.data(), Pinv.data())) return false;
    }
    const double inv_var = 1.0 / (opt_.point_sigma * opt_.point_sigma);
    const double huber = 2.0 * opt_.point_sigma;
    Mat3 R_seen = mat3Identity();
    Vec3 p_seen;
    bool seen = false;
    // The sweep's end read later on the IMU's clock than it was propagated to:
    // the LiDAR is that much further along its turn.
    double lag = 0;
    out.matched = 0;
    out.rms = 0;
    double seen_info[36] = {};
    for (int it = 0; it < opt_.iterations; it++) {
        const Mat3 R = mul(x_.R, so3Exp(rate * lag));
        const Vec3 p = x_.p + x_.v * lag;
        // Planes are found again once the pose has left where they were found.
        if (!seen || so3Log(mul(transpose(R_seen), R)).norm() > 2e-3 || (p - p_seen).norm() > 0.01) {
            findPlanes(pts, range, R, p, planes);
            R_seen = R;
            p_seen = p;
            seen = true;
        }
        double H[kSeen * kSeen] = {}, g[kSeen] = {}, sum2 = 0;
        int used = 0;
        const Mat3 Rt = transpose(R);
        for (size_t i = 0; i < n; i++) {
            const Plane& pl = planes[i];
            if (!pl.ok) continue;
            const Vec3 xl{pts[i * 3], pts[i * 3 + 1], pts[i * 3 + 2]};
            const Vec3 xw = mul(R, xl) + p;
            const Vec3 nn{pl.n[0], pl.n[1], pl.n[2]};
            const double r = nn.dot(xw) + pl.d;
            const double gate = std::max(0.05, gate_boost_ * 0.11 * std::sqrt(std::max(1.0f, range[i])));
            if (std::fabs(r) > gate) continue;
            const double w = std::fabs(r) > huber ? huber / std::fabs(r) : 1.0;
            const Vec3 jt = xl.cross(mul(Rt, nn));
            // The lag is read off the turn alone: along the path it would
            // soak up whatever the velocity is out by.
            const double J[kSeen] = {jt.x, jt.y, jt.z, nn.x, nn.y, nn.z, has_imu_ ? jt.dot(rate) : 0.0};
            for (int a = 0; a < kSeen; a++) {
                g[a] += w * J[a] * r;
                for (int b = a; b < kSeen; b++) H[a * kSeen + b] += w * J[a] * J[b];
            }
            sum2 += r * r;
            used++;
        }
        // What a camera riding along saw holds the same pose.
        double Hs[36] = {}, gs[6] = {};
        seen_rows_ = rider_ ? rider_->rows(R, p, Hs, gs) : 0;
        if (used + seen_rows_ < 30) {
            x_ = prior;
            return false;
        }
        out.matched = used;
        out.rms = used ? (float)std::sqrt(sum2 / used) : 0.0f;
        // Of the pose alone, a return: the place's part turned into the LiDAR's axes.
        for (int a = 0; a < 6; a++)
            for (int b = 0; b < 6; b++)
                seen_info[a * 6 + b] = (H[std::min(a, b) * kSeen + std::max(a, b)] + Hs[a * 6 + b] / inv_var) /
                                       std::max(1, used);
        Mat3 lo, mid;
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++) {
                lo[(size_t)(a * 3 + b)] = seen_info[(a + 3) * 6 + b + 3];
                mid[(size_t)(a * 3 + b)] = seen_info[(a + 3) * 6 + b];
            }
        lo = mul(mul(Rt, lo), R);
        mid = mul(Rt, mid);
        for (int a = 0, at = 0; a < 6; a++)
            for (int b = 0; b <= a; b++, at++)
                out.info[at] = (float)(a < 3 ? seen_info[a * 6 + b]
                                             : b < 3 ? mid[(size_t)((a - 3) * 3 + b)] : lo[(size_t)((a - 3) * 3 + b - 3)]);
        double d[N];
        const Vec3 parts[8] = {so3Log(mul(transpose(prior.R), x_.R)), x_.p - prior.p, x_.v - prior.v,
                               x_.bg - prior.bg, x_.ba - prior.ba, x_.g - prior.g,
                               so3Log(mul(transpose(prior.R_imu), x_.R_imu)), x_.p_imu - prior.p_imu};
        for (int b = 0; b < 8; b++) {
            d[b * 3] = parts[b].x;
            d[b * 3 + 1] = parts[b].y;
            d[b * 3 + 2] = parts[b].z;
        }
        d[kLag] = lag;
        A = Pinv;
        double rhs[N];
        for (int i = 0; i < N; i++) {
            double sum = 0;
            for (int k = 0; k < N; k++) sum += Pinv[(size_t)(i * N + k)] * d[k];
            rhs[i] = -sum;
        }
        for (int a = 0; a < kSeen; a++) {
            rhs[kSeenAt[a]] -= g[a] * inv_var;
            for (int b = a; b < kSeen; b++) {
                A[(size_t)(kSeenAt[a] * N + kSeenAt[b])] += H[a * kSeen + b] * inv_var;
                if (b != a) A[(size_t)(kSeenAt[b] * N + kSeenAt[a])] += H[a * kSeen + b] * inv_var;
            }
        }
        for (int a = 0; a < 6; a++) {
            rhs[a] -= gs[a];
            for (int b = 0; b < 6; b++) A[(size_t)(a * N + b)] += Hs[a * 6 + b];
        }
        // ... and reads the lag off the turn as the returns do: left out, what
        // the two disagree by on the turn would be taken for the clocks'.
        if (has_imu_ && seen_rows_ > 0) {
            const double w[3] = {rate.x, rate.y, rate.z};
            double across = 0;
            for (int a = 0; a < 6; a++) {
                double h = 0;
                for (int b = 0; b < 3; b++) h += Hs[a * 6 + b] * w[b];
                A[(size_t)(a * N + kLag)] += h;
                A[(size_t)(kLag * N + a)] += h;
                if (a < 3) across += w[a] * h;
            }
            A[(size_t)(kLag * N + kLag)] += across;
            for (int a = 0; a < 3; a++) rhs[kLag] -= w[a] * gs[a];
        }
        // Gravity is as strong as it is anywhere; only its direction is open.
        if (has_imu_ && x_.g.norm() > 1.0) {
            const double gn = x_.g.norm(), e = gn - kGravity, wg = 1.0 / (0.03 * 0.03);
            const double u[3] = {x_.g.x / gn, x_.g.y / gn, x_.g.z / gn};
            for (int a = 0; a < 3; a++) {
                rhs[kG + a] -= wg * u[a] * e;
                for (int b = 0; b < 3; b++) A[(size_t)((kG + a) * N + kG + b)] += wg * u[a] * u[b];
            }
        }
        Lw = A;
        if (!cholesky(N, Lw.data())) {
            x_ = prior;
            return false;
        }
        cholSolve(N, Lw.data(), rhs);
        x_.R = mul(x_.R, so3Exp(at3(rhs, kTh)));
        x_.p = x_.p + at3(rhs, kP);
        x_.v = x_.v + at3(rhs, kV);
        x_.bg = x_.bg + at3(rhs, kBg);
        x_.ba = x_.ba + at3(rhs, kBa);
        x_.g = x_.g + at3(rhs, kG);
        x_.R_imu = mul(x_.R_imu, so3Exp(at3(rhs, kPhi)));
        x_.p_imu = x_.p_imu + at3(rhs, kArm);
        lag += rhs[kLag];
        if (at3(rhs, kTh).norm() < 2e-5 && at3(rhs, kP).norm() < 2e-4) break;
    }
    if (!spdInverse(N, A.data(), x_.P)) {
        x_ = prior;
        return false;
    }
    // The state moves on to where the sweep's end really was on the IMU's clock.
    lag = std::min(0.02, std::max(-0.02, lag));
    x_.R = mul(x_.R, so3Exp(rate * lag));
    x_.p = x_.p + x_.v * lag;
    x_.t += lag;
    x_.lag += lag;
    return true;
}

void Odometry::insert(const std::vector<float>& pts, const std::vector<float>& range,
                      const std::vector<Plane>& planes, bool all) {
    const OdometryMap::Submap& sm = map_.submaps.back();
    const uint32_t id = (uint32_t)map_.submaps.size() - 1;
    const Mat3 St = transpose(sm.R);
    for (size_t i = 0; i < range.size(); i++) {
        if (!all) {
            const float s = opt_.map.at(range[i]);
            if (planes[i].nearest2 >= 0 && planes[i].nearest2 < s * s) continue;
        }
        const Vec3 xw = mul(x_.R, Vec3{pts[i * 3], pts[i * 3 + 1], pts[i * 3 + 2]}) + x_.p;
        const Vec3 xl = mul(St, xw - sm.p);
        for (double v : {xw.x, xw.y, xw.z}) map_.xyz.push_back((float)v);
        for (double v : {xl.x, xl.y, xl.z}) map_.local.push_back((float)v);
        map_.submap.push_back(id);
    }
    map_.forest.grow(map_.xyz.data(), (uint32_t)map_.size());
}

bool Odometry::add(const Sweep& sweep) {
    if (sweep.points.size() < 50) return false;
    const double t1 = sweep.t0 + sweep.span;
    if (!started_) initialise(sweep.t0);
    // The clocks have drifted on since the last sweep.
    if (started_ && has_imu_ && !track_.sweeps.empty()) {
        if (track_.sweeps.size() % 50 == 0) drift_ = clockDrift();
        x_.lag += drift_ * (t1 - track_.sweeps.back().t1);
    }
    const double lag = x_.lag;
    if (started_ && t1 + lag <= x_.t + 1e-6) return false;

    SweepState s;
    s.t0 = sweep.t0;
    s.t1 = t1;
    s.lag = lag;
    s.motion = (uint32_t)track_.motion.size();
    pushMotion({}, {});
    propagate(t1 + lag);
    s.motions = (uint32_t)track_.motion.size() - s.motion;
    s.R = x_.R;
    s.p = x_.p;
    const Vec3 rate = track_.motion.back().w;
    track_.sweeps.push_back(s);
    const int k = (int)track_.sweeps.size() - 1;
    seen_rows_ = 0;
    if (rider_) rider_->observe(track_, k);

    std::vector<float> all_xyz, all_range;
    deskew(sweep, track_, k, false, opt_.blind, all_xyz, all_range);
    // A dense sensor is strided down before neighbours are looked for.
    const size_t stride = std::max<size_t>(1, all_range.size() / 40000);
    if (stride > 1) {
        size_t w = 0;
        for (size_t i = 0; i < all_range.size(); i += stride, w++) {
            std::memcpy(&all_xyz[w * 3], &all_xyz[i * 3], 12);
            all_range[w] = all_range[i];
        }
        all_range.resize(w);
        all_xyz.resize(w * 3);
    }
    const std::vector<uint32_t> keep =
        thinByRange(all_xyz.data(), all_range.data(), (uint32_t)all_range.size(), thin_, scratch_);
    std::vector<float> pts(keep.size() * 3), range(keep.size());
    for (size_t i = 0; i < keep.size(); i++) {
        std::memcpy(&pts[i * 3], &all_xyz[(size_t)keep[i] * 3], 12);
        range[i] = all_range[keep[i]];
    }
    // Hold the count near its target by the share of range kept apart.
    if (!keep.empty()) {
        const double want = std::sqrt((double)keep.size() / std::max(1, opt_.target_points));
        thin_.share = (float)std::min(0.2, std::max((double)opt_.map.share,
                                                    thin_.share * std::min(1.5, std::max(0.67, want))));
    }

    SweepState& out = track_.sweeps.back();
    out.points = (int)range.size();
    if (!range.empty()) {
        std::vector<float> sorted = range;
        std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
        out.depth = sorted[sorted.size() / 2];
        std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 4, sorted.end());
        out.near_depth = sorted[sorted.size() / 4];
        scale_ = scale_ > 0 ? scale_ + 0.1f * (out.depth - scale_) : out.depth;
    }
    const Mat3 R_pred = x_.R;
    const Vec3 p_pred = x_.p;
    std::vector<Plane> planes;
    if (!started_) {
        started_ = true;
        map_.submaps.push_back({0, 0, x_.R, x_.p, 0.0, 0.0});
        path_anchor_ = x_.p;
        insert(pts, range, planes, true);
        out.tracked = true;
    } else if (range.size() >= 30 || rider_) {
        if (opt_.window > 0) {
            eligible_.assign(map_.submaps.size(), 1);
            for (size_t i = 0; i + 1 < map_.submaps.size(); i++)
                eligible_[i] = path_ - map_.submaps[i + 1].path <= opt_.window;
        }
        out.tracked = fit(pts, range, rate, planes, out);
        if (out.tracked) {
            // A new submap opens before its first points go in.
            const OdometryMap::Submap& sm = map_.submaps.back();
            if ((size_t)k - sm.first_sweep >= 5 && views_ - sm.views > opt_.submap_views)
                map_.submaps.push_back({(size_t)k, (size_t)k, x_.R, x_.p, path_, views_});
            insert(pts, range, planes, false);
        }
    }
    out.R = x_.R;
    out.p = x_.p;
    out.v = x_.v;
    out.bg = x_.bg;
    out.ba = x_.ba;
    out.g = x_.g;
    out.R_imu = x_.R_imu;
    out.p_imu = x_.p_imu;
    out.lag = x_.lag;
    out.drift = drift_;
    out.fix_r = so3Log(mul(transpose(R_pred), x_.R));
    out.fix_p = x_.p - p_pred;
    // How far the prediction was out sets how wide the next gate opens.
    const double dev = out.fix_p.norm() + 5.0 * out.fix_r.norm();
    gate_boost_ = std::min(6.0, std::max({1.0, 0.8 * gate_boost_, dev / 0.05}));
    const double step = (x_.p - path_anchor_).norm(), scale = std::max(0.1f, scale_);
    if (step > 0.02 * scale) {
        path_ += step;
        views_ += step / scale;
        path_anchor_ = x_.p;
    }
    out.path = path_;
    out.views = views_;
    out.scale = (float)scale;
    out.submap = (int)map_.submaps.size() - 1;
    map_.submaps.back().last_sweep = (size_t)k;
    // Far enough on, or turned enough, to see something of its own.
    if (out.tracked && (keys_.empty() || (x_.p - key_p_).norm() > opt_.key_views * scale ||
                        so3Log(mul(transpose(key_R_), x_.R)).norm() > opt_.key_turn)) {
        Keyframe key;
        key.sweep = (uint32_t)k;
        const size_t step = std::max<size_t>(1, range.size() / 1500);
        for (size_t i = 0; i < range.size(); i += step)
            key.xyz.insert(key.xyz.end(), &pts[i * 3], &pts[i * 3] + 3);
        keys_.push_back(std::move(key));
        key_R_ = x_.R;
        key_p_ = x_.p;
    }
    out.sighted = seen_rows_;
    if (rider_) rider_->settle(track_, k, map_, opt_.map);
    return true;
}

void Odometry::mount(Mat3& R_imu, Vec3& p_imu, double& lag, double& turn_sigma, double& arm_sigma,
                     double& lag_sigma) const {
    R_imu = x_.R_imu;
    p_imu = x_.p_imu;
    lag = x_.lag;
    double turn = 0, arm = 0;
    for (int i = 0; i < 3; i++) {
        turn = std::max(turn, x_.P[(kPhi + i) * N + kPhi + i]);
        arm = std::max(arm, x_.P[(kArm + i) * N + kArm + i]);
    }
    turn_sigma = std::sqrt(turn);
    arm_sigma = std::sqrt(arm);
    lag_sigma = std::sqrt(std::max(0.0, x_.P[kLag * N + kLag]));
}

// The slope of the lag over the last while, when it is one a clock could have.
double Odometry::clockDrift() const {
    const double end = track_.sweeps.back().t1;
    double n = 0, st = 0, sl = 0, stt = 0, stl = 0, first = end;
    for (size_t k = track_.sweeps.size(); k-- > 0;) {
        const SweepState& s = track_.sweeps[k];
        if (end - s.t1 > opt_.drift_window) break;
        const double t = s.t1 - end;
        n += 1;
        st += t;
        sl += s.lag;
        stt += t * t;
        stl += t * s.lag;
        first = s.t1;
    }
    const double det = n * stt - st * st;
    if (end - first < 0.5 * opt_.drift_window || det <= 0) return drift_;
    const double slope = (n * stl - st * sl) / det;
    if (std::fabs(slope) < opt_.drift_least) return 0;
    return std::min(2e-3, std::max(-2e-3, slope));
}

Vec3 Odometry::up() const {
    if (!has_imu_ || x_.g.norm() < 1.0) return {0, 0, 1};
    return x_.g.normalized() * -1.0;
}

}  // namespace sfm::lidar
