// Focal calibration from fundamental matrices over the view graph.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <mutex>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

#include "core/HardwareThreads.h"
#include "sfm/core/Camera.h"
#include "sfm/core/Cancel.h"
#include "sfm/core/Features.h"
#include "sfm/core/Matches.h"
#include "sfm/geometry/LinAlg.h"
#include "sfm/geometry/TwoView.h"

namespace sfm {

struct FocalGraphEdge {
    uint32_t camera1 = 0, camera2 = 0;
    Mat3 F{};
};

struct FocalGraphOptions {
    int max_iterations = 100, cg_iterations = 200;
    double cauchy_scale = 0.01, max_ratio = 10, tolerance = 1e-6;
    size_t min_edges = 3;
};

struct FocalGraphResult {
    std::map<uint32_t, Camera> cameras;
    std::set<uint32_t> calibrated;
    size_t edges = 0;
    double initial_cost = 0, final_cost = 0;
};

namespace focal_graph_detail {

using Coefficients = std::array<double, 4>;
// Fetzer's cross-product equations have a trivial solution at both focals = 1.
constexpr double focal_scale = 32;

inline Coefficients coefficients(const Vec3& a, const Vec3& b,
                                 const Vec3& c, const Vec3& d, int u, int v) {
    const double av[3] = {a.x, a.y, a.z}, bv[3] = {b.x, b.y, b.z};
    const double cv[3] = {c.x, c.y, c.z}, dv[3] = {d.x, d.y, d.z};
    return {av[u] * cv[v] - av[v] * cv[u], av[u] * dv[v] - av[v] * dv[u],
            bv[u] * cv[v] - bv[v] * cv[u], bv[u] * dv[v] - bv[v] * dv[u]};
}

struct Constraint {
    size_t a = 0, b = 0;
    Coefficients d01{}, d12{};
};

inline bool usablePinhole(const Camera& c) {
    return !c.isFisheye() && !c.isSpherical() && c.focal() > 0 &&
           std::isfinite(c.focal()) && std::isfinite(c.cx) && std::isfinite(c.cy);
}

inline bool usableFisheye(const Camera& c) {
    return c.isFisheye() && c.focal() > 0 && std::isfinite(c.focal()) &&
           std::isfinite(c.cx) && std::isfinite(c.cy);
}

inline bool validUnitBearing(const Vec3& b) {
    if (!std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.z)) return false;
    const double n = b.norm();
    return std::isfinite(n) && std::abs(n - 1.0) < 1e-3;
}

// First-order pixel-space Sampson squared error for unit bearings (valid past 90 deg).
inline double sampsonPxSq(const Mat3& E, const Mat3& Et, const Vec3& b1, const Vec3& b2,
                          double fa, double fb) {
    const Vec3 Eb1 = mul(E, b1);
    const Vec3 Etb2 = mul(Et, b2);
    const double num = b2.dot(Eb1);
    const Vec3 g1 = Etb2 - b1 * b1.dot(Etb2);
    const Vec3 g2 = Eb1 - b2 * b2.dot(Eb1);
    const double den = g1.dot(g1) / (fa * fa) + g2.dot(g2) / (fb * fb);
    if (!(den > 1e-30) || !std::isfinite(den)) return 1e30;
    return num * num / den;
}

struct FisheyePairSample {
    uint32_t ca = 0, cb = 0;
    std::vector<Vec2> p1, p2;
    double pixel_scale = 1.0;
    uint32_t seed = 1;
};

inline bool unprojectFisheyePair(const FisheyePairSample& pair, const Camera& ca, const Camera& cb,
                                 std::vector<Vec3>& b1, std::vector<Vec3>& b2) {
    const size_t m = pair.p1.size();
    b1.resize(m);
    b2.resize(m);
    for (size_t k = 0; k < m; k++) {
        b1[k] = ca.bearing(pair.p1[k]);
        b2[k] = cb.bearing(pair.p2[k]);
        if (!validUnitBearing(b1[k]) || !validUnitBearing(b2[k])) return false;
    }
    return true;
}

inline double fisheyePairCauchyCost(const FisheyePairSample& pair, const Mat3& E,
                                    const std::vector<Vec3>& b1, const std::vector<Vec3>& b2,
                                    double fa, double fb, double& median_err_px) {
    const Mat3 Et = transpose(E);
    const double s2 = (2.0 * pair.pixel_scale) * (2.0 * pair.pixel_scale);
    double sum = 0.0;
    std::vector<double> errs;
    errs.reserve(b1.size());
    for (size_t k = 0; k < b1.size(); k++) {
        const double e2 = sampsonPxSq(E, Et, b1[k], b2[k], fa, fb);
        sum += 0.5 * s2 * std::log1p(e2 / s2);
        errs.push_back(std::sqrt(std::min(e2, 1e8)));
    }
    if (!errs.empty()) {
        const size_t mid = errs.size() / 2;
        std::nth_element(errs.begin(), errs.begin() + (ptrdiff_t)mid, errs.end());
        median_err_px = errs[mid];
    } else {
        median_err_px = 1e9;
    }
    return sum;
}

inline double fisheyeFallbackCost(const FisheyePairSample& pair) {
    const double s2 = (2.0 * pair.pixel_scale) * (2.0 * pair.pixel_scale);
    const double cap = 16.0 * pair.pixel_scale;
    return (double)pair.p1.size() * 0.5 * s2 * std::log1p((cap * cap) / s2);
}

inline Camera scaledCamera(Camera cam, double focal) {
    const double ratio = focal / cam.focal();
    cam.fx *= ratio;
    cam.fy *= ratio;
    return cam;
}

inline bool evalFisheyePairRansac(const FisheyePairSample& pair, const Camera& ca, const Camera& cb,
                                  const TwoViewOptions& geometry, Pose& out_pose, Mat3& out_E,
                                  std::vector<char>& out_inliers, double& out_cost,
                                  double& out_med_px) {
    std::vector<Vec3> b1, b2;
    if (!unprojectFisheyePair(pair, ca, cb, b1, b2)) return false;
    TwoViewOptions tv = geometry;
    tv.calibrated_essential = true;
    tv.estimate_homography = false;
    tv.recover_pose = true;
    tv.ransac.seed = pair.seed;
    tv.ransac.min_num_trials = std::min(tv.ransac.min_num_trials, 24);
    tv.ransac.max_num_trials = std::min(tv.ransac.max_num_trials, 48);
    if (!tv.ransac.check_interrupt) tv.ransac.check_interrupt = cancel::check;
    const double f_avg = 0.5 * (ca.focal() + cb.focal());
    tv.ransac.max_error = std::max(3.0, 1.5 * geometry.ransac.max_error) *
                          pair.pixel_scale / std::max(1.0, f_avg);
    const TwoViewGeometry fit = estimateTwoViewBearing(b1, b2, tv);
    if (!fit.has_pose || fit.config != TwoViewConfig::Uncalibrated || fit.num_inliers < 16)
        return false;
    out_pose = fit.pose;
    out_E = mul(crossMatrix(fit.pose.t), fit.pose.R);
    out_inliers.assign(b1.size(), 0);
    const Mat3 Et = transpose(out_E);
    const double gate = 4.0 * pair.pixel_scale;
    const double gate2 = gate * gate;
    int kept = 0;
    for (size_t k = 0; k < b1.size(); k++) {
        if (sampsonPxSq(out_E, Et, b1[k], b2[k], ca.focal(), cb.focal()) <= gate2) {
            out_inliers[k] = 1;
            kept++;
        }
    }
    if (kept < 12) return false;
    out_cost = fisheyePairCauchyCost(pair, out_E, b1, b2, ca.focal(), cb.focal(), out_med_px);
    return std::isfinite(out_cost);
}

inline bool evalFisheyePairRefine(const FisheyePairSample& pair, const Camera& ca, const Camera& cb,
                                  const Pose& base_pose, const std::vector<char>& inliers,
                                  double& out_cost, double& out_med_px) {
    std::vector<Vec3> b1, b2;
    if (!unprojectFisheyePair(pair, ca, cb, b1, b2)) return false;
    Pose pose = base_pose;
    const double f_avg = 0.5 * (ca.focal() + cb.focal());
    const double radius = 3.0 * pair.pixel_scale / std::max(1.0, f_avg);
    known_rotation_detail::refineNearRotation(b1, b2, inliers, base_pose.R, 0.0, radius, pose, 6);
    const Mat3 E = mul(crossMatrix(pose.t), pose.R);
    out_cost = fisheyePairCauchyCost(pair, E, b1, b2, ca.focal(), cb.focal(), out_med_px);
    return std::isfinite(out_cost);
}

// Calibrates unknown fisheye focal lengths via pixel-space bearing-essential Sampson error.
inline void calibrateFisheyeViewGraph(
    const MatchesDatabase& db, const std::vector<FeatureSet>& features,
    const std::vector<uint32_t>& camera_ids, const std::set<uint32_t>& fixed,
    const TwoViewOptions& geometry, int threads, const FocalGraphOptions& options,
    FocalGraphResult& result) {
    constexpr size_t kMaxPairs = 10;
    constexpr size_t kMaxMatches = 128;
    constexpr int kGridPoints = 15;
    constexpr int kGoldenIters = 12;
    constexpr double kMaxThetaRad = 2.4;

    std::vector<uint32_t> unknown_fisheye;
    for (const auto& item : result.cameras) {
        if (!fixed.count(item.first) && usableFisheye(item.second))
            unknown_fisheye.push_back(item.first);
    }
    if (unknown_fisheye.empty()) return;

    struct Cand { int tier; size_t matches; size_t idx; };
    std::map<uint32_t, std::vector<FisheyePairSample>> samples;
    std::map<uint32_t, double> radius_p98;
    bool any_unknown_neighbor = false;
    const size_t min_matches = (size_t)std::max(30, geometry.min_num_inliers);

    for (uint32_t cid : unknown_fisheye) {
        std::vector<Cand> cands;
        for (size_t i = 0; i < db.pairs.size(); i++) {
            const TwoViewMatches& pair = db.pairs[i];
            if (pair.config != (int)TwoViewConfig::Uncalibrated ||
                pair.image1 >= features.size() || pair.image2 >= features.size() ||
                pair.image1 == pair.image2 || pair.matches.size() < min_matches)
                continue;
            const uint32_t ca = camera_ids[pair.image1], cb = camera_ids[pair.image2];
            if (ca != cid && cb != cid) continue;
            const uint32_t other = ca == cid ? cb : ca;
            const auto oit = result.cameras.find(other);
            if (oit == result.cameras.end()) continue;
            int tier = -1;
            if (ca == cb) tier = 0;
            else if (fixed.count(other) || result.calibrated.count(other) ||
                     oit->second.isSpherical())
                tier = 1;
            else if (usableFisheye(oit->second))
                tier = 2;
            if (tier < 0) continue;
            cands.push_back({tier, pair.matches.size(), i});
        }
        std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) {
            if (x.tier != y.tier) return x.tier < y.tier;
            if (x.matches != y.matches) return x.matches > y.matches;
            return x.idx < y.idx;
        });
        std::vector<FisheyePairSample> list;
        std::vector<double> radii;
        const Camera& base_cam = result.cameras.at(cid);
        for (const Cand& c : cands) {
            if (list.size() >= kMaxPairs) break;
            // Once self/calibrated pairs suffice, skip uncalibrated peers to avoid cross-bias.
            if (c.tier == 2 && list.size() >= options.min_edges) break;
            if (c.tier == 2) any_unknown_neighbor = true;
            const TwoViewMatches& pair = db.pairs[c.idx];
            const size_t m = pair.matches.size();
            const size_t take = std::min(m, kMaxMatches);
            FisheyePairSample s;
            s.ca = camera_ids[pair.image1];
            s.cb = camera_ids[pair.image2];
            s.pixel_scale = 0.5 * (features[pair.image1].pixelScale() +
                                   features[pair.image2].pixelScale());
            s.seed = (uint32_t)(1u + c.idx);
            s.p1.reserve(take);
            s.p2.reserve(take);
            for (size_t k = 0; k < take; k++) {
                const FeatureMatch& fm = pair.matches[(k * m) / take];
                if (fm.idx1 >= features[pair.image1].keypoints.size() ||
                    fm.idx2 >= features[pair.image2].keypoints.size())
                    continue;
                const Keypoint& x = features[pair.image1].keypoints[fm.idx1];
                const Keypoint& y = features[pair.image2].keypoints[fm.idx2];
                s.p1.push_back({x.x, x.y});
                s.p2.push_back({y.x, y.y});
                if (s.ca == cid) radii.push_back(std::hypot(x.x - base_cam.cx, x.y - base_cam.cy));
                if (s.cb == cid) radii.push_back(std::hypot(y.x - base_cam.cx, y.y - base_cam.cy));
            }
            if (s.p1.size() >= 24) list.push_back(std::move(s));
        }
        if (list.size() < options.min_edges) continue;
        if (!radii.empty()) {
            const size_t pos = std::min(radii.size() - 1, (size_t)(0.98 * (double)radii.size()));
            std::nth_element(radii.begin(), radii.begin() + (ptrdiff_t)pos, radii.end());
            radius_p98[cid] = radii[pos];
        } else {
            radius_p98[cid] = 0.5 * std::hypot((double)base_cam.width, (double)base_cam.height);
        }
        samples[cid] = std::move(list);
    }
    if (samples.empty()) return;

    const unsigned hc = spirula::hardware_threads();
    const size_t n_threads = std::max<size_t>(1, threads > 0 ? (size_t)threads : (hc ? hc : 1));
    const int sweeps = any_unknown_neighbor ? 2 : 1;
    std::map<uint32_t, size_t> accepted_support;

    for (int sweep = 0; sweep < sweeps; sweep++) {
        for (uint32_t cid : unknown_fisheye) {
            const auto sit = samples.find(cid);
            if (sit == samples.end()) continue;
            cancel::check();
            const std::vector<FisheyePairSample>& list = sit->second;
            const Camera orig_cam = result.cameras.at(cid);
            const double f0 = orig_cam.focal();
            const double f_min = std::max(f0 / options.max_ratio,
                                          radius_p98[cid] / kMaxThetaRad);
            const double f_max = std::min(f0 * options.max_ratio,
                                          4.0 * (double)std::max(orig_cam.width, orig_cam.height));
            if (!(f_max > f_min * 1.05)) continue;
            const double lo_log = std::log(f_min);
            const double hi_log = std::log(f_max);

            auto evalGridPoint = [&](double focal, std::vector<Pose>& poses,
                                     std::vector<std::vector<char>>& masks,
                                     std::vector<uint8_t>& ok, double& cost_out) {
                const size_t p_count = list.size();
                poses.assign(p_count, Pose{});
                masks.assign(p_count, {});
                ok.assign(p_count, 0);
                std::vector<double> costs(p_count, 0.0);
                std::atomic<size_t> next{0};
                const size_t workers = std::min(n_threads, p_count);
                auto run = [&] {
                    for (size_t idx = next.fetch_add(1); idx < p_count && !cancel::requested();
                         idx = next.fetch_add(1)) {
                        try {
                            const FisheyePairSample& s = list[idx];
                            const Camera ca = s.ca == cid ? scaledCamera(orig_cam, focal)
                                                          : result.cameras.at(s.ca);
                            const Camera cb = s.cb == cid ? scaledCamera(orig_cam, focal)
                                                          : result.cameras.at(s.cb);
                            Mat3 E;
                            double c = 0.0, med_px = 0.0;
                            if (evalFisheyePairRansac(s, ca, cb, geometry, poses[idx], E,
                                                      masks[idx], c, med_px)) {
                                costs[idx] = c;
                                ok[idx] = 1;
                            }
                        } catch (const Cancelled&) {
                            break;
                        }
                    }
                };
                std::vector<std::thread> pool;
                for (size_t t = 1; t < workers; t++) pool.emplace_back(run);
                run();
                for (std::thread& th : pool) th.join();
                cancel::check();
                size_t valid_n = 0, total_m = 0;
                double sum = 0.0;
                for (size_t idx = 0; idx < p_count; idx++) {
                    total_m += list[idx].p1.size();
                    if (ok[idx]) { sum += costs[idx]; valid_n++; }
                    else sum += fisheyeFallbackCost(list[idx]);
                }
                if (valid_n < options.min_edges || total_m == 0) {
                    cost_out = std::numeric_limits<double>::infinity();
                    return false;
                }
                cost_out = sum / (double)total_m;
                return true;
            };

            double best_cost = std::numeric_limits<double>::infinity();
            int best_g = -1;
            std::vector<Pose> best_poses;
            std::vector<std::vector<char>> best_masks;
            std::vector<uint8_t> best_ok;
            std::vector<double> grid_log(kGridPoints);
            for (int g = 0; g < kGridPoints; g++) {
                grid_log[g] = lo_log + (hi_log - lo_log) * (double)g / (double)(kGridPoints - 1);
                std::vector<Pose> poses;
                std::vector<std::vector<char>> masks;
                std::vector<uint8_t> ok;
                double c = 0.0;
                if (evalGridPoint(std::exp(grid_log[g]), poses, masks, ok, c) && c < best_cost) {
                    best_cost = c;
                    best_g = g;
                    best_poses.swap(poses);
                    best_masks.swap(masks);
                    best_ok.swap(ok);
                }
            }
            if (best_g < 0) continue;

            // Smooth deterministic refinement using the frozen inlier sets and poses.
            auto evalRefine = [&](double log_f, size_t& support) {
                const double focal = std::exp(log_f);
                support = 0;
                size_t total_m = 0;
                double sum = 0.0;
                for (size_t idx = 0; idx < list.size(); idx++) {
                    total_m += list[idx].p1.size();
                    if (!best_ok[idx]) { sum += fisheyeFallbackCost(list[idx]); continue; }
                    const FisheyePairSample& s = list[idx];
                    const Camera ca = s.ca == cid ? scaledCamera(orig_cam, focal)
                                                  : result.cameras.at(s.ca);
                    const Camera cb = s.cb == cid ? scaledCamera(orig_cam, focal)
                                                  : result.cameras.at(s.cb);
                    double c = 0.0, med_px = 0.0;
                    if (evalFisheyePairRefine(s, ca, cb, best_poses[idx], best_masks[idx],
                                              c, med_px)) {
                        sum += c;
                        if (med_px <= 4.0 * s.pixel_scale) support++;
                    } else {
                        sum += fisheyeFallbackCost(s);
                    }
                }
                if (support < options.min_edges || total_m == 0)
                    return std::numeric_limits<double>::infinity();
                return sum / (double)total_m;
            };

            double a = grid_log[std::max(0, best_g - 1)];
            double b = grid_log[std::min(kGridPoints - 1, best_g + 1)];
            constexpr double kPhi = 0.6180339887498949;
            double c_pt = b - kPhi * (b - a);
            double d_pt = a + kPhi * (b - a);
            size_t sup_tmp = 0;
            double fc = evalRefine(c_pt, sup_tmp);
            double fd = evalRefine(d_pt, sup_tmp);
            for (int it = 0; it < kGoldenIters; it++) {
                cancel::check();
                if (fc < fd) { b = d_pt; d_pt = c_pt; fd = fc; c_pt = b - kPhi * (b - a); fc = evalRefine(c_pt, sup_tmp); }
                else { a = c_pt; c_pt = d_pt; fc = fd; d_pt = a + kPhi * (b - a); fd = evalRefine(d_pt, sup_tmp); }
            }
            const double opt_log = 0.5 * (a + b);
            if (opt_log <= lo_log + 0.01 || opt_log >= hi_log - 0.01) continue;
            size_t opt_sup = 0, tmp_sup = 0;
            const double opt_cost = evalRefine(opt_log, opt_sup);
            if (!std::isfinite(opt_cost) || opt_sup < options.min_edges)
                continue;
            // Require clear curvature around the minimum so degenerate/flat views stay untouched.
            const double probe_lo = evalRefine(std::max(lo_log, opt_log - 0.15), tmp_sup);
            const double probe_hi = evalRefine(std::min(hi_log, opt_log + 0.15), tmp_sup);
            const double best_probe = std::min(probe_lo, probe_hi);
            if (!(opt_cost < 0.98 * best_probe)) continue;
            result.cameras[cid] = scaledCamera(orig_cam, std::exp(opt_log));
            result.calibrated.insert(cid);
            accepted_support[cid] = opt_sup;
        }
    }
    for (const auto& kv : accepted_support) result.edges += kv.second;
}

