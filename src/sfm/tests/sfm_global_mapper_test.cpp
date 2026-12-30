#include <cmath>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <vector>

#include "sfm/Pipeline.h"
#include "sfm/core/Progress.h"
#include "sfm/map/Mapper.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;

static int testGlobalMapper(int argc, char** argv) {
    bool gpu_ba = false, rig = false, unknown_focal = false, gravity = false;
    for (int i = 1; i < argc; i++) {
        gpu_ba = gpu_ba || std::string(argv[i]) == "--vulkan";
        rig = rig || std::string(argv[i]) == "--rig";
        unknown_focal = unknown_focal || std::string(argv[i]) == "--unknown-focal";
        gravity = gravity || std::string(argv[i]) == "--gravity";
    }
    constexpr uint32_t nimages = 6, npoints = 160;
    MatchesDatabase db;
    db.images.resize(nimages);
    std::vector<FeatureSet> features(nimages);
    const Camera camera = Camera::defaultFor(1, 1280, 960, 1000);
    const std::vector<Vec3> centres = {{0, 0, 0}, {0.8, 0, 0}, {0.1, 0.7, 0.1},
                                       {0.8, 0.7, 0.1}, {0.4, 0.3, 0.4}, {1.1, 0.4, 0.3}};
    RigTable rigs;
    if (rig) {
        RigSpec spec;
        spec.members.resize(2);
        spec.members[0].has_ext = spec.members[1].has_ext = true;
        spec.members[0].ext = {mat3Identity(), {0, 0, 0}};
        spec.members[1].ext = {angleAxisToRotation({0.01, -0.02, 0.005}), {-0.3, 0.02, 0}};
        spec.frames = {{0, 1}, {2, 3}, {4, 5}};
        rigs.rigs.push_back(spec);
        rigs.index(nimages);
    }
    std::vector<Pose> poses(nimages);
    const Mat3 global_tilt = gravity ? angleAxisToRotation({0.42, -0.28, 0.15}) : mat3Identity();
    for (uint32_t i = 0; i < nimages; i++) {
        db.images[i] = {"global_" + std::to_string(i) + ".jpg", npoints};
        features[i].width = 1280;
        features[i].height = 960;
        const uint32_t frame = rig ? i / 2 : i;
        const Mat3 R = mul(angleAxisToRotation({0.01 * frame, 0.025 * frame, -0.005 * frame}),
                           global_tilt);
        const Pose frame_pose{R, mul(R, centres[rig ? 2 * frame : frame]) * -1.0};
        poses[i] = rig ? composePose(rigs.rigs[0].members[i % 2].ext, frame_pose) : frame_pose;
    }
    std::mt19937 rng(42);
    std::uniform_real_distribution<double> xy(-1.5, 1.5), z(4, 8);
    std::normal_distribution<double> noise(0, 0.12);
    for (uint32_t p = 0; p < npoints; p++) {
        const Vec3 x{xy(rng), xy(rng), z(rng)};
        for (uint32_t i = 0; i < nimages; i++) {
            const Vec2 pixel = camera.project(mul(poses[i].R, x) + poses[i].t);
            features[i].keypoints.push_back({(float)(pixel.x + noise(rng)),
                                             (float)(pixel.y + noise(rng)), 2, 0, 0});
        }
    }
    for (uint32_t i = 0; i < nimages; i++)
        for (uint32_t j = i + 1; j < nimages; j++) {
            TwoViewMatches pair;
            pair.image1 = i;
            pair.image2 = j;
            pair.config = (int)TwoViewConfig::Uncalibrated;
            for (uint32_t p = 0; p < npoints; p++) pair.matches.push_back({p, p});
            db.pairs.push_back(std::move(pair));
        }
    SfmConfig cfg;
    cfg.mapper_mode = "global";
    cfg.quiet = true;
    cfg.threads = 2;
    cfg.mapper.verbose = false;
    cfg.mapper.initial_cameras = {{1, camera}};
    cfg.mapper.known_focal_cameras = {1};
    cfg.mapper.given_focal_cameras = {1};
    if (unknown_focal) {
        cfg.mapper.initial_cameras.at(1).setFocal(1200);
        cfg.mapper.known_focal_cameras.clear();
        cfg.mapper.given_focal_cameras.clear();
    }
    cfg.mapper.ba_real = gpu_ba ? "float" : "cpu";
    cfg.mapper.ba_real_coarse = cfg.mapper.ba_real;
    cfg.manager.do_grow = false;
    cfg.manager.do_reseed = false;
    cfg.manager.do_audit = false;
    cfg.assemble.reseed_trials = 0;
    struct DeclaredUpSource : PriorSource {
        std::vector<Vec3> ups;
        bool has(uint32_t i) const override { return i < ups.size(); }
        bool relativeRotation(uint32_t, uint32_t, Mat3&, double&) const override { return false; }
        std::vector<uint32_t> neighbours(uint32_t) const override { return {}; }
        bool declaredUp(uint32_t i, Vec3& u) const override {
            if (i >= ups.size()) return false;
            u = ups[i];
            return true;
        }
        PosePriors factors(const std::vector<PosedImage>&) override { return {}; }
    } up_source;
    const Vec3 up_w{0, 0, 1};
    if (gravity) {
        for (uint32_t i = 0; i < nimages; i++) up_source.ups.push_back(mul(poses[i].R, up_w));
    }
    Mapper mapper(db, features, cfg.mapper, std::vector<uint32_t>(nimages, 1), rig ? &rigs : nullptr,
                  nullptr, gravity ? &up_source : nullptr);
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = std::filesystem::temp_directory_path() /
                      ("spirula_global_mapper_test_" + std::to_string(nonce));
    if (!std::filesystem::create_directory(path)) return 1;
    RunContext context;
    context.set_progress_dir((path / "progress").string());
    bool early_preview = false, incremental_seed = false;
    context.set_events([&](const Event& event) {
        progress::status(event);
        incremental_seed = incremental_seed || event.stage == Stage::Seed;
        if (event.stage == Stage::GlobalInitialize && event.kind == Event::Kind::Progress &&
            event.done > 0 && event.done < 9000)
            early_preview = early_preview || std::filesystem::exists(path / "progress" / "model.bin");
    });
    AssembleStats stats;
    auto models = runMapper(mapper, db, features, cfg, stats);
    if (models.size() != 1 || models[0].numRegistered() != nimages ||
        models[0].points3D.size() < 80) {
        std::printf("global mapping and BA: FAIL (%zu models)\n", models.size());
        return 1;
    }
    double mean = 0, median = 0;
    size_t observations = 0;
    reprojStats(models[0], features, mean, median, observations);
    models[0].writeBinary(path.string());
    const Reconstruction loaded = Reconstruction::readBinary(path.string());
    std::filesystem::remove_all(path);
    bool ok = early_preview && !incremental_seed && std::isfinite(mean) && mean < 2 && observations >= 300 &&
              loaded.numRegistered() == nimages &&
              loaded.points3D.size() == models[0].points3D.size();
    if (rig) {
        const Pose expected = rigs.rigs[0].members[1].ext;
        for (uint32_t f = 0; f < nimages / 2; f++) {
            const Pose actual = relativePose(loaded.images.at(2 * f).pose,
                                             loaded.images.at(2 * f + 1).pose);
            ok = ok && (actual.t - expected.t).norm() < 1e-4 &&
                 rotationToAngleAxis(mul(actual.R, transpose(expected.R))).norm() < 1e-5;
        }
        const Pose& a = loaded.images.at(0).pose;
        const Pose& b = loaded.images.at(4).pose;
        const Vec3 ca = mul(transpose(a.R), a.t) * -1.0;
        const Vec3 cb = mul(transpose(b.R), b.t) * -1.0;
        ok = ok && std::abs((cb - ca).norm() - (centres[4] - centres[0]).norm()) < 0.1;
    }
    double max_tilt_deg = 0.0;
    if (gravity) {
        for (uint32_t i = 0; i < nimages; i++) {
            const Vec3 wu = mul(transpose(loaded.images.at(i).pose.R), up_source.ups[i]);
            const double ang = std::acos(std::clamp(wu.dot(up_w), -1.0, 1.0)) * 180.0 / M_PI;
            max_tilt_deg = std::max(max_tilt_deg, ang);
        }
        ok = ok && max_tilt_deg < 0.5;
    }
    std::printf("global mapping, BA and export%s%s: %s (%zu points, %zu observations, %.3f px",
                rig ? " with rig" : "", gravity ? " with gravity" : "",
                ok ? "PASS" : "FAIL", models[0].points3D.size(), observations, mean);
    if (gravity) std::printf(", max tilt %.3f deg", max_tilt_deg);
    std::printf(")\n");
    return ok ? 0 : 1;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, testGlobalMapper); }
