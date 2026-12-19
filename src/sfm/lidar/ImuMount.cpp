#include "sfm/lidar/ImuMount.h"

#include <algorithm>
#include <cmath>

#include "sfm/core/Pose.h"

namespace sfm::lidar {

namespace {

double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
    return v[v.size() / 2];
}

Mat3 wahba(const Mat3& M) {
    const Svd3 s = svd3(M);
    Mat3 D = mat3Identity();
    D[8] = det3(mul(s.U, transpose(s.V))) < 0 ? -1.0 : 1.0;
    return mul(mul(s.U, D), transpose(s.V));
}

// The gyro summed from its first sample: the IMU's frame at any time, in
// the frame it started in.
struct GyroTurn {
    const std::vector<ImuSample>& imu;
    std::vector<Mat3> Q;

    explicit GyroTurn(const std::vector<ImuSample>& s) : imu(s), Q(s.size(), mat3Identity()) {
        for (size_t j = 0; j + 1 < imu.size(); j++) {
            const double dt = std::min(0.1, imu[j + 1].t - imu[j].t);
            Q[j + 1] = mul(Q[j], so3Exp(imu[j].w * dt));
        }
    }
    bool at(double t, Mat3& R) const {
        if (imu.size() < 2 || t < imu.front().t || t > imu.back().t) return false;
        const size_t j = (size_t)(std::upper_bound(imu.begin(), imu.end(), t,
                                                   [](double v, const ImuSample& s) { return v < s.t; }) -
                                  imu.begin()) - 1;
        R = mul(Q[j], so3Exp(imu[j].w * std::min(0.1, t - imu[j].t)));
        return true;
    }
    bool between(double a, double b, Vec3& turn) const {
        Mat3 Ra, Rb;
        if (!at(a, Ra) || !at(b, Rb)) return false;
        turn = so3Log(mul(transpose(Ra), Rb));
        return true;
    }
};

}  // namespace

