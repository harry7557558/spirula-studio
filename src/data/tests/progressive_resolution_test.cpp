// progressive_resolution_test -- the resolution schedule (data/ResolutionSchedule.h)
// and the batches DataManager builds from it in both cache modes: sizes,
// intrinsics and area-filtered pixels per epoch. Host only.

#include "data/DataManager.h"
#include "data/DownscaleCache.h"
#include "data/ResolutionSchedule.h"

#include "external/stb_image_write.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

bool throws(const std::function<void()>& f) {
    try { f(); } catch (const std::exception&) { return true; }
    return false;
}

void schedule_math() {
    using progressive::Setpoints;
    check(progressive::automatic_setpoints(4, 0.3, 30000) == Setpoints{{0, 4}, {3000, 2}, {9000, 1}},
          "start 4: 1/4 for a third of full_at, then 1/2, then full");
    check(progressive::automatic_setpoints(8, 0.7, 7000) == Setpoints{{0, 8}, {700, 4}, {2100, 2}, {4900, 1}},
          "start 8: each stage twice the last");
    check(throws([] { progressive::automatic_setpoints(3, 0.3, 100); }), "a start that is not a power of two");
    check(throws([] { progressive::automatic_setpoints(4, 0.0, 100); }), "full_at outside (0, 1]");
    check(progressive::automatic_start_divisor(1919, 1920) == 1 && progressive::automatic_start_divisor(1920, 1920) == 2 &&
          progressive::automatic_start_divisor(3839, 1920) == 2 && progressive::automatic_start_divisor(3840, 1920) == 4,
          "auto start halves while the short side is at least min_pixels");
    check(progressive::automatic_start_divisor(4000, 0) == 1 && progressive::automatic_start_divisor(1 << 30, 1) == 64,
          "auto start: 0 is off, at most 64");

    check(progressive::parse_setpoints("0:4, 3000:2 9000:1") == Setpoints{{0, 4}, {3000, 2}, {9000, 1}},
          "commas and spaces both separate");
    check(progressive::parse_setpoints("3000:2") == Setpoints{{0, 2}, {3000, 2}},
          "a schedule starting late begins at its first divisor");
    for (const char* bad : {"0:2, 100:4", "x", "5:0", "0:2,0:1", "-1:2", "10:2.5", "10:", ""})
        check(throws([&] { progressive::parse_setpoints(bad); }), std::string("rejects '") + bad + "'");

    check(progressive::to_epochs({{0, 4}, {3000, 2}, {9000, 1}}, 1000) == Setpoints{{0, 4}, {3, 2}, {9, 1}},
          "steps on epoch boundaries");
    check(progressive::to_epochs({{0, 4}, {2600, 2}}, 1000) == Setpoints{{0, 4}, {3, 2}},
          "a switch moves to the nearest boundary");
    check(progressive::to_epochs({{0, 4}, {3000, 2}, {9000, 1}}, 10000) == Setpoints{{0, 2}, {1, 1}},
          "stages that share a boundary keep the finer one");
    check(progressive::divisor_at({{0, 4}, {3, 2}, {9, 1}}, 5) == 2 && progressive::divisor_at({}, 5) == 1,
          "divisor per epoch");
    check(progressive::scaled_extent(7, 4) == 1 && progressive::scaled_extent(3, 4) == 1 &&
          progressive::scaled_extent(9, 2) == 4 && progressive::scaled_extent(8, 1) == 8,
          "floored, never below one pixel");
    using progressive::Budget;
    const Setpoints three{{0, 4}, {3000, 2}, {9000, 1}};
    check(progressive::automatic_budget(three, 1000000, 8000000) ==
              Budget{{0, 2000000}, {3000, 4000000}, {9000, 8000000}},
          "automatic budget: the same factor each stage, from the seed to the cap");
    check(progressive::automatic_budget(three, 9000000, 8000000) == Budget{{0, 8000000}, {3000, 8000000}, {9000, 8000000}} &&
              progressive::automatic_budget(three, 0, 8000000).back().second == 8000000,
          "automatic budget: a seed at or over the cap, or none, holds nothing back");
    check(progressive::stage_budget(three, "500000, 0.5, 100%", 1000000, 8000000) ==
              Budget{{0, 500000}, {3000, 4000000}, {9000, 8000000}},
          "per-stage budget: a count, a fraction of the cap and a percent");
    check(progressive::stage_budget(three, " , 3000000", 1000000, 8000000) ==
              Budget{{0, 2000000}, {3000, 3000000}, {9000, 8000000}},
          "per-stage budget: blank and missing stages take the automatic value");
    check(throws([&] { progressive::stage_budget(three, "4000000, 1000000", 1000000, 8000000); }),
          "per-stage budget that shrinks");
    check(throws([&] { progressive::stage_budget(three, "1, 2, 3, 4", 1000000, 8000000); }),
          "more values than stages");
    check(throws([&] { progressive::stage_budget(three, "lots", 1000000, 8000000); }), "a value that is not a number");
    check(progressive::resolve_budget(three, "", 1000000, 8000000) == progressive::automatic_budget(three, 1000000, 8000000) &&
              progressive::resolve_budget(three, "0:10%", 1000000, 8000000) == Budget{{0, 800000}},
          "resolve: empty is automatic, step:splats is the explicit schedule");
    check(progressive::parse_budget("3000:50%, 9000:1000000 6000:600000", 1000000) ==
              Budget{{0, 500000}, {3000, 500000}, {6000, 600000}, {9000, 1000000}},
          "manual budget: percents, counts, sorted, anchored at step 0");
    check(progressive::parse_budget("0:5000000", 1000000) == Budget{{0, 1000000}}, "manual budget clamps to the cap");
    check(throws([] { progressive::parse_budget("0:50%, 100:20%", 1000); }), "a budget that shrinks");
    check(throws([] { progressive::parse_budget("0:150%", 1000); }), "a percent over 100");
    check(throws([] { progressive::parse_budget("0:abc", 1000); }), "a budget that is not a number");
    check(throws([] { progressive::parse_budget("5:10, 5:20", 1000); }), "a step named twice");
    check(throws([] { progressive::parse_budget(" ", 1000); }), "an empty budget");
}

