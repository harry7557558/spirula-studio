#include "app/gui/BatchProcess.h"
#include "app/gui/DatasetPlan.h"
#include "app/gui/DatasetRecord.h"
#include "app/gui/SourceList.h"
#include "app/gui/TrainPreset.h"
#include "data/Json.h"
#include "data/rosbag/BagScan.h"
#include "app/AppPaths.h"
#include "core/SourcePath.h"
#include "i18n/catalog/Gui.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>

namespace fs = std::filesystem;

static int failures = 0;

#define SS_CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::printf("FAIL %s:%d %s\n", SS_FILE, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static bool close(float a, float b) { return std::abs(a - b) < 1e-6f; }

static void training_overrides(const fs::path& root) {
    gui::TrainPreset preset;
    train_apply_preset(preset.cfg, preset.base);
    preset.cfg.quality = "high";
    preset.cfg.floater_suppression = "moderate";
    preset.cfg.sh_reg = 0.25f;
    preset.touched = {"quality", "floater_suppression", "sh_reg"};
    preset.cfg.finish_command = "shutdown now";
    train_resolve_macros(preset.cfg, preset.touched);
    const std::string path = (root / "train.json").string();
    gui::save_preset(preset, path);

    gui::BatchRow row;
    row.runs.emplace_back();
    auto& run = row.runs.front();
    run.preset = {path, "saved"};
    TrainConfig cfg;
    std::string base, error;
    std::set<std::string> touched;
    auto build = [&] {
        return gui::batch_build_train_config(row, 0, root.string(), "external-images",
                                             "external-masks", true, cfg, base, error,
                                             &touched);
    };

    SS_CHECK(build());
    SS_CHECK(cfg.floater_suppression == "moderate");
    SS_CHECK(cfg.num_iterations == 50000 && cfg.cap_max == 3000000);
    SS_CHECK(close(cfg.depth_distortion_reg, 0.03f));
    SS_CHECK(close(cfg.sh_reg, 0.25f));
    SS_CHECK(cfg.image_dir == "external-images" && cfg.mask_dir == "external-masks");
    SS_CHECK(cfg.flip_mask && cfg.disable_viewer);
    SS_CHECK(cfg.output_dir_prefix == (root / "outputs").string());
    SS_CHECK(cfg.finish_command.empty());

    run.iterations = "12";
    run.cap_max = "12345";
    run.sh_degree = "0";
    run.floater_suppression = "mild";
    row.partition = (root / "partition.json").string();
    row.partition_part = 2;
    SS_CHECK(build());
    SS_CHECK(cfg.num_iterations == 12 && cfg.cap_max == 12345 && cfg.sh_degree == 0);
    SS_CHECK(cfg.partition == row.partition && cfg.partition_part == 2);
    SS_CHECK(cfg.floater_suppression == "mild");
    SS_CHECK(close(cfg.depth_distortion_reg, 0.01f) && close(cfg.sh_reg, 0.25f));
    SS_CHECK(close(cfg.sb_reg, 0.067f));
    SS_CHECK(touched.count("cap_max") && touched.count("num_iterations") &&
             touched.count("sh_degree") && touched.count("floater_suppression"));

    run.floater_suppression = "strong";
    SS_CHECK(build());
    SS_CHECK(cfg.pca_reg_neighbors == 31);
    SS_CHECK(close(cfg.depth_distortion_reg, 0.1f) && close(cfg.max_screen_size, 0.1f));

    run.floater_suppression = "off";
    SS_CHECK(build());
    TrainConfig stock;
    train_apply_preset(stock, base);
    SS_CHECK(cfg.pca_reg_neighbors == stock.pca_reg_neighbors);
    SS_CHECK(close(cfg.depth_distortion_reg, stock.depth_distortion_reg));
    SS_CHECK(close(cfg.rgb_distortion_reg, stock.rgb_distortion_reg));
    SS_CHECK(close(cfg.sb_reg, stock.sb_reg));
    SS_CHECK(close(cfg.max_screen_size, stock.max_screen_size));
    SS_CHECK(close(cfg.sh_reg, 0.25f));

    run.floater_suppression = "invalid";
    SS_CHECK(!build());
    SS_CHECK(error.find("floater_suppression") != std::string::npos);
    gui::BatchCapabilities caps;
    caps.device = true;
    bool bad_floater = false;
    for (const auto& issue : gui::batch_check_row(row, {row}, 0, caps))
        bad_floater = bad_floater || (issue.fatal &&
                       issue.raw.find("floater_suppression") != std::string::npos);
    SS_CHECK(bad_floater);
    run.floater_suppression.clear();
    for (const auto& bad : {"0", "1x", "1000000001"}) {
        run.iterations = bad;
        SS_CHECK(!build());
    }
    run.iterations = "12";
    run.sh_degree = "5";
    SS_CHECK(!build());
    run.sh_degree = "0";
    run.preset.path = (root / "missing.json").string();
    SS_CHECK(!build());
}

