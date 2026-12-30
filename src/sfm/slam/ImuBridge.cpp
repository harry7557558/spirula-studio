// ImuBridge.cpp -- see ImuBridge.h.

#include "sfm/slam/ImuBridge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "sfm/map/ImuScale.h"

namespace sfm::slam {

namespace {

constexpr double kDeg = M_PI / 180.0;
const Vec3 kGravity{0, 0, -9.81};

class Bridge {
public:
    Bridge(Trajectory& tr, ChunkClouds clouds, const SensorTimeline& imu, const Mat3& X, double sign, double dt,
           const ImuBridgeOptions& opt)
        : tr_(tr), clouds_(clouds), imu_(imu), X_(X), sign_(sign), dt_(dt), opt_(opt) {}

    ImuBridgeStats run() {
        ImuBridgeStats st;
        for (int a = 0; a >= 0 && a < (int)tr_.chunks.size();) {
            const int b = next(a);
            if (b < 0) {
                a++;
                continue;
            }
            const size_t from = end(a, true), to = end(b, false);
            const double gap = tr_.frames[to].t - tr_.frames[from].t;
            st.gaps++;
            if (gap <= 0 || gap > opt_.max_gap || !join(a, b, from, to)) {
                a = b;
                continue;
            }
            st.joined++;
            st.seconds += gap;
        }
        if (st.joined) dropEmptyChunks(tr_, clouds_);
        return st;
    }

private:
    bool firm(int c) const { return tr_.chunks[(size_t)c].metric && tr_.chunks[(size_t)c].upright; }
    // The chunk that follows `a` in time, both in metres; -1 where none does.
    int next(int a) const {
        if (!firm(a) || end(a, true) == SIZE_MAX) return -1;
        for (size_t s = end(a, true) + 1; s < tr_.frames.size(); s++)
            if (tr_.frames[s].chunk >= 0 && tr_.frames[s].chunk != a)
                return firm(tr_.frames[s].chunk) && end(tr_.frames[s].chunk, false) != SIZE_MAX ? tr_.frames[s].chunk : -1;
        return -1;
    }
    // Its last frame the map posed, or its first.
    size_t end(int c, bool last) const {
        size_t out = SIZE_MAX;
        for (size_t s = tr_.chunks[(size_t)c].first; s <= tr_.chunks[(size_t)c].last && s < tr_.frames.size(); s++)
            if (tr_.frames[s].chunk == c && tr_.frames[s].status == FrameStatus::Tracked) {
                out = s;
                if (!last) return out;
            }
        return out;
    }
    double clock(size_t s) const { return tr_.frames[s].t + dt_; }
    Mat3 body(size_t s) const { return mul(transpose(tr_.frames[s].R), X_); }   // world <- IMU

