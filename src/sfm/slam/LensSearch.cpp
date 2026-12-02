// LensSearch.cpp -- see LensSearch.h.

#include "sfm/slam/LensSearch.h"

#include "core/Env.h"

#include "sfm/core/Pose.h"
#include "sfm/geometry/AbsolutePose.h"
#include "sfm/geometry/TwoView.h"
#include "sfm/slam/LocalBundle.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sfm::slam {

namespace {

constexpr double kDeg = M_PI / 180.0;
constexpr int kFrames = 8;   // frames a decision is made on

double medianOf(std::vector<double>& v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
    return v[v.size() / 2];
}

double angleBetween(const Vec3& a, const Vec3& b) {
    return std::atan2(a.cross(b).norm(), a.dot(b));
}

// The rotation taking most of `a` onto `b`: two-pair samples, then a
// least-squares refit on what agreed. Returns the inlier count.
int fitRotation(const std::vector<Vec3>& a, const std::vector<Vec3>& b, double thr, unsigned seed,
                Mat3& R, std::vector<char>& mask) {
    const size_t n = a.size();
    mask.assign(n, 0);
    if (n < 6) return 0;
    auto frameOf = [](const Vec3& u, const Vec3& v, Mat3& F) {
        const Vec3 w = u.cross(v);
        if (w.norm() < 1e-6) return false;
        const Vec3 z = w.normalized(), y = z.cross(u);
        F = {u.x, y.x, z.x, u.y, y.y, z.y, u.z, y.z, z.z};
        return true;
    };
    auto count = [&](const Mat3& M, std::vector<char>* out) {
        int c = 0;
        for (size_t i = 0; i < n; i++) {
            const bool in = angleBetween(mul(M, a[i]), b[i]) < thr;
            if (out) (*out)[i] = in;
            c += in ? 1 : 0;
        }
        return c;
    };
    uint64_t rng = 0x9E3779B97F4A7C15ull ^ seed;
    auto next = [&]() {
        rng ^= rng << 13;
        rng ^= rng >> 7;
        rng ^= rng << 17;
        return (size_t)(rng % n);
    };
    int best = 0;
    R = mat3Identity();
    for (int trial = 0; trial < 150; trial++) {
        const size_t i = next(), j = next();
        Mat3 Fa, Fb;
        if (i == j || !frameOf(a[i], a[j], Fa) || !frameOf(b[i], b[j], Fb)) continue;
        const Mat3 M = mul(Fb, transpose(Fa));
        const int c = count(M, nullptr);
        if (c > best) {
            best = c;
            R = M;
        }
    }
    for (int round = 0; round < 2; round++) {
        count(R, &mask);
        Mat3 H{};
        for (size_t i = 0; i < n; i++) {
            if (!mask[i]) continue;
            const double av[3] = {a[i].x, a[i].y, a[i].z}, bv[3] = {b[i].x, b[i].y, b[i].z};
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) H[(size_t)(3 * r + c)] += bv[r] * av[c];
        }
        const Svd3 s = svd3(H);
        Mat3 M = mul(s.U, transpose(s.V));
        if (det3(M) < 0) {
            Mat3 U = s.U;
            for (int r = 0; r < 3; r++) U[(size_t)(3 * r + 2)] = -U[(size_t)(3 * r + 2)];
            M = mul(U, transpose(s.V));
        }
        R = M;
    }
    return count(R, &mask);
}

bool triangulateRays(const Vec3& c0, const Vec3& d0, const Vec3& c1, const Vec3& d1, Vec3& X) {
    const Vec3 w = c0 - c1;
    const double b = d0.dot(d1), d = d0.dot(w), e = d1.dot(w), den = 1.0 - b * b;
    if (den < 1e-10) return false;
    const double s = (b * e - d) / den, u = (e - b * d) / den;
    if (s <= 0 || u <= 0) return false;
    X = ((c0 + d0 * s) + (c1 + d1 * u)) * 0.5;
    return true;
}

}  // namespace

