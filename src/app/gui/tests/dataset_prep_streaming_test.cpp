#include "app/FrameMask.h"
#include "app/InferenceWorkerDevices.h"
#include "app/MaskWorker.h"
#include "app/gui/BagFrames.h"
#include "app/gui/DatasetPrep.h"
#include "sfm/core/WorkspaceLock.h"
#include "app/gui/Subprocess.h"
#include "i18n/catalog/Data.h"
#include "i18n/catalog/Log.h"
#include "nn/Device.h"
#include "core/BufferedFile.h"
#include "core/Sha256.h"
#include "data/rosbag/BagScan.h"
#include "external/stb_image_write.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

void extract(const fs::path& video, const fs::path& workspace, bool block_write) {
    gui::PrepJob job;
    job.workspace = workspace.string();
    job.resume = false;
    job.force_external_decode = true;
    job.video_fps = gui::kFpsEveryFrame;
    job.sharp_window = 1;
    job.max_frames = 4;
    gui::PrepInput input;
    input.path = video.string();
    input.is_video = true;
    input.lut = gui::kLutNone;
    job.inputs.push_back(input);
    if (block_write) fs::create_directories(workspace / "images/00000.jpg");

    gui::RunProgress progress;
    std::atomic<bool> cancel{false};
    gui::DatasetPrep prep(&progress, {}, cancel);
    gui::PrepResult out;
    std::string error;
    bool frames_done = false;
    const bool ok = prep.run(job, out, error, {},
        [&](gui::Stage stage, const gui::PrepJob&) {
            if (stage == gui::Stage::Frames) frames_done = true;
        });
    const int saved = gui::DatasetPrep::count_images((workspace / "images").string());
    if (block_write) {
        check(saved == 3, "one blocked write leaves three successfully saved frames");
        check(!ok, "a partial write failure fails preparation");
        check(!frames_done, "a partial extraction does not complete the frames step");
        check(error == spirula::i18n::format(spirula::i18n::msg::data::write_failures, {1}),
              "the error reports the failed write count: " + error);
    } else {
        check(ok && error.empty(), "successful extraction completes preparation: " + error);
        check(saved == 4 && out.n_images == 4, "all four frames reach disk");
        check(frames_done, "successful extraction completes the frames step");
    }
}

void one_packed_lens(const fs::path& video, const fs::path& workspace) {
    gui::PrepJob job;
    job.workspace = workspace.string();
    job.resume = false;
    job.force_external_decode = true;
    job.video_fps = gui::kFpsEveryFrame;
    job.sharp_window = 1;
    job.max_frames = 4;
    gui::PrepInput input;
    input.path = video.string();
    input.is_video = true;
    input.lut = gui::kLutNone;
    input.packed_lenses = 2;
    input.active_lens = 1;
    job.inputs.push_back(input);
    gui::RunProgress progress;
    std::atomic<bool> cancel{false};
    gui::DatasetPrep prep(&progress, {}, cancel);
    gui::PrepResult out;
    std::string error;
    check(prep.run(job, out, error), "one packed lens: " + error);
    check(!out.per_folder_cameras, "one packed lens is one camera");
    const fs::path images = workspace / "images";
    check(!fs::exists(images / "cam0") &&
              gui::DatasetPrep::count_images((images / "cam1").string()) == 4 &&
              gui::DatasetPrep::count_images(images.string()) == 4,
          "only the lens kept is written, and no whole frame is left");
}

