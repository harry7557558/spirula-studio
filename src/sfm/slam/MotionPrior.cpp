// MotionPrior.cpp -- see MotionPrior.h.

#include "sfm/slam/MotionPrior.h"

#include <cmath>

namespace sfm::slam {

namespace {

constexpr double kGravity = 9.81;
constexpr double kNoise = 0.02;        // m/s^2/sqrt(Hz)
constexpr double kUpError = 0.01;      // radians the fitted up may lean
constexpr double kMaxSigma = 0.03;     // relative, of a scale worth holding to

ImuPair pairOf(const SensorTimeline& imu, double sign, const SensorFrame& a, const SensorFrame& b, int j) {
    ImuPair p;
    p.j = j;
    p.k = j + 1;
    p.P = imu.preintegrate(a.t, b.t, {0, 0, 0}, {0, 0, 0}, sign);
    p.has_preint = p.P.ok();
    return p;
}

}  // namespace

MotionFit fitMotion(const std::vector<SensorFrame>& frames, const SensorTimeline& imu, const Mat3& X, double sign) {
    MotionFit out;
    std::vector<Vec3> votes;
    for (const SensorFrame& f : frames)
        if (f.up.ok) votes.push_back(mul(transpose(f.R), mul(X, f.up.up)));
    const UpConsensus up = consensusUp(votes);
    if (!up.ok || up.spread_deg > 12.0) return out;
    std::vector<ImuPair> pairs;
    for (size_t k = 1; k < frames.size(); k++) {
        if (frames[k].t - frames[k - 1].t > 0.6) continue;
        const ImuPair p = pairOf(imu, sign, frames[k - 1], frames[k], (int)k - 1);
        if (p.has_preint) pairs.push_back(p);
    }
    const std::vector<ImuTriple> triples = imuTriples(pairs);
    if (triples.size() < 30) return out;
    ImuGroupView g;
    g.frames = &frames;
    g.pairs = &pairs;
    g.triples = &triples;
    g.X = X;
    const ImuScaleFit fit = solveImuScale({g}, up.up);
    if (!(fit.s > 0) || !(fit.sigma <= kMaxSigma * fit.s)) return out;
    // Gravity left free must come out as gravity, or the poses are not metres of anything.
    if (std::fabs(fit.g_norm - kGravity) > 0.05 * kGravity || fit.g_angle_deg > 3.0) return out;
    out.ok = true;
    out.s = fit.s;
    out.sigma = fit.sigma / fit.s;
    out.up = up.up;
    out.bg = fit.bg;
    out.ba = fit.ba;
    return out;
}

bool motionPrior(const MotionFit& fit, const SensorTimeline& imu, const Mat3& X, double sign,
                 const SensorFrame& i, const SensorFrame& j, const SensorFrame& k, BundleMotionPrior& out) {
    const std::vector<SensorFrame> fr{i, j, k};
    const std::vector<ImuPair> pairs{pairOf(imu, sign, i, j, 0), pairOf(imu, sign, j, k, 1)};
    const std::vector<ImuTriple> t = imuTriples(pairs);
    if (t.size() != 1) return false;
    const ImuTripleTerms T = imuTripleTerms(fr, pairs, t[0], X, fit.bg, fit.ba, {0, 0, 0});
    const Vec3 want = T.Q - fit.up * (kGravity * T.Gs);
    out.d1 = pairs[0].P.dt;
    out.d2 = pairs[1].P.dt;
    out.want = want * (1.0 / fit.s);
    const double lean = kUpError * kGravity * T.Gs, size = fit.sigma * want.norm();
    out.sigma = std::sqrt(imuTripleNoise(kNoise, pairs, t[0]) + lean * lean + size * size) / fit.s;
    return out.sigma > 0;
}

}  // namespace sfm::slam
