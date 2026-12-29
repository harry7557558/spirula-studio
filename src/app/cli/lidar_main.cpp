// spirula lidar -- a reconstruction aligned with a laser scan and given its
// geometry (app/LidarDataset.h). The dataset screen's Align step calls the same
// write_lidar_dataset in process (app/gui/LidarStep.cpp).

#include "app/LidarDataset.h"
#include "app/Tools.h"
#include "app/cli/UsageError.h"
#include "data/PointCloudFile.h"
#include "data/rosbag/BagScan.h"
#include "i18n/Message.h"
#include "i18n/catalog/Data.h"
#include "i18n/catalog/Lidar.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <system_error>

#ifdef SS_TOOL_SFM
#include "app/BagLidar.h"
#endif

namespace {

namespace L = spirula::i18n::msg::lidar;
using spirula::i18n::format;

void help_row(const char* flags, const std::string& text, int col = 22) {
    std::string left = std::string("    ") + flags;
    if (spirula::i18n::display_width(left) >= col + 4) {
        std::fprintf(stderr, "%s\n", left.c_str());
        left.clear();
    }
    left = spirula::i18n::pad_to(left, col + 4);
    for (const std::string& line : spirula::i18n::wrap(text, 86 - col - 4)) {
        std::fprintf(stderr, "%s%s\n", left.c_str(), line.c_str());
        left.assign((size_t)col + 4, ' ');
    }
}

void usage() {
    const std::string prog = app::program_name();
    const app::lidar::DatasetOptions defaults;
    std::fprintf(stderr, "%s -- %s\n\n", prog.c_str(), L::tagline.get());
    std::fprintf(stderr, "    %s <dataset folder> --cloud <scan> [options]\n", prog.c_str());
    std::fprintf(stderr, "    %s --extract <scan.e57> <dataset folder> [<subfolder>]\n",
                 prog.c_str());
    std::fprintf(stderr, "    %s --info <scan>\n\n", prog.c_str());
    for (const std::string& l : spirula::i18n::wrap(L::usage_about.get(), 80))
        std::fprintf(stderr, "    %s\n", l.c_str());
    std::fprintf(stderr, "\n");
    for (const std::string& l : spirula::i18n::wrap(L::usage_extract.get(), 80))
        std::fprintf(stderr, "    %s\n", l.c_str());
    std::fprintf(stderr, "\n%s\n", L::head_options.get());
    help_row("--cloud <file>", L::opt_cloud.get());
    help_row("--mode <m>", L::opt_mode.get());
    help_row("--points <n>|all", format(L::opt_points, {(long long)defaults.seed_points}));
    help_row("--track-cap <n>", format(L::opt_track_cap, {(long long)defaults.track_cap}));
    help_row("--no-depth", L::opt_no_depth.get());
    help_row("--no-gap-points", L::opt_no_gaps.get());
    help_row("--anchors <file>", L::opt_anchors.get());
    help_row("--image-dir <dir>", L::opt_image_dir.get());
    help_row("--mask-dir <dir>", L::opt_mask_dir.get());
    help_row("--scan-frames <auto|shared|separate>", L::opt_scan_frames.get());
    help_row("--flip-masks", L::opt_flip_masks.get());
    help_row("--overwrite", L::opt_overwrite.get());
    help_row("--scanner-poses", L::opt_scanner_poses.get());
    help_row("--render-anchors", L::opt_render.get());
    help_row("--info <file>", L::opt_info.get());
#ifdef SS_TOOL_SFM
    help_row("--cloud <bag>", L::opt_slam.get());
    help_row("--lidar-topic <name>", L::opt_lidar_topic.get());
    help_row("--imu-topic <name>|none", L::opt_imu_topic.get());
    help_row("--from <s>, --to <s>", L::opt_span.get());
#endif
}

void say(const std::string& line) {
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

#ifdef SS_TOOL_SFM
// A bag's LiDAR followed into <dataset>/lidar/<bag's name>.ply; "" on failure.
std::string follow_bag(const std::string& path, const std::string& dataset,
                       const app::BagLidarOptions& bo, bool overwrite) {
    app::BagLidarSinks sinks;
    sinks.log = say;
    int said[3] = {-1, -1, -1};
    sinks.progress = [&](int pass, double done) {
        const int tenth = (int)(done * 10.0);
        if (tenth <= said[pass]) return;
        said[pass] = tenth;
        say(format(pass == 0 ? L::slam_progress_follow
                             : pass == 1 ? L::slam_progress_cloud : L::slam_progress_start,
                   {(long long)tenth * 10}));
    };
    std::string cloud, error;
    bool reused = false;
    const std::string dir = (std::filesystem::path(dataset) / "lidar").string();
    if (!app::follow_bag_cloud(path, dir, bo, sinks, overwrite, cloud, reused, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return "";
    }
    say(format(reused ? L::slam_reused : L::slam_wrote, {cloud}));
    return cloud;
}
#endif

int info(const std::string& path) {
    spirula::cloud::Reader r(path);
    static const char* kFormat[] = {"E57", "LAS", "PLY"};
    say(format(L::info_cloud, {path, kFormat[(int)r.info().format], (long long)r.info().points,
                               r.info().has_color ? L::word_yes.get() : L::word_no.get(),
                               (long long)r.info().stations.size()}));
    return 0;
}

}  // namespace

int spirula_lidar_main(int argc, char** argv) {
    app::set_program_name(argc > 0 ? argv[0] : nullptr, "spirula lidar");
    app::lidar::DatasetOptions opt;
#ifdef SS_TOOL_SFM
    app::BagLidarOptions bag;
#endif
    const char* error_word = spirula::i18n::msg::data::word_error.get();
    auto bad = [&](const std::string& flag, const std::string& v) {
        std::fprintf(stderr, "%s\n", format(L::err_bad_value, {flag, v}).c_str());
        return 2;
    };
    try {
        for (int i = 1; i < argc; ++i) {
            const std::string a = argv[i];
            const bool has_value = i + 1 < argc;
            if (a == "--help" || a == "-h") { usage(); return 0; }
            const auto is_option = [](const std::string& v) { return !v.empty() && v[0] == '-'; };
            if (a == "--info" && has_value) {
                if (i + 2 < argc) return app::unexpected_argument(argv[i + 2]);
                return info(argv[i + 1]);
            }
            if (a == "--extract" && i + 2 < argc) {
                for (int k = i + 1; k < argc; k++) {
                    if (is_option(argv[k])) return app::usage_error(format(L::err_unknown_option, {argv[k]}));
                    if (k > i + 3) return app::unexpected_argument(argv[k]);
                }
                const std::string ds = argv[i + 2];
                const std::string sub = i + 3 < argc
                    ? argv[i + 3] : std::filesystem::path(argv[i + 1]).stem().string();
                const app::lidar::ExtractedPhotos x = app::lidar::extract_e57_anchors(
                    argv[i + 1], (std::filesystem::path(ds) / "images").string(), sub,
                    (std::filesystem::path(ds) / "lidar" / "anchors.json").string());
                say(format(L::extracted, {(long long)(x.pinhole + x.panorama), (long long)x.pinhole,
                                          (long long)x.panorama}));
                return 0;
            }
            if (a == "--render-anchors" && i + 2 < argc) {
                std::vector<std::string> clouds;
                std::string ds;
                for (int k = i + 1; k < argc; k++) {
                    const std::string v = argv[k];
                    if (is_option(v)) return app::usage_error(format(L::err_unknown_option, {v}));
                    if (spirula::cloud::is_cloud_path(v)) clouds.push_back(v);
                    else if (ds.empty()) ds = v;
                    else return app::unexpected_argument(v);
                }
                const int64_t n = app::lidar::render_anchor_views(
                    clouds, !app::lidar::scans_share_frame(clouds),
                    (std::filesystem::path(ds) / "images").string(), "scan_views",
                    (std::filesystem::path(ds) / "lidar" / "anchors.json").string(), say);
                say(format(L::rendered_views, {(long long)n}));
                return n > 0 ? 0 : 1;
            }
            if (a == "--cloud" && has_value) opt.clouds.push_back(argv[++i]);
            else if (a == "--anchors" && has_value) opt.anchors = argv[++i];
            else if (a == "--image-dir" && has_value) opt.image_dir = argv[++i];
            else if (a == "--mask-dir" && has_value) opt.mask_dir = argv[++i];
            else if (a == "--scan-frames" && has_value) {
                const std::string v = argv[++i];
                if (v == "auto") opt.frames = app::lidar::ScanFrameMode::Auto;
                else if (v == "shared") opt.frames = app::lidar::ScanFrameMode::Shared;
                else if (v == "separate") opt.frames = app::lidar::ScanFrameMode::Separate;
                else return bad(a, v);
            }
#ifdef SS_TOOL_SFM
            else if (a == "--lidar-topic" && has_value) bag.lidar_topic = argv[++i];
            else if (a == "--imu-topic" && has_value) bag.imu_topic = argv[++i];
            else if (a == "--from" && has_value) bag.begin_s = std::atof(argv[++i]);
            else if (a == "--to" && has_value) bag.end_s = std::atof(argv[++i]);
#endif
            else if (a == "--no-depth") opt.depth_maps = false;
            else if (a == "--no-gap-points") opt.sfm_points_in_gaps = false;
            else if (a == "--flip-masks") opt.flip_masks = true;
            else if (a == "--overwrite") opt.overwrite = true;
            else if (a == "--scanner-poses") opt.scanner_poses_only = true;
            else if (a == "--mode" && has_value) {
                const std::string v = argv[++i];
                if (v == "auto") opt.mode = app::lidar::AlignMode::Auto;
                else if (v == "anchors") opt.mode = app::lidar::AlignMode::Anchors;
                else if (v == "keep") opt.mode = app::lidar::AlignMode::Keep;
                else if (v == "refine") opt.mode = app::lidar::AlignMode::Refine;
                else return bad(a, v);
            } else if (a == "--points" && has_value) {
                const char* v = argv[++i];
                if (std::strcmp(v, "all") == 0) { opt.all_points = true; continue; }
                char* end = nullptr;
                const long long n = std::strtoll(v, &end, 10);
                if (end == v || *end != '\0' || n < 0) return bad(a, v);
                opt.seed_points = n;
            } else if (a == "--track-cap" && has_value) {
                const char* v = argv[++i];
                char* end = nullptr;
                const long n = std::strtol(v, &end, 10);
                if (end == v || *end != '\0' || n < 1 || n > 64) return bad(a, v);
                opt.track_cap = (int)n;
            } else if (is_option(a)) {
                // One of these gets here only for want of its value.
                for (const char* f : {"--cloud", "--anchors", "--image-dir", "--mask-dir", "--scan-frames",
                                      "--mode", "--points", "--track-cap", "--info", "--extract",
                                      "--render-anchors", "--lidar-topic", "--imu-topic", "--from", "--to"})
                    if (a == f) return app::missing_value(a);
                return app::usage_error(format(L::err_unknown_option, {a}));
            } else if (spirula::cloud::is_cloud_path(a) || spirula::cloud::is_laz_path(a) ||
                       spirula::rosbag::Bag::probe(a)) {
                opt.clouds.push_back(a);
            } else if (opt.dataset.empty()) {
                opt.dataset = a;
            } else {
                return app::unexpected_argument(a);
            }
        }
        // No cloud named: the ones a bag's LiDAR left in the dataset.
        if (!opt.dataset.empty() && opt.clouds.empty()) {
            std::error_code ec;
            const std::filesystem::path dir = std::filesystem::path(opt.dataset) / "lidar";
            for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                std::filesystem::path poses = it->path();
                poses.replace_extension(".poses.txt");
                if (it->path().extension() == ".ply" && std::filesystem::exists(poses, ec))
                    opt.clouds.push_back(it->path().string());
            }
            std::sort(opt.clouds.begin(), opt.clouds.end());
        }
        if (opt.dataset.empty() || opt.clouds.empty()) {
            std::fprintf(stderr, "%s\n", format(L::err_no_input, {app::program_name()}).c_str());
            return 2;
        }
        // A bag among the clouds is followed first and stands as its cloud.
        bool followed_bag = false;
        for (std::string& c : opt.clouds) {
            if (spirula::cloud::is_cloud_path(c) || !spirula::rosbag::Bag::probe(c)) {
                if (!std::filesystem::exists(c)) {
                    const auto missing = std::make_error_code(std::errc::no_such_file_or_directory);
                    std::fprintf(stderr, "%s\n", format(L::scan_unreadable, {c, missing.message()}).c_str());
                    return 1;
                }
                continue;
            }
#ifdef SS_TOOL_SFM
            c = follow_bag(c, opt.dataset, bag, opt.overwrite);
            if (c.empty()) return 1;
            followed_bag = true;
#else
            std::fprintf(stderr, "%s\n", L::slam_not_built.get());
            return 1;
#endif
        }
        std::error_code ec;
        const bool has_sparse = std::filesystem::exists(std::filesystem::path(opt.dataset) / "sparse", ec);
        if (followed_bag && opt.clouds.size() == 1 && !has_sparse) return 0;
        if (!has_sparse && opt.clouds.size() > 1) {
            // Scans and no reconstruction: they are put together as one cloud.
            app::lidar::MergeOptions mo;
            mo.clouds = opt.clouds;
            mo.out = (std::filesystem::path(opt.dataset) / app::lidar::kMergedCloud).string();
            mo.frames = opt.frames;
            mo.overwrite = opt.overwrite;
            return app::lidar::merge_scans(mo, say).cancelled ? 1 : 0;
        }
        const app::lidar::DatasetResult r = app::lidar::write_lidar_dataset(opt, say);
        if (r.cancelled) return 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s %s\n", error_word, e.what());
        return 1;
    }
    return 0;
}