LensSearch::LensSearch(int width, int height, double max_error_px)
    : width_(width), height_(height), max_error_px_(max_error_px) {
    const double half = 0.5 * std::max(width, height);
    // r = f tan(a theta) / a: rectilinear at a = 1, stereographic at a half,
    // equidistant as a goes to 0. Kannala-Brandt's series carries all three.
    for (double a : {1.0, 0.5, 0.0})
        for (double fov_deg : {50.0, 60.0, 70.0, 82.0, 95.0, 110.0, 125.0, 145.0, 170.0}) {
            if (a == 1.0 && fov_deg > 125.0) continue;
            if (a == 0.0 && fov_deg < 95.0) continue;
            const double th = 0.5 * fov_deg * kDeg;
            const double g = a > 0 ? std::tan(a * th) / a : th;
            Candidate c;
            c.cam = Camera::defaultFor(0, width, height, half / g,
                                       a == 1.0 ? CamModel::SimplePinhole : CamModel::OpenCVFisheye);
            if (a != 1.0) {
                const double a2 = a * a;
                c.cam.k1 = a2 / 3.0;
                c.cam.k2 = 2.0 * a2 * a2 / 15.0;
                c.cam.k3 = 17.0 * a2 * a2 * a2 / 315.0;
                c.cam.k4 = 62.0 * a2 * a2 * a2 * a2 / 2835.0;
                // The corners see further than the long side's half field.
                c.half_fov = std::min(115.0 * kDeg, 1.25 * th);
            }
            candidates_.push_back(c);
        }
}

bool LensSearch::push(const std::vector<std::pair<int64_t, Pt>>& tracks) {
    if (result_.found) return true;
    std::unordered_map<int64_t, Pt> now(tracks.begin(), tracks.end());
    if (frames_.empty()) {
        if (now.size() >= 40) frames_.push_back(std::move(now));
        return false;
    }
    // Kept once the tracks shared with the last kept frame have moved 3 % of
    // the frame; restarted when too few of them are left to say.
    std::vector<double> flow;
    for (const auto& kv : frames_.back()) {
        auto it = now.find(kv.first);
        if (it != now.end())
            flow.push_back(std::hypot(it->second.x - kv.second.x, it->second.y - kv.second.y));
    }
    if (flow.size() < 30) {
        frames_.clear();
        if (now.size() >= 40) frames_.push_back(std::move(now));
        return false;
    }
    if (medianOf(flow) < 0.03 * std::max(width_, height_)) return false;
    frames_.push_back(std::move(now));
    if (spirula::env("SLAM_TRACE"))
        std::fprintf(stderr, "[slam] lens search holds %zu frame(s)\n", frames_.size());
    if ((int)frames_.size() < kFrames) return false;
    decide();
    if (!result_.found) frames_.erase(frames_.begin(), frames_.begin() + kFrames / 2);
    return result_.found;
}

