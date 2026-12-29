#include "cluster/training/BenchProbe.h"

#include "app/Tools.h"
#include "core/AtomicFile.h"
#include "core/CheckedImageWrite.h"
#include "data/JsonWrite.h"

#ifdef SS_BACKEND_VULKAN
#include "app/TrainerCore.h"
#include "backend/api/BackendRuntime.h"
#endif
#ifdef SS_TOOL_SFM
#include "sfm/Pipeline.h"
#endif
#ifdef SS_TOOL_SAM
#include "app/MaskFrames.h"
#include "sam/model/Variants.h"
#endif
#ifdef SS_TOOL_GEOMETRY
#include "moge/model/Variants.h"
#endif
#if defined(SS_BACKEND_VULKAN) && defined(SS_TOOL_MESH)
#include "checkpoint/SplatPly.h"
#include "mesh/MeshImport.h"
#endif

#include <chrono>
#include <cmath>
#include <cstdint>
#include <random>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace spirula::cluster {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

struct Measurement {
    double seconds;
    long long work;
};

double elapsed(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

void write_text(const fs::path& path, const std::string& text) {
    if (!write_file_atomic(path, text.data(), text.size(), {}, FileSync::BeforePublish))
        throw std::runtime_error("cannot write " + path.string());
}

constexpr int kSize = 320;
constexpr int kViews = 3;

std::string image_name(int view) { return "view-" + std::to_string(view) + ".png"; }

void generate_images(const fs::path& root, int views) {
    fs::create_directories(root);
    // A fixed, textured scene with translated views. Marks at several scales
    // give SIFT stable extrema and the matcher real overlapping descriptors.
    struct Mark { int x, y, radius, shade; };
    std::vector<Mark> marks;
    std::mt19937 rng(42);
    for (int i = 0; i < 320; ++i) {
        const int x = 14 + rng() % (kSize - 28);
        const int y = 14 + rng() % (kSize - 28);
        marks.push_back({x, y, 2 + int(rng() % 10), 60 + int(rng() % 196)});
    }
    std::vector<uint8_t> rgb(kSize * kSize * 3);
    for (int view = 0; view < views; ++view) {
        const int shift = 4 * view;
        for (int y = 0; y < kSize; ++y) {
            for (int x = 0; x < kSize; ++x) {
                const int dx = x - kSize / 2 - shift, dy = y - kSize / 2;
                const int sphere = 72 * 72 - dx * dx - dy * dy;
                auto* p = rgb.data() + 3 * (y * kSize + x);
                p[0] = sphere >= 0 ? 145 + int(std::sqrt(sphere)) : 30 + y / 10;
                p[1] = sphere >= 0 ? 59 : 38 + y / 10;
                p[2] = sphere >= 0 ? 38 : 49 + y / 10;
            }
        }
        for (const auto& [cx, cy, r, shade] : marks)
            for (int y = cy - r; y <= cy + r; ++y)
                for (int x = cx + shift - r; x <= cx + shift + r; ++x) {
                    const int dx = x - cx - shift, dy = y - cy;
                    if (x >= kSize || dx * dx + dy * dy > r * r) continue;
                    auto* p = rgb.data() + 3 * (y * kSize + x);
                    p[0] = shade;
                    p[1] = shade * 3 / 4;
                    p[2] = shade / 2;
                }
        const auto path = root / image_name(view);
        if (!write_image_checked(path, rgb.data(), kSize, kSize, 3))
            throw std::runtime_error("cannot write " + path.string());
    }
}

#if defined(SS_BACKEND_VULKAN) || defined(SS_TOOL_GEOMETRY)
void generate_dataset(const fs::path& root, int views) {
    generate_images(root / "images", views);
    const auto sparse = root / "sparse" / "0";
    fs::create_directories(sparse);
    static_assert(kSize == 320);
    write_text(sparse / "cameras.txt", "1 PINHOLE 320 320 280 280 160 160\n");
    std::ostringstream cameras, points;
    for (int i = 0; i < views; ++i)
        cameras << i + 1 << " 1 0 0 0 " << 0.05 * i << " 0 0 1 " << image_name(i) << "\n\n";
    int id = 0;
    for (int y = -8; y <= 8; ++y)
        for (int x = -8; x <= 8; ++x)
            points << ++id << ' ' << x * 0.08 << ' ' << y * 0.08 << ' '
                   << 2.5 + 0.01 * (x + y) << " 145 80 55 0\n";
    write_text(sparse / "images.txt", cameras.str());
    write_text(sparse / "points3D.txt", points.str());
}
#endif

#ifdef SS_BACKEND_VULKAN
Measurement train(const fs::path& root, const std::string& device) {
    generate_dataset(root, kViews);
    if (!backend::device_select_identity(device.c_str()))
        throw std::runtime_error(backend::device_selection_error());
    const TrainProbeWindow window{512, 1024, 2, 8, kViews};
    TrainerSession session;
    session.cfg.data = root.string();
    session.cfg.data_format = "colmap";
    session.cfg.cache_images = "cpu";
    session.cfg.cap_max = window.high_splats;
    session.check_config();
    session.load_dataset();
    const auto [low, high] = session.benchmark(window, {});
    return {(low + high) * window.timed_steps, 2LL * window.timed_steps};
}
#endif

#ifdef SS_TOOL_SFM
sfm::SfmConfig sfm_config(const std::string& device, int stage) {
    sfm::SfmConfig cfg;
    cfg.device_request = device;
    cfg.device_request_set = true;
    cfg.quiet = true;
    cfg.sift.max_num_features = 1024;
    if (const auto error = cfg.finalize(stage); !error.empty()) throw std::runtime_error(error);
    if (const auto error = cfg.resolveDevice(); !error.empty()) throw std::runtime_error(error);
    return cfg;
}

Measurement sfm_probe(const fs::path& root, const std::string& device, bool match) {
    const auto images = root / "images";
    const auto features = root / "features";
    generate_images(images, kViews);
    const auto extract_cfg = sfm_config(device, sfm::CMD_EXTRACT);
    sfm::ExtractStats extracted;
    const auto extract_start = Clock::now();
    const int extract_rc = sfm::extractDirectory(images.string(), features, extract_cfg, extracted);
    const double extract_seconds = elapsed(extract_start);
    if (extract_rc || extracted.images != kViews || extracted.failed || extracted.unreadable ||
        extracted.features == 0)
        throw std::runtime_error("SIFT probe did not extract the generated images");
    if (!match) return {extract_seconds, static_cast<long long>(extracted.images)};

    auto match_cfg = sfm_config(device, sfm::CMD_MATCH);
    std::vector<sfm::FeatureSet> sets;
    sfm::MatchesDatabase matches;
    sfm::MatchStats matched;
    const auto match_start = Clock::now();
    const int match_rc = sfm::matchFeatureDir(features.string(), match_cfg, sfm::PairMode::Exhaustive,
                                              false, sets, matches, matched);
    const double match_seconds = elapsed(match_start);
    if (match_rc || matched.pairs != kViews * (kViews - 1) / 2 || matched.kept != matched.pairs)
        throw std::runtime_error("SIFT probe did not match all generated pairs");
    return {match_seconds, static_cast<long long>(matched.pairs)};
}
#endif

#if defined(SS_TOOL_SAM) || defined(SS_TOOL_GEOMETRY)
std::string staged_model(const fs::path& inputs) {
    const auto models = fs::absolute(inputs / "models");
    fs::directory_iterator file(models), end;
    if (file == end || !fs::is_regular_file(file->symlink_status()))
        throw std::runtime_error("benchmark requires one staged model in inputs/models");
    const auto path = file->path().string();
    if (++file != end)
        throw std::runtime_error("benchmark requires exactly one staged model in inputs/models");
    return path;
}
#endif

#ifdef SS_TOOL_SAM
Measurement mask(const fs::path& root, const fs::path& inputs, const std::string& device) {
    app::MaskFramesJob job;
    job.mask.model = staged_model(inputs);
    const auto identity = sam::identify(job.mask.model);
    if (identity.ids.empty()) throw std::runtime_error("benchmark requires text-capable SAM 3: " + identity.what);
    job.mask.device = device;
    job.mask.text = "ball";
    generate_images(root / "images", 1);
    const auto result = root / "mask.png";
    job.frames.push_back({root / "images" / image_name(0), result});
    app::MaskFramesStats stats;
    std::string error;
    if (!app::mask_frames(job, {}, error, &stats)) throw std::runtime_error(error);
    if (!fs::is_regular_file(result)) throw std::runtime_error("mask probe produced no mask");
    return {stats.model_ms / 1000, 1};
}
#endif

#if defined(SS_TOOL_GEOMETRY) || defined(SS_TOOL_MESH)
void invoke(int (*main_fn)(int, char**), std::vector<std::string> args) {
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    if (const int rc = main_fn(static_cast<int>(args.size()), argv.data()))
        throw std::runtime_error(args.front() + " probe failed (exit " + std::to_string(rc) + ")");
}
#endif

#ifdef SS_TOOL_GEOMETRY
Measurement geometry(const fs::path& root, const fs::path& inputs, const std::string& device) {
    const auto model = staged_model(inputs);
    const auto identity = moge::identify(model);
    if (!identity.serves("moge2-vits") && !identity.serves("moge2-vitb") && !identity.serves("moge2-vitl"))
        throw std::runtime_error("benchmark requires a MoGe-2 checkpoint: " + identity.what);
    generate_dataset(root, 1);
    const auto start = Clock::now();
    invoke(spirula_geometry_main, {"geometry", root.string(), "--model", model, "--device", device,
                                   "--depth", "--split", "no", "--max-size", "320",
                                   "--num-tokens", "256"});
    const double seconds = elapsed(start);
    const auto name = image_name(0);
    if (!fs::is_regular_file(root / "normals" / name) || !fs::is_regular_file(root / "depths" / name))
        throw std::runtime_error("geometry probe produced no depth or normals");
    return {seconds, 1};
}
#endif

#if defined(SS_BACKEND_VULKAN) && defined(SS_TOOL_MESH)
Measurement mesh(const fs::path& root, const std::string& device) {
    SplatCloud cloud;
    // Overlapping splats form a compact solid with a nontrivial isosurface.
    std::mt19937 rng(42);
    auto jitter = [&] { return 0.0001f * static_cast<float>(rng() % 97); };
    for (int z = -3; z <= 3; ++z)
        for (int y = -3; y <= 3; ++y)
            for (int x = -3; x <= 3; ++x) {
                if (x * x + y * y + z * z > 9) continue;
                ++cloud.num;
                cloud.means.insert(cloud.means.end(), {x * 0.2f + jitter(), y * 0.2f + jitter(),
                                                       z * 0.2f + jitter()});
                cloud.quats.insert(cloud.quats.end(), {1.f, 0.f, 0.f, 0.f});
                cloud.scales.insert(cloud.scales.end(), 3, std::log(0.17f));
                cloud.opacities.push_back(2.f);
                cloud.features_dc.insert(cloud.features_dc.end(), 3, 0.f);
            }
    const auto source = root / "splats.ply";
    const auto surface = root / "surface.ply";
    write_splat_ply(cloud, source.string());
    const auto start = Clock::now();
    // Camera-free simplification can shrink this tiny surface below the floater cutoff.
    invoke(spirula_mesh_main, {"mesh", source.string(), "--no-data", "--device", device,
                               "--merge-factor", "0", "--color", "none", "--format", "ply",
                               "--output", surface.string()});
    const double seconds = elapsed(start);
    if (!meshing::ply_is_mesh(surface.string())) throw std::runtime_error("mesh probe produced no faces");
    return {seconds, 1};
}
#endif

}  // namespace