ImuMount fitImuMount(const Track& lidar, const std::vector<ImuSample>& imu) {
    ImuMount out;
    const size_t n = lidar.sweeps.size();
    if (n < 30 || imu.size() < 100) return out;
    const GyroTurn gyro(imu);
    std::vector<double> t(n);
    for (size_t k = 0; k < n; k++) t[k] = lidar.sweeps[k].t1;

    // ---- the lag: where the sizes of the two's turns agree, which needs no rotation ----
    auto unlike = [&](double lag, int& used) {
        double sum = 0;
        used = 0;
        for (size_t k = 0; k + 2 < n; k++) {
            Vec3 b;
            if (t[k + 2] - t[k] > 0.5 || !gyro.between(t[k] + lag, t[k + 2] + lag, b)) continue;
            const double a = so3Log(mul(transpose(lidar.sweepR(k)), lidar.sweepR(k + 2))).norm();
            sum += std::min(0.1, std::fabs(a - b.norm()));
            used++;
        }
        return used ? sum / used : 1e9;
    };
    {
        std::vector<double> xs, ys;
        int used = 0, most = 0;
        for (double l = -0.3; l <= 0.3 + 1e-9; l += 0.01) {
            xs.push_back(l);
            ys.push_back(unlike(l, used));
            most = std::max(most, used);
        }
        const size_t best = (size_t)(std::min_element(ys.begin(), ys.end()) - ys.begin());
        // A cost with no clear low says nothing: the clocks are taken to agree.
        if (most >= 20 && ys[best] < 0.7 * median(ys) && best > 0 && best + 1 < ys.size()) {
            const double a = ys[best - 1], b = ys[best], c = ys[best + 1], den = a - 2 * b + c;
            out.lag = xs[best] + (den > 1e-12 ? 0.5 * (a - c) / den : 0.0) * 0.01;
        }
    }

    // ---- the rotation: a = R b over half-second turns ----
    struct Pair {
        Vec3 a, b;
    };
    std::vector<Pair> pairs;
    Mat3 spread{};
    for (size_t k = 0; k + 5 < n; k++) {
        Vec3 b;
        if (t[k + 5] - t[k] > 1.0 || !gyro.between(t[k] + out.lag, t[k + 5] + out.lag, b)) continue;
        const Vec3 a = so3Log(mul(transpose(lidar.sweepR(k)), lidar.sweepR(k + 5)));
        const double na = a.norm(), nb = b.norm();
        if (nb < 0.05 || nb > 2.0 || std::fabs(na - nb) > 0.3 * std::max(na, nb) + 0.02) continue;
        pairs.push_back({a, b});
        const Vec3 u = a.normalized();
        const double o[9] = {u.x * u.x, u.x * u.y, u.x * u.z, u.y * u.x, u.y * u.y, u.y * u.z, u.z * u.x, u.z * u.y, u.z * u.z};
        for (size_t i = 0; i < 9; i++) spread[i] += o[i];
    }
    out.pairs = (int)pairs.size();
    if (pairs.size() < 15) return out;
    Mat3 R = mat3Identity();
    double sigma = 0.05;
    std::vector<double> err;
    for (int it = 0; it < 8; it++) {
        Mat3 M{};
        err.clear();
        for (const Pair& p : pairs) {
            const double e = (p.a - mul(R, p.b)).norm();
            const double w = it == 0 ? 1.0 : 1.0 / (1.0 + (e / sigma) * (e / sigma));
            const double o[9] = {p.a.x * p.b.x, p.a.x * p.b.y, p.a.x * p.b.z, p.a.y * p.b.x, p.a.y * p.b.y,
                                 p.a.y * p.b.z, p.a.z * p.b.x, p.a.z * p.b.y, p.a.z * p.b.z};
            for (size_t i = 0; i < 9; i++) M[i] += w * o[i];
            err.push_back(e);
        }
        R = wahba(M);
        if (it > 0) sigma = std::max(0.005, 1.5 * median(err));
    }
    err.clear();
    std::vector<double> size;
    for (const Pair& p : pairs) {
        err.push_back((p.a - mul(R, p.b)).norm());
        size.push_back(p.a.norm());
    }
    out.agree = median(err);
    out.R = R;
    out.ok = out.agree < 0.25 * median(size) + 0.01;
    if (!out.ok) return out;

    // ---- turned about one axis: the angle about it, by the accelerometer ----
    std::vector<double> S(spread.begin(), spread.end()), w, V;
    for (double& v : S) v /= (double)pairs.size();
    jacobiEigenSymmetric(S, 3, w, V);
    int top = 0, low = 0;
    for (int k = 1; k < 3; k++) {
        if (w[(size_t)k] > w[(size_t)top]) top = k;
        if (w[(size_t)k] < w[(size_t)low]) low = k;
    }
    const int mid = 3 - top - low;
    if (top == low || w[(size_t)mid] >= 0.03) return out;
    const Vec3 axis{V[(size_t)top], V[(size_t)(3 + top)], V[(size_t)(6 + top)]};

    // Per second of the track: the LiDAR's change of speed, and what turns the
    // IMU's readings into it, K vec(R) (columns stacked) + g dt.
    struct Span {
        Vec3 dv;
        double dt;
        double K[27];
    };
    std::vector<Span> spans;
    auto speed = [&](size_t k) { return (lidar.sweepP(k + 2) - lidar.sweepP(k - 2)) * (1.0 / (t[k + 2] - t[k - 2])); };
    for (size_t k = 2; k + 12 < n; k += 5) {
        if (t[k + 10] - t[k] > 1.5 || t[k + 2] - t[k - 2] > 0.6 || t[k + 12] - t[k + 8] > 0.6) continue;
        Span s{};
        s.dv = speed(k + 10) - speed(k);
        s.dt = t[k + 10] - t[k];
        size_t j = (size_t)(std::lower_bound(imu.begin(), imu.end(), t[k] + out.lag,
                                             [](const ImuSample& a, double v) { return a.t < v; }) - imu.begin());
        bool whole = j < imu.size();
        for (; j + 1 < imu.size() && imu[j].t < t[k + 10] + out.lag; j++) {
            const double dt = imu[j + 1].t - imu[j].t;
            Mat3 Rl;
            Vec3 pl;
            if (dt > 0.1 || !lidar.poseAt(imu[j].t - out.lag, Rl, pl)) {
                whole = false;
                break;
            }
            const double a[3] = {imu[j].a.x, imu[j].a.y, imu[j].a.z};
            for (int c = 0; c < 3; c++)
                for (int r = 0; r < 3; r++)
                    for (int m = 0; m < 3; m++) s.K[r * 9 + c * 3 + m] += dt * a[c] * Rl[(size_t)(r * 3 + m)];
        }
        if (whole) spans.push_back(s);
    }
    if (spans.size() < 20) return out;
    auto misfit = [&](const Mat3& Rc) {
        std::vector<Vec3> left;
        Vec3 num{0, 0, 0};
        double den = 0;
        for (const Span& s : spans) {
            Vec3 pred{0, 0, 0};
            for (int r = 0; r < 3; r++) {
                double v = 0;
                for (int c = 0; c < 3; c++)
                    for (int m = 0; m < 3; m++) v += s.K[r * 9 + c * 3 + m] * Rc[(size_t)(m * 3 + c)];
                (&pred.x)[r] = v;
            }
            left.push_back(s.dv - pred);
            num = num + left.back() * s.dt;
            den += s.dt * s.dt;
        }
        const Vec3 g = num * (1.0 / den);
        std::vector<double> e;
        for (size_t i = 0; i < spans.size(); i++) e.push_back((left[i] - g * spans[i].dt).norm());
        return median(e);
    };
    std::vector<double> cost;
    double best = 0, least = 1e300;
    for (int step = 0; step < 72; step++) {
        const double a = step * (2.0 * 3.14159265358979323846 / 72.0);
        cost.push_back(misfit(mul(so3Exp(axis * a), R)));
        if (cost.back() < least) {
            least = cost.back();
            best = a;
        }
    }
    // A low that does not stand out says nothing: the gyro's answer stays.
    if (!(least < 0.8 * median(cost))) return out;
    for (double a = best - 0.08; a <= best + 0.08 + 1e-9; a += 0.01) {
        const double c = misfit(mul(so3Exp(axis * a), R));
        if (c < least) {
            least = c;
            best = a;
        }
    }
    out.R = mul(so3Exp(axis * best), R);
    out.by_force = true;
    return out;
}

}  // namespace sfm::lidar