// A run folder's config.json records its --finish-command; loading it as a
// preset must not arm that command for the next run.
static void finish_command_not_loaded(const fs::path& root) {
    const fs::path path = root / "config.json";
    std::ofstream(path) << R"({"preset": "3dgs", "sh_degree": 2, )"
                           R"("finish_command": "shutdown now"})";
    const gui::TrainPreset p = gui::load_preset(path.string());
    SS_CHECK(p.cfg.sh_degree == 2);
    SS_CHECK(p.cfg.finish_command.empty());
    SS_CHECK(!p.touched.count("finish_command"));
}

// Each run of one row trains in its own region; a region since deleted is
// caught before the queue starts rather than when that run loads.
static void region_per_run(const fs::path& root) {
    const fs::path ds = root / "roi-dataset";
    fs::create_directories(ds / "roi");
    std::ofstream(ds / "roi" / "castle.json") << "{}";
    gui::BatchRow row;
    row.dataset = ds.string();
    row.runs.resize(3);
    row.runs[1].roi_region = "roi/castle.json";
    row.runs[2].roi_region = "off";
    const char* want[] = {"", "roi/castle.json", "off"};
    for (int k = 0; k < 3; k++) {
        TrainConfig cfg;
        std::string base, error;
        SS_CHECK(gui::batch_build_train_config(row, k, ds.string(), {}, {}, false, cfg, base,
                                               error));
        SS_CHECK(cfg.roi_region == want[k]);
    }

    gui::BatchCapabilities caps;
    caps.device = true;
    auto duplicate = [&](const std::vector<gui::BatchRow>& all) {
        for (const auto& issue : gui::batch_check_row(all[0], all, 0, caps))
            if (issue.text == &spirula::i18n::msg::gui::chk_dataset_duplicate) return true;
        return false;
    };
    auto missing = [&](const char* name) {
        for (const auto& issue : gui::batch_check_row(row, {row}, 0, caps))
            if (issue.fatal && issue.raw.find(name) != std::string::npos) return true;
        return false;
    };
    gui::BatchRow other = row;
    SS_CHECK(duplicate({row, other}));
    other.runs[1].roi_region = "off";
    SS_CHECK(!duplicate({row, other}));

    SS_CHECK(!missing("castle.json"));
    row.runs[1].roi_region = "roi/gone.json";
    SS_CHECK(missing("gone.json"));
}

static void queue_roundtrip(const fs::path& root) {
    gui::BatchRow row;
    row.dataset = root.string();
    const char* regions[] = {"", "roi/castle.json", "off", "roi/castle.json", "off"};
    int n = 0;
    for (const auto& value : {"", "off", "mild", "moderate", "strong"}) {
        gui::BatchRun run;
        run.iterations = "123";
        run.cap_max = "456";
        run.sh_degree = "0";
        run.floater_suppression = value;
        run.roi_region = regions[n++];
        row.runs.push_back(run);
    }
    gui::save_batch_list({row});
    const auto loaded = gui::load_batch_list();
    SS_CHECK(loaded.size() == 1);
    if (loaded.size() != 1) return;
    SS_CHECK(loaded[0].runs.size() == row.runs.size());
    if (loaded[0].runs.size() != row.runs.size()) return;
    for (size_t i = 0; i < row.runs.size(); i++) {
        const auto& run = loaded[0].runs[i];
        SS_CHECK(run.floater_suppression == row.runs[i].floater_suppression);
        SS_CHECK(run.roi_region == row.runs[i].roi_region);
        SS_CHECK(run.iterations == "123" && run.cap_max == "456" && run.sh_degree == "0");
    }

    const fs::path file = fs::path(app::config_dir()) / "batch.json";
    std::ofstream(file) << R"({"rows":[{"runs":[{"preset":{"name":"3dgs"},"sh_degree":"0"}]}]})";
    const auto legacy = gui::load_batch_list();
    SS_CHECK(legacy.size() == 1);
    if (legacy.size() == 1 && !legacy[0].runs.empty()) {
        SS_CHECK(legacy[0].runs[0].floater_suppression.empty());
        SS_CHECK(legacy[0].runs[0].sh_degree == "0");
    } else {
        SS_CHECK(false);
    }
}

