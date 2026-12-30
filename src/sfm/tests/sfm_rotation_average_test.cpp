#include <cmath>
#include <cstdio>
#include <vector>

#include "sfm/map/RotationAverage.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;

static int testRotationAverage(int, char**) {
    MatchesDatabase db;
    db.images.resize(8);
    std::vector<Mat3> truth;
    for (int i = 0; i < 8; i++)
        truth.push_back(angleAxisToRotation({0.04 * i, -0.07 * i, 0.025 * i}));
    std::vector<RelativeViewEdge> edges;
    auto add = [&](uint32_t a, uint32_t b, const Mat3& rotation, uint32_t weight) {
        TwoViewMatches p;
        p.image1 = a;
        p.image2 = b;
        db.pairs.push_back(p);
        RelativeViewEdge e;
        e.pose.R = rotation;
        e.inliers = weight;
        e.status = RelativeViewStatus::Accepted;
        edges.push_back(e);
    };
    for (uint32_t i = 0; i < 5; i++)
        for (uint32_t j = i + 1; j < 5; j++) {
            const Mat3 relative = mul(truth[j], transpose(truth[i]));
            const double d = 0.002 * (int(j - i) - 2);
            add(i, j, mul(angleAxisToRotation({d, -d * 0.5, d * 0.3}), relative), 100);
        }
    const size_t bad_edge = edges.size();
    add(0, 4, mul(angleAxisToRotation({0.5, 0, 0}),
                  mul(truth[4], transpose(truth[0]))), 1000);
    add(6, 5, mul(truth[5], transpose(truth[6])), 100);
    RotationAverageOptions opt;
    opt.irls_sigma_radians = 0.025;
    opt.max_error_radians = 0.10;
    const RotationAverageResult result = averageViewRotations(db, edges, opt);
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
        failures += !ok;
    };
    check(result.converged, "rotation solver converged");
    double worst = 0;
    for (int i = 0; i < 5; i++) {
        const Mat3 expected = mul(truth[i], transpose(truth[0]));
        worst = std::max(worst,
                         rotationToAngleAxis(mul(result.rotations[i], transpose(expected))).norm());
    }
    check(worst < 0.01, "noisy rotations recovered up to gauge");
    check(!result.accepted[bad_edge], "inconsistent relative rotation removed");
    RotationAverageOptions l1_only = opt;
    l1_only.irls_iterations = 0;
    const RotationAverageResult l1_result = averageViewRotations(db, edges, l1_only);
    double l1_worst = 0;
    for (int i = 0; i < 5; i++) {
        const Mat3 expected = mul(truth[i], transpose(truth[0]));
        l1_worst = std::max(l1_worst,
                            rotationToAngleAxis(mul(l1_result.rotations[i], transpose(expected))).norm());
    }
    check(l1_result.converged && l1_worst < 0.01 && !l1_result.accepted[bad_edge],
          "L1 ADMM rejects a high-weight outlier");
    check(result.component[0] == 0 && result.component[4] == 0 &&
          result.component[5] == 5 && result.component[6] == 5 &&
          result.component[7] == UINT32_MAX,
          "disconnected components and isolated image");
    const Mat3 expected = mul(truth[6], transpose(truth[5]));
    check(rotationToAngleAxis(mul(result.rotations[6], transpose(expected))).norm() < 1e-8,
          "reversed edge convention");
    MatchesDatabase rig_db;
    rig_db.images.resize(6);
    RigSpec spec;
    spec.members.resize(2);
    spec.members[0].has_ext = true;
    spec.members[0].ext = {mat3Identity(), {0, 0, 0}};
    spec.members[1].has_ext = true;
    spec.members[1].ext = {angleAxisToRotation({0.1, -0.3, 0.2}), {0.2, 0, 0}};
    spec.frames = {{0, 1}, {2, 3}, {4, 5}};
    RigTable rigs;
    rigs.rigs.push_back(spec);
    rigs.index(rig_db.images.size());
    std::vector<Mat3> rig_truth;
    for (uint32_t f = 0; f < 3; f++) {
        const Mat3 frame_rotation = angleAxisToRotation({0.04 * f, -0.08 * f, 0.03 * f});
        for (uint32_t m = 0; m < 2; m++)
            rig_truth.push_back(mul(spec.members[m].ext.R, frame_rotation));
    }
    std::vector<RelativeViewEdge> rig_edges;
    auto rig_edge = [&](uint32_t a, uint32_t b, const Mat3& noise) {
        TwoViewMatches pair;
        pair.image1 = a;
        pair.image2 = b;
        rig_db.pairs.push_back(pair);
        RelativeViewEdge edge;
        edge.pose.R = mul(noise, mul(rig_truth[b], transpose(rig_truth[a])));
        edge.inliers = 100;
        edge.status = RelativeViewStatus::Accepted;
        rig_edges.push_back(edge);
    };
    for (uint32_t a = 0; a < 3; a++)
        for (uint32_t b = a + 1; b < 3; b++)
            for (uint32_t m = 0; m < 2; m++)
                rig_edge(2 * a + m, 2 * b + m,
                         angleAxisToRotation({m ? 0.004 : -0.004, 0.002, 0}));
    rig_edge(0, 1, mat3Identity());
    rig_edge(2, 3, angleAxisToRotation({0.5, 0, 0}));
    const auto rig_result = averageRigViewRotations(rig_db, rig_edges, &rigs, opt);
    bool rig_ok = true;
    for (uint32_t f = 0; f < 3; f++) {
        const Mat3 actual = mul(rig_result.rotations[2 * f + 1],
                                transpose(rig_result.rotations[2 * f]));
        rig_ok = rig_ok && rotationToAngleAxis(mul(actual, transpose(spec.members[1].ext.R))).norm()
                           < 1e-8;
    }
    check(rig_ok && rig_result.accepted[6] && !rig_result.accepted[7],
          "fixed rig rotations share frame orientation and reject inconsistent edges");
    rigs.rigs[0].members[1].ext_fixed = false;
    const auto free_result = averageRigViewRotations(rig_db, rig_edges, &rigs, opt);
    const auto independent = averageViewRotations(rig_db, rig_edges, opt);
    bool free_ok = free_result.accepted == independent.accepted &&
                   free_result.component == independent.component;
    for (size_t i = 0; i < rig_db.images.size(); i++)
        free_ok = free_ok && rotationToAngleAxis(mul(free_result.rotations[i],
                                       transpose(independent.rotations[i]))).norm() < 1e-10;
    check(free_ok, "refinable rig rotation is not treated as fixed");
    MatchesDatabase loop_db;
    constexpr uint32_t loop_size = 128;
    loop_db.images.resize(loop_size);
    std::vector<RelativeViewEdge> loop_edges;
    for (uint32_t i = 0; i < loop_size; i++) {
        TwoViewMatches pair;
        pair.image1 = i;
        pair.image2 = (i + 1) % loop_size;
        loop_db.pairs.push_back(pair);
        RelativeViewEdge edge;
        edge.status = RelativeViewStatus::Accepted;
        edge.inliers = 100;
        edge.pose.R = i + 1 == loop_size ? mat3Identity() : angleAxisToRotation({0, 0, 0.002});
        loop_edges.push_back(edge);
    }
    RotationAverageOptions loop_opt;
    loop_opt.max_iterations = 20;
    loop_opt.max_error_radians = 0.3;
    const auto loop = averageViewRotations(loop_db, loop_edges, loop_opt);
    double loop_error = 0;
    for (const Mat3& R : loop.rotations)
        loop_error = std::max(loop_error, rotationToAngleAxis(R).norm());
    check(loop.converged && loop_error < 0.01 && loop.accepted.back(),
          "long loop distributes rotational drift globally");

    // Gravity aligns a tilted component upright (yaw-only anchor on root).
    {
        MatchesDatabase gdb;
        gdb.images.resize(6);
        const Vec3 up_w{0, 0, 1};
        std::vector<Mat3> gtruth(6);
        std::vector<RelativeViewEdge> gedges;
        std::vector<RotationGravityPrior> gpriors;
        const Mat3 global_tilt = angleAxisToRotation({0.45, -0.35, 0.2});
        for (uint32_t i = 0; i < 6; i++) {
            const Mat3 local = angleAxisToRotation({0.08 * (i % 3), -0.05 * i, 0.12 * i});
            gtruth[i] = mul(local, global_tilt);
            gpriors.push_back({i, mul(gtruth[i], up_w), 0.015});
        }
        for (uint32_t i = 0; i < 6; i++)
            for (uint32_t j = i + 1; j < 6; j++) {
                TwoViewMatches pair;
                pair.image1 = i;
                pair.image2 = j;
                gdb.pairs.push_back(pair);
                RelativeViewEdge e;
                e.status = RelativeViewStatus::Accepted;
                e.inliers = 100;
                e.pose.R = mul(gtruth[j], transpose(gtruth[i]));
                gedges.push_back(e);
            }
        RotationAverageOptions gopt;
        gopt.gravity = &gpriors;
        const auto res = averageViewRotations(gdb, gedges, gopt);
        double max_tilt = 0.0;
        for (uint32_t i = 0; i < 6; i++) {
            const Vec3 world_u = mul(transpose(res.rotations[i]), gpriors[i].up);
            max_tilt = std::max(max_tilt, std::acos(std::clamp(world_u.dot(up_w), -1.0, 1.0)));
        }
        check(res.converged && res.gravity_components == 1 && max_tilt < 1e-4,
              "gravity aligns tilted component upright with yaw-only root anchor");
    }

    // Gravity removes tilt drift across a long loop and rejects a bad up prior.
    {
        MatchesDatabase gdb;
        constexpr uint32_t count = 64;
        gdb.images.resize(count);
        const Vec3 up_w{0, 0, 1};
        std::vector<Mat3> gtruth(count);
        std::vector<RelativeViewEdge> gedges;
        std::vector<RotationGravityPrior> gpriors;
        for (uint32_t i = 0; i < count; i++) {
            gtruth[i] = angleAxisToRotation({0.0, 0.0, 2.0 * M_PI * i / count});
            const Vec3 u = i == 17 ? mul(angleAxisToRotation({0.7, 0.0, 0.0}), mul(gtruth[i], up_w))
                                   : mul(gtruth[i], up_w);
            gpriors.push_back({i, u, 0.015});
        }
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t j = (i + 1) % count;
            TwoViewMatches pair;
            pair.image1 = i;
            pair.image2 = j;
            gdb.pairs.push_back(pair);
            RelativeViewEdge e;
            e.status = RelativeViewStatus::Accepted;
            e.inliers = 100;
            const Mat3 rel = mul(gtruth[j], transpose(gtruth[i]));
            const Mat3 drift = i + 1 == count ? mat3Identity() : angleAxisToRotation({0.002, -0.001, 0});
            e.pose.R = mul(drift, rel);
            gedges.push_back(e);
        }
        RotationAverageOptions gopt;
        gopt.gravity = &gpriors;
        gopt.gravity_max_spread_radians = 15.0 * M_PI / 180.0;
        const auto res = averageViewRotations(gdb, gedges, gopt);
        double max_tilt = 0.0;
        size_t kept = 0;
        for (uint32_t i = 0; i < count; i++) {
            kept += res.gravity_accepted[i];
            if (i == 17) continue;
            const Vec3 world_u = mul(transpose(res.rotations[i]), gpriors[i].up);
            max_tilt = std::max(max_tilt, std::acos(std::clamp(world_u.dot(up_w), -1.0, 1.0)));
        }
        check(res.converged && res.gravity_components == 1 && !res.gravity_accepted[17] &&
                  kept == count - 1 && max_tilt < 0.01,
              "gravity removes loop tilt drift and rejects outlier up prior");
    }

    // Mixed components, single prior, and fail-closed on contradictory up votes.
    {
        MatchesDatabase gdb;
        gdb.images.resize(7);
        const Vec3 up_w{0, 0, 1};
        std::vector<RelativeViewEdge> gedges;
        auto addEdge = [&](uint32_t a, uint32_t b, const Mat3& R) {
            TwoViewMatches p;
            p.image1 = a;
            p.image2 = b;
            gdb.pairs.push_back(p);
            RelativeViewEdge e;
            e.status = RelativeViewStatus::Accepted;
            e.inliers = 100;
            e.pose.R = R;
            gedges.push_back(e);
        };
        const Mat3 r0 = angleAxisToRotation({0.3, -0.2, 0.1});
        const Mat3 r1 = angleAxisToRotation({0.1, 0.25, -0.3});
        addEdge(0, 1, mul(r1, transpose(r0)));
        addEdge(2, 3, mat3Identity());
        addEdge(4, 5, mat3Identity());
        addEdge(5, 6, mat3Identity());
        addEdge(4, 6, mat3Identity());
        std::vector<RotationGravityPrior> gpriors = {
            {0, mul(r0, up_w), 0.02},
            {4, {1, 0, 0}, 0.02},
            {5, {0, 1, 0}, 0.02},
            {6, {0, 0, -1}, 0.02},
        };
        RotationAverageOptions gopt;
        gopt.gravity = &gpriors;
        gopt.gravity_max_spread_radians = 15.0 * M_PI / 180.0;
        const auto res = averageViewRotations(gdb, gedges, gopt);
        const Vec3 world_u0 = mul(transpose(res.rotations[0]), gpriors[0].up);
        const double tilt0 = std::acos(std::clamp(world_u0.dot(up_w), -1.0, 1.0));
        const double root2 = rotationToAngleAxis(res.rotations[2]).norm();
        check(res.converged && res.gravity_components == 1 && res.gravity_accepted[0] &&
                  !res.gravity_accepted[1] && !res.gravity_accepted[2] && !res.gravity_accepted[3] &&
                  tilt0 < 1e-4 && root2 < 1e-10,
              "mixed gravity component, unguided component, and fail-closed spread gate");

        // Fixed rig maps member gravity prior into the rig frame.
        RotationAverageOptions ropt;
        std::vector<RotationGravityPrior> rgpriors;
        const Mat3 rig_world = angleAxisToRotation({0.4, -0.3, 0.2});
        for (uint32_t f = 0; f < 3; f++) {
            const uint32_t img = 2 * f + 1;
            const Mat3 frame_R = mul(angleAxisToRotation({0.04 * f, -0.08 * f, 0.03 * f}), rig_world);
            const Mat3 sensor_R = mul(spec.members[1].ext.R, frame_R);
            rgpriors.push_back({img, mul(sensor_R, up_w), 0.02});
        }
        rigs.rigs[0].members[1].ext_fixed = true;
        std::vector<RelativeViewEdge> clean_rig_edges(rig_edges.begin(), rig_edges.begin() + 6);
        MatchesDatabase clean_rig_db;
        clean_rig_db.images.resize(6);
        clean_rig_db.pairs.assign(rig_db.pairs.begin(), rig_db.pairs.begin() + 6);
        ropt.gravity = &rgpriors;
        ropt.irls_sigma_radians = 0.025;
        ropt.max_error_radians = 0.10;
        const auto rres = averageRigViewRotations(clean_rig_db, clean_rig_edges, &rigs, ropt);
        double rig_tilt = 0.0;
        for (size_t k = 0; k < rgpriors.size(); k++) {
            const Vec3 wu = mul(transpose(rres.rotations[rgpriors[k].image]), rgpriors[k].up);
            rig_tilt = std::max(rig_tilt, std::acos(std::clamp(wu.dot(up_w), -1.0, 1.0)));
        }
        check(rres.converged && rres.gravity_components == 1 && rig_tilt < 0.01,
              "fixed rig aligns member gravity priors upright");
    }

    // Invalid gravity prior is rejected.
    {
        std::vector<RotationGravityPrior> bad = {{0, {0, 0, 0}, 0.02}};
        RotationAverageOptions bopt;
        bopt.gravity = &bad;
        bool threw = false;
        try {
            averageViewRotations(db, edges, bopt);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        check(threw, "invalid zero-length gravity prior throws");
    }
    return failures ? 1 : 0;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, testRotationAverage); }
