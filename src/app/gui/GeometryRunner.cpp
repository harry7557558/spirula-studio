// GeometryRunner.cpp -- see GeometryRunner.h.

#include "app/gui/GeometryRunner.h"

#include "app/FrameMask.h"
#include "app/AppPaths.h"
#include "app/OwnWeights.h"
#include "app/gui/FetchSource.h"
#include "app/gui/Subprocess.h"
#include "core/FileStamp.h"
#include "i18n/Locale.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Geometry.h"
#include "i18n/catalog/Log.h"
#include "ssnet/Release.h"

#ifdef SS_TOOL_GEOMETRY
#include "app/GeometryModel.h"
#include "marigold/model/Fetch.h"
#include "metric3d/model/Variants.h"
#include "moge/model/Variants.h"
#include "nn/Device.h"
#include "nn/io/OwnWeights.h"
#include "ssnet/Ssnet.h"
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>

namespace fs = std::filesystem;
namespace dmsg = spirula::i18n::msg::dataset;
namespace lmsg = spirula::i18n::msg::log;
namespace gmsg = spirula::i18n::msg::geometry;

using spirula::i18n::format;

namespace gui {

namespace {

const char* kTri[] = {"auto", "yes", "no"};

// Streamed, never stored: the files on disk come to 11 GB.
constexpr uint64_t kMarigoldBytes = 44844605868ull;
// Marigold's depth is anchored to MoGe-2's (app/GeometryModel.cpp).
constexpr const char* kAnchorModel = "moge2-vitb";

std::string trim_right(const std::string& s) {
    size_t n = s.size();
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    return s.substr(0, n);
}

}  // namespace

const std::vector<GeometryModel>& geometry_models() {
    static const std::vector<GeometryModel> kModels = {
        {"spirula-geometry-base", &dmsg::geom_model_spirula_b,
         &dmsg::geom_model_spirula_b_blurb, ssnet::kGeometryBaseFile.bytes},
        {"spirula-geometry-small", &dmsg::geom_model_spirula_s,
         &dmsg::geom_model_spirula_s_blurb, ssnet::kGeometrySmallFile.bytes},
        {"spirula-geometry-base-fast", &dmsg::geom_model_spirula_b_fast,
         &dmsg::geom_model_spirula_b_fast_blurb,
         ssnet::kGeometryBaseFile.bytes + ssnet::kGeometryBaseRefinerFile.bytes},
        {"spirula-geometry-small-fast", &dmsg::geom_model_spirula_s_fast,
         &dmsg::geom_model_spirula_s_fast_blurb,
         ssnet::kGeometrySmallFile.bytes + ssnet::kGeometrySmallRefinerFile.bytes},
        {"moge2-vits", &dmsg::geom_model_moge_s, &dmsg::geom_model_moge_s_blurb, 0},
        {"moge2-vitb", &dmsg::geom_model_moge_b, &dmsg::geom_model_moge_b_blurb, 0},
        {"moge2-vitl", &dmsg::geom_model_moge_l, &dmsg::geom_model_moge_l_blurb, 0},
        {"moge3-vitl", &dmsg::geom_model_moge3_l, &dmsg::geom_model_moge3_l_blurb, 0},
        {"metric3d-vit-small", &dmsg::geom_model_small, &dmsg::geom_model_small_blurb, 0},
        {"metric3d-vit-large", &dmsg::geom_model_large, &dmsg::geom_model_large_blurb, 0},
        {"metric3d-vit-giant2", &dmsg::geom_model_giant, &dmsg::geom_model_giant_blurb, 0},
        {"marigold-v2", &dmsg::geom_model_marigold, &dmsg::geom_model_marigold_blurb,
         kMarigoldBytes},
    };
    return kModels;
}

std::string known_geometry_model(const std::string& id) {
    for (const GeometryModel& m : geometry_models())
        if (id == m.id) return id;
    // A path stays, for the run to report when it is missing.
    std::string ext = fs::path(id).extension().string();
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    const bool path = id.find_first_of("/\\") != std::string::npos || ext == ".pt" ||
                      ext == ".pth" || ext == ".safetensors" || ext == ".onnx" || ext == ".sswp";
    return path ? id : geometry_models().front().id;
}

std::string geometry_file_missing(const std::string& id) {
    for (const GeometryModel& m : geometry_models())
        if (id == m.id) return {};
    std::error_code ec;
    return fs::is_regular_file(id, ec) ? std::string() : id;
}

void pick_geometry_model(GeometryJob& g, const std::string& id) {
    if (g.max_size == geometry_default_size(g.model)) g.max_size = geometry_default_size(id);
    g.model = id;
}

#ifdef SS_TOOL_GEOMETRY
namespace {

// Asked from draw code every frame, and Marigold's answer reads the file its
// installer keeps replacing, which Windows refuses while it is open. Two seconds.
app::GeometryInstall install_needs(const std::string& id) {
    static std::mutex mu;
    static std::map<std::string, std::pair<app::GeometryInstall, std::chrono::steady_clock::time_point>> seen;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lk(mu);
    auto it = seen.find(id);
    if (it != seen.end() && now - it->second.second < std::chrono::seconds(2)) return it->second.first;
    const app::GeometryInstall need = app::geometry_install_needs(id, true, true);
    seen[id] = {need, now};
    return need;
}

// A Spirula pack that is downloaded unless a file is chosen for it. Ids only:
// draw code asks every frame, and a path would be read each time.
const nn::FetchFile* pack_download(const std::string& id) {
    const nn::FetchFile* f = ssnet::download(id);
    return f && ssnet::is_task(id, ssnet::Task::Geometry) ? f : nullptr;
}

}  // namespace
#endif

std::string geometry_own_weights(const std::string& id) {
#ifdef SS_TOOL_GEOMETRY
    if (id == marigold::kModelId) return kAnchorModel;
    if (moge::is_model_id(id) || metric3d::is_model_id(id)) return id;
#else
    (void)id;
#endif
    return {};
}

std::string geometry_own_weights_missing(const std::string& id) {
    const std::string own = geometry_own_weights(id);
    return !own.empty() && app::own_weights_path(own).empty() ? own : std::string();
}

std::vector<PendingDownload> geometry_model_downloads(const std::string& id) {
    std::vector<PendingDownload> out;
#ifdef SS_TOOL_GEOMETRY
    // A fast id needs its full-size base pack as well as its refiner.
    for (const char* k : {id.c_str(), ssnet::base_id(id)})
        if (const nn::FetchFile* f = k ? pack_download(k) : nullptr;
            f && app::own_weights_path(k).empty() && !file_is_cached(nn::cached_path(*f), f->bytes))
            out.push_back(pending_download(*f));
    if (id == marigold::kModelId) {
        // Both maps: a run that later turns depth on should not stop for a second
        // install. The child checks the disk before anything streams.
        const app::GeometryInstall need = install_needs(id);
        if (need.needed()) {
            PendingDownload d;
            d.bytes = need.download;
            d.command = {app::exe_path(), "--lang", spirula::i18n::code(spirula::i18n::current()),
                         "geometry", "--install", id, "--depth"};
            out.push_back(d);
        }
    }
#else
    (void)id;
#endif
    return out;
}

std::vector<std::string> geometry_fetched_weights(const std::string& id) {
#ifdef SS_TOOL_GEOMETRY
    if (id == marigold::kModelId && install_needs(id).needed())
        return {marigold::kBaseRepo, marigold::kTaskRepo};
    if (pack_download(id) && !geometry_model_downloads(id).empty()) return {id};
#else
    (void)id;
#endif
    return {};
}

std::string geometry_downloaded_weights(const std::string& id) {
#ifdef SS_TOOL_GEOMETRY
    if (pack_download(id)) return id;
#else
    (void)id;
#endif
    return {};
}

bool geometry_model_cached(const std::string& id) {
#ifdef SS_TOOL_GEOMETRY
    if (geometry_own_weights(id).empty() && geometry_downloaded_weights(id).empty()) {
        std::error_code ec;
        return fs::is_regular_file(id, ec);   // a file the user pointed at
    }
    return geometry_own_weights_missing(id).empty() && geometry_model_downloads(id).empty();
#else
    (void)id;
    return false;
#endif
}

int geometry_default_size(const std::string& id) {
#ifdef SS_TOOL_GEOMETRY
    return app::default_geometry_size(id);
#else
    (void)id;
    return 1064;
#endif
}

std::string geometry_weights_revision(const std::string& id) {
#ifdef SS_TOOL_GEOMETRY
    const nn::FetchFile* published = pack_download(id);
    if (!published && !app::geometry_reads_distorted_frames(id)) return {};
    const std::string path = published ? app::own_weights_path(id) : id;
    if (path.empty()) return published->sha256;
    const std::string stamp = spirula::size_time_stamp(path);
    if (stamp.empty()) return published ? published->sha256 : std::string();
    thread_local std::string last_path, last_stamp, sha;
    if (last_path != path || last_stamp != stamp || sha.empty()) {
        sha = nn::weights_sha256(path);
        last_path = path;
        last_stamp = stamp;
    }
    return sha;
#else
    (void)id;
    return {};
#endif
}

GeometryDisk geometry_model_disk(const std::string& id) {
    GeometryDisk d;
#ifdef SS_TOOL_GEOMETRY
    const app::GeometryInstall need = install_needs(id);
    d.needed = need.needed();
    d.fits = need.fits();
    d.disk = need.disk;
    d.download = need.download - need.local;
    d.free = need.free;
    d.spare = need.spare;
    d.where = need.where;
#else
    (void)id;
#endif
    return d;
}

std::string geometry_availability() {
#ifndef SS_TOOL_GEOMETRY
    return lmsg::err_no_geometry_module.get();
#else
    if (app::exe_path().empty()) return lmsg::err_no_exe_path.get();
    return "";
#endif
}

bool run_geometry_step(const GeometryJob& job, const std::string& dataset,
                       const std::string& images, RunProgress& prog,
                       FilmReel* reel, const std::atomic<bool>& cancel,
                       std::string& error) {
    if (std::string why = geometry_availability(); !why.empty()) {
        error = why;
        return false;
    }
    if (!job.want_depth && !job.want_normal) return true;

    prog.enter(Stage::Geometry, lmsg::stage_geometry.get());
    auto log = [&](const std::string& s, bool detail) { prog.note(s, detail); };

    std::vector<std::string> argv = {
        app::exe_path(), "--lang", spirula::i18n::code(spirula::i18n::current()),
        "geometry", dataset,
        "--image-dir", images.empty() ? std::string("images") : images,
        "--model", job.model,
        "--max-size", std::to_string(job.max_size),
        "--num-tokens", std::to_string(job.num_tokens),
        "--normal-format", job.normal_jpg ? "jpg" : "png",
        "--jpeg-quality", std::to_string(job.jpeg_quality),
        "--depth-units", job.depth_mm ? "mm" : "relative",
        "--ray-depth", kTri[std::clamp(job.ray_depth, 0, 2)],
        "--split", kTri[std::clamp(job.split, 0, 2)],
        "--face-res", job.face_res == 1 ? "source" : "output",
    };
    if (job.want_depth) argv.push_back("--depth");
    if (!job.want_normal) argv.push_back("--no-normal");
    if (job.overwrite) argv.push_back("--overwrite");
    if (!job.worker_devices.empty())
        argv.insert(argv.end(), {"--worker-devices", job.worker_devices});
    // Carry the frozen UUID so an inherited environment cannot redirect the child.
    std::string device = job.device_uuid;
#ifdef SS_TOOL_GEOMETRY
    if (device.empty()) device = nn::configured_device_selector();
#endif
    if (!device.empty()) argv.insert(argv.end(), {"--device", device});
    if (!job.image_colors.empty())
        argv.insert(argv.end(), {"--image-colors", spirula::write_image_colors(job.image_colors)});
    if (!job.image_gamut.empty()) {
        argv.push_back("--image-gamut");
        argv.push_back(job.image_gamut);
    }
    if (job.image_is_linear.has_value())
        argv.push_back(*job.image_is_linear ? "--image-linear" : "--no-image-linear");
    if (!job.image_exposure.empty()) {
        argv.push_back("--image-exposure");
        argv.push_back(job.image_exposure);
    }

    std::string cmd;
    for (const std::string& a : argv) cmd += (cmd.empty() ? "$ " : " ") + a;
    log(cmd, true);

    // The normals are what a reconstruction usually wants and so what the run
    // is watched by; a depth-only run has only the other folder. A redo
    // rewrites maps already listed, so it shows only what it writes.
    const fs::path root(dataset);
    OutputWatch watch(reel, root / (job.want_normal ? "normals" : "depths"),
                      images, job.want_depth ? root / "depths" : fs::path(),
                      /*fresh_only=*/job.overwrite, /*atomic_outputs=*/true);
    const int rc = run_process(argv, "", [&](const std::string& raw) {
        const std::string line = trim_right(raw);
        if (line.empty()) return;
        std::vector<std::string> got;
        if (spirula::i18n::scan(gmsg::log_progress, line, got) && got.size() == 4) {
            prog.count(Stage::Geometry, std::atoll(got[0].c_str()),
                       std::atoll(got[1].c_str()));
            prog.detail(Stage::Geometry,
                        spirula::i18n::format(gmsg::progress_caption, {got[0], got[1], got[2]}));
            watch.poll();
            return;
        }
        // The dataset line and the per-camera warp lines are what a user who
        // is not debugging wants: how many images, and whether a wide lens was
        // split into faces.
        log(line, !spirula::i18n::scan(gmsg::log_dataset, line, got) &&
                      !spirula::i18n::scan(gmsg::log_done, line, got));
        watch.poll();
    }, cancel);
    watch.poll(/*flush=*/true);

    if (rc == kCancelled) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    if (rc == kSpawnFailed) {
        error = format(lmsg::err_spawn_geometry, {argv[0]});
        return false;
    }
    if (rc != 0) {
        error = lmsg::err_geometry_failed.get();
        return false;
    }
    prog.mark(Stage::Geometry, StageStatus::Done);
    return true;
}

}  // namespace gui