static void queue_save_denial() {
    const auto file = fs::path(app::config_dir()) / "batch.json";
    fs::remove(file);
    fs::create_directory(file);
    const auto previous = file / "previous";
    std::ofstream(previous) << "keep";
    gui::BatchRow row;
    row.dataset = "updated-dataset";
    bool reported_failure = false;
    try {
        gui::save_batch_list({row});
    } catch (const std::exception&) {
        reported_failure = true;
    }
    SS_CHECK(reported_failure);
    SS_CHECK(fs::is_regular_file(previous));

    const std::vector<gui::BatchRow> rows{row};
    gui::BatchSaveState save;
    SS_CHECK(!save.dirty() && !save.needs_autosave() && !save.failed());
    save.edited();
    SS_CHECK(save.dirty() && save.needs_autosave());
    SS_CHECK(!save.save(rows));
    SS_CHECK(save.dirty() && !save.needs_autosave() && save.failed());
    const std::string detail = save.error();
    SS_CHECK(detail.find(file.string()) != std::string::npos);
    SS_CHECK(detail.find("not a regular file") != std::string::npos);
    save.edited();
    SS_CHECK(save.dirty() && save.needs_autosave() && !save.failed());
    SS_CHECK(!save.save(rows));
    SS_CHECK(save.dirty() && !save.needs_autosave() && save.failed());
    fs::remove_all(file);
    SS_CHECK(save.save(rows));  // Explicit retry bypasses the latched failure.
    SS_CHECK(!save.dirty() && !save.needs_autosave() && !save.failed());
    const auto loaded = gui::load_batch_list();
    SS_CHECK(loaded.size() == 1 && loaded.front().dataset == row.dataset);
}

static void running_task_forecast() {
    std::vector<gui::BatchTask> tasks(3);
    tasks[0].status = gui::BatchStatus::Done;
    tasks[0].seconds = 100.0;
    tasks[1].status = gui::BatchStatus::Running;

    const auto fallback = gui::batch_progress(tasks, 1, 0.5, 50.0, -1.0);
    SS_CHECK(fallback.task_remaining == 50.0 && fallback.remaining == 150.0);
    const auto forecast = gui::batch_progress(tasks, 1, 0.5, 50.0, 80.0);
    SS_CHECK(forecast.task_remaining == 80.0 && forecast.remaining == 180.0);
    const auto revised = gui::batch_progress(tasks, 1, 0.5, 51.0, 90.0);
    SS_CHECK(revised.task_remaining == 90.0 && revised.remaining == 190.0);
}

// A 360 row unwrapped unlike the job is other frames; following is not.
static void per_input_unwrap() {
    using namespace gui;
    PrepJob job;
    PrepInput max;
    max.path = "/captures/max.360";
    max.is_video = true;
    max.video_tracks = 2;
    max.pano360.track_w = 4096;
    max.pano360.track_h = max.pano360.face = 1344;
    max.pano360.strip = 64;
    max.pano360_fit.found = max.pano360;
    PrepInput other = max;
    other.path = "/captures/max2.360";
    other.subdir = "b";
    max.subdir = "a";
    job.inputs = {max, other};
    job.pano.mode = app::Pano360Mode::Faces;
    settle_source_pano(job.inputs, job.pano);
    PrepJob own = job;
    own.inputs[1].pano_follows = false;
    own.inputs[1].pano_mode = app::Pano360Mode::Equirect;
    settle_source_pano(own.inputs, own.pano);
    SS_CHECK(input_pano(own, own.inputs[1]).mode == app::Pano360Mode::Equirect);
    SS_CHECK(input_pano(own, own.inputs[0]).mode == app::Pano360Mode::Faces);
    SS_CHECK(lens_dirs(own, own.inputs[1]).empty() && lens_dirs(own, own.inputs[0]).size() == 10);
    SS_CHECK(!(frames_fields(job) == frames_fields(own)));
    // Choosing what the row above has is following it.
    PrepJob same = own;
    same.inputs[1].pano_mode = app::Pano360Mode::Faces;
    settle_source_pano(same.inputs, same.pano);
    SS_CHECK(same.inputs[1].pano_follows && frames_fields(job) == frames_fields(same));
    // A row the removal of the first promoted keeps what it was read as.
    PrepJob promoted = own;
    promoted.inputs.erase(promoted.inputs.begin());
    settle_source_pano(promoted.inputs, promoted.pano);
    SS_CHECK(promoted.pano.mode == app::Pano360Mode::Equirect && promoted.inputs[0].pano_follows);
    const RecordInputs back = decode_record_inputs(json_parse(encode_record_inputs({own.inputs, {}})));
    SS_CHECK(back.rows.size() == 2 && back.rows[0].pano_follows && !back.rows[1].pano_follows &&
             back.rows[1].pano_mode == app::Pano360Mode::Equirect);
}