LensSearch::Score LensSearch::evaluate(const Candidate& c) const {
    Score sc;
    const double px = 1.0 / c.cam.focal(), thr = max_error_px_ * px;
    const int nf = (int)frames_.size();
    auto bearing = [&](const Pt& p) { return c.cam.bearing({(double)p.x, (double)p.y}); };

    // ---- as rotations of one sphere: every frame against the first ---------
    // The candidate's shape at a few focals: a pan's flow says which.
    for (double scale : {0.86, 0.93, 1.0, 1.07, 1.15}) {
        Camera cam = c.cam;
        cam.fx *= scale;
        cam.fy *= scale;
        const double rpx = 1.0 / cam.focal();
        double frac = 0;
        std::vector<double> err;
        int used = 0;
        for (int f = 1; f < nf; f++) {
            std::vector<Vec3> a, b;
            for (const auto& kv : frames_[0]) {
                auto it = frames_[(size_t)f].find(kv.first);
                if (it == frames_[(size_t)f].end()) continue;
                a.push_back(cam.bearing({(double)kv.second.x, (double)kv.second.y}));
                b.push_back(cam.bearing({(double)it->second.x, (double)it->second.y}));
            }
            if (a.size() < 20) continue;
            Mat3 R;
            std::vector<char> mask;
            const int in = fitRotation(a, b, 2.0 * max_error_px_ * rpx, (unsigned)f, R, mask);
            frac += (double)in / (double)a.size();
            for (size_t i = 0; i < a.size(); i++)
                if (mask[i]) err.push_back(angleBetween(mul(R, a[i]), b[i]) / rpx);
            used++;
        }
        if (!used || err.empty()) continue;
        const double e = medianOf(err);
        frac /= used;
        if (frac > sc.rot_fraction + 0.03 || (frac > sc.rot_fraction - 0.03 && e < sc.rot_error)) {
            sc.rot_fraction = std::max(sc.rot_fraction, frac);
            sc.rot_error = e;
            sc.rot_scale = scale;
        }
    }

    // ---- as a reconstruction: first and last frame seed it -----------------
    std::vector<int64_t> ids;
    std::vector<Vec3> b0, b1;
    for (const auto& kv : frames_[0]) {
        auto it = frames_[(size_t)nf - 1].find(kv.first);
        if (it == frames_[(size_t)nf - 1].end()) continue;
        ids.push_back(kv.first);
        b0.push_back(bearing(kv.second));
        b1.push_back(bearing(it->second));
    }
    if (ids.size() < 30) return sc;
    TwoViewOptions to;
    to.ransac.max_error = thr;
    to.ransac.max_num_trials = 400;
    to.ransac.seed = 7;
    to.min_num_inliers = 20;
    to.estimate_homography = false;
    to.recover_pose = true;
    to.calibrated_essential = true;
    const TwoViewGeometry g = estimateTwoViewBearing(b0, b1, to);
    if (!g.has_pose) return sc;
    std::vector<BundleFrame> poses((size_t)nf);
    poses[0].fixed = true;
    poses[(size_t)nf - 1].R = g.pose.R;
    poses[(size_t)nf - 1].c = mul(transpose(g.pose.R), g.pose.t) * -1.0;
    std::unordered_map<int64_t, int> point_of;
    std::vector<Vec3> X;
    for (size_t i = 0; i < ids.size(); i++) {
        if (!g.inlier_mask[i]) continue;
        const Vec3 d1 = mul(transpose(g.pose.R), b1[i]);
        Vec3 P;
        if (angleBetween(b0[i], d1) < 1.0 * kDeg) continue;
        if (!triangulateRays({0, 0, 0}, b0[i], poses[(size_t)nf - 1].c, d1, P)) continue;
        point_of[ids[i]] = (int)X.size();
        X.push_back(P);
    }
    if (X.size() < 20) return sc;
    // The frames between, each by PnP against those points.
    std::vector<char> posed((size_t)nf, 0);
    posed[0] = posed[(size_t)nf - 1] = 1;
    for (int f = 1; f + 1 < nf; f++) {
        std::vector<Vec3> Xs, bs;
        for (const auto& kv : frames_[(size_t)f]) {
            auto it = point_of.find(kv.first);
            if (it == point_of.end()) continue;
            Xs.push_back(X[(size_t)it->second]);
            bs.push_back(bearing(kv.second));
        }
        if (Xs.size() < 12) continue;
        const PnPResult pr = ransacPnP(Xs, bs, c.cam.focal(), 2.0 * max_error_px_, (unsigned)f, 300);
        if (!pr.success || pr.num_inliers < 10) continue;
        poses[(size_t)f].R = pr.pose.R;
        poses[(size_t)f].c = cameraCenter(pr.pose);
        posed[(size_t)f] = 1;
    }
    std::vector<BundleFrame> frames;
    std::vector<int> local((size_t)nf, -1);
    for (int f = 0; f < nf; f++)
        if (posed[(size_t)f]) {
            local[(size_t)f] = (int)frames.size();
            frames.push_back(poses[(size_t)f]);
        }
    if (frames.size() < 4) return sc;
    std::vector<BundleObs> obs;
    size_t offered = 0;
    for (int f = 0; f < nf; f++)
        for (const auto& kv : frames_[(size_t)f]) {
            auto it = point_of.find(kv.first);
            if (it == point_of.end()) continue;
            offered++;
            if (local[(size_t)f] < 0) continue;
            BundleObs o;
            o.frame = local[(size_t)f];
            o.point = it->second;
            o.b = bearing(kv.second);
            o.sigma = (float)px;
            o.px = kv.second.x;
            o.py = kv.second.y;
            obs.push_back(o);
        }
    LocalBundleOptions bo;
    bo.max_iterations = 10;
    bo.huber = 2.0;
    solveLocalBundle(frames, X, obs, {}, bo);
    // Then with the focal free, until it stops moving: where it settles is the
    // lens's focal, and the error left is what this shape cannot explain.
    Camera cam = c.cam;
    LocalBundleResult res;
    for (int round = 0; round < 5; round++) {
        bo.refine_focal = true;
        bo.camera = &cam;
        bo.focal_prior_sigma = 0.5;
        res = solveLocalBundle(frames, X, obs, {}, bo);
        if (!res.ok) return sc;
        const double step = std::min(1.6, std::max(1.0 / 1.6, res.focal_scale));
        cam.fx *= step;
        cam.fy *= step;
        for (BundleObs& o : obs) {
            o.b = cam.bearing({(double)o.px, (double)o.py});
            o.sigma = (float)(1.0 / cam.focal());
        }
        if (std::fabs(step - 1.0) < 0.01) break;
    }
    bo.refine_focal = false;
    res = solveLocalBundle(frames, X, obs, {}, bo);
    if (!res.ok) return sc;
    std::vector<double> err;
    size_t good = 0;
    for (float e : res.error) {
        if (e > 1e5f) continue;
        err.push_back(e);
        good += e <= max_error_px_ ? 1 : 0;
    }
    sc.fit_fraction = offered ? (double)good / (double)offered : 0.0;
    sc.fit_error = err.empty() ? 1e9 : medianOf(err);
    sc.focal_scale = cam.focal() / c.cam.focal();
    return sc;
}