void parallel_extract(const fs::path& video, const fs::path& root, bool blur = false) {
    gui::PrepJob job;
    job.resume = false;
    job.force_external_decode = true;
    job.video_fps = gui::kFpsEveryFrame;
    job.sharp_window = 1;
    job.max_frames = 4;
    gui::PrepInput input;
    input.path = video.string();
    input.is_video = true;
    input.lut = gui::kLutNone;
    input.packed_lenses = blur ? 0 : 2;
    if (blur) {
        job.video_fps = 5;
        job.skip_blurry = true;
        job.blur_px = 1000;
        job.blur_neighbour = 0;
        job.similar_bits = 0;
    }
    input.subdir = "a";
    job.inputs.push_back(input);
    std::atomic<bool> cancel{false};
    auto run = [&](const char* name) {
        job.workspace = (root / name).string();
        gui::RunProgress progress;
        gui::DatasetPrep prep(&progress, {}, cancel);
        gui::PrepResult output;
        std::string error;
        check(prep.run(job, output, error), std::string(name) + ": " + error);
        check(output.captures.size() == job.inputs.size(), "ordered capture count");
        for (size_t k = 0; k < output.captures.size(); ++k)
            check(output.captures[k].subdir == job.inputs[k].subdir, "capture order");
    };
    run("serial");
    input.subdir = "b";
    job.inputs.push_back(input);
    run("parallel");
    size_t compared = 0;
    for (const auto& file : fs::recursive_directory_iterator(root / "serial/images/a")) {
        if (!file.is_regular_file() || file.path().extension() != ".jpg") continue;
        const auto relative = fs::relative(file.path(), root / "serial/images/a");
        const auto hash = spirula::sha256_file(file.path().string());
        for (const char* camera : {"a", "b"})
            check(!hash.empty() && hash == spirula::sha256_file(
                (root / "parallel/images" / camera / relative).string()),
                "parallel packed JPEG parity: " + relative.string());
        ++compared;
    }
    check(blur ? compared > 0 : compared == 8, "selected frames reach both output folders");
    job.adaptive_fps = true;
    job.video_fps = 5;
    run("adaptive");
}

void synced_rig_extract(const fs::path& a, const fs::path& b, const fs::path& root) {
    auto run_mode = [&](const char* name, bool adaptive, int sharp_window, double follower_end = 0.0) {
        gui::PrepJob job;
        job.workspace = (root / name).string();
        job.resume = false;
        job.force_external_decode = true;
        job.video_fps = 10;
        job.sharp_window = sharp_window;
        job.adaptive_fps = adaptive;
        job.sync_tracks = true;
        for (size_t k = 0; k < 2; k++) {
            gui::PrepInput in;
            in.path = (k == 0 ? a : b).string();
            in.subdir = k == 0 ? "cam0" : "cam1";
            in.is_video = true;
            in.video_tracks = 1;
            in.rig = gui::kRigFirstShared;
            in.rig_dual_fisheye = true;
            in.lut = gui::kLutNone;
            if (k == 1) in.clip_end = follower_end;
            job.inputs.push_back(in);
        }
        gui::RunProgress progress;
        std::atomic<bool> cancel{false};
        gui::DatasetPrep prep(&progress, {}, cancel);
        gui::PrepResult out;
        std::string error;
        bool frames_done = false;
        const bool ok = prep.run(job, out, error, {},
            [&](gui::Stage stage, const gui::PrepJob&) {
                if (stage == gui::Stage::Frames) frames_done = true;
            });
        if (follower_end > 0.0) {
            check(!ok && !frames_done &&
                      error == spirula::i18n::format(spirula::i18n::msg::log::err_rig_frame_sets, {"A"}),
                  std::string(name) + ": unequal frame sets fail before completion: " + error);
            return;
        }
        check(ok && frames_done, std::string(name) + ": " + error);
        if (!ok) return;
        auto stems = [&](const char* dir) {
            std::vector<std::string> names;
            for (const auto& entry : fs::directory_iterator(root / name / "images" / dir))
                if (entry.is_regular_file()) names.push_back(entry.path().filename().string());
            std::sort(names.begin(), names.end());
            return names;
        };
        const std::vector<std::string> s0 = stems("cam0"), s1 = stems("cam1");
        check(!s0.empty() && s0 == s1,
              std::string(name) + ": synced rig videos keep matching frame filenames");
    };
    run_mode("fixed_window", false, 3);
    run_mode("adaptive_window", true, 3);
    run_mode("short_companion_fixed", false, 3, 0.8);
    run_mode("short_companion_adaptive", true, 3, 0.8);
    run_mode("short_companion_no_window", false, 1, 0.8);
}