// A dual fisheye listed between two .360 files: the second .360 cannot follow
// across it, and each input's views keep a width of their own resolution.
static void mixed_360_rows() {
    using namespace gui;
    PrepJob job;
    PrepInput max;
    max.path = "/captures/max.360";
    max.subdir = "a";
    max.is_video = true;
    max.video_tracks = 2;
    max.pano360.track_w = 4096;
    max.pano360.track_h = max.pano360.face = 1344;
    max.pano360.strip = 64;
    max.pano360_fit.found = max.pano360;
    PrepInput dual;
    dual.path = "/captures/dual.insv";
    dual.subdir = "b";
    dual.is_video = true;
    dual.pano360_fit.fisheye.packing = app::Pano360Packing::Fisheye;
    dual.pano360_fit.fisheye.track_w = dual.pano360_fit.fisheye.track_h = 1440;
    dual.pano360_fit.fisheye.face = 824;
    PrepInput lesser = max;
    lesser.path = "/captures/lesser.360";
    lesser.subdir = "c";
    lesser.pano360.face = 800;
    lesser.pano360_fit.found = lesser.pano360;
    job.inputs = {max, dual, lesser};
    job.pano.mode = app::Pano360Mode::Equirect;
    job.pano.stitch = app::Pano360Mode::Faces;
    apply_pano_read(job.inputs, job.pano);
    const PrepInput& last = job.inputs[2];
    SS_CHECK(!last.pano_follows && last.pano_mode == app::Pano360Mode::Equirect);
    SS_CHECK(job.inputs[1].stitch == app::Pano360Mode::Faces && job.inputs[1].pano360.valid());
    // Stitching the dual fisheye into views leaves both .360 widths their own.
    SS_CHECK(input_pano_size(job.pano, job.inputs[0]) == 4 * 1344);
    SS_CHECK(input_pano_size(job.pano, last) == 4 * 800);
    // ... and a record lists the job's width and each other one.
    int sized = 0;
    for (const StepField& f : frames_fields(job))
        if (f.key == "pano_size") sized++;
    SS_CHECK(sized == 3);
    // Two alike share a camera until one is given its own width.
    std::vector<PrepInput> twins = {job.inputs[0], job.inputs[0]};
    twins[1].subdir = "d";
    SfmJob sfm;
    sfm.prep.pano = job.pano;
    ColmapJob colmap;
    apply_pano_sharing(twins, sfm, colmap);
    SS_CHECK(sfm.camera_mode == 0 && colmap.camera_mode == 0);
    twins[1].pano_size = 2048;
    apply_pano_sharing(twins, sfm, colmap);
    SS_CHECK(sfm.camera_mode == 1 && colmap.camera_mode == 1);
}

// A phone clip under a .360 keeps its own lens whatever the .360 is unwrapped
// into, even when it followed the .360 before the probe placed its packing.
static void flat_row_under_360() {
    using namespace gui;
    PrepInput pano;
    pano.path = "/captures/max.360";
    pano.subdir = "a";
    pano.is_video = true;
    pano.camera_model = "opencv";
    PrepInput phone;
    phone.path = "/captures/phone.mp4";
    phone.subdir = "b";
    phone.is_video = true;
    std::vector<PrepInput> sources = {pano, phone};
    SfmJob sfm;
    ColmapJob colmap;
    normalize_source_lenses(sources, sfm.camera_model);
    SS_CHECK(sources[1].camera_model.empty());
    sources[0].pano360.packing = app::Pano360Packing::Eac;
    sources[0].pano360.face = 1344;
    sfm.prep.pano.mode = app::Pano360Mode::Faces;
    apply_pano_lens(sources, sfm, colmap);
    SS_CHECK(sources[0].camera_model == "pinhole" && sources[1].camera_model == "opencv");
    sfm.prep.pano.mode = app::Pano360Mode::Equirect;
    apply_pano_lens(sources, sfm, colmap);
    SS_CHECK(sources[0].camera_model == "equirectangular" && sources[1].camera_model == "opencv");
    // A second flat clip still follows the first.
    sources.push_back(phone);
    sources[2].subdir = "c";
    sources[2].camera_model = "opencv";
    normalize_source_lenses(sources, sfm.camera_model);
    SS_CHECK(sources[2].camera_model.empty());
}

