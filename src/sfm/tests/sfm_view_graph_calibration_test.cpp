#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <vector>

#include "sfm/core/Pose.h"
#include "sfm/map/ViewGraphCalibration.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;

static Mat3 fundamental(const Camera& a, const Camera& b, const Mat3& R, const Vec3& t) {
    const Mat3 cross{0, -t.z, t.y, t.z, 0, -t.x, -t.y, t.x, 0};
    return mul(mul(transpose(inverse3(b.K())), mul(cross, R)), inverse3(a.K()));
}

static int testViewGraphCalibration(int, char**) {
    Camera a = Camera::defaultFor(1, 1600, 1200, 800, CamModel::Pinhole);
    Camera b = Camera::defaultFor(2, 1600, 1200, 1200, CamModel::Pinhole);
    std::vector<FocalGraphEdge> edges;
    for (int i = 0; i < 18; i++) {
        const Mat3 R = angleAxisToRotation({0.05 * std::sin(i), 0.08 + 0.02 * i,
                                            -0.03 * std::cos(i * 0.7)});
        const Vec3 t{0.4 + 0.03 * i, 0.2 * std::sin(i * 0.4), 0.3 + 0.01 * i};
        if (i % 3 == 0) edges.push_back({1, 1, fundamental(a, a, R, t)});
        else if (i % 3 == 1) edges.push_back({2, 2, fundamental(b, b, R, t)});
        else edges.push_back({1, 2, fundamental(a, b, R, t)});
    }
    Camera guess_a = a, guess_b = b;
    guess_a.setFocal(950);
    guess_b.setFocal(1050);
    const std::map<uint32_t, Camera> guesses{{1, guess_a}, {2, guess_b}};
    focal_graph_detail::Constraint constraint;
    const bool decomposed = focal_graph_detail::decompose(edges.back().F, guess_a, guess_b, constraint);
    focal_graph_detail::Linearization analytic, left, right;
    bool jacobian = decomposed && focal_graph_detail::linearize(constraint, 0.1, -0.1, analytic);
    constexpr double eps = 1e-6;
    for (int axis = 0; axis < 2 && jacobian; axis++) {
        const double da = axis == 0 ? eps : 0, db = axis == 1 ? eps : 0;
        jacobian = focal_graph_detail::linearize(constraint, 0.1 - da, -0.1 - db, left) &&
                   focal_graph_detail::linearize(constraint, 0.1 + da, -0.1 + db, right);
        for (int k = 0; k < 2 && jacobian; k++) {
            const double numerical = (right.residual[k] - left.residual[k]) / (2 * eps);
            const double exact = axis == 0 ? analytic.ja[k] : analytic.jb[k];
            jacobian = std::abs(numerical - exact) < 1e-5 * std::max(1.0, std::abs(exact));
        }
    }
    const auto both = calibrateFocalGraph(guesses, {}, edges);
    std::printf("constraints: %zu, cost %.9g -> %.9g, calibrated: %zu\n",
                both.edges, both.initial_cost, both.final_cost, both.calibrated.size());
    const bool recovered = both.calibrated.size() == 2 && both.final_cost < both.initial_cost &&
        std::abs(both.cameras.at(1).focal() / a.focal() - 1) < 0.02 &&
        std::abs(both.cameras.at(2).focal() / b.focal() - 1) < 0.02;
    auto fixed_cameras = guesses;
    fixed_cameras[1] = a;
    const auto fixed = calibrateFocalGraph(fixed_cameras, {1}, edges);
    const bool prior = fixed.cameras.at(1).focal() == a.focal() && fixed.calibrated.count(2) &&
                       std::abs(fixed.cameras.at(2).focal() / b.focal() - 1) < 0.02;
    auto contaminated = edges;
    Camera wrong_a = a, wrong_b = b;
    wrong_a.setFocal(500); wrong_b.setFocal(1700);
    for (int i = 0; i < 4; i++) {
        const Mat3 R = angleAxisToRotation({0.1, 0.1 + 0.05 * i, -0.08});
        contaminated.push_back({1, 2, fundamental(wrong_a, wrong_b, R, {0.7, 0.2, 0.3})});
    }
    const auto robust = calibrateFocalGraph(guesses, {}, contaminated);
    const bool outliers = robust.calibrated.size() == 2 &&
        std::abs(robust.cameras.at(1).focal() / a.focal() - 1) < 0.03 &&
        std::abs(robust.cameras.at(2).focal() / b.focal() - 1) < 0.03;
    const auto too_few = calibrateFocalGraph(guesses, {}, {edges[0]});
    const bool underconstrained = too_few.calibrated.empty() &&
                                  too_few.cameras.at(1).focal() == guess_a.focal();
    Camera wide = guess_a;
    wide.model = CamModel::OpenCVFisheye;
    auto mixed = guesses;
    mixed[1] = wide;
    const auto fisheye = calibrateFocalGraph(mixed, {}, edges);
    const bool excluded = !fisheye.calibrated.count(1) && fisheye.cameras.at(1).focal() == wide.focal();

    // End-to-end calibrateViewGraph over synthetic pixel correspondences.
    MatchesDatabase db;
    db.images.resize(4);
    std::vector<FeatureSet> features(4);
    std::vector<uint32_t> camera_ids{1, 1, 2, 2};
    std::vector<Pose> poses(4);
    for (size_t i = 0; i < 4; i++) {
        poses[i].R = angleAxisToRotation({0.04 * (double)i, 0.14 * (double)i, -0.05 * (double)i});
        poses[i].t = {0.45 * (double)i, 0.12 * std::sin((double)i), 0.18 * (double)i};
        features[i].width = 1600;
        features[i].height = 1200;
        features[i].extract_width = 800;
        features[i].extract_height = 600;
    }
    std::mt19937 rng(73);
    std::uniform_real_distribution<double> xy(-2.0, 2.0), depth(4.0, 10.0);
    std::normal_distribution<double> noise(0.0, 0.25);
    std::vector<Vec3> cloud;
    for (int p = 0; p < 120; p++) cloud.push_back({xy(rng), xy(rng), depth(rng)});
    for (size_t i = 0; i < 4; i++) {
        const Camera& cam = i < 2 ? a : b;
        for (const Vec3& X : cloud) {
            const Vec2 px = cam.project(mul(poses[i].R, X) + poses[i].t);
            features[i].keypoints.push_back({(float)(px.x + noise(rng)), (float)(px.y + noise(rng))});
        }
    }
    for (uint32_t i = 0; i < 4; i++)
        for (uint32_t j = i + 1; j < 4; j++) {
            TwoViewMatches pair;
            pair.image1 = i;
            pair.image2 = j;
            pair.config = (int)TwoViewConfig::Uncalibrated;
            for (uint32_t k = 0; k < (uint32_t)cloud.size(); k++) pair.matches.push_back({k, k});
            db.pairs.push_back(std::move(pair));
        }
    TwoViewOptions tv;
    tv.ransac.min_num_trials = 30;
    tv.ransac.max_num_trials = 200;
    tv.ransac.max_error = 2.0;
    size_t progress_calls = 0;
    const auto from_db = calibrateViewGraph(db, features, camera_ids, guesses, {}, tv, 2, {},
                                            [&](size_t, size_t) { progress_calls++; });
    const bool view_graph = from_db.calibrated.size() == 2 && from_db.edges == db.pairs.size() &&
        progress_calls == db.pairs.size() &&
        std::abs(from_db.cameras.at(1).focal() / a.focal() - 1) < 0.05 &&
        std::abs(from_db.cameras.at(2).focal() / b.focal() - 1) < 0.05;

    // Invalid pinhole intrinsics must be skipped before RANSAC.
    auto bad_cameras = guesses;
    bad_cameras[1].fx = bad_cameras[1].fy = 0;
    bad_cameras[2].cx = std::numeric_limits<double>::quiet_NaN();
    size_t bad_progress = 0;
    const auto skipped_invalid = calibrateViewGraph(db, features, camera_ids, bad_cameras, {}, tv, 2, {},
                                                    [&](size_t, size_t) { bad_progress++; });
    const bool invalid_skipped = skipped_invalid.calibrated.empty() &&
                                 skipped_invalid.edges == 0 && bad_progress == 0;

    // Pre-cancelled run must unwind worker threads cleanly and rethrow Cancelled.
    bool cancelled = false;
    {
        std::atomic<bool> stop{true};
        struct ResetCancel {
            ~ResetCancel() { cancel::set_token(nullptr); }
        } reset_cancel;
        cancel::set_token(&stop);
        try {
            calibrateViewGraph(db, features, camera_ids, guesses, {}, tv, 2);
        } catch (const Cancelled&) {
            cancelled = true;
        }
    }

    std::printf("Fetzer jacobians: %s\n", jacobian ? "PASS" : "FAIL");
    std::printf("shared and different camera focal recovery: %s (%.3f %.3f)\n",
                recovered ? "PASS" : "FAIL", both.cameras.at(1).focal(), both.cameras.at(2).focal());
    std::printf("fixed focal prior: %s\n", prior ? "PASS" : "FAIL");
    std::printf("robust to inconsistent edges: %s (%.3f %.3f)\n", outliers ? "PASS" : "FAIL",
                robust.cameras.at(1).focal(), robust.cameras.at(2).focal());
    std::printf("insufficient edges and fisheye: %s\n", underconstrained && excluded ? "PASS" : "FAIL");
    std::printf("calibrateViewGraph end-to-end: %s (%.3f %.3f, edges=%zu)\n",
                view_graph ? "PASS" : "FAIL", from_db.cameras.at(1).focal(),
                from_db.cameras.at(2).focal(), from_db.edges);
    std::printf("invalid pinhole skipped without work: %s\n", invalid_skipped ? "PASS" : "FAIL");
    std::printf("cancelled view graph unwinds cleanly: %s\n", cancelled ? "PASS" : "FAIL");

    // Fisheye view-graph calibration: single, distorted, dual-fisheye, mixed pinhole/equirect.
    auto makeSyntheticDb = [](const std::vector<Camera>& view_cams, double noise_px,
                              int outliers, uint32_t seed, MatchesDatabase& out_db,
                              std::vector<FeatureSet>& out_feats) {
        const size_t nv = view_cams.size();
        out_db = {};
        out_db.images.resize(nv);
        out_feats.assign(nv, FeatureSet{});
        std::vector<Pose> vposes(nv);
        for (size_t i = 0; i < nv; i++) {
            vposes[i].R = angleAxisToRotation({0.07 * std::sin(0.9 * (double)i),
                                               0.18 * (double)i,
                                               -0.06 * std::cos(0.7 * (double)i)});
            vposes[i].t = {0.55 * (double)i, 0.25 * std::sin((double)i),
                           0.3 * std::cos(0.8 * (double)i)};
            out_feats[i].width = view_cams[i].width;
            out_feats[i].height = view_cams[i].height;
        }
        std::mt19937 r(seed);
        std::uniform_real_distribution<double> az(-1.35, 1.35), el(-0.85, 0.85), dist(3.5, 9.0);
        std::normal_distribution<double> gn(0.0, noise_px);
        std::vector<Vec3> pts3d;
        for (int p = 0; p < 160; p++) {
            const double th = az(r), ph = el(r), d = dist(r);
            pts3d.push_back({d * std::cos(ph) * std::sin(th) + 1.0,
                             d * std::sin(ph),
                             d * std::cos(ph) * std::cos(th)});
        }
        for (size_t i = 0; i < nv; i++) {
            std::uniform_real_distribution<double> ux(20.0, (double)view_cams[i].width - 20.0);
            std::uniform_real_distribution<double> uy(20.0, (double)view_cams[i].height - 20.0);
            for (size_t p = 0; p < pts3d.size(); p++) {
                const Vec3 pc = mul(vposes[i].R, pts3d[p]) + vposes[i].t;
                const Vec2 px = view_cams[i].project(pc);
                const bool bad = (int)p < outliers;
                const double x = bad ? ux(r) : px.x + gn(r);
                const double y = bad ? uy(r) : px.y + gn(r);
                out_feats[i].keypoints.push_back({(float)x, (float)y});
            }
        }
        for (size_t i = 0; i < nv; i++) {
            for (size_t j = i + 1; j < nv; j++) {
                TwoViewMatches pair;
                pair.image1 = (uint32_t)i;
                pair.image2 = (uint32_t)j;
                pair.config = (int)TwoViewConfig::Uncalibrated;
                for (uint32_t k = 0; k < (uint32_t)pts3d.size(); k++) {
                    const auto& ka = out_feats[i].keypoints[k];
                    const auto& kb = out_feats[j].keypoints[k];
                    if (ka.x < 2 || ka.y < 2 || ka.x >= view_cams[i].width - 2 ||
                        ka.y >= view_cams[i].height - 2 || kb.x < 2 || kb.y < 2 ||
                        kb.x >= view_cams[j].width - 2 || kb.y >= view_cams[j].height - 2)
                        continue;
                    pair.matches.push_back({k, k});
                }
                if (pair.matches.size() >= 35) out_db.pairs.push_back(std::move(pair));
            }
        }
    };

    // 1. Single OpenCVFisheye with distortion, noise, outliers, and far-off initial guess.
    Camera fish_true = Camera::defaultFor(1, 1600, 1200, 520, CamModel::OpenCVFisheye);
    fish_true.k1 = -0.05;
    fish_true.k2 = 0.01;
    Camera fish_guess = fish_true;
    fish_guess.setFocal(900);
    MatchesDatabase fish_db;
    std::vector<FeatureSet> fish_feats;
    makeSyntheticDb({fish_true, fish_true, fish_true, fish_true, fish_true}, 0.4, 24, 91,
                    fish_db, fish_feats);
    const auto fish_res = calibrateViewGraph(fish_db, fish_feats, {1, 1, 1, 1, 1},
                                             {{1, fish_guess}}, {}, tv, 2);
    const bool fish_ok = fish_res.calibrated.count(1) &&
                         std::abs(fish_res.cameras.at(1).focal() / fish_true.focal() - 1.0) < 0.04;
    std::printf("fisheye single (distorted + outliers): %s (%.2f vs %.2f, edges=%zu)\n",
                fish_ok ? "PASS" : "FAIL", fish_res.cameras.at(1).focal(), fish_true.focal(),
                fish_res.edges);

    // 2. Dual unknown fisheye (OpenCVFisheye + ThinPrismFisheye) with different focals.
    Camera fish_b = Camera::defaultFor(2, 1600, 1200, 680, CamModel::ThinPrismFisheye);
    Camera fish_a_guess = Camera::defaultFor(1, 1600, 1200, 636, CamModel::OpenCVFisheye);
    Camera fish_b_guess = fish_b;
    fish_b_guess.setFocal(480);
    Camera fish_a_true = Camera::defaultFor(1, 1600, 1200, 450, CamModel::OpenCVFisheye);
    MatchesDatabase dual_db;
    std::vector<FeatureSet> dual_feats;
    makeSyntheticDb({fish_a_true, fish_a_true, fish_a_true, fish_b, fish_b, fish_b},
                    0.25, 0, 113, dual_db, dual_feats);
    const auto dual_res = calibrateViewGraph(dual_db, dual_feats, {1, 1, 1, 2, 2, 2},
                                             {{1, fish_a_guess}, {2, fish_b_guess}}, {}, tv, 2);
    const bool dual_ok = dual_res.calibrated.count(1) && dual_res.calibrated.count(2) &&
                         std::abs(dual_res.cameras.at(1).focal() / fish_a_true.focal() - 1.0) < 0.04 &&
                         std::abs(dual_res.cameras.at(2).focal() / fish_b.focal() - 1.0) < 0.04;
    std::printf("fisheye dual (OpenCV + ThinPrism): %s (%.2f vs %.2f, %.2f vs %.2f)\n",
                dual_ok ? "PASS" : "FAIL", dual_res.cameras.at(1).focal(), fish_a_true.focal(),
                dual_res.cameras.at(2).focal(), fish_b.focal());

    // 3. Mixed unknown OpenCVFisheye with fixed Equirect neighbor (no self-pairs).
    Camera eq = Camera::defaultFor(2, 2048, 1024, 0, CamModel::Equirect);
    MatchesDatabase mix_db;
    std::vector<FeatureSet> mix_feats;
    makeSyntheticDb({fish_a_true, eq, eq, eq, eq}, 0.25, 0, 141, mix_db, mix_feats);
    // Drop equirect-equirect pairs so fisheye relies purely on cross-model pairs.
    mix_db.pairs.erase(std::remove_if(mix_db.pairs.begin(), mix_db.pairs.end(),
                                      [](const TwoViewMatches& p) {
                                          return p.image1 > 0 && p.image2 > 0;
                                      }),
                       mix_db.pairs.end());
    const auto mix_res = calibrateViewGraph(mix_db, mix_feats, {1, 2, 2, 2, 2},
                                            {{1, fish_a_guess}, {2, eq}}, {2}, tv, 2);
    const bool mix_ok = mix_res.calibrated.count(1) && !mix_res.calibrated.count(2) &&
                        std::abs(mix_res.cameras.at(1).focal() / fish_a_true.focal() - 1.0) < 0.05;
    std::printf("fisheye + equirect mixed: %s (%.2f vs %.2f)\n",
                mix_ok ? "PASS" : "FAIL", mix_res.cameras.at(1).focal(), fish_a_true.focal());

    // 4. Underconstrained and invalid fisheye skipped cleanly; cancellation unwinds.
    Camera fish_bad = fish_guess;
    fish_bad.fx = fish_bad.fy = 0.0;
    const auto fish_bad_res = calibrateViewGraph(fish_db, fish_feats, {1, 1, 1, 1, 1},
                                                 {{1, fish_bad}}, {}, tv, 2);
    MatchesDatabase fish_few = fish_db;
    fish_few.pairs.resize(2);
    const auto fish_few_res = calibrateViewGraph(fish_few, fish_feats, {1, 1, 1, 1, 1},
                                                 {{1, fish_guess}}, {}, tv, 2);
    const bool fish_guard_ok = fish_bad_res.calibrated.empty() && fish_few_res.calibrated.empty();
    std::printf("fisheye invalid/underconstrained skipped: %s\n", fish_guard_ok ? "PASS" : "FAIL");

    std::atomic<bool> fish_stop{true};
    bool fish_cancelled = false;
    cancel::set_token(&fish_stop);
    try {
        calibrateViewGraph(fish_db, fish_feats, {1, 1, 1, 1, 1}, {{1, fish_guess}}, {}, tv, 2);
    } catch (const Cancelled&) {
        fish_cancelled = true;
    }
    cancel::set_token(nullptr);
    std::printf("cancelled fisheye view graph unwinds cleanly: %s\n",
                fish_cancelled ? "PASS" : "FAIL");

    return jacobian && recovered && prior && outliers && underconstrained && excluded &&
           view_graph && invalid_skipped && cancelled &&
           fish_ok && dual_ok && mix_ok && fish_guard_ok && fish_cancelled ? 0 : 1;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, testViewGraphCalibration); }