constexpr int W = 8, H = 8;

std::string write_image(const fs::path& dir) {
    std::vector<uint8_t> px((size_t)W * H * 3);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint8_t* p = &px[((size_t)y * W + x) * 3];
            p[0] = (uint8_t)(x * 20); p[1] = (uint8_t)(y * 20); p[2] = 7;
        }
    const auto path = (dir / "gradient.png").string();
    stbi_write_png(path.c_str(), W, H, 3, px.data(), W * 3);
    return path;
}

void data_manager(const std::string& image, CacheMode mode, const char* name) {
    DataManagerConfig cfg;
    cfg.cache_mode = mode;
    cfg.cache_downscaled_images = true;
    cfg.planned_steps = 64;
    cfg.load_masks = cfg.load_depths = cfg.load_normals = false;
    cfg.resolution_stages = {{0, 2}, {1, 1}};
    std::vector<float> viewmat(16, 0.0f);
    viewmat[0] = viewmat[5] = viewmat[10] = viewmat[15] = 1.0f;
    auto make = [&](int64_t first_step) {
        cfg.first_step = first_step;
        return std::make_unique<DataManager>(cfg, std::vector<int32_t>{0}, std::vector<int32_t>{0},
            std::vector<std::string>{image}, std::vector<std::string>{}, std::vector<std::string>{},
            std::vector<std::string>{}, std::vector<int32_t>{W}, std::vector<int32_t>{H},
            std::vector<int32_t>{}, std::vector<int32_t>{}, viewmat, std::vector<float>{10.0f, 12.0f, 4.0f, 3.0f},
            std::vector<float>(8, 0.0f), std::vector<int32_t>{}, std::vector<int32_t>{}, std::vector<float>{},
            std::vector<float>{}, std::vector<float>{}, std::vector<int32_t>{}, std::vector<float>{},
            std::vector<int32_t>{0}, std::vector<int32_t>{});
    };
    const std::string tag = std::string(name) + ": ";
    if (mode == CacheMode::DISK) {
        auto dm = make(0);
        int halves = 0, fulls = 0;
        bool shapes = true;
        std::vector<uint8_t> half;
        for (int k = 0; k < 64; ++k) {
            const DecodedBatch& b = *dm->next_train_step().subs[0];
            if (b.resolution_divisor == 2) {
                shapes &= k == 0;
                ++halves;
                // Within a JPEG q95 copy's error of the 2x2 area average.
                shapes &= b.width == 4 && b.intrins == std::vector<float>{5.0f, 6.0f, 2.0f, 1.5f} &&
                          b.rgb_buffer.size() == 4 * 4 * 3 && std::abs(b.rgb_buffer[3] - 50) <= 6;
                half = b.rgb_buffer;
            } else {
                ++fulls;
                shapes &= b.width == W && b.intrins[0] == 10.0f && b.rgb_buffer[3] == 20;
            }
        }
        check(halves == 1 && fulls == 63, tag + "one pass at half size, the rest at the loaded size");
        check(shapes, tag + "each batch's size, intrinsics and pixels match its divisor");
        const auto cached = dscache::path_for(image, "", 2);
        check(dscache::usable(cached, image, 2) &&
                  dscache::format_of(cached) == dscache::Format::Jpeg,
              tag + "progressive level persisted on disk as a JPEG beside the image folder");
        {
            auto again = make(0);
            bool reused = false;
            for (int k = 0; k < 64; ++k) {
                const auto& b = *again->next_train_step().subs[0];
                if (b.resolution_divisor == 2) reused = b.rgb_buffer == half && b.width == 4;
            }
            check(reused, tag + "warm cache loads the pixels the cold run trained on");
        }
        auto resumed = make(1);
        bool all_full = true;
        for (int k = 0; k < 4; ++k) all_full &= resumed->next_train_step().subs[0]->width == W;
        check(all_full, tag + "a resume past the stage starts at full size");
        return;
    }
    {
        auto dm = make(0);
        const DecodedBatch& half = *dm->next_train_step().subs[0];
        bool pixels = half.rgb_buffer.size() == 4 * 4 * 3;
        for (int y = 0; y < 4 && pixels; ++y)
            for (int x = 0; x < 4; ++x) {
                const uint8_t* p = &half.rgb_buffer[((size_t)y * 4 + x) * 3];
                pixels &= std::abs(p[0] - (40 * x + 10)) <= 1 && std::abs(p[1] - (40 * y + 10)) <= 1 && p[2] == 7;
            }
        check(half.width == 4 && half.height == 4 && half.input_width == 4 && half.resolution_divisor == 2,
              tag + "epoch 0 trains at half size");
        check(half.intrins == std::vector<float>{5.0f, 6.0f, 2.0f, 1.5f}, tag + "intrinsics follow the image");
        check(pixels, tag + "pixels are 2x2 area averages");
        check(dm->last_train_divisor() == 2, tag + "the divisor handed out is reported");
        const DecodedBatch& full = *dm->next_train_step().subs[0];
        check(full.width == W && full.resolution_divisor == 1 && full.intrins[0] == 10.0f &&
              full.rgb_buffer.size() == (size_t)W * H * 3 && full.rgb_buffer[3] == 20,
              tag + "epoch 1 trains at the loaded size");
        check(dm->next_train_step().subs[0]->width == W, tag + "and stays there");
    }
    {
        auto dm = make(1);
        check(dm->next_train_step().subs[0]->width == W, tag + "a resume past the stage starts at full size");
    }
}