// The 360 camera preset masks with Spirula's class model, which finds the lens
// border itself; every other built-in keeps SAM 2.1.
static void preset_360_masks() {
    using namespace gui;
    DatasetSettings general, cam;
    SS_CHECK(dataset_apply_preset(general, "general") && dataset_apply_preset(cam, "360-camera"));
    SS_CHECK(general.mask_model_id == "sam2.1-base-plus");
    SS_CHECK(cam.mask_model_id == "spirula-masks-base" && !cam.border_enable &&
             cam.mask.classes.find("border") != std::string::npos);
    // A panorama with a lens switched off is black over half, a known area.
    PrepInput row;
    row.path = "/captures/walk.360";
    row.is_video = true;
    row.active_lens = 0;
    row.pano360_fit.found.face = 128;
    cam.sfm.prep.pano.mode = app::Pano360Mode::Equirect;
    row.pano360 = input_layout(cam.sfm.prep.pano, row);
    std::vector<PrepInput> sources = {row};
    dataset_adapt_preset("360-camera", sources, cam.sfm, cam.colmap, cam.border_enable, "");
    SS_CHECK(cam.border_enable);
    bool both = false;
    sources[0].active_lens = -1;
    sources[0].pano360 = input_layout(cam.sfm.prep.pano, sources[0]);
    dataset_adapt_preset("360-camera", sources, cam.sfm, cam.colmap, both, "");
    SS_CHECK(!both);

    cam.mask_model_id = "sam2.1-base-plus";
    cam.mask.prompt = "selfie stick";
    cam.sfm.prep.mask_enable = false;
    cam.sfm.camera_model = "pinhole";
    SS_CHECK(dataset_apply_preset(cam, "360-camera", DatasetPresetApply::RefreshCapture));
    SS_CHECK(cam.mask_model_id == "sam2.1-base-plus" && cam.mask.prompt == "selfie stick" &&
             !cam.sfm.prep.mask_enable && cam.border_enable);
    SS_CHECK(cam.sfm.camera_model == "thin-prism-fisheye");
    SS_CHECK(dataset_apply_preset(cam, "360-camera"));
    SS_CHECK(cam.mask_model_id == "spirula-masks-base" && cam.sfm.prep.mask_enable &&
             !cam.border_enable);
}

// A preset from a newer build may name a geometry model this one does not
// list; the pre-flight checks the model it will run instead, and says when a
// model given by path is a file that is not there.
static void newer_geometry_id(const fs::path& root) {
    gui::DatasetPreset p;
    p.name = "newer";
    p.s.sfm.geometry.enable = true;
    p.s.sfm.geometry.model = "spirula-geometry-future";
    const fs::path path = root / "newer-geometry.json";
    gui::save_dataset_preset(p, path.string());
    gui::BatchRow row;
    row.sources = {root.string()};
    row.dataset_preset = {path.string(), p.name};
    row.does(gui::BatchStage::Dataset) = true;
    gui::BatchCapabilities caps;
    caps.device = caps.geometry = true;
    caps.geometry_model = [](const std::string& id) {
        return id == "spirula-geometry-future" ? std::string("spirula-geometry-base") : id;
    };
    std::string ready = "spirula-geometry-base";
    caps.geometry_model_ready = [&](const std::string& id) { return id == ready; };
    auto missing = [&](const spirula::i18n::Msg& m) {
        for (const auto& issue : gui::batch_check_row(row, {row}, 0, caps))
            if (issue.text == &m) return issue.arg;
        return std::string();
    };
    const auto& not_downloaded = spirula::i18n::msg::gui::chk_geometry_model_missing;
    const auto& not_found = spirula::i18n::msg::gui::chk_geometry_file_missing;
    SS_CHECK(missing(not_downloaded).empty());
    ready.clear();
    SS_CHECK(missing(not_downloaded) == "spirula-geometry-base");

    const std::string gone = (root / "gone" / "geometry.sswp").string();
    p.s.sfm.geometry.model = gone;
    gui::save_dataset_preset(p, path.string());
    caps.geometry_file_missing = [&](const std::string& id) { return id == gone; };
    SS_CHECK(missing(not_found) == gone && missing(not_downloaded).empty());
}

