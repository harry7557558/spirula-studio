#include "app/gui/LidarStep.h"

#include "app/LidarDataset.h"
#ifdef SS_TOOL_SFM
#include "app/BagLidar.h"
#include "app/TrackFile.h"
#endif
#include "data/DatasetOwnership.h"
#include "data/PointCloudFile.h"
#include "i18n/Message.h"
#include "i18n/catalog/Lidar.h"
#include "i18n/catalog/Log.h"
#ifdef SS_HAVE_SCAN_GPU
#include "nn/Device.h"
#endif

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
                           std::vector<PrepInput>& inputs, LidarPrep& out, std::string& error) {
    const fs::path root = fs::path(workspace) / "lidar";
    const fs::path anchors = root / "anchors.json";
    std::error_code ec;
    // Written afresh every run, so a scan taken off the list leaves nothing.
    fs::remove(anchors, ec);
    if (!job.enabled() || job.in_frame || !job.scan_photos) return true;
    try {
        const std::vector<std::string> subs = scan_photo_subdirs(job.clouds);
        for (size_t i = 0; i < job.clouds.size(); i++) {
            const std::string& c = job.clouds[i];
            if (std::find(job.followed.begin(), job.followed.end(), c) != job.followed.end()) continue;
            spirula::cloud::Reader r(c);
            if (!r.e57() || r.e57()->images().empty()) continue;
            const std::string& sub = subs[i];
            const app::lidar::ExtractedPhotos x = app::lidar::extract_e57_anchors(
                c, (root / "photos").string(), sub, anchors.string());
            const auto drawn = stencils.find(c);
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
    return true;
}

std::string scan_photo_dir(const std::vector<std::string>& clouds, size_t scan,
                           const std::string& workspace) {
    if (scan >= clouds.size() || workspace.empty()) return {};
    return (fs::path(workspace) / "lidar" / "photos" / scan_photo_subdirs(clouds)[scan]).string();
}

bool extract_scan_photos(const std::string& cloud, const std::string& into, std::string& dir,
                         std::string& error) {
    const fs::path anchors = fs::path(into) / "anchors.json";
    std::error_code ec;
    try {
        app::lidar::extract_e57_anchors(cloud, into, "photos", anchors.string());
    } catch (const std::exception& e) {
        error = e.what();
        fs::remove(anchors, ec);
        return false;
    }
    fs::remove(anchors, ec);
    dir = (fs::path(into) / "photos").string();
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
    const fs::path views = fs::path(image_dir) / kViewsDir;
    auto log = [&](const std::string& s) { prog.note(s, false); };
    const auto prepare_views = [&](bool rebuild) {
        return prepare_scan_views_output(views, workspace, rebuild, log, error);
    };
    if (!job.enabled() || job.in_frame) return prepare_views(false);
    try {
        // A bag's cloud is anchored by the bag's cameras, and is in no other's frame.
        std::vector<std::string> given;
        for (const std::string& c : job.clouds)
            if (std::find(job.followed.begin(), job.followed.end(), c) == job.followed.end()) given.push_back(c);
        if (given.empty()) return prepare_views(false);
        const bool shared = app::lidar::scans_share_frame(given);
        std::vector<std::string> clouds;
        for (const std::string& c : given)
            if (std::find(out.photographed.begin(), out.photographed.end(), c) ==
                out.photographed.end())
                clouds.push_back(c);
        if (clouds.empty() || (shared && out.photos > 0)) return prepare_views(false);
        if (!prepare_views(true)) return false;
        const fs::path anchors = fs::path(workspace) / "lidar" / "anchors.json";
        out.views = app::lidar::render_anchor_views(clouds, !shared, image_dir, kViewsDir,
                                                    anchors.string(), log, &cancel);
        dataset_ownership::add_rebuilt(image_dir, views,
                                       {clouds.begin(), clouds.end()});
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

bool follow_scan_bags(const LidarJob& job, RunProgress& prog, const std::atomic<bool>& cancel,
                      std::string& error, app::TrackLiveSet* tracks) {
#ifndef SS_TOOL_SFM
    (void)prog; (void)cancel; (void)tracks;
    if (job.bags.empty()) return true;
    error = ldmsg::slam_not_built.get();
    return false;
#else
    int order = 0;
    for (const ScanBag& b : job.bags) {
        prog.enter(Stage::Frames, format(ldmsg::stage_follow, {fs::path(b.bag).filename().string()}));
        app::BagLidarOptions bo;
        if (b.lidar != "auto") bo.lidar_topic = b.lidar;
        if (b.imu != "auto") bo.imu_topic = b.imu;
        bo.begin_s = b.from;
        bo.end_s = b.to;
        app::BagLidarSinks sinks;
        sinks.log = [&](const std::string& line) { prog.note(line, false); };
        sinks.cancel = &cancel;
        sinks.progress = [&](int pass, double done) {
            prog.fraction(Stage::Frames, (float)done);
            prog.detail(Stage::Frames, format(pass == 0   ? ldmsg::slam_progress_follow
                                              : pass == 1 ? ldmsg::slam_progress_cloud
                                                          : ldmsg::slam_progress_start,
                                              {(long long)std::llround(done * 100.0)}));
        };
        std::shared_ptr<app::TrackLiveSet::Pass> pass;
        if (tracks) {
            pass = tracks->begin(fs::path(b.bag).filename().string(), 1000 + order++, app::lidar_view_path(b.cloud));
            sinks.live = &pass->live;
        }
        std::string cloud;
        bool reused = false;
        if (!app::follow_bag_cloud(b.bag, fs::path(b.cloud).parent_path().string(), bo, sinks, false, cloud,
                                   reused, error)) {
            if (cancel.load()) error = lmsg::err_cancelled.get();
            return false;
        }
        prog.note(format(reused ? ldmsg::slam_reused : ldmsg::slam_wrote, {cloud}), false);
        // A cloud kept was not followed: its pass is as the earlier run left it.
        std::string unread;
        if (reused && pass) app::read_track_live(pass->file, {}, pass->live, unread);
    }
    return true;
#endif
}

bool merge_scan_clouds(const LidarJob& job, const std::string& workspace, RunProgress& prog,
                       const std::atomic<bool>& cancel, std::string& cloud, int& placed, std::string& error) {
    if (job.clouds.size() == 1) {
        cloud = job.clouds[0];
        placed = 1;
        return true;
    }
    prog.enter(Stage::Align, ldmsg::stage_merge.get());
    app::lidar::MergeOptions opt;
    opt.clouds = job.clouds;
    opt.out = (fs::path(workspace) / app::lidar::kMergedCloud).string();
    opt.overwrite = job.overwrite;
    app::lidar::MergeResult r;
    try {
        r = app::lidar::merge_scans(opt, [&](const std::string& line) { prog.note(line, false); },
                                    [&](double f) { prog.fraction(Stage::Align, (float)f); }, &cancel);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    if (r.cancelled || cancel.load()) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    prog.mark(Stage::Align, StageStatus::Done);
    cloud = opt.out;
    placed = r.placed;
    return true;
}

bool run_lidar_step(const LidarJob& job, const std::string& dataset,
                    const std::string& image_dir, RunProgress& prog, FilmReel* reel,
                    app::AlignLive* live, const std::atomic<bool>& cancel, std::string& error) {
    prog.enter(Stage::Align, ldmsg::stage_align.get());
    // In process, not as `spirula lidar`: a command line naming every scan
    // passes Windows' 32,767-character limit at a few hundred scans.
    app::lidar::DatasetOptions opt;
    opt.dataset = dataset;
    if (!image_dir.empty()) opt.image_dir = image_dir;
    if (!job.mask_dir.empty()) opt.mask_dir = job.mask_dir;
    opt.clouds = job.clouds;
    opt.bag_settings = job.bag_settings;
    if (job.in_frame) opt.mode = app::lidar::AlignMode::Keep;
    opt.flip_masks = job.flip_masks;
    opt.scanner_poses_only = job.scanner_poses_only;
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
    // Each part has a bar of its own: a new label starts the step's clock over.
    int part = -1;
    auto progress = [&](app::lidar::DatasetPhase phase, double f) {
        if ((int)phase != part) {
            part = (int)phase;
            if (phase == app::lidar::DatasetPhase::Reading) prog.enter(Stage::Align, ldmsg::stage_reading.get());
            if (phase == app::lidar::DatasetPhase::Placing) prog.enter(Stage::Align, ldmsg::stage_placing.get());
            if (phase == app::lidar::DatasetPhase::Maps) prog.enter(Stage::Align, ldmsg::stage_maps.get());
        }
        if (phase != app::lidar::DatasetPhase::Maps) prog.fraction(Stage::Align, (float)f);
    };
    app::lidar::DatasetResult r;
    bool threw = false;
#ifdef SS_HAVE_SCAN_GPU
    // The maps' device, handed back as DatasetPrep::run does its own.
    struct ReleaseDevice {
        ~ReleaseDevice() { nn::shutdown(); }
    } release_device;
#endif
    try {
        r = app::lidar::write_lidar_dataset(opt, log, &cancel, progress, live);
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