inline bool decompose(const Mat3& F, const Camera& a, const Camera& b, Constraint& c) {
    const Mat3 K0{a.focal() / focal_scale, 0, a.cx, 0, a.focal() / focal_scale, a.cy, 0, 0, 1};
    const Mat3 K1{b.focal() / focal_scale, 0, b.cx, 0, b.focal() / focal_scale, b.cy, 0, 0, 1};
    Mat3 G = mul(mul(transpose(K1), F), K0);
    double magnitude = 0;
    for (double x : G) {
        if (!std::isfinite(x)) return false;
        magnitude = std::max(magnitude, std::abs(x));
    }
    if (!(magnitude > 0) || !std::isfinite(magnitude)) return false;
    for (double& x : G) x /= magnitude;
    const Svd3 svd = svd3(G);
    if (!(svd.s.y > 1e-7 * svd.s.x)) return false;
    const Vec3 v0{svd.V[0], svd.V[3], svd.V[6]}, v1{svd.V[1], svd.V[4], svd.V[7]};
    const Vec3 u0{svd.U[0], svd.U[3], svd.U[6]}, u1{svd.U[1], svd.U[4], svd.U[7]};
    const double s0 = svd.s.x, s1 = svd.s.y;
    const Vec3 ai{s0 * s0 * (v0.x * v0.x + v0.y * v0.y),
                  s0 * s1 * (v0.x * v1.x + v0.y * v1.y),
                  s1 * s1 * (v1.x * v1.x + v1.y * v1.y)};
    const Vec3 bi{s0 * s0 * v0.z * v0.z, s0 * s1 * v0.z * v1.z, s1 * s1 * v1.z * v1.z};
    const Vec3 aj{u1.x * u1.x + u1.y * u1.y, -(u0.x * u1.x + u0.y * u1.y),
                  u0.x * u0.x + u0.y * u0.y};
    const Vec3 bj{u1.z * u1.z, -u0.z * u1.z, u0.z * u0.z};
    c.d01 = coefficients(ai, bi, aj, bj, 1, 0);
    c.d12 = coefficients(ai, bi, aj, bj, 2, 1);
    return true;
}