// A capture on a camera card gets its dataset beside DCIM/, never among the
// camera's own files; a folder picked inside DCIM/ is flagged.
static void output_outside_camera_folder(const fs::path& root) {
    const fs::path card = root / "card";
    const fs::path camera = card / "DCIM" / "Camera01";
    fs::create_directories(camera);
    gui::PrepInput video;
    video.path = (camera / "VID_20261205_101010_00_001.insv").string();
    video.is_video = true;
    const std::string ws = gui::default_workspace({video});
    SS_CHECK(fs::path(ws) == card / "VID_20261205_101010_00_001_dataset");
    SS_CHECK(gui::workspace_named_by({video}, ws));
    SS_CHECK(!gui::in_camera_folder(ws));
    SS_CHECK(gui::in_camera_folder(camera.string()));
    SS_CHECK(gui::in_camera_folder((card / "dcim").string()));
    SS_CHECK(!gui::in_camera_folder((card / "DCIM_dataset").string()));

    gui::PrepInput photos;
    photos.path = camera.string();
    SS_CHECK(fs::path(gui::default_workspace({photos})) == card / "Camera01_dataset");
    SS_CHECK(fs::path(gui::default_workspace({video, video})) == card / "Camera01_dataset");

    gui::PrepInput elsewhere;
    elsewhere.path = (root / "clips" / "walk.mp4").string();
    elsewhere.is_video = true;
    SS_CHECK(fs::path(gui::default_workspace({elsewhere})) == root / "clips" / "walk_dataset");
}

// An Android capture session folder is its video, named after the folder; a
// folder of sessions is all their videos, and a folder of photos stays one.
static void capture_sessions(const fs::path& root) {
    const auto touch = [](const fs::path& p) { std::ofstream(p) << "x"; };
    const fs::path apps = root / "phone", vic = apps / "rec_a", ai = apps / "rec_b";
    fs::create_directories(vic);
    fs::create_directories(ai);
    touch(vic / "video_recording.mp4");
    touch(vic / "video_meta.pb3");
    touch(vic / "unrelated.mp4");
    touch(ai / "camera_0.mp4");
    touch(ai / "camera_0_frames.csv");
    touch(ai / "sensors.csv");
    touch(apps / "unrelated.mp4");
    SS_CHECK(gui::capture_session_videos(vic.string()) == std::vector<std::string>{(vic / "video_recording.mp4").string()});
    SS_CHECK(gui::capture_session_videos(apps.string()) ==
             std::vector<std::string>({(vic / "video_recording.mp4").string(), (ai / "camera_0.mp4").string()}));
    SS_CHECK(gui::capture_session_videos((vic / "video_recording.mp4").string()).empty());

    std::vector<gui::PrepInput> one = {gui::make_source((ai / "camera_0.mp4").string(), true)};
    SS_CHECK(fs::path(gui::default_workspace(one)) == apps / "rec_b_dataset");
    std::vector<gui::PrepInput> both = {gui::make_source((vic / "video_recording.mp4").string(), true), one[0]};
    gui::assign_source_subdirs(both);
    SS_CHECK(both[0].subdir == "rec_a" && both[1].subdir == "rec_b");
    SS_CHECK(fs::path(gui::default_workspace(both)) == apps / "phone_dataset");

    touch(apps / "still.jpg");
    SS_CHECK(gui::capture_session_videos(apps.string()).empty());
}