    // What the gyro and the accelerometer read at rest, over the seconds
    // either side of a gap.
    void bias(const std::vector<std::pair<size_t, int>>& sides) {
        std::vector<double> N(9, 0.0), rhs(3, 0.0);
        const double w0 = 1.0 / (opt_.bias_sigma * opt_.bias_sigma);
        for (int k = 0; k < 3; k++) N[(size_t)k * 4] = w0;
        std::vector<Vec3> rate;
        for (const auto& side : sides) {
            // A second at a time: how much further it turned than the camera.
            for (double t0 = 0; t0 + 1 < opt_.bias_window; t0 += 1) {
                const size_t s0 = along(side.first, side.second, t0), s1 = along(side.first, side.second, t0 + 1);
                if (s0 == SIZE_MAX || s1 == SIZE_MAX || s0 == s1) break;
                const size_t lo = std::min(s0, s1), hi = std::max(s0, s1);
                Mat3 dR;
                if (!imu_.rotationBetween(clock(lo), clock(hi), dR, sign_)) continue;
                const Mat3 seen = mul(transpose(body(lo)), body(hi));
                rate.push_back(so3Log(mul(transpose(seen), dR)) * (1.0 / (tr_.frames[hi].t - tr_.frames[lo].t)));
            }
        }
        bg_ = {middle(rate, 0), middle(rate, 1), middle(rate, 2)};
        for (const auto& side : sides) {
            std::vector<SensorFrame> fr;
            const int chunk = tr_.frames[side.first].chunk;
            for (size_t s = side.first; s < tr_.frames.size(); s = (size_t)((std::ptrdiff_t)s + side.second)) {
                const TrackedFrame& f = tr_.frames[s];
                if (f.chunk != chunk || std::fabs(f.t - tr_.frames[side.first].t) > opt_.bias_window) break;
                if (f.status == FrameStatus::Tracked && (fr.empty() || std::fabs(f.t + dt_ - fr.back().t) >= 0.18)) {
                    SensorFrame sf;
                    sf.t = f.t + dt_;
                    sf.R = f.R;
                    sf.c = f.c;
                    fr.push_back(sf);
                }
                if (s == 0) break;
            }
            if (side.second < 0) std::reverse(fr.begin(), fr.end());
            std::vector<ImuPair> pairs;
            for (size_t k = 1; k < fr.size(); k++) {
                ImuPair p;
                p.j = (int)k - 1;
                p.k = (int)k;
                if (fr[k].t - fr[k - 1].t > 0.6) continue;
                p.P = imu_.preintegrate(fr[k - 1].t, fr[k].t, bg_, {0, 0, 0}, sign_);
                p.has_preint = p.P.ok();
                if (p.has_preint) pairs.push_back(p);
            }
            for (const ImuTriple& t : imuTriples(pairs)) {
                const ImuTripleTerms T = imuTripleTerms(fr, pairs, t, X_, {0, 0, 0}, {0, 0, 0}, {0, 0, 0});
                // A pose is good to some millimetres, which here outweighs the sensor's own noise.
                const double d = pairs[(size_t)t.p1].P.dt, pose = 0.005 * 2.5 * d;
                const double w = 1.0 / (imuTripleNoise(0.02, pairs, t) + pose * pose);
                const Vec3 e = T.L - T.Q - kGravity * T.Gs;
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 3; c++) {
                        for (int k = 0; k < 3; k++) N[(size_t)r * 3 + c] += w * T.Ja[(size_t)k * 3 + r] * T.Ja[(size_t)k * 3 + c];
                        rhs[(size_t)r] += w * T.Ja[(size_t)c * 3 + r] * (c == 0 ? e.x : c == 1 ? e.y : e.z);
                    }
            }
        }
        const std::vector<double> x = solveNormalPinv(N, rhs, 3);
        ba_ = {x[0], x[1], x[2]};
    }

    // The slot `seconds` from `s` the way given, in its chunk and posed.
    size_t along(size_t s, int way, double seconds) const {
        for (size_t k = s; k < tr_.frames.size(); k = (size_t)((std::ptrdiff_t)k + way)) {
            const TrackedFrame& f = tr_.frames[k];
            if (f.chunk != tr_.frames[s].chunk) break;
            if (std::fabs(f.t - tr_.frames[s].t) >= seconds && f.status == FrameStatus::Tracked) return k;
            if (k == 0) break;
        }
        return SIZE_MAX;
    }
    static double middle(const std::vector<Vec3>& v, int axis) {
        if (v.size() < 5) return 0;
        std::vector<double> x;
        for (const Vec3& e : v) x.push_back(axis == 0 ? e.x : axis == 1 ? e.y : e.z);
        std::nth_element(x.begin(), x.begin() + (std::ptrdiff_t)(x.size() / 2), x.end());
        return x[x.size() / 2];
    }

    // The camera's velocity at slot `s`, from the frames of its chunk up to a
    // window before it (`way` -1) or after.
    bool velocity(size_t s, int way, Vec3& v) const {
        const TrackedFrame& f = tr_.frames[s];
        Vec3 sum{0, 0, 0};
        double weight = 0;
        for (size_t k = s; k < tr_.frames.size(); k = (size_t)((std::ptrdiff_t)k + way)) {
            const TrackedFrame& g = tr_.frames[k];
            const double T = std::fabs(g.t - f.t);
            if (g.chunk != f.chunk || T > opt_.window) break;
            if (T > 0.15 && g.status == FrameStatus::Tracked) {
                const Preintegration P = way < 0 ? imu_.preintegrate(clock(k), clock(s), bg_, ba_, sign_)
                                                 : imu_.preintegrate(clock(s), clock(k), bg_, ba_, sign_);
                if (P.ok()) {
                    const Vec3 moved = way < 0 ? f.c - g.c + kGravity * (0.5 * T * T) + mul(body(k), P.dv * T - P.dp)
                                               : g.c - f.c - kGravity * (0.5 * T * T) - mul(body(s), P.dp);
                    sum = sum + moved * T;
                    weight += T * T;
                }
            }
            if (k == 0) break;
        }
        if (weight < 0.3) return false;
        v = sum * (1.0 / weight);
        return true;
    }