struct Linearization {
    double residual[2]{}, ja[2]{}, jb[2]{};
};

inline bool linearize(const Constraint& c, double log_a, double log_b, Linearization& out) {
    const double x = focal_scale * focal_scale * std::exp(2 * log_a);
    const double y = focal_scale * focal_scale * std::exp(2 * log_b);
    const auto& p = c.d01;
    const auto& q = c.d12;
    const double da = y * p[0] + p[1], db = x * q[0] + q[2];
    const double sa = std::max({std::abs(y * p[0]), std::abs(p[1]), 1e-30});
    const double sb = std::max({std::abs(x * q[0]), std::abs(q[2]), 1e-30});
    if (std::abs(da) < 1e-12 * sa || std::abs(db) < 1e-12 * sb) return false;
    const double ra = (y * p[2] + p[3]) / (x * da);
    const double rb = (x * q[1] + q[3]) / (y * db);
    out.residual[0] = 1 + ra;
    out.residual[1] = 1 + rb;
    out.ja[0] = -2 * ra;
    out.jb[0] = 2 * y * (p[2] * p[1] - p[0] * p[3]) / (x * da * da);
    out.ja[1] = 2 * x * (q[1] * q[2] - q[0] * q[3]) / (y * db * db);
    out.jb[1] = -2 * rb;
    for (int k = 0; k < 2; k++)
        if (!std::isfinite(out.residual[k]) || !std::isfinite(out.ja[k]) || !std::isfinite(out.jb[k]))
            return false;
    return true;
}

}  // namespace focal_graph_detail