// A bag's cameras are rows below its own: one set to the lens above follows
// it, each keeps its lens when another topic is switched off and on, and the
// row below the bag follows its last camera.
static void bag_rows_follow() {
    using namespace gui;
    namespace rb = spirula::rosbag;
    auto scan = std::make_shared<rb::BagScan>();
    auto cam = [&](const std::string& topic, int w, int h, int64_t shift) {
        rb::TopicScan t;
        t.topic = topic;
        t.role = rb::Role::Camera;
        t.width = w;
        t.height = h;
        for (int64_t k = 0; k < 20; k++) t.stamps.push_back(k * 100000000 + shift);
        scan->topics.push_back(t);
    };
    cam("/fisheye_left/image_raw", 800, 800, 0);
    cam("/front_camera/image_raw", 960, 720, 31000000);
    cam("/theta/image_raw", 1920, 960, 57000000);
    PrepInput bag;
    bag.path = "/captures/mixed.bag";
    bag.subdir = "a";
    bag.is_bag = bag.is_video = true;
    bag.bag.rig = false;
    bag.camera_model = "opencv";
    PrepInput clip;
    clip.path = "/captures/clip.mp4";
    clip.subdir = "b";
    clip.is_video = true;
    clip.camera_model = "opencv";
    std::vector<PrepInput> sources = {bag, clip};
    SfmJob sfm;
    // Not read yet, the bag's last camera may be anything.
    normalize_source_lenses(sources, sfm.camera_model);
    SS_CHECK(sources[1].camera_model == "opencv");
    sources[0].bag_scan = scan;
    sources[0].camera_model = bag_lens_model(sources[0]);
    bag_start_lenses(sources[0]);
    sources[1].camera_model = "equirectangular";
    normalize_source_lenses(sources, sfm.camera_model);
    SS_CHECK(sources[0].camera_model == "opencv-fisheye" && sources[0].bag.models.at("front_camera") == "opencv" &&
             sources[0].bag.models.at("theta") == "equirectangular" && sources[1].camera_model.empty());
    sources[0].bag.models["front_camera"] = "opencv-fisheye";
    normalize_source_lenses(sources, sfm.camera_model);
    SS_CHECK(sources[0].bag.models.at("front_camera").empty());
    sources[0].bag.models["front_camera"] = "pinhole";
    const app::BagSelect all = sources[0].bag;
    sources[0].bag.topics = {"/front_camera/image_raw", "/theta/image_raw"};
    bag_keep_lenses(sources[0], all, "opencv-fisheye");
    normalize_source_lenses(sources, sfm.camera_model);
    SS_CHECK(sources[0].camera_model == "pinhole" &&
             bag_folder_lenses(sources[0], "pinhole") == std::vector<std::string>({"pinhole", "equirectangular"}));
    const app::BagSelect two = sources[0].bag;
    sources[0].bag.topics.clear();
    bag_keep_lenses(sources[0], two, "pinhole");
    normalize_source_lenses(sources, sfm.camera_model);
    SS_CHECK(sources[0].camera_model == "opencv-fisheye" &&
             bag_folder_lenses(sources[0], "opencv-fisheye") ==
                 std::vector<std::string>({"opencv-fisheye", "pinhole", "equirectangular"}));
    SS_CHECK(camera_group_models(sources, camera_groups(sources), sfm.camera_model).back() == "equirectangular");
}

static void split_insv_rigs_guessed() {
    std::vector<gui::PrepInput> sources;
    auto push = [&](const std::string& p, int tracks) {
        gui::PrepInput in = gui::make_source(p, false);
        in.video_tracks = tracks;
        if (tracks >= 2) in.rig = gui::kRigOwn;
        sources.push_back(std::move(in));
    };
    push("/sd/VID_20261201_120000_00_001.insv", 1);
    push("/sd/VID_20261201_120000_10_001.insv", 1);
    push("/sd/VID_20261201_120000_00_002.insv", 1);
    push("/sd/VID_20261201_120500_combined.insv", 2);
    gui::guess_source_rigs(sources, false);
    SS_CHECK(sources[0].rig == gui::kRigFirstShared &&
             sources[1].rig == gui::kRigFirstShared &&
             sources[0].rig_dual_fisheye && sources[1].rig_dual_fisheye);
    SS_CHECK(sources[2].rig == gui::kRigNone && !sources[2].rig_dual_fisheye);
    SS_CHECK(sources[3].rig == gui::kRigOwn);

    sources[3].rig = gui::kRigFirstShared + 1;
    push("/sd/VID_20261201_120600_00_001.insv", 1);
    push("/sd/VID_20261201_120600_10_001.insv", 1);
    gui::guess_source_rigs(sources, false);
    SS_CHECK(sources[0].rig == gui::kRigFirstShared &&
             sources[1].rig == gui::kRigFirstShared &&
             sources[0].rig_dual_fisheye && sources[1].rig_dual_fisheye);
    SS_CHECK(sources[3].rig == gui::kRigFirstShared + 1 && !sources[3].rig_dual_fisheye);
    SS_CHECK(sources[4].rig == gui::kRigFirstShared + 2 &&
             sources[5].rig == gui::kRigFirstShared + 2 &&
             sources[4].rig_dual_fisheye && sources[5].rig_dual_fisheye);
}

