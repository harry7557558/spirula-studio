// The run pane filled from an output folder: which images, masks and features
// are listed, a camera track with its map and its kept frames, how the model
// was placed in a scan, and the model an interrupted run left.

#include "app/TrackFile.h"
#include "app/gui/StoredViews.h"
#include "external/stb_image_write.h"
#include "sfm/core/Model.h"
#include "sfm/core/Progress.h"
#include "sfm/slam/Trajectory.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failures++;
}

void write_image(const fs::path& path) {
    fs::create_directories(path.parent_path());
    const std::vector<uint8_t> rgb(8 * 8 * 3, 90);
    stbi_write_png(path.string().c_str(), 8, 8, 3, rgb.data(), 8 * 3);
}

void write_bytes(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << "x";
}

// Two chunks of a ten-frame video, as the pass writes them.
sfm::slam::Trajectory trajectory() {
    sfm::slam::Trajectory tr;
    tr.fps = 30;
    tr.lenses.resize(1);
    tr.chunks.resize(2);
    tr.chunks[0].metric = tr.chunks[0].upright = true;
    tr.chunks[0].last = 5;
    tr.chunks[1].first = 6;
    tr.chunks[1].last = 9;
    for (int i = 0; i < 10; i++) {
        sfm::slam::TrackedFrame f;
        f.index = i;
        f.t = i / 30.0;
        f.chunk = i < 6 ? 0 : 1;
        f.status = sfm::slam::FrameStatus::Tracked;
        f.c = {(double)i, 0.5 * i, 0};
        tr.frames.push_back(f);
    }
    return tr;
}

void write_track(const std::string& file, int points) {
    fs::create_directories(fs::path(file).parent_path());
    check(sfm::slam::writeTrajectory(file, trajectory()), "the track is written");
    app::TrackLive live;
    std::string error;
    check(app::read_track_live(file, {}, live, error), "a track reads back with no map beside it");
    live.write([&](std::vector<app::TrackLiveChunk>& chunks, std::vector<float>&, app::TrackLiveStatus& s) {
        for (int i = 0; i < points; i++) {
            chunks[0].cloud.insert(chunks[0].cloud.end(), {(float)i, 1.0f, 2.0f});
            chunks[0].rgb.insert(chunks[0].rgb.end(), {10, 20, 30});
        }
        s.frame = 11;
    });
    check(app::write_track_map(file, live), "the map is written");
}

template <class Done>
bool wait_for(Done done) {
    for (int i = 0; i < 1000; i++) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

}  // namespace

void write_alignment(const fs::path& ws, const char* steps_of) {
    app::AlignLive live;
    app::AlignBody scan;
    scan.scan = true;
    scan.xyz = {0, 0, 0};
    scan.rgb = {9, 9, 9};
    live.add(scan);
    app::AlignStep s;
    s.gap = {7};
    live.add(s);
    live.finish();
    check(app::write_align_steps((ws / app::kAlignSteps).string(), steps_of, live), "the alignment's steps are written");
    fs::create_directories(ws / "sparse/0");
    std::ofstream(ws / "sparse/0/lidar_alignment.json") << "{\"signature\": \"of this model\"}";
}