void LensSearch::decide() {
    std::vector<Score> scores;
    for (const Candidate& c : candidates_) scores.push_back(evaluate(c));
    double best_rot = 0;
    for (const Score& s : scores) best_rot = std::max(best_rot, s.rot_fraction);
    if (spirula::env("SLAM_TRACE"))
        for (size_t i = 0; i < scores.size(); i++)
            std::fprintf(stderr,
                         "[slam] lens %s f %6.1f k1 %.3f: turned %.3f at %.2f px | built %.3f at "
                         "%.2f px, focal x%.3f\n",
                         candidates_[i].cam.model == CamModel::SimplePinhole ? "rect" : "fish",
                         candidates_[i].cam.focal(), candidates_[i].cam.k1, scores[i].rot_fraction,
                         scores[i].rot_error, scores[i].fit_fraction, scores[i].fit_error,
                         scores[i].focal_scale);
    // Frames that only turned: nothing to triangulate, and the sphere fit says more.
    const bool rotation = best_rot >= 0.85;
    // A lens is judged by the tracks it explains, then by how well: within
    // 3 % of the best share, the smallest median error.
    auto share = [&](const Score& s) { return rotation ? s.rot_fraction : s.fit_fraction; };
    auto error = [&](const Score& s) { return rotation ? s.rot_error : s.fit_error; };
    double top = 0;
    for (const Score& s : scores) top = std::max(top, share(s));
    if (top < 0.5) return;
    int best = -1, second = -1;
    for (int i = 0; i < (int)scores.size(); i++) {
        if (share(scores[(size_t)i]) < top - 0.03) continue;
        if (best < 0 || error(scores[(size_t)i]) < error(scores[(size_t)best])) {
            second = best;
            best = i;
        } else if (second < 0 || error(scores[(size_t)i]) < error(scores[(size_t)second])) {
            second = i;
        }
    }
    if (best < 0) return;
    result_.found = true;
    result_.camera = candidates_[(size_t)best].cam;
    result_.half_fov = candidates_[(size_t)best].half_fov;
    result_.rotation = rotation;
    result_.error_px = error(scores[(size_t)best]);
    result_.margin = second >= 0 ? error(scores[(size_t)second]) / std::max(1e-9, result_.error_px) : 0;
    const double scale = rotation ? scores[(size_t)best].rot_scale : scores[(size_t)best].focal_scale;
    result_.camera.fx *= scale;
    result_.camera.fy *= scale;
}

}  // namespace sfm::slam