static void packed_insv_detected() {
    gui::PrepInput s = gui::make_source("/captures/VID_4k.insv", false);
    s.video_tracks = 1;
    s.pano360_fit.fisheye.packing = app::Pano360Packing::Fisheye;
    s.pano360_fit.fisheye.face = 1920;
    s.pano360_fit.fisheye.track_w = 3840;
    s.pano360_fit.fisheye.track_h = 1920;
    s.pano360_fit.fisheye.lenses = 3;
    s.pano360_fit.fisheye.packed = true;
    SS_CHECK(gui::has_packed_fisheye(s));
    gui::set_packed_lenses(s, 3840, 1920, gui::has_packed_fisheye(s));
    SS_CHECK(s.packed_lenses == 2 && s.rig == gui::kRigOwn &&
             s.camera_model == "thin-prism-fisheye");

    s.video_tracks = 2;
    SS_CHECK(!gui::has_packed_fisheye(s));

    gui::PrepInput mp4 = gui::make_source("unstitched.mp4", false);
    gui::PrepInput custom = mp4;
    custom.camera_model = "opencv-fisheye";
    gui::set_packed_lenses(mp4, 1920, 3840, true);
    gui::set_packed_lenses(custom, 1920, 3840, true);
    SS_CHECK(mp4.packed_lenses == 2 && mp4.camera_model == "thin-prism-fisheye");
    SS_CHECK(custom.packed_lenses == 2 && custom.camera_model == "opencv-fisheye");
}

static void fixed_rig_sampling() {
    gui::PrepJob prep;
    prep.track_camera = true;
    prep.adaptive_fps = true;
    prep.inputs.resize(4);
    for (auto& in : prep.inputs) in.is_video = true;
    prep.inputs[0].rig = prep.inputs[2].rig = gui::kRigFirstShared;
    prep.inputs[1].fps = 4.0f;
    gui::fix_rig_video_sync(prep.inputs, prep, gui::kRigFirstShared);
    SS_CHECK(prep.video_fps == 2.0f && prep.sharp_window == 1);
    SS_CHECK(!prep.track_camera && !prep.adaptive_fps);
    SS_CHECK(gui::video_sampling(prep, prep.inputs[1]).track && gui::video_sampling(prep, prep.inputs[3]).track);
    SS_CHECK(gui::input_fps(prep, prep.inputs[0]) == 2.0f);
    SS_CHECK(gui::input_fps(prep, prep.inputs[2]) == 2.0f);
    SS_CHECK(!gui::shared_rig_video_sync(prep.inputs, prep, gui::kRigFirstShared).any());

    prep.inputs[1].track = prep.inputs[3].track = -1;
    prep.inputs[1].motion = gui::kMotionFirstShared;
    prep.inputs[2].track = 1;
    gui::fix_rig_video_sync(prep.inputs, prep, gui::kRigFirstShared);
    SS_CHECK(gui::input_fps(prep, prep.inputs[1]) == 4.0f);
    SS_CHECK(gui::input_fps(prep, prep.inputs[3]) == 4.0f);
    SS_CHECK(gui::video_sampling(prep, prep.inputs[3]).motion == gui::kMotionFirstShared);
    SS_CHECK(!gui::video_sampling(prep, prep.inputs[2]).adaptive());

    prep.video_fps = 0.0f;
    gui::fix_rig_video_sync(prep.inputs, prep, gui::kRigFirstShared);
    SS_CHECK(prep.video_fps == 2.0f);
    SS_CHECK(gui::input_fps(prep, prep.inputs[2]) == 2.0f);
}

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() /
                          ("spirula-batch-test-" + std::to_string(stamp));
    fs::create_directories(root);
#ifdef _WIN32
    _putenv_s("APPDATA", root.string().c_str());
#else
    setenv("XDG_CONFIG_HOME", root.string().c_str(), 1);
#endif
    training_overrides(root);
    finish_command_not_loaded(root);
    region_per_run(root);
    queue_roundtrip(root);
    queue_save_denial();
    running_task_forecast();
    per_input_unwrap();
    flat_row_under_360();
    preset_360_masks();
    newer_geometry_id(root);
    bag_rows_follow();
    mixed_360_rows();
    output_outside_camera_folder(root);
    capture_sessions(root);
    split_insv_rigs_guessed();
    packed_insv_detected();
    fixed_rig_sampling();
    fs::remove_all(root);
    std::printf("batch_process_test: %d failures\n", failures);
    return failures ? 1 : 0;
}