int main() {
    const fs::path ws = fs::temp_directory_path() /
        ("spirula-stored-views-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    for (const char* stem : {"00002", "00005", "00008"})
        for (const char* lens : {"cam0", "cam1"})
            write_image(ws / "images/clip" / lens / (std::string(stem) + ".png"));
    write_image(ws / "images/photos/a.png");
    write_image(ws / "masks/clip/cam0/00002.png");
    write_bytes(ws / "features/clip/cam0/00002.bin");
    write_bytes(ws / "features/photos/a.bin");
    write_bytes(ws / "features/photos/no_such_image.bin");
    write_image(ws / "normals/photos/a.png");
    const std::string track = gui::track_file(ws.string(), "clip");
    write_track(track, 4);
    {
        sfm::progress::set_dir((ws / ".progress").string());
        sfm::Reconstruction rec;
        rec.cameras[1] = sfm::Camera::defaultFor(1, 640, 480, 500);
        for (uint32_t id : {1u, 2u}) {
            sfm::Image im;
            im.id = id;
            im.camera_id = 1;
            im.registered = true;
            im.pose.t = {(double)id, 0, 0};
            rec.images.emplace(id, im);
        }
        sfm::progress::capture_images(7);
        sfm::progress::model(rec, true);
        sfm::progress::set_dir({});
    }

    gui::FilmReel frames, masks, features, geometry;
    app::TrackLiveSet tracks;
    app::AlignLive align;
    app::AlignLive::View placed;
    write_alignment(ws, "of this model");
    gui::StoredViews stored;
    gui::StoredViewsJob job;
    job.workspace = ws.string();
    job.image_dir = (ws / "images").string();
    job.mask_dir = (ws / "masks").string();
    job.frames = &frames;
    job.masks = &masks;
    job.features = &features;
    job.geometry = &geometry;
    job.tracks = &tracks;
    job.align = &align;
    job.matrix = job.model = true;
    job.captures = {{"clip", "/videos/walk.mp4"}};
    stored.start(job);
    check(wait_for([&] { return geometry.size() == 1; }), "the maps are listed");
    check(frames.size() == 7, "every image is a frame");
    check(masks.size() == 1, "only an image with a mask is in the masks view");
    check(features.size() == 2, "only an image with a feature file is in the features view");
    check(stored.matrix_settled(), "a folder with no matches still settles");

    check(align.read(placed) && placed.done && placed.steps.size() == 1 && placed.steps[0]->gap[0] == 7,
          "how the model was placed is there");

    check(tracks.passes().size() == 1, "the video's track is there");
    if (!tracks.empty()) {
        const auto pass = tracks.passes().front();
        app::TrackLive::View v;
        pass->live.read(v);
        check(pass->name == "walk.mp4", "a track is named after its video");
        check(v.status.done && v.status.imu && v.status.posed == 10, "the pass reads as finished");
        check(v.status.frame == 11, "the frames read after the last posed one are counted");
        check(v.chunks.size() == 2 && v.chunks[0].path.size() == 18 && v.chunks[1].path.size() == 12,
              "each chunk has its own path");
        check(v.chunks[0].metric && !v.chunks[1].metric, "a chunk keeps its unit");
        check(v.chunks[0].cloud.size() == 12 && v.chunks[0].rgb[2] == 30, "the map points come back");
        check(v.plan == std::vector<int64_t>({2, 5, 8}) && v.plan_final, "the kept frames are the plan");
        app::TrackLivePicture pic;
        check(pass->live.picture(6, pic) && pic.frame == 5 && pic.files.size() == 2,
              "a kept frame's picture is both its lenses");
    }

    check(stored.has_model(), "an interrupted mapper's snapshot is a model");
    stored.request_model();
    gui::LiveModel model;
    std::string error;
    check(wait_for([&] { return stored.take_model(model, error); }) && error.empty() &&
              model.n_registered == 2 && model.n_images == 7,
          "the model is read when asked for");

    // Again over the same set, as after a run: nothing is listed twice.
    app::AlignLive other_align;
    app::AlignLive::View none;
    gui::FilmReel again;
    write_alignment(ws, "of an earlier model");
    job.align = &other_align;
    job.geometry = &again;
    stored.start(job);
    check(wait_for([&] { return again.size() == 1; }), "the folder is read again");
    stored.stop();
    other_align.read(none);
    check(none.steps.empty(), "an earlier model's alignment is not shown");
    check(tracks.passes().size() == 1, "a track already shown is not added again");
    check(!stored.has_model(), "a stopped loader offers nothing");

    // A track made again since: the map beside it is another pass's.
    sfm::slam::Trajectory other = trajectory();
    other.frames.pop_back();
    other.chunks[1].last = 8;
    sfm::slam::writeTrajectory(track, other);
    app::TrackLive live;
    app::TrackLive::View v;
    check(app::read_track_live(track, {}, live, error) && live.read(v) && v.chunks[0].cloud.empty(),
          "a map of another pass is not drawn");
    fs::resize_file(app::track_map_file(track), fs::file_size(app::track_map_file(track)) - 3);
    write_track(track, 0);
    std::ofstream(app::track_map_file(track), std::ios::trunc) << "short";
    check(app::read_track_live(track, {}, live, error), "a damaged map leaves the path");

    std::error_code ec;
    fs::remove_all(ws, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "PASS");
    return g_failures ? 1 : 0;
}