void shared_rig_timing(const fs::path& video, const fs::path& root) {
    const fs::path other = root / "other-rate.mkv";
    const std::atomic<bool> cancel{false};
    int rc = gui::run_process({"ffmpeg", "-nostdin", "-loglevel", "error", "-f", "lavfi",
                              "-i", "testsrc2=size=256x256:rate=24", "-frames:v", "48",
                              "-c:v", "ffv1", other.string()}, "", {}, cancel);
    check(rc == 0, "create the 24 FPS rig member");
    if (rc != 0) return;

    gui::PrepJob job;
    job.workspace = (root / "shared-rig").string();
    job.resume = false;
    job.force_external_decode = true;
    job.sharp_window = 1;
    job.max_frames = 4;
    for (const char* name : {"left", "right"}) {
        gui::PrepInput& in = job.inputs.emplace_back();
        in.path = video.string();
        in.subdir = name;
        in.is_video = true;
        in.rig = gui::kRigFirstShared;
    }
    job.inputs.back().path = other.string();
    gui::RunProgress progress;
    gui::DatasetPrep prep(&progress, {}, cancel);
    gui::PrepResult result;
    std::string error;
    check(!prep.run(job, result, error) &&
              error == spirula::i18n::format(spirula::i18n::msg::log::err_rig_video_timing, {"A"}) &&
              !fs::exists(job.workspace),
          "mixed source rates are rejected before extracting frames");

    job.inputs.back().path = video.string();
    error.clear();
    const bool ok = prep.run(job, result, error);
    const fs::path images = fs::path(job.workspace) / "images";
    check(ok && fs::exists(images / "left/00015.jpg") && fs::exists(images / "right/00015.jpg"),
          "matching source rates keep the same stems: " + error);
}

constexpr int photo_width = 128;
constexpr int photo_height = 96;

void require(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}

void write_camera_bag(const fs::path& path) {
    spirula::BufferedOutputFile out(path, std::ios::binary);
    const char magic[] = "\x89MCAP0\r\n";
    out.write(magic, 8);
    using Bytes = std::vector<uint8_t>;
    auto put = [](Bytes& b, uint64_t v, int n) {
        for (int i = 0; i < n; ++i) b.push_back((uint8_t)(v >> (8 * i)));
    };
    auto str = [&](Bytes& b, const std::string& s) {
        put(b, s.size(), 4);
        b.insert(b.end(), s.begin(), s.end());
    };
    auto record = [&](uint8_t op, const Bytes& body, const Bytes& pixels = {}) {
        Bytes header{op};
        put(header, body.size() + pixels.size(), 8);
        out.write((const char*)header.data(), header.size());
        out.write((const char*)body.data(), body.size());
        if (!pixels.empty()) out.write((const char*)pixels.data(), pixels.size());
    };
    Bytes header;
    str(header, "ros1");
    str(header, "dataset_prep_streaming_test");
    record(1, header);
    Bytes schema{1, 0};
    str(schema, "sensor_msgs/Image");
    str(schema, "ros1msg");
    put(schema, 0, 4);
    record(3, schema);
    for (uint8_t id = 1; id <= 3; ++id) {
        const std::string camera = id == 1 ? "left" : id == 2 ? "right" : "fast";
        Bytes channel{id, 0, 1, 0};
        str(channel, "/" + camera + "/image_raw");
        str(channel, "ros1");
        put(channel, 0, 4);
        record(4, channel);
        const int fps = id == 3 ? 60 : 30;
        // The left camera is written first and padded past the pending budget.
        const uint32_t stride = id == 1 ? 65536 : 32;
        Bytes pixels(stride * 32, 117);
        for (int i = 0; i < (id == 3 ? 144 : 72); ++i) {
            const uint64_t stamp = 1000000000ULL + (uint64_t)i * 1000000000 / fps;
            const uint64_t recorded = stamp + id * 4000000000ULL;
            Bytes message{id, 0};
            put(message, i, 4);
            put(message, recorded, 8);
            put(message, stamp, 8);
            put(message, i, 4);
            put(message, stamp / 1000000000, 4);
            put(message, stamp % 1000000000, 4);
            str(message, camera);
            put(message, 32, 4);
            put(message, 32, 4);
            str(message, "mono8");
            put(message, 0, 1);
            put(message, stride, 4);
            put(message, pixels.size(), 4);
            record(5, message, pixels);
        }
    }
    record(0x0f, Bytes(4));
    out.write(magic, 8);
    out.close();
    require((bool)out, "write camera bag fixture");
}