// Three images, so one pass is three steps: a switch lands on its step whether
// the run resumed mid-pass or the stage starts inside one.
void stage_steps(const std::string& image, CacheMode mode, const char* name) {
    DataManagerConfig cfg;
    cfg.cache_mode = mode;
    cfg.load_masks = cfg.load_depths = cfg.load_normals = false;
    cfg.seed = 42;
    cfg.workers_rgb = 1;
    std::vector<int> order;
    std::vector<unsigned> marks;
    auto widths = [&](int64_t first_step, std::vector<std::pair<int64_t, int>> stages, int steps, int n = 3) {
        cfg.first_step = first_step;
        order.clear();
        marks.clear();
        cfg.resolution_stages = std::move(stages);
        std::vector<float> viewmats(n*16, 0.f), intr;
        std::vector<int32_t> ids;
        for (int k = 0; k < n; ++k) {
            for (int j = 0; j < 4; ++j) viewmats[k*16+j*5] = 1.f;
            intr.insert(intr.end(), {10.f,12.f,4.f,3.f});
            ids.push_back(k);
        }
        DataManager dm(cfg, std::vector<int32_t>(n, 0), std::vector<int32_t>(n, 0),
            std::vector<std::string>(n, image), std::vector<std::string>{}, std::vector<std::string>{},
            std::vector<std::string>{}, std::vector<int32_t>(n, W), std::vector<int32_t>(n, H),
            std::vector<int32_t>{}, std::vector<int32_t>{}, viewmats,
            intr,
            std::vector<float>(8*n, 0.0f), std::vector<int32_t>{}, std::vector<int32_t>{}, std::vector<float>{},
            std::vector<float>{}, std::vector<float>{}, std::vector<int32_t>{}, std::vector<float>{},
            ids, std::vector<int32_t>{});
        if (cfg.planned_steps == 100000)
            check(dm.planned_camera_steps() == 100000, std::string(name) + ": all 100k steps planned before training");
        std::vector<int> out;
        for (int k = 0; k < steps; ++k) {
            const auto& batch = *dm.next_train_step().subs[0];
            order.insert(order.end(), batch.indices.begin(), batch.indices.end());
            marks.push_back(batch.precompute_maps | (batch.release_maps << 16));
            out.push_back(cfg.batch_stages.empty() ? batch.width : batch.num);
        }
        return out;
    };
    const std::string tag = std::string(name) + ": ";
    check(widths(1, {{0, 2}, {3, 1}}, 4) == std::vector<int>{4, 4, W, W},
          tag + "resumed at step 1, the switch still lands on step 3");
    check(widths(0, {{0, 2}, {2, 1}}, 5) == std::vector<int>{4, 4, W, W, W},
          tag + "a switch inside a pass ends that pass early");
    cfg.train_batch_size = 3;
    cfg.batch_stages = {{0, 3}, {2, 1}};
    check(widths(0, {{0, 2}, {2, 1}}, 5) == std::vector<int>{3, 3, 1, 1, 1},
          tag + "a batch size switch coincides with the resolution change");
    const auto expected = order;
    cfg.planned_steps = 5;
    cfg.workers_rgb = 8;
    check(widths(0, {{0, 2}, {2, 1}}, 5) == std::vector<int>{3, 3, 1, 1, 1} && order == expected,
          tag + "planning preserves the seeded sequence across stages");
    cfg.prefetch_batches = 0;
    check(widths(0, {{0, 2}, {2, 1}}, 5) == std::vector<int>{3, 3, 1, 1, 1} && order == expected,
          tag + "automatic prefetch keeps planned batch order");
    cfg.batch_stages = {{0,3}};
    cfg.frequency_period = cfg.frequency_end = 3;
    widths(0, {{0,1}}, 5);
    check(marks == std::vector<unsigned>{7,0,7u<<16,0,0}, tag + "structure map lifetime");

    cfg.planned_steps = 100000;
    cfg.batch_stages = {{0,15}};
    check(widths(0, {{0,1}}, 3, 15) == std::vector<int>{15,15,15} &&
          marks == std::vector<unsigned>{0x7fffu,0,0x7fff0000u},
          tag + "100k plan keeps structure flags across the 8+7 boundary");
    cfg.batch_stages = {{0,3},{60000,1}};
    cfg.frequency_period = 40;
    cfg.frequency_end = 60000;
    const auto batches = widths(0, {{0,4},{20000,2},{35000,1}}, cfg.planned_steps);
    check(std::all_of(batches.begin(), batches.begin()+60000, [](int n){ return n == 3; }) &&
          std::all_of(batches.begin()+60000, batches.end(), [](int n){ return n == 1; }),
          tag + "100k camera plan respects the batch change");
    bool lifetime = true;
    for (int i = 0; i < cfg.planned_steps; ++i) {
        const bool first = i == 0 || i == 20000 || i == 35000;
        const bool last = i == 19999 || i == 34999 || i == 59999;
        lifetime &= marks[i] == (first ? 7u : last ? 7u << 16 : 0u);
    }
    check(lifetime, tag + "100k plan marks first and last use at each resolution");
}

