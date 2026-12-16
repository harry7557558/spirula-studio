// A run that is interrupted and restarted must publish the cloud of one that was not: kept
// references stand in for their pairs, damaged ones are refined again, and neither that, the
// thread count, the memory budget nor where tiles are sorted changes a byte of the PLY or a counter.
#include "dense/Reconstruction.h"
#include "core/CameraModel.h"
#include "core/OwnedDirectory.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace spirula::dense;

namespace {

constexpr int kSize = 48, kViews = 9;
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

spirula::roma::Prediction prediction(double disparity) {
    spirula::roma::Prediction p;
    p.width = p.height = kSize;
    p.warp.resize(kSize * kSize * 2); p.overlap.resize(kSize * kSize); p.precision.resize(kSize * kSize * 3);
    for (int y = 0; y < kSize; ++y) for (int x = 0; x < kSize; ++x) {
        const size_t i = (size_t)y * kSize + x;
        // A surface that tilts with the row, and confidence that varies, so points and filters differ per pixel.
        p.warp[i * 2] = (float)(2 * (x + 0.5 + disparity * (1 + 0.004 * y)) / kSize - 1);
        p.warp[i * 2 + 1] = (float)(2 * (y + 0.5) / kSize - 1);
        p.overlap[i] = (x * 7 + y * 3) % 11 ? 1.0f : 0.3f;
        p.precision[i * 3] = p.precision[i * 3 + 2] = 1;
    }
    return p;
}

struct Outcome { std::string cloud; ReconstructionStatistics stats; };

struct Scene {
    std::vector<View> views;
    ViewPixels pixels;
    std::vector<std::pair<uint32_t,uint32_t>> pairs;
    ParsedDataset dataset;
    Scene() : views(kViews) {
        pixels.width = pixels.height = kSize;
        pixels.rgb.resize(kSize * kSize * 3);
        for (size_t i = 0; i < pixels.rgb.size(); ++i) pixels.rgb[i] = (float)(i % 251) / 250;
        pixels.keep.assign(kSize * kSize, 1);
        for (int y = 0; y < kSize; ++y) for (int x = 0; x < 6; ++x) pixels.keep[y * kSize + x] = 0;
        for (int i = 0; i < kViews; ++i) {
            views[i].source_image = i; views[i].center = {i * 0.25, 0, 0};
            views[i].camera.model = (int)CameraModelType::PINHOLE;
            views[i].camera.width = views[i].camera.height = kSize;
            views[i].camera.fx = views[i].camera.fy = kSize; views[i].camera.cx = views[i].camera.cy = kSize / 2;
        }
        for (uint32_t a = 0; a < kViews; ++a) for (uint32_t b = a + 1; b < kViews && b <= a + 3; ++b) pairs.emplace_back(a, b);
        dataset.center = {0, 0, 0};
        dataset.raw_to_file = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    }

    // What run_dense's consumer does with pairs [first, last): a reference completes with its last pair.
    void feed(Reconstruction& run, size_t first, size_t last, std::vector<int>& remaining, bool background, uint64_t* added) const {
        for (size_t k = first; k < last; ++k) {
            const auto [a, b] = pairs[k];
            if (run.pair_restored(a, b)) run.skip_pair(a, b);
            else {
                const double disparity = -(double)(b - a) * 2.0;
                run.add_pair(a, b, pixels, pixels, {prediction(disparity), prediction(-disparity)});
                if (added) ++*added;
            }
            if (--remaining[a] == 0) run.complete_reference(a, background);
            if (--remaining[b] == 0) run.complete_reference(b, background);
        }
    }

    std::vector<int> counts() const {
        std::vector<int> remaining(views.size());
        for (const auto& [a, b] : pairs) { ++remaining[a]; ++remaining[b]; }
        return remaining;
    }

    Outcome run(const fs::path& root, const DenseConfig& config, const fs::path& kept, size_t stop_after = SIZE_MAX,
                uint64_t* added = nullptr) const {
        fs::remove_all(root / "work");
        Reconstruction reconstruction((root / "work").string(), views, config);
        if (!kept.empty()) reconstruction.keep_references(kept.string());
        auto remaining = counts();
        // An interrupted run refines in the foreground, so which references it kept does not depend on timing.
        feed(reconstruction, 0, std::min(stop_after, pairs.size()), remaining, stop_after >= pairs.size(), added);
        if (stop_after < pairs.size()) return {};
        const auto ply = root / "cloud.ply";
        Outcome outcome;
        outcome.stats = reconstruction.finish(ply.string(), dataset);
        std::ifstream input(ply, std::ios::binary);
        outcome.cloud.assign(std::istreambuf_iterator<char>(input), {});
        return outcome;
    }
};

void same(const Outcome& a, const Outcome& b, const char* message) {
    const auto& x = a.stats; const auto& y = b.stats;
    require(!a.cloud.empty() && a.cloud == b.cloud, message);
    require(x.tested == y.tested && x.masked == y.masked && x.low_overlap == y.low_overlap && x.cycle == y.cycle &&
            x.geometry == y.geometry && x.triangulated == y.triangulated && x.insufficient_support == y.insufficient_support &&
            x.refined == y.refined && x.fused == y.fused && x.exported == y.exported && x.imprecise == y.imprecise &&
            x.two_image_candidates == y.two_image_candidates && x.two_image_admitted == y.two_image_admitted, message);
}

}  // namespace