// Try the mask reads the bag itself, a camera at a time, before any dataset.
void bag_preview_test(const std::shared_ptr<const spirula::rosbag::Bag>& bag,
                      const std::shared_ptr<const spirula::rosbag::BagScan>& scan,
                      const std::string& path) {
    gui::PreviewSource src;
    src.input = path;
    src.is_video = true;
    src.builtin_decode = false;
    std::string error;
    src.cameras = gui::bag_cameras(bag, scan, {}, error);
    const std::vector<std::string> folders = gui::preview_folders(src);
    check(folders.size() == 3, "every camera topic is offered: " + error);
    const std::atomic<bool> cancel{false};
    for (int k = 0; k < (int)folders.size(); k++) {
        std::vector<gui::PreviewFrame> frames;
        gui::list_camera_frames(src, k, 0, frames);
        const size_t want = folders[(size_t)k] == "fast" ? 144 : 72;
        check(frames.size() == want, folders[(size_t)k] + " lists the frames of its own clock");
        int w = 0, h = 0;
        std::vector<uint8_t> rgb;
        check(!frames.empty() &&
                  gui::load_preview_frame(src, frames.back(), k, w, h, rgb, error, cancel) &&
                  w == 32 && h == 32 && rgb.size() == 32 * 32 * 3 && rgb[0] == 117,
              folders[(size_t)k] + " previews its last frame: " + error);
    }
    gui::PreviewFrame past;
    past.index = 1000;
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
    error.clear();
    check(!gui::load_preview_frame(src, past, 0, w, h, rgb, error, cancel) && !error.empty(),
          "a frame past the end says why");
}

int bag_extract_test() {
    const auto devices = nn::list_devices();
    if (std::none_of(devices.begin(), devices.end(), [](const auto& d) { return d.usable; })) {
        std::puts("SKIP: no usable Vulkan device");
        return 77;
    }
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("spirula-rosbag-extract-" + std::to_string(nonce));
    if (!fs::create_directory(root)) return 1;
    try {
        // A bag directory, as ROS 2 records one.
        const auto path = root / "capture";
        fs::create_directories(path);
        std::ofstream(path / "metadata.yaml") << "rosbag2_bagfile_information:\n";
        write_camera_bag(path / "capture.mcap");
        namespace rb = spirula::rosbag;
        auto bag = std::make_shared<rb::Bag>();
        auto scan = std::make_shared<rb::BagScan>();
        std::string error;
        if (!bag->open(path.string(), error) || !rb::scan_bag(*bag, *scan, error))
            throw std::runtime_error(error);
        bag_preview_test(bag, scan, path.string());

        gui::PrepJob job;
        job.workspace = (root / "dataset").string();
        job.video_fps = 15;
        job.sharp_window = 1;
        auto& in = job.inputs.emplace_back();
        in.path = path.string();
        in.is_bag = in.is_video = true;
        in.bag_scan = scan;
        const auto rigs = gui::bag_rigs(in);
        require(rigs == std::vector<std::vector<std::string>>{{"left", "right"}},
                "fixture groups the delayed stereo pair");
        std::atomic<bool> cancel{false};
        gui::RunProgress progress;
        gui::DatasetPrep prep(&progress, {}, cancel);
        gui::PrepResult result;
        if (!prep.run(job, result, error)) throw std::runtime_error(error);
        const auto images = fs::path(job.workspace) / "images";
        for (const char* camera : {"left", "right", "fast"})
            check(gui::DatasetPrep::count_images((images / camera).string()) == 36,
                  std::string(camera) + " writes 36 frames at 15 FPS");
        check(fs::exists(images / "left/00070.jpg") && fs::exists(images / "right/00070.jpg") &&
                  fs::exists(images / "fast/00140.jpg"),
              "indexed recovery and mixed frame rates preserve the intended frame stems");
        const sfm::resume::WorkspaceLock lock(job.workspace);
        gui::clear_workspace_artifacts(lock, job.inputs,
                                       gui::workspace_artifacts(job.workspace, job.inputs),
                                       [](const std::string&) {});
        check(!fs::exists(images), "Clear removes every camera folder a bag filled");
    } catch (const std::exception& e) {
        check(false, e.what());
    }
    fs::remove_all(root);
    return failures == 0 ? 0 : 1;
}