void run_benchmark(std::string_view capability, [[maybe_unused]] const fs::path& inputs,
                   const fs::path& outputs, const std::string& device) {
    if (device.empty()) throw std::runtime_error("benchmark requires a Vulkan device selector");
    fs::create_directories(outputs);
    if (!fs::is_empty(outputs)) throw std::runtime_error("benchmark outputs must be empty");
    const auto scratch = fs::absolute(outputs).parent_path() / "scratch";
    fs::create_directories(scratch);
    // Reserve a fresh fixture even if a prior attempt left scratch behind.
    const auto root = reserve_file_directory(scratch / "workload");

    Measurement result;
#ifdef SS_BACKEND_VULKAN
    if (capability == "train") result = train(root, device);
    else
#endif
#ifdef SS_TOOL_SFM
    if (capability == "extract" || capability == "match") result = sfm_probe(root, device, capability == "match");
    else
#endif
#ifdef SS_TOOL_SAM
    if (capability == "mask") result = mask(root, inputs, device);
    else
#endif
#ifdef SS_TOOL_GEOMETRY
    if (capability == "geometry") result = geometry(root, inputs, device);
    else
#endif
#if defined(SS_BACKEND_VULKAN) && defined(SS_TOOL_MESH)
    if (capability == "mesh") result = mesh(root, device);
    else
#endif
    throw std::runtime_error("unsupported benchmark capability: " + std::string(capability));

    if (!std::isfinite(result.seconds) || result.seconds <= 0 || result.work <= 0)
        throw std::runtime_error("benchmark did not measure positive work and time");
    JsonWriter json;
    json.object().field("capability", std::string(capability)).field("seconds", result.seconds)
        .field("work", result.work).end();
    write_text(outputs / "measurement.json", json.str());
}

}  // namespace spirula::cluster