int main() {
    const auto root = fs::temp_directory_path() /
        ("spirula-dense-resume-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        const Scene scene;
        for (const bool tracks : {false, true}) {
            DenseConfig config;
            config.preset = "custom"; config.stride = 1;
            config.match.low_width = config.match.low_height = kSize;
            config.match.high_width = config.match.high_height = 0;
            config.geometry.min_source_images = 3; config.voxel_size = 0.02;
            // The second pass keeps point tracks: two-image admission and the written-cloud check read them.
            if (tracks) { config.two_image_points = "auto"; config.reprojection_check = true; }
            config.cpu_workers = 1;
            const auto base = root / (tracks ? "tracks" : "plain");
            const auto reference = scene.run(base, config, {});
            require(reference.stats.exported > 500 && reference.stats.masked && reference.stats.low_overlap,
                    "the scene does not exercise the pipeline");

            // Fusion cuts the cloud by the thread count, or by the budget when that is small: 1 MiB
            // cuts these 15,000 surfaces into 19 partitions. 0 is the default of each.
            for (const uint64_t budget : {uint64_t(0), uint64_t(1) << 20})
                for (const int workers : {1, 4, 0}) {
                    auto varied = config; varied.image_cache_bytes = budget; varied.cpu_workers = workers;
                    same(reference, scene.run(base, varied, {}), "the memory budget or the thread count changed the cloud");
                }

            config.cpu_workers = 8;
            same(reference, scene.run(base, config, {}), "the thread count changed the cloud");

            // A reference sorts its tiles in memory when its share of the budget holds the largest,
            // and through files when it does not; 1.5 MiB makes every tile several runs.
            require(reference.stats.memory_tiles && !reference.stats.disk_tiles, "tiles that fit were not sorted in memory");
            config.image_cache_bytes = 3ull << 19;
            const auto tight = scene.run(base, config, {});
            same(reference, tight, "sorting tiles through files changed the cloud");
            require(tight.stats.disk_tiles && !tight.stats.memory_tiles, "tiles larger than the share were not sorted through files");
            config.image_cache_bytes = 0;

            const auto whole = base / "kept-whole";
            same(reference, scene.run(base, config, whole), "keeping references changed the cloud");

            // Interrupted after 60% of the pairs, then restarted from the start.
            const auto kept = base / "kept";
            scene.run(base, config, kept, scene.pairs.size() * 6 / 10);
            uint64_t added = 0;
            const auto resumed = scene.run(base, config, kept, SIZE_MAX, &added);
            same(reference, resumed, "a resumed run published a different cloud");
            require(resumed.stats.restored_references > 0 && resumed.stats.restored_pairs > 0 &&
                    added + resumed.stats.restored_pairs == scene.pairs.size() && added < scene.pairs.size(),
                    "a resumed run did not skip the pairs of its kept references");

            // Every reference is kept now, so nothing is matched or refined again.
            added = 0;
            const auto replayed = scene.run(base, config, kept, SIZE_MAX, &added);
            same(reference, replayed, "a run of kept references published a different cloud");
            require(added == 0 && replayed.stats.restored_references == (uint64_t)kViews, "a fully kept run still added pairs");

            // A reference without its marker or with a short file is refined again.
            fs::remove(whole / "done-2.bin");
            fs::resize_file(whole / "reference-5.bin", fs::file_size(whole / "reference-5.bin") / 2);
            const auto repaired = scene.run(base, config, whole);
            same(reference, repaired, "a damaged kept reference changed the cloud");
            require(repaired.stats.restored_references == (uint64_t)kViews - 2, "a damaged kept reference was reused");

            // An interruption can cut the pair log mid-record; whole records before it still count.
            const auto torn = base / "kept-torn";
            scene.run(base, config, torn, scene.pairs.size() * 6 / 10);
            { std::ofstream log(torn / "pairs.log", std::ios::binary | std::ios::app); log.write("torn", 4); }
            same(reference, scene.run(base, config, torn), "a torn pair log changed the cloud");

            const auto cache = fs::canonical(base) / "cache";
            Reconstruction reconstruction((cache / "work").string(), scene.views, config);
            reconstruction.keep_references((cache / "kept").string());
            auto remaining = scene.counts();
            scene.feed(reconstruction, 0, scene.pairs.size(), remaining, true, nullptr);
            reconstruction.finish((base / "cloud.ply").string(), scene.dataset);
            require(fs::exists(cache / "kept" / "pairs.log"), "the cache cleanup test needs a pair log");
            spirula::remove_owned_directory(cache, cache.parent_path(), "cache");
            require(!fs::exists(cache), "the cache should be removable after finish");
        }
        fs::remove_all(root);
        std::printf("PASS interrupted, damaged and fully kept runs publish the uninterrupted cloud at any thread count and budget\n");
        return 0;
    } catch (const std::exception& error) {
        std::error_code ignored; fs::remove_all(root, ignored);
        std::fprintf(stderr, "FAIL: %s\n", error.what()); return 1;
    }
}