std::string frame_name(int frame) {
    return std::to_string(frame) + ".png";
}

fs::path mask_path(const gui::PrepJob& job, int frame) {
    return fs::path(job.workspace) / "masks" / frame_name(frame);
}

gui::PrepJob mask_job(const fs::path& root, int frames, const fs::path& model, const char* device) {
    const auto photos = root / "photos";
    fs::create_directories(photos);
    std::vector<unsigned char> rgb(photo_width * photo_height * 3);
    for (int i = 0; i < frames; ++i) {
        for (int y = 0; y < photo_height; ++y) {
            for (int x = 0; x < photo_width; ++x) {
                const bool object = x >= 20 + 9 * i && x < 72 + 9 * i && y >= 23 && y < 74;
                auto* pixel = &rgb[(y * photo_width + x) * 3];
                pixel[0] = object ? 220 : 32;
                pixel[1] = object ? 88 : 139;
                pixel[2] = object ? 39 : 191;
            }
        }
        require(stbi_write_png((photos / frame_name(i)).string().c_str(),
            photo_width, photo_height, 3, rgb.data(), photo_width * 3) != 0,
            "write synthetic mask input");
    }
    gui::PrepJob job;
    job.workspace = (root / "workspace").string();
    job.photo_import = gui::PhotoImport::InPlace;
    job.inputs.emplace_back().path = photos.string();
    job.mask_enable = true;
    job.mask_model_path = model.string();
    job.mask_prompt = "red rectangle";
    job.mask_feature_prompt = "blue background";
    job.inference_devices = device;
    return job;
}

void seed_masks(const gui::PrepJob& job, int frames) {
    const std::vector<unsigned char> saved(photo_width * photo_height, 37);
    fs::create_directories(mask_path(job, 0).parent_path());
    for (int i = 0; i < frames; ++i)
        require(stbi_write_png(mask_path(job, i).string().c_str(),
            photo_width, photo_height, 1, saved.data(), photo_width) != 0,
            "write distinctive retained mask");
}

std::string mask_hash(const gui::PrepJob& job, int frame) {
    return spirula::sha256_file(mask_path(job, frame).string());
}

gui::StageProgress run_masks(const gui::PrepJob& job, const std::string& label, const char* expected_error = nullptr) {
    gui::RunProgress progress;
    const std::atomic<bool> cancel{false};
    gui::DatasetPrep prep(&progress, {}, cancel);
    gui::PrepResult out;
    bool masks_done = false;
    std::string error;
    const bool ok = prep.run(job, out, error, {},
        [&](gui::Stage stage, const gui::PrepJob&) { masks_done |= stage == gui::Stage::Masks; });
    if (expected_error) {
        check(!ok && !masks_done && error.find(expected_error) != std::string::npos, label + ": " + error);
        return {};
    }
    if (!ok)
        for (const auto& line : progress.drain()) std::fprintf(stderr, "%s\n", line.text.c_str());
    require(ok && error.empty() && masks_done &&
            out.mask_dir == mask_path(job, 0).parent_path().string() &&
            out.masks_segment == !job.mask_feature_prompt.empty(),
            label + ": " + error);
    return progress.stage(gui::Stage::Masks);
}

void click_first(gui::PrepJob& job) {
    auto& click = job.mask_clicks.emplace_back();
    click.x = 29;
    click.y = 48;
}

void complete_only(const fs::path& root) {
    auto job = mask_job(root, 3, root / "unavailable-model.ggml", "must-not-enumerate-devices");
    seed_masks(job, 3);
    for (bool temporal : {false, true}) {
        if (temporal) click_first(job);
        const auto train = mask_hash(job, 0);
        run_masks(job, temporal ? "complete click resume without a device or model"
                                : "complete image resume without a device or model");
        check(!fs::exists(fs::path(job.workspace) / ".spirula-mask-attempts"), "no mask worker scratch");
        for (int i = 0; i < 3; ++i)
            check(!train.empty() && mask_hash(job, i) == train,
                "complete masks remain unchanged: " + frame_name(i));
    }
    const std::vector<unsigned char> rgb(photo_width * photo_height * 3, 128);
    const auto alias = fs::path(job.inputs.front().path) / "0.jpg";
    require(stbi_write_jpg(alias.string().c_str(), photo_width, photo_height, 3, rgb.data(), 90) != 0,
        "write a second image with the same mask destination");
    run_masks(job, "retained output has two owners", "Multiple mask images own the same output path");
}