    bool join(int a, int b, size_t from, size_t to) {
        bias({{from, -1}, {to, 1}});
        Vec3 va, vb;
        if (!velocity(from, -1, va) || !velocity(to, 1, vb)) return false;
        Preintegration P = imu_.preintegrate(clock(from), clock(to), bg_, ba_, sign_);
        if (!P.ok()) return false;
        const TrackedFrame A = tr_.frames[from], B = tr_.frames[to];
        const double T = B.t - A.t;
        const Mat3 Qa = body(from);
        // b's world in a's: the gyro turns the camera across, and both know up.
        auto across = [&] { return so3Log(mul(Qa, mul(P.dR, mul(transpose(X_), B.R)))); };
        Vec3 w = across();
        const double tilt = std::hypot(w.x, w.y);
        // Its lean on arrival is the gyro's, taken out evenly on the way: half a
        // degree of it is 0.3 m/s of gravity after four seconds.
        bg_ = bg_ + mul(transpose(mul(Qa, P.dR)), Vec3{w.x, w.y, 0}) * (1.0 / T);
        P = imu_.preintegrate(clock(from), clock(to), bg_, ba_, sign_);
        w = across();
        const Mat3 W = so3Exp({0, 0, w.z});
        const Vec3 v1 = mul(W, vb), v0 = va + kGravity * T + mul(Qa, P.dv);
        const double miss = (v1 - v0).norm();
        const bool ok = tilt <= opt_.tilt_deg * kDeg && miss <= opt_.meet + opt_.meet_rate * T;
        const Vec3 ahead = A.c + va * T + kGravity * (0.5 * T * T) + mul(Qa, P.dp);
        const Vec3 back = A.c + v1 * T - kGravity * (0.5 * T * T) - mul(Qa, P.dv * T - P.dp);
        const Vec3 at = (ahead + back) * 0.5;
        if (opt_.verbose)
            std::fprintf(stderr, "[slam] frames %lld..%lld: %.1f s the IMU alone crossed, %.2f m, the ends %.2f m/s and "
                         "%.1f deg from meeting, bias %.3f %.3f %.3f m/s2, %.2f deg/s: %s\n", (long long)A.index, (long long)B.index, T,
                         (at - A.c).norm(), miss, tilt / kDeg, ba_.x, ba_.y, ba_.z, bg_.norm() / kDeg, ok ? "joined" : "left apart");
        if (!ok) return false;
        layChunk(tr_, clouds_, a, b, W, at - mul(W, B.c), 1.0);
        fill(a, from, to, va, at - ahead);
        return true;
    }

    // The frames between take the path integrated from the near side, what it
    // missed the far one by shared out as a steady push would have caused it.
    void fill(int chunk, size_t from, size_t to, const Vec3& v, const Vec3& missed) {
        const TrackedFrame A = tr_.frames[from], B = tr_.frames[to];
        const Mat3 Qa = body(from);
        const double T = B.t - A.t;
        const Vec3 turn_missed = so3Log(mul(B.R, transpose(turned(from, to))));
        for (size_t s = from + 1; s < to; s++) {
            TrackedFrame& f = tr_.frames[s];
            const double t = f.t - A.t, u = t / T;
            const Preintegration P = imu_.preintegrate(clock(from), clock(s), bg_, ba_, sign_);
            if (!P.ok()) continue;
            f.chunk = chunk;
            f.status = FrameStatus::Bridged;
            f.keyframe = false;
            f.piece = 0;
            f.R = mul(so3Exp(turn_missed * u), turned(from, s));
            f.c = A.c + v * t + kGravity * (0.5 * t * t) + mul(Qa, P.dp) + missed * (u * u);
            f.depth = (float)(A.depth * (1 - u) + B.depth * u);
            f.near_depth = (float)(A.near_depth * (1 - u) + B.near_depth * u);
            f.path = A.path + (f.c - A.c).norm();
        }
    }
    Mat3 turned(size_t from, size_t s) const {
        const Preintegration P = imu_.preintegrate(clock(from), clock(s), bg_, ba_, sign_);
        return P.ok() ? mul(X_, mul(transpose(P.dR), transpose(body(from)))) : tr_.frames[from].R;
    }

    Trajectory& tr_;
    ChunkClouds clouds_;
    const SensorTimeline& imu_;
    const Mat3 X_;
    const double sign_, dt_;
    const ImuBridgeOptions opt_;
    Vec3 bg_{0, 0, 0}, ba_{0, 0, 0};
};

}  // namespace

ImuBridgeStats bridgeChunks(Trajectory& tr, ChunkClouds clouds, const SensorTimeline& imu, const Mat3& X,
                            double sign, double time_offset, const ImuBridgeOptions& opt) {
    clouds.resize(tr.chunks.size());
    if (tr.chunks.size() < 2 || !imu.canPreintegrate()) return {};
    return Bridge(tr, clouds, imu, X, sign, time_offset, opt).run();
}

}  // namespace sfm::slam