inline FocalGraphResult calibrateFocalGraph(const std::map<uint32_t, Camera>& cameras,
                                           const std::set<uint32_t>& fixed,
                                           const std::vector<FocalGraphEdge>& edges,
                                           const FocalGraphOptions& opt = {}) {
    using namespace focal_graph_detail;
    FocalGraphResult result;
    result.cameras = cameras;
    if (opt.max_iterations < 1 || opt.cg_iterations < 1 || !(opt.cauchy_scale > 0) ||
        !(opt.max_ratio > 1 && opt.max_ratio < focal_scale) || !(opt.tolerance > 0) ||
        !std::isfinite(opt.cauchy_scale) ||
        !std::isfinite(opt.max_ratio) || !std::isfinite(opt.tolerance))
        throw std::invalid_argument("view graph calibration: invalid options");
    std::vector<uint32_t> ids;
    std::map<uint32_t, size_t> index;
    for (const auto& item : cameras) {
        if (!usablePinhole(item.second)) continue;
        index[item.first] = ids.size();
        ids.push_back(item.first);
    }
    const size_t n = ids.size();
    std::vector<Constraint> constraints;
    std::vector<size_t> counts(n, 0);
    for (const auto& edge : edges) {
        const auto a = index.find(edge.camera1), b = index.find(edge.camera2);
        if (a == index.end() || b == index.end()) continue;
        Constraint c;
        c.a = a->second; c.b = b->second;
        if (!decompose(edge.F, cameras.at(edge.camera1), cameras.at(edge.camera2), c)) continue;
        Linearization l;
        if (!linearize(c, 0, 0, l)) continue;
        constraints.push_back(c);
        counts[c.a]++;
        if (c.a != c.b) counts[c.b]++;
    }
    result.edges = constraints.size();
    std::vector<uint8_t> free(n);
    for (size_t i = 0; i < n; i++) free[i] = !fixed.count(ids[i]) && counts[i] >= opt.min_edges;
    std::vector<double> x(n, 0), rhs(n), diag(n), step(n), r(n), z(n), p(n), Ap(n), trial(n);
    struct Term { size_t a, b; double aa, ab, bb; };
    std::vector<Term> terms;
    const double c2 = opt.cauchy_scale * opt.cauchy_scale;
    auto objective = [&](const std::vector<double>& state) {
        double cost = 0;
        for (const Constraint& c : constraints) {
            Linearization l;
            if (!linearize(c, state[c.a], state[c.b], l))
                return std::numeric_limits<double>::infinity();
            const double sq = l.residual[0] * l.residual[0] + l.residual[1] * l.residual[1];
            cost += 0.5 * c2 * std::log1p(sq / c2);
        }
        return cost;
    };
    double cost = objective(x), damping = 1e-3;
    result.initial_cost = cost;
    auto dot = [&](const std::vector<double>& a, const std::vector<double>& b) {
        double v = 0;
        for (size_t i = 0; i < n; i++) v += a[i] * b[i];
        return v;
    };
    const double bound = std::log(opt.max_ratio);
    for (int iter = 0; iter < opt.max_iterations && std::isfinite(cost); iter++) {
        cancel::check();
        std::fill(rhs.begin(), rhs.end(), 0);
        std::fill(diag.begin(), diag.end(), 0);
        terms.clear();
        for (const Constraint& c : constraints) {
            Linearization l;
            if (!linearize(c, x[c.a], x[c.b], l)) continue;
            const double sq = l.residual[0] * l.residual[0] + l.residual[1] * l.residual[1];
            const double w = 1 / (1 + sq / c2);
            Term t{c.a, c.b, 0, 0, 0};
            for (int k = 0; k < 2; k++) {
                const double ja = free[c.a] ? l.ja[k] : 0;
                const double jb = free[c.b] ? l.jb[k] : 0;
                rhs[c.a] -= w * ja * l.residual[k];
                rhs[c.b] -= w * jb * l.residual[k];
                t.aa += w * ja * ja; t.ab += w * ja * jb; t.bb += w * jb * jb;
            }
            diag[c.a] += t.aa; diag[c.b] += t.bb;
            if (c.a == c.b) diag[c.a] += 2 * t.ab;
            terms.push_back(t);
        }
        std::fill(step.begin(), step.end(), 0);
        for (size_t i = 0; i < n; i++) {
            r[i] = rhs[i];
            z[i] = free[i] ? r[i] / (diag[i] + damping * std::max(diag[i], 1e-12)) : 0;
            p[i] = z[i];
        }
        double rz = dot(r, z), initial = dot(r, r);
        if (!(rz > 0) || !std::isfinite(rz)) break;
        for (int cg = 0; cg < opt.cg_iterations; cg++) {
            std::fill(Ap.begin(), Ap.end(), 0);
            for (const Term& t : terms) {
                Ap[t.a] += t.aa * p[t.a] + t.ab * p[t.b];
                Ap[t.b] += t.ab * p[t.a] + t.bb * p[t.b];
            }
            for (size_t i = 0; i < n; i++) Ap[i] += damping * std::max(diag[i], 1e-12) * p[i];
            const double denominator = dot(p, Ap);
            if (!(denominator > 0) || !std::isfinite(denominator)) break;
            const double alpha = rz / denominator;
            for (size_t i = 0; i < n; i++) { step[i] += alpha * p[i]; r[i] -= alpha * Ap[i]; }
            if (dot(r, r) < 1e-12 * initial) break;
            for (size_t i = 0; i < n; i++)
                z[i] = free[i] ? r[i] / (diag[i] + damping * std::max(diag[i], 1e-12)) : 0;
            const double next = dot(r, z);
            if (!(next > 0) || !std::isfinite(next)) break;
            const double beta = next / rz;
            for (size_t i = 0; i < n; i++) p[i] = z[i] + beta * p[i];
            rz = next;
        }
        for (size_t i = 0; i < n; i++) trial[i] = std::clamp(x[i] + step[i], -bound, bound);
        const double next = objective(trial);
        if (std::isfinite(next) && next < cost) {
            const double change = (cost - next) / std::max(cost, 1e-30);
            x.swap(trial);
            cost = next;
            damping = std::max(1e-12, damping * 0.5);
            if (change < opt.tolerance) break;
        } else {
            if (damping >= 1e12) break;
            damping = std::min(1e12, damping * 4);
        }
    }
    result.final_cost = cost;
    std::vector<size_t> support(n, 0);
    std::vector<double> information(n, 0);
    for (const Constraint& c : constraints) {
        Linearization l;
        if (!linearize(c, x[c.a], x[c.b], l)) continue;
        const double sq = l.residual[0] * l.residual[0] + l.residual[1] * l.residual[1];
        if (sq > 4) continue;
        const double w = 1 / (1 + sq / c2);
        support[c.a]++;
        if (c.a != c.b) support[c.b]++;
        for (int k = 0; k < 2; k++) {
            if (c.a == c.b) {
                const double j = l.ja[k] + l.jb[k];
                information[c.a] += w * j * j;
            } else {
                information[c.a] += w * l.ja[k] * l.ja[k];
                information[c.b] += w * l.jb[k] * l.jb[k];
            }
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (!free[i] || support[i] < opt.min_edges || information[i] <= 1e-12 ||
            !std::isfinite(x[i]) || std::abs(x[i]) >= bound - 1e-6) continue;
        Camera& camera = result.cameras[ids[i]];
        const double ratio = std::exp(x[i]);
        camera.fx *= ratio; camera.fy *= ratio;
        result.calibrated.insert(ids[i]);
    }
    return result;
}

inline FocalGraphResult calibrateViewGraph(
    const MatchesDatabase& db, const std::vector<FeatureSet>& features,
    const std::vector<uint32_t>& camera_ids, const std::map<uint32_t, Camera>& cameras,
    const std::set<uint32_t>& fixed, const TwoViewOptions& geometry, int threads,
    const FocalGraphOptions& options = {},
    const std::function<void(size_t, size_t)>& progress = {}) {
    if (features.size() != db.images.size() || camera_ids.size() != db.images.size())
        throw std::invalid_argument("view graph calibration: input counts differ");
    bool has_unknown_pinhole = false, has_unknown_fisheye = false;
    for (const auto& item : cameras) {
        if (fixed.count(item.first)) continue;
        has_unknown_pinhole = has_unknown_pinhole || focal_graph_detail::usablePinhole(item.second);
        has_unknown_fisheye = has_unknown_fisheye || focal_graph_detail::usableFisheye(item.second);
    }
    if (!has_unknown_pinhole && !has_unknown_fisheye)
        return calibrateFocalGraph(cameras, fixed, {}, options);
    FocalGraphResult result;
    result.cameras = cameras;
    if (has_unknown_pinhole) {
        std::vector<FocalGraphEdge> estimated(db.pairs.size());
        std::vector<uint8_t> valid(db.pairs.size(), 0);
        std::atomic<size_t> next{0};
        const unsigned hc = spirula::hardware_threads();
        const size_t requested = threads > 0 ? (size_t)threads : (hc ? hc : 1);
        const size_t count = std::max<size_t>(1, std::min(requested, db.pairs.size()));
        std::mutex progress_mutex;
        size_t done = 0;
        auto worker = [&] {
            std::vector<Vec2> p1, p2;
            for (size_t i = next.fetch_add(1); i < db.pairs.size() && !cancel::requested();
                 i = next.fetch_add(1)) {
                auto estimate = [&] {
                    const TwoViewMatches& pair = db.pairs[i];
                    if (pair.config != (int)TwoViewConfig::Uncalibrated ||
                        pair.image1 >= features.size() || pair.image2 >= features.size() ||
                        pair.image1 == pair.image2 || pair.matches.size() > (size_t)std::numeric_limits<int>::max() ||
                        pair.matches.size() < (size_t)std::max(30, geometry.min_num_inliers)) return;
                    const uint32_t ca = camera_ids[pair.image1], cb = camera_ids[pair.image2];
                    const auto a = cameras.find(ca), b = cameras.find(cb);
                    if (a == cameras.end() || b == cameras.end() ||
                        (fixed.count(ca) && fixed.count(cb)) ||
                        !focal_graph_detail::usablePinhole(a->second) ||
                        !focal_graph_detail::usablePinhole(b->second)) return;
                    p1.clear(); p2.clear();
                    p1.reserve(pair.matches.size()); p2.reserve(pair.matches.size());
                    for (const FeatureMatch& match : pair.matches) {
                        if (match.idx1 >= features[pair.image1].keypoints.size() ||
                            match.idx2 >= features[pair.image2].keypoints.size()) break;
                        const Keypoint& x = features[pair.image1].keypoints[match.idx1];
                        const Keypoint& y = features[pair.image2].keypoints[match.idx2];
                        p1.push_back({x.x, x.y}); p2.push_back({y.x, y.y});
                    }
                    if (p1.size() != pair.matches.size()) return;
                    TwoViewOptions opt = geometry;
                    opt.estimate_homography = false;
                    opt.recover_pose = false;
                    if (!opt.ransac.check_interrupt) opt.ransac.check_interrupt = cancel::check;
                    opt.ransac.max_error *= 0.5 * (features[pair.image1].pixelScale() +
                                                   features[pair.image2].pixelScale());
                    const TwoViewGeometry g = estimateTwoView(p1, p2, opt);
                    if (g.config != TwoViewConfig::Uncalibrated ||
                        g.num_inliers < std::max(30, geometry.min_num_inliers)) return;
                    estimated[i] = {ca, cb, g.F};
                    valid[i] = 1;
                };
                // Worker threads must unwind locally so cancel::check() rethrows after join.
                try {
                    estimate();
                } catch (const Cancelled&) {
                    break;
                }
                if (progress) {
                    std::lock_guard<std::mutex> lock(progress_mutex);
                    progress(++done, db.pairs.size());
                }
            }
        };
        std::vector<std::thread> pool;
        for (size_t i = 1; i < count; i++) pool.emplace_back(worker);
        worker();
        for (std::thread& thread : pool) thread.join();
        cancel::check();
        std::vector<FocalGraphEdge> edges;
        for (size_t i = 0; i < estimated.size(); i++) if (valid[i]) edges.push_back(estimated[i]);
        result = calibrateFocalGraph(cameras, fixed, edges, options);
    }
    if (has_unknown_fisheye) {
        focal_graph_detail::calibrateFisheyeViewGraph(db, features, camera_ids, fixed,
                                                      geometry, threads, options, result);
    }
    return result;
}

}  // namespace sfm