void check_mask_scratch_empty(const gui::PrepJob& job, const char* label) {
    const auto staging = fs::path(job.workspace) / ".spirula-mask-attempts";
    check(!fs::exists(staging) || (fs::is_directory(staging) && fs::is_empty(staging)), label);
}

void mask_resume(const fs::path& root, const fs::path& model, const char* device) {
    require(fs::is_regular_file(model), "pass a text-capable SAM checkpoint file (for example sam3-q4_0.ggml)");
    require(std::string(device).find(',') == std::string::npos && app::workers_per_gpu() == 1,
        "mask-resume requires one device UUID and SS_WORKERS_PER_GPU=1");
    auto job = mask_job(root / "independent", 6, fs::absolute(model), device);
    auto fresh = job;
    fresh.workspace = (root / "independent/reference").string();
    fresh.resume = false;
    run_masks(fresh, "fresh independent reference");
    {
        // The blue background comes out as the sky's 128 band.
        int w = 0, h = 0;
        std::vector<uint8_t> px;
        app::load_stencil(mask_path(fresh, 0).string(), w, h, px);
        const auto has = [&](uint8_t v) { return std::count(px.begin(), px.end(), v) > 0; };
        check(has(128) && has(255), "fresh masks hold the segment band");
        // In process, without workers, the same pixels.
        auto local = fresh;
        local.workspace = (root / "independent/in-process").string();
        local.inference_devices.clear();
        run_masks(local, "fresh in-process reference");
        std::vector<uint8_t> mine;
        app::load_stencil(mask_path(local, 0).string(), w, h, mine);
        check(mine == px, "in-process masks match the workers'");
    }
    seed_masks(job, 6);
    const auto train = mask_hash(job, 0);
    fs::remove(mask_path(job, 0));
    const auto truncated = mask_path(job, 1);
    fs::resize_file(truncated, fs::file_size(truncated) - 4);
    fs::resize_file(mask_path(job, 2), 0);
    const unsigned char tiny_pixel = 91;
    require(stbi_write_png(mask_path(job, 3).string().c_str(), 1, 1, 1, &tiny_pixel, 1) != 0,
        "write wrong-size PNG");
    {
        // stb writes IHDR then IDAT. Break zlib without disturbing dimensions or IEND.
        std::fstream png(mask_path(job, 4), std::ios::binary | std::ios::in | std::ios::out);
        png.seekg(37);
        char chunk[4];
        require(bool(png.read(chunk, 4)) && std::string(chunk, 4) == "IDAT", "locate IDAT fixture payload");
        png.seekp(41);
        png.put('\0');
        png.close();
        require(bool(png), "write undecodable IDAT");
    }
    const auto independent = run_masks(job, "partial independent resume");
    check(independent.done == 6 && independent.total == 6, "count each independent frame once");
    check_mask_scratch_empty(job, "independent resume leaves no staged masks");
    for (int i = 0; i < 6; ++i) {
        const bool retained = i == 5;
        const auto expected = retained ? train : mask_hash(fresh, i);
        check(!expected.empty() && mask_hash(job, i) == expected,
            std::string(retained ? "retained mask bytes preserved: " : "missing or invalid mask repaired: ") +
            mask_path(job, i).lexically_relative(job.workspace).generic_string());
    }
    seed_masks(job, 6);
    job.resume = true;
    job.redo_masks = true;
    run_masks(job, "redo rewrites valid retained masks");
    for (int i = 0; i < 6; ++i) {
        const auto expected = mask_hash(fresh, i);
        check(!expected.empty() && expected != train && mask_hash(job, i) == expected,
            "redo replaces retained bytes: " +
            mask_path(job, i).lexically_relative(job.workspace).generic_string());
    }

    job = mask_job(root / "temporal", 3, fs::absolute(model), device);
    job.mask_prompt.clear();
    click_first(job);
    fresh = job;
    fresh.workspace = (root / "temporal/reference").string();
    fresh.resume = false;
    run_masks(fresh, "fresh whole-sequence click reference");
    seed_masks(job, 3);
    const auto retained_train = mask_hash(job, 0);
    fs::remove(mask_path(job, 2));
    const auto temporal = run_masks(job, "resume a click sequence with partial mask families");
    check(temporal.done == 3 && temporal.total == 3, "count each replayed frame once");
    check_mask_scratch_empty(job, "temporal resume leaves no staged masks");
    for (int i = 0; i < 3; ++i) {
        const bool retained = i != 2;
        const auto expected = retained ? retained_train : mask_hash(fresh, i);
        check(!expected.empty() && mask_hash(job, i) == expected,
            std::string(retained ? "retained temporal mask bytes preserved: "
                                 : "pending temporal mask matches whole-sequence reference: ") +
            mask_path(job, i).lexically_relative(job.workspace).generic_string());
    }
}