// A fisheye split into two 6x6 faces: faces render at 1/divisor, the input it
// is warped from is resampled, so each takes its own scale.
void split_camera(const std::string& image) {
    DataManagerConfig cfg;
    cfg.cache_mode = CacheMode::CPU;
    cfg.load_masks = cfg.load_depths = cfg.load_normals = false;
    cfg.resolution_stages = {{0, 2}};
    std::vector<float> viewmats(32, 0.0f), axes(18, 0.0f);
    for (int k = 0; k < 2; ++k) {
        for (int d = 0; d < 4; ++d) viewmats[k * 16 + d * 5] = 1.0f;
        for (int d = 0; d < 3; ++d) axes[k * 9 + d * 4] = 1.0f;
    }
    DataManager dm(cfg, std::vector<int32_t>{(int32_t)CameraModelType::FISHEYE}, std::vector<int32_t>{0},
                   std::vector<std::string>{image}, std::vector<std::string>{}, std::vector<std::string>{},
                   std::vector<std::string>{}, std::vector<int32_t>{W}, std::vector<int32_t>{H},
                   std::vector<int32_t>{2}, std::vector<int32_t>{0}, viewmats,
                   std::vector<float>{3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f, 3.0f}, std::vector<float>(16, 0.0f),
                   std::vector<int32_t>{6, 6}, std::vector<int32_t>{6, 6}, axes,
                   std::vector<float>{2.5f, 2.5f, 4.0f, 4.0f}, std::vector<float>(8, 0.0f),
                   std::vector<int32_t>{}, std::vector<float>{}, std::vector<int32_t>{0}, std::vector<int32_t>{});
    const DecodedBatch& b = *dm.next_train_step().subs[0];
    bool passes = !b.face_passes.empty();
    for (const auto& p : b.face_passes) passes &= p.width == 3 && p.height == 3;
    check(b.K == 2 && b.width == 3 && b.height == 3 && passes, "split faces render at half size");
    check(b.intrins == std::vector<float>(8, 1.5f), "face intrinsics halve with them");
    check(b.input_width == 4 && b.input_intrins == std::vector<float>{1.25f, 1.25f, 2.0f, 2.0f} &&
          b.rgb_buffer.size() == 4 * 4 * 3, "the input image and its camera are resampled together");
    check(b.face_axes == axes, "face frames are untouched");
    check(b.face_map_mask(1) == 3 && b.face_map_mask(0) == 0,
          "structure map lifetimes cover both faces");
    DecodedBatch pair;
    pair.input_num = 2;
    pair.post_offsets = {15,5};
    pair.num = 10;
    pair.K = 5;
    std::vector<int32_t> ids;
    pair.post_camera_indices(ids);
    check(ids == std::vector<int32_t>{15,16,17,18,19,5,6,7,8,9}, "per-face cache ids follow camera order");
    check(pair.face_map_mask(1) == 31 && pair.face_map_mask(2) == (31u << 5),
          "fisheye structure map bits stay with the input image");
}

}  // namespace

int main() {
    schedule_math();
    const fs::path dir = fs::temp_directory_path() / "spirula-progressive-resolution-test";
    const fs::path copies = dir.string() + "_2";
    fs::remove_all(dir);
    fs::remove_all(copies);
    fs::create_directories(dir);
    const std::string image = write_image(dir);
    data_manager(image, CacheMode::CPU, "cpu cache");
    data_manager(image, CacheMode::DISK, "disk stream");
    stage_steps(image, CacheMode::CPU, "cpu cache");
    stage_steps(image, CacheMode::DISK, "disk stream");
    split_camera(image);
    fs::remove_all(dir);
    fs::remove_all(copies);
    std::printf(g_failures ? "FAIL %d\n" : "PASS progressive resolution schedule and batches\n", g_failures);
    return g_failures ? 1 : 0;
}
