#include "app/gui/LidarStep.h"

#include "app/CaptureTrajectory.h"
#include "app/FrameMask.h"
#include "app/LidarDataset.h"
#include "data/PointCloudFile.h"
#include "data/XbinReader.h"
#include "i18n/Message.h"
#include "i18n/catalog/Lidar.h"
#include "i18n/catalog/Log.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <stdexcept>

namespace fs = std::filesystem;
namespace lmsg = spirula::i18n::msg::log;
namespace ldmsg = spirula::i18n::msg::lidar;
using spirula::i18n::format;

namespace gui {
namespace {

constexpr const char* kScanPrefix = "scan_";
constexpr const char* kViewsDir = "scan_views";
// The rendered views' lens: 1024 px square, 90 degrees across.
constexpr const char* kViewsFocal = "512";

std::string folder_name(const std::string& cloud) {
    std::string s = kScanPrefix;
    for (char c : fs::path(cloud).stem().string())
        s += (std::isalnum((unsigned char)c) || c == '-') ? c : '_';
    return s;
}

// The dataset's copies of a capture's frames follow what `photos`/`sub` now
// holds: a run at a higher rate, or with another camera, left frames there
// that the frames step does not remove and the reconstruction would read.
void prune_capture_copies(const fs::path& workspace, const fs::path& photos,
                          const std::string& sub) {
    for (const char* tree : {"images", "masks", "depths", "normals"}) {
        std::error_code ec;
        std::vector<fs::path> cams;
        for (fs::directory_iterator it(workspace / tree / sub, ec), end; !ec && it != end;
             it.increment(ec))
            if (it->is_directory(ec)) cams.push_back(it->path());
        for (const fs::path& cam : cams) {
            // A folder that could not be read is no answer: nothing goes on its say.
            const fs::path source = photos / sub / cam.filename();
            const bool there = fs::exists(source, ec);
            if (ec) continue;
            if (!there) {
                fs::remove_all(cam, ec);
                continue;
            }
            std::set<std::string> kept;
            for (fs::directory_iterator it(source, ec), end; !ec && it != end; it.increment(ec))
                kept.insert(it->path().stem().string());
            if (ec || kept.empty()) continue;
            std::vector<fs::path> gone;
            for (fs::directory_iterator it(cam, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_regular_file(ec) && !kept.count(it->path().stem().string()))
                    gone.push_back(it->path());
            for (const fs::path& f : gone) fs::remove(f, ec);
        }
    }
}

std::vector<app::lidar::XbinCameraPick> xbin_cameras_of(const LidarJob& job,
                                                        const std::string& cloud) {
    const auto it = job.xbin_cameras.find(cloud);
    return it == job.xbin_cameras.end() ? std::vector<app::lidar::XbinCameraPick>{} : it->second;
}

}  // namespace

std::vector<std::string> scan_photo_subdirs(const std::vector<std::string>& clouds) {
    std::vector<std::string> out;
    std::set<std::string> used;
    for (const std::string& c : clouds) {
        std::string sub = folder_name(c);
        for (int k = 2; used.count(sub); k++) sub = folder_name(c) + "_" + std::to_string(k);
        used.insert(sub);
        out.push_back(sub);
    }
    return out;
}

bool add_scan_photo_inputs(const LidarJob& job, const std::string& workspace,
                           const std::map<std::string, app::FrameStencil>& stencils,
                           std::vector<PrepInput>& inputs, LidarPrep& out, RunProgress& prog,
                           const std::atomic<bool>& cancel, std::string& error) {
    const fs::path root = fs::path(workspace) / "lidar";
    const fs::path anchors = root / "anchors.json";
    std::error_code ec;
    // Written afresh every run, so a scan taken off the list leaves nothing.
    fs::remove(anchors, ec);
    if (!job.enabled() || job.in_frame) return true;
    try {
        const std::vector<std::string> subs = scan_photo_subdirs(job.clouds);
        for (size_t i = 0; i < job.clouds.size(); i++) {
            const std::string& c = job.clouds[i];
            if (spirula::xbin::is_xbin_path(c)) {
                prog.enter(Stage::ScanPhotos, format(ldmsg::trajectory_making, {c}));
                if (!app::lidar::ensure_trajectory(
                        c, root.string(), [&](const std::string& l) { prog.note(l, false); },
                        [&](double f) { prog.count(Stage::ScanPhotos, (int64_t)(1000 * f), 1000); }, &cancel))
                    return false;
            }
            if (!job.takes_photos(c)) continue;
            const std::string& sub = subs[i];
            const auto drawn = stencils.find(c);
            if (spirula::xbin::is_xbin_path(c)) {
                prog.enter(Stage::ScanPhotos, format(ldmsg::scan_photos_taking, {c}));
                const std::vector<app::lidar::XbinCameraFolder> folders =
                    app::lidar::extract_xbin_anchors(
                        c, (root / "photos").string(), sub, anchors.string(),
                        xbin_cameras_of(job, c), job.xbin_place_only.count(c) > 0,
                        job.decoder, &cancel,
                        [&](const std::string& camera, int64_t done, int64_t total) {
                            prog.count(Stage::ScanPhotos, done, total);
                            prog.detail(Stage::ScanPhotos, camera + "   " + std::to_string(done) +
                                                               " / " + std::to_string(total));
                        });
                if (cancel.load()) return false;
                prune_capture_copies(workspace, root / "photos", sub);
                for (const app::lidar::XbinCameraFolder& f : folders) {
                    PrepInput in;
                    in.path = (root / "photos" / f.rel).string();
                    in.subdir = f.rel;
                    in.camera_model = f.fisheye ? "opencv-fisheye" : "opencv";
                    in.focal_factor = (float)f.focal_factor;
                    in.lens_params = f.params;
                    in.lens_width = f.width;
                    in.sequential = true;
                    in.scan = c;
                    if (drawn != stencils.end())
                        static_cast<app::CameraStencil&>(in.stencil) =
                            drawn->second.for_camera(fs::path(f.rel).filename().string());
                    inputs.push_back(in);
                    out.photos += f.frames;
                }
                if (!folders.empty()) out.photographed.push_back(c);
                continue;
            }
            spirula::cloud::Reader r(c);
            if (!r.e57() || r.e57()->images().empty()) continue;
            prog.enter(Stage::ScanPhotos, format(ldmsg::scan_photos_taking, {c}));
            const app::lidar::ExtractedPhotos x = app::lidar::extract_e57_anchors(
                c, (root / "photos").string(), sub, anchors.string());
            auto add = [&](const std::string& rel, bool pinhole) {
                PrepInput in;
                in.path = (root / "photos" / rel).string();
                in.subdir = rel;
                in.camera_model = pinhole ? "pinhole" : "equirectangular";
                in.focal_factor = pinhole ? (float)x.focal_factor : 0.0f;
                // A walk's panoramas are taken in order; a tripod's faces are not.
                in.sequential = !pinhole;
                in.scan = c;
                // Faces and panoramas, when a scan has both, are its two
                // camera folders, each with its own areas.
                if (drawn != stencils.end() && !x.split) {
                    in.stencil = drawn->second;
                } else if (drawn != stencils.end()) {
                    static_cast<app::CameraStencil&>(in.stencil) =
                        drawn->second.for_camera(pinhole ? "pinhole" : "panorama");
                }
                inputs.push_back(in);
            };
            if (x.pinhole) add(x.split ? sub + "/pinhole" : sub, true);
            if (x.panorama) add(x.split ? sub + "/panorama" : sub, false);
            out.photos += x.pinhole + x.panorama;
            if (x.pinhole + x.panorama > 0) out.photographed.push_back(c);
        }
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    if (prog.stage(Stage::ScanPhotos).status == StageStatus::Running)
        prog.mark(Stage::ScanPhotos, StageStatus::Done);
    return true;
}

bool extract_scan_photos(const LidarJob& job, size_t scan, const std::string& workspace,
                         const std::string& scratch, const std::string& camera,
                         const std::atomic<bool>& cancel, std::string& dir, std::string& error) {
    const std::vector<std::string>& clouds = job.clouds;
    if (scan >= clouds.size()) return false;
    const std::string sub = scan_photo_subdirs(clouds)[scan];
    if (spirula::xbin::is_xbin_path(clouds[scan])) {
        if (scratch.empty() || camera.empty()) return false;
        // A folder of its own holding only <camera>/, so the panel's slider and
        // border fit are all that camera's, and the others stay decoded beside it.
        const fs::path root = fs::path(scratch) / sub / camera;
        try {
            // As many as the border fit reads; the panel offers fewer.
            app::lidar::extract_xbin_samples(clouds[scan], root.string(),
                                             xbin_cameras_of(job, clouds[scan]), camera,
                                             app::BorderDetectOptions{}.samples, job.decoder,
                                             &cancel);
        } catch (const std::exception& e) {
            error = e.what();
            return false;
        }
        if (cancel.load()) return false;
        dir = root.string();
        return true;
    }
    if (workspace.empty()) return false;
    const fs::path photos = fs::path(workspace) / "lidar" / "photos";
    const fs::path anchors = fs::path(workspace) / "lidar" / ("preview-" + sub + ".json");
    std::error_code ec;
    try {
        app::lidar::extract_e57_anchors(clouds[scan], photos.string(), sub, anchors.string());
    } catch (const std::exception& e) {
        error = e.what();
        fs::remove(anchors, ec);
        return false;
    }
    fs::remove(anchors, ec);
    dir = (photos / sub).string();
    return true;
}

bool render_scan_views(const LidarJob& job, const std::string& workspace,
                       const std::string& image_dir, RunProgress& prog,
                       const std::atomic<bool>& cancel, LidarPrep& out, std::string& error) {
    std::error_code ec;
    const fs::path rel = fs::weakly_canonical(image_dir, ec)
                             .lexically_relative(fs::weakly_canonical(workspace, ec));
    if (rel.empty() || *rel.begin() == "..") return true;
    // Views of an earlier run would otherwise be reconstructed as photographs.
    fs::remove_all(fs::path(image_dir) / kViewsDir, ec);
    if (!job.enabled() || job.in_frame) return true;
    auto log = [&](const std::string& s) { prog.note(s, false); };
    try {
        const bool shared = app::lidar::scans_share_frame(job.clouds);
        std::vector<std::string> clouds;
        for (const std::string& c : job.clouds)
            if (std::find(out.photographed.begin(), out.photographed.end(), c) ==
                out.photographed.end())
                clouds.push_back(c);
        if (clouds.empty() || (shared && out.photos > 0)) return true;
        const fs::path anchors = fs::path(workspace) / "lidar" / "anchors.json";
        out.views = app::lidar::render_anchor_views(clouds, !shared, image_dir, kViewsDir,
                                                    anchors.string(), log, &cancel);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    if (cancel.load()) return false;
    log(format(ldmsg::rendered_views, {(long long)out.views}));
    if (out.views > 0)
        out.sfm_args.insert(out.sfm_args.end(),
                            {"--camera-model", std::string(kViewsDir) + "=pinhole",
                             "--focal", std::string(kViewsDir) + "=" + kViewsFocal});
    return true;
}

bool run_lidar_step(const LidarJob& job, const std::string& dataset,
                    const std::string& image_dir, RunProgress& prog, FilmReel* reel,
                    const std::atomic<bool>& cancel, std::string& error) {
    prog.enter(Stage::Align, ldmsg::stage_align.get());
    // In process, not as `spirula lidar`: a command line naming every scan
    // passes Windows' 32,767-character limit at a few hundred scans.
    app::lidar::DatasetOptions opt;
    opt.dataset = dataset;
    if (!image_dir.empty()) opt.image_dir = image_dir;
    if (!job.mask_dir.empty()) opt.mask_dir = job.mask_dir;
    opt.clouds = job.clouds;
    if (job.in_frame) opt.mode = app::lidar::AlignMode::Keep;
    opt.flip_masks = job.flip_masks;
    opt.scanner_poses_only = job.scanner_poses_only;
    opt.refine_capture = job.refine_capture;
    opt.overwrite = job.overwrite;

    const fs::path root(dataset);
    OutputWatch watch(reel, root / "normals", image_dir, root / "depths", /*fresh_only=*/true);
    auto log = [&](const std::string& line) {
        std::vector<std::string> got;
        if (spirula::i18n::scan(ldmsg::progress_maps, line, got) && got.size() >= 2) {
            prog.count(Stage::Align, std::atoll(got[0].c_str()), std::atoll(got[1].c_str()));
            prog.detail(Stage::Align, line);
        } else {
            prog.note(line, false);
        }
        watch.poll();
    };
    app::lidar::DatasetResult r;
    bool threw = false;
    try {
        r = app::lidar::write_lidar_dataset(opt, log, &cancel);
    } catch (const std::exception& e) {
        error = e.what();
        threw = true;
    }
    watch.poll(/*flush=*/true);
    if (threw) return false;
    if (r.cancelled || cancel.load()) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    prog.mark(Stage::Align, StageStatus::Done);
    return true;
}

}  // namespace gui