int mask_test(bool complete, const char* model, const char* device) {
    const auto nonce = (long long)std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("spirula-mask-resume-test-" + std::to_string(nonce));
    if (!fs::create_directory(root)) {
        check(false, "create exclusive mask resume test workspace");
        return 1;
    }
    try {
        if (complete) complete_only(root);
        else mask_resume(root, model, device);
    } catch (const std::exception& e) {
        check(false, e.what());
    }
    fs::remove_all(root);
    return failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "sam" && std::string(argv[2]) == "--mask-worker") {
        const int rc = app::mask_worker_main(argv[3]);
        nn::shutdown();
        return rc;
    }
    if (argc == 2 && std::string(argv[1]) == "--rosbag-only") return bag_extract_test();
    if (argc == 2 && std::string(argv[1]) == "--complete-only") return mask_test(true, nullptr, nullptr);
    if (argc == 4 && std::string(argv[1]) == "--mask-resume") return mask_test(false, argv[2], argv[3]);
    if (argc != 1) {
        std::fprintf(stderr, "Usage: dataset_prep_streaming_test [--rosbag-only | --complete-only | --mask-resume <SAM3-model> <uuid:...>]\n");
        return 2;
    }
    if (!gui::command_exists("ffmpeg")) {
        std::puts("SKIP: ffmpeg is unavailable");
        return 0;
    }
    const auto devices = nn::list_devices();
    if (std::none_of(devices.begin(), devices.end(), [](const auto& d) { return d.usable; })) {
        std::puts("SKIP: no usable Vulkan device");
        return 0;
    }
    const fs::path root = fs::temp_directory_path() / "spirula_dataset_prep_streaming_test";
    fs::remove_all(root);
    fs::create_directories(root);
    const fs::path video = root / "frames.mkv";
    const std::atomic<bool> cancel{false};
    std::string output;
    const int rc = gui::run_process(
        {"ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-f", "lavfi",
         "-i", "testsrc2=size=256x256:rate=30", "-frames:v", "60", "-c:v", "ffv1",
         video.string()},
        "", [&](const std::string& line) { output += line + "\n"; }, cancel);
    check(rc == 0, "create a 60-frame software video: " + output);
    if (rc == 0) {
        extract(video, root / "blocked", true);
        extract(video, root / "complete", false);
        one_packed_lens(video, root / "one_lens");
        parallel_extract(video, root);
        parallel_extract(video, root / "blur", true);
        const fs::path alt_video = root / "frames_alt.mkv";
        std::string alt_out;
        const int rc_alt = gui::run_process(
            {"ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-f", "lavfi",
             "-i", "testsrc=size=256x256:rate=30", "-frames:v", "60",
             "-pix_fmt", "yuv420p", "-c:v", "ffv1", alt_video.string()},
            "", [&](const std::string& line) { alt_out += line + "\n"; }, cancel);
        check(rc_alt == 0, "create second synthetic video for rig sync test: " + alt_out);
        if (rc_alt == 0) synced_rig_extract(video, alt_video, root / "synced_rig");
        shared_rig_timing(video, root);
    }
    fs::remove_all(root);
    return failures == 0 ? 0 : 1;
}
