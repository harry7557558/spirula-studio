// `spirula-sam extract` -- the sharpest frames of a video, optionally masked.
//
// Decode is Vulkan Video where the build and device have it and ffmpeg where
// they do not (app/FrameDecode.h). Selection is extract_frames.py's -- a
// window of `keep` frames, one written every `skip` -- so every decoder names
// the same source frames alike.
//
//   spirula-sam extract clip.mp4 --skip 10
//   spirula-sam extract clip.mp4 --skip 10 --model sam3-f16.ggml --text "person; car"

#include "app/FfmpegVideo.h"
#include "app/FrameExtract.h"
#include "app/FrameMask.h"
#include "app/FrameMaskSvg.h"
#include "app/Pano360Probe.h"
#include "app/SphereLenses.h"
#include "app/LogLuts.h"
#include "app/Tools.h"
#include "data/rosbag/RosBag.h"
#include "i18n/catalog/Cli.h"
#include "i18n/catalog/Data.h"
#include "i18n/catalog/SamHelp.h"
#include "nn/core/Log.h"
#include "birefnet/BiRefNet.h"
#include "sam/Masking.h"
#include "sam/Sam.h"
#ifdef SS_TOOL_SFM
#include "app/FrameTrack.h"
#include "core/Env.h"
#include "sfm/core/Camera.h"
#include "sfm/core/Telemetry.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>

namespace fs = std::filesystem;

namespace {

void set_env(const char* key, const char* value) {
#ifdef _WIN32
    _putenv_s(key, value);
#else
    setenv(key, value, 1);
#endif
}

#ifdef SS_TOOL_SFM
// SS_SLAM_SCAN=DIR: follow the camera, write DIR/track.ply, DIR/track.txt (one
// line a frame), DIR/scan.track and DIR/plan.txt (the frames 0.8 keeps), and
// stop. For looking at the tracker alone.
int scan_only(const app::FrameExtractJob& job, const app::FrameExtractSinks& sinks,
              const std::string& dir) {
    app::TrackScan scan;
    std::string error;
    if (!app::scan_track(job, sinks, scan, error)) {
        std::fprintf(stderr, "track: %s\n", error.c_str());
        return 1;
    }
    std::error_code ec;
    fs::create_directories(dir, ec);
    const sfm::slam::Trajectory& tr = scan.trajectory;
    sfm::slam::writeTrajectoryPly((fs::path(dir) / "track.ply").string(), tr, scan.points);
    sfm::slam::writeTrajectory((fs::path(dir) / "scan.track").string(), tr);
    if (FILE* f = std::fopen((fs::path(dir) / "track.txt").string().c_str(), "w")) {
        for (const sfm::slam::TrackedFrame& fr : tr.frames)
            std::fprintf(f, "%lld %.4f %d %d %d %.6f %.6f %.6f %.4f %d %.4f %.5f %.5f %.5f %.5f "
                            "%.5f %.5f %.5f %.5f %.5f %.4f %.3f\n",
                         (long long)fr.index, fr.t, fr.chunk, (int)fr.status, fr.keyframe ? 1 : 0,
                         fr.c.x, fr.c.y, fr.c.z, fr.depth, fr.tracked, fr.path, fr.R[0], fr.R[1],
                         fr.R[2], fr.R[3], fr.R[4], fr.R[5], fr.R[6], fr.R[7], fr.R[8], fr.near_depth,
                         fr.flow);
        std::fclose(f);
    }
    const sfm::slam::TrackerStats& st = scan.stats;
    std::fprintf(stderr,
                 "track: %lld frames (every %d of %.2f fps), %d lens(es)%s%s, %.1f s\n"
                 "track: %lld posed, %lld bridged, %lld keyframes, %zu chunk(s)\n"
                 "track: per frame %.2f ms tracking, %.2f ms pose, %.2f ms keyframes (%.2f ms "
                 "bundle)\n",
                 (long long)st.frames, scan.stride, scan.fps, scan.lenses,
                 scan.calibrated ? ", factory lens" : ", guessed lens",
                 tr.imu_calibrated ? ", gyro" : scan.imu ? ", gyro not calibrated" : "",
                 scan.seconds, (long long)st.tracked, (long long)st.bridged,
                 (long long)st.keyframes, tr.chunks.size(), st.ms_track / std::max<int64_t>(1, st.frames),
                 st.ms_pose / std::max<int64_t>(1, st.frames),
                 st.ms_keyframe / std::max<int64_t>(1, st.frames),
                 st.ms_bundle / std::max<int64_t>(1, st.frames));
    {
        // The frames each overlap would keep, as extraction plans them.
        const double fps = scan.fps > 1.0 ? scan.fps : 30.0;
        const int64_t min_gap = std::max<int64_t>(std::lround(0.1 * fps), (int64_t)std::ceil(fps / 10.0));
        const int64_t fallback = std::max<int64_t>(min_gap, (int64_t)std::lround(0.5 * fps));
        std::fprintf(stderr, "track: frames kept at overlap");
        for (double o : {0.6, 0.7, 0.8, 0.9}) {
            const std::vector<int64_t> plan = sfm::slam::planByOverlap(tr, o, scan.fov, min_gap, fallback);
            std::fprintf(stderr, " %.1f: %zu", o, plan.size());
            if (o != 0.8) continue;
            if (FILE* f = std::fopen((fs::path(dir) / "plan.txt").string().c_str(), "w")) {
                for (int64_t i : plan) std::fprintf(f, "%lld\n", (long long)i);
                std::fclose(f);
            }
        }
        std::fprintf(stderr, "\n");
    }
    for (size_t c = 0; c < tr.chunks.size(); c++) {
        const sfm::slam::TrackedChunk& ch = tr.chunks[c];
        std::fprintf(stderr, "track: chunk %zu frames %lld..%lld, %d keyframes, path %.2f%s", c,
                     (long long)tr.frames[ch.first].index, (long long)tr.frames[ch.last].index,
                     ch.keyframes, tr.frames[ch.last].path, ch.metric ? " m" : "");
        if (ch.upright)
            std::fprintf(stderr, ", up to %.2f deg", ch.up_spread_deg);
        if (ch.metric)
            std::fprintf(stderr, ", scale %.4f..%.4f (%.1f%%), g %.2f", ch.scale_lo, ch.scale_hi,
                         100 * ch.scale_sigma, ch.gravity);
        std::fprintf(stderr, "\n");
    }
    return 0;
}
#endif

// ---------------------------------------------------------------------------
// Options
// ---------------------------------------------------------------------------

// A row of `--help`: identifier on the left, translated sentence on the right,
// wrapped by i18n::wrap so a language without spaces still breaks.
void help_row(const char* flags, const std::string& text) {
    constexpr int kCol = 25;
    std::string left = std::string("  ") + flags;
    if (spirula::i18n::display_width(left) >= kCol) {
        std::fprintf(stderr, "%s\n", left.c_str());
        left.clear();
    }
    left = spirula::i18n::pad_to(left, kCol);
    for (const std::string& line : spirula::i18n::wrap(text, 86 - kCol)) {
        std::fprintf(stderr, "%s%s\n", left.c_str(), line.c_str());
        left.assign(kCol, ' ');
    }
}

void help_row(const char* flags, const spirula::i18n::Msg& m) {
    help_row(flags, std::string(m.get()));
}

void usage() {
    namespace H = spirula::i18n::msg::samhelp;
    std::fprintf(stderr, "%s extract <video> [options]\n\n",
                 app::program_name().c_str());

    std::fprintf(stderr, "%s\n", H::xh_frame_selection.get());
    help_row("-o, --out <dir>", H::xh_out);
    help_row("-s, --skip <n>", H::xh_skip);
    help_row("-k, --keep <n>", H::xh_keep);
    help_row("-n, --max-frames <n>", H::xh_max_frames);
    help_row("    --start <time>", H::xh_start);
    help_row("    --end <time>", H::xh_end);
    help_row("-q, --quality <0..100>", H::xh_quality);
    help_row("-r, --rotate <deg>", H::xh_rotate);
    help_row("    --no-autorotate", H::xh_no_autorotate);
    help_row("    --scale <f>", H::xh_scale);
    std::string luts;
    for (const app::BuiltinLut& b : app::builtin_luts())
        luts += (luts.empty() ? "" : ", ") + std::string(b.id);
    help_row("    --lut <file|name>", spirula::i18n::format(H::xh_lut, {luts}));
    help_row("    --track <i>", H::xh_track);
    help_row("    --sync", H::xh_sync);
    help_row("    --adaptive", H::xh_adaptive);
    help_row("    --adaptive-range <f>", H::xh_adaptive_range);
    help_row("    --lenses <n>", H::xh_lenses);
    help_row("    --slam", H::xh_slam);
    help_row("    --slam-overlap <f>", H::xh_slam_overlap);
    help_row("    --slam-focal <px>", H::xh_slam_focal);
    help_row("    --slam-fisheye", H::xh_slam_fisheye);
    help_row("    --slam-equirect", H::xh_slam_equirect);
    help_row("    --slam-lens-exact", H::xh_slam_lens_exact);
    help_row("    --slam-mask <shapes|svg>", H::xh_slam_mask);
    help_row("    --track-file <file>", H::xh_track_file);
    help_row("    --blur-reject <f>", H::xh_blur_reject);
    help_row("    --similar <n>", H::xh_similar);
    help_row("    --skipped-dir <dir>", H::xh_skipped_dir);
    help_row("    --report <file>", H::xh_report);
    help_row("    --threads <n>", H::xh_threads);
    help_row("    --decoder <d>", H::xh_decoder);
    help_row("    --ffmpeg <exe>", H::xh_ffmpeg);

    std::fprintf(stderr, "\n%s\n", H::xh_bag_section.get());
    help_row("    --topics <t,...>", H::xh_bag_topics);
    help_row("    --imu-topic <t>", H::xh_bag_imu);
    help_row("    --gps-topic <t>", H::xh_bag_gps);
    help_row("    --lidar-topic <t>", H::xh_bag_lidar);
    help_row("    --lidar-imu-topic <t>", H::xh_bag_lidar_imu);
    help_row("    --no-bag-calibration", H::xh_bag_no_calibration);
    help_row("    --no-bag-rig", H::xh_bag_no_rig);
    help_row("    --sensor-dir <dir>", H::xh_bag_sensor_dir);
    help_row("    --topic-model <t=model,...>", H::xh_bag_topic_model);

    std::fprintf(stderr, "\n%s\n", H::xh_360_section.get());
    help_row("    --360 <mode>", H::xh_360);
    help_row("    --360-layout <l>", H::xh_360_layout);
    help_row("    --360-lenses <l>", H::xh_360_lenses);
    help_row("    --360-size <n>", H::xh_360_size);
    help_row("    --360-orient <y,p,r>", H::xh_360_orient);

    std::fprintf(stderr, "\n%s\n", H::xh_masking.get());
    for (const std::string& l : spirula::i18n::wrap(H::model_kinds.get(), 76))
        std::fprintf(stderr, "  %s\n", l.c_str());
    help_row("    --model <file>", H::xh_model);
    help_row("    --detector <id>", H::opt_detector);
    help_row("    --detector-threshold <f>", H::opt_detector_threshold);
    help_row("    --text <phrases>", H::xh_text);
    help_row("    --neg-text <ph>", H::xh_neg_text);
    help_row("    --mask-mode <m>", H::xh_mask_mode);
    help_row("    --mask-keep <w>", H::xh_mask_keep);
    help_row("    --mask-out <dir>", H::xh_mask_out);
    help_row("    --detect-every <n>", H::xh_detect_every);
    help_row("    --memory-frames <n>", H::xh_memory_frames);
    help_row("    --max-size <n>", H::mask_max_size);
    help_row("    --threshold <f>", H::xh_threshold);
    help_row("    --nms <f>", H::xh_nms);
    help_row("    --dilate-ratio <f>", H::mask_dilate);
    help_row("    --overlay", H::xh_overlay);

    std::fprintf(stderr, "\n%s --device <index|name|auto|-1|uuid:hex>  --profile  "
                         "--validate\n",
                 H::label_common.get());
}

// Seconds, or [[h:]m:]s with a fraction.
bool parse_seconds(const char* text, double& out) {
    double total = 0.0;
    int parts = 0;
    for (const char* p = text; *p;) {
        char* end = nullptr;
        const double v = std::strtod(p, &end);
        if (end == p || !(v >= 0.0) || ++parts > 3) return false;
        total = total * 60.0 + v;
        p = end;
        if (*p == ':') p++;
        else if (*p) return false;
    }
    if (parts == 0) return false;
    out = total;
    return true;
}

struct Options {
    std::string input;
    std::string out_dir, mask_dir;
    int    skip = 1, keep = -1, max_frames = 0;
    double clip_start = 0.0, clip_end = 0.0;
    int    quality = 95, rotate = 0;
    bool   auto_rotate = true;
    float  scale = 1.0f;
    std::string lut;
    int    track = -1;
    bool   sync = false;
    bool   adaptive = false;
    float  adaptive_range = 4.0f;
    bool   slam = false;
    float  slam_overlap = 0.8f;
    app::StatedLens slam_lens;
    std::string slam_mask;
    int    lenses = 0;
    std::string track_file;
    float  blur_reject = 0.0f;
    int    similar = 0;
    std::string skipped_dir;
    std::string report;
    int    threads = 0;
    app::FrameDecoder decoder = app::FrameDecoder::Auto;
    std::string ffmpeg = "ffmpeg";
    app::BagSelect bag;

    std::string pano_mode = "faces";
    bool pano_mode_given = false;   // a dual fisheye is stitched only when asked
    app::Pano360Options pano;
    int pano_lenses = 0;   // 0: as the frames say (SphereLenses.h bits)

    std::string model, text, neg_text, device, detector;
    float  detector_threshold = 0.3f;   // sam::MaskOptions, same default
    std::string mask_mode = "image";
    std::optional<bool> keep_subject;   // unset: BiRefNet keeps, SAM removes
    int    detect_every = 1, memory_frames = 0, max_size = 1600;
    float  threshold = 0.5f, nms = 0.1f;
    float  dilate_ratio = 0.05f;   // sam::MaskOptions, same default
    bool   overlay = false, profile = false, validate = false;
};

bool parse_args(int argc, char** argv, Options& o) {
    if (argc < 2) return false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](const char* what) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s\n",
                             spirula::i18n::format(
                                 spirula::i18n::msg::cli::sam_flag_needs_value,
                                 {what}).c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-o" || a == "--out") o.out_dir = next("--out");
        else if (a == "-s" || a == "--skip") o.skip = std::atoi(next("--skip"));
        else if (a == "-k" || a == "--keep") o.keep = std::atoi(next("--keep"));
        else if (a == "-n" || a == "--max-frames") o.max_frames = std::atoi(next("--max-frames"));
        else if (a == "--start" || a == "--end") {
            const char* v = next(a.c_str());
            double t = 0.0;
            if (!parse_seconds(v, t)) {
                std::fprintf(stderr, "%s\n",
                             spirula::i18n::format(
                                 spirula::i18n::msg::cli::sam_unexpected_argument,
                                 {a + " " + v}).c_str());
                return false;
            }
            (a == "--start" ? o.clip_start : o.clip_end) = t;
        }
        else if (a == "-q" || a == "--quality") o.quality = std::atoi(next("--quality"));
        else if (a == "-r" || a == "--rotate") o.rotate = std::atoi(next("--rotate"));
        else if (a == "--no-autorotate") o.auto_rotate = false;
        else if (a == "--autorotate") o.auto_rotate = true;
        else if (a == "--scale") o.scale = std::strtof(next("--scale"), nullptr);
        else if (a == "--lut") o.lut = next("--lut");
        else if (a == "--track") o.track = std::atoi(next("--track"));
        else if (a == "--sync") o.sync = true;
        else if (a == "--adaptive") o.adaptive = true;
        else if (a == "--adaptive-range")
            o.adaptive_range = std::strtof(next("--adaptive-range"), nullptr);
        else if (a == "--topics") {
            o.bag.topics.clear();
            std::string list = next("--topics"), cur;
            for (char ch : list + ",") {
                if (ch != ',') cur += ch;
                else if (!cur.empty()) o.bag.topics.push_back(cur), cur.clear();
            }
        }
        else if (a == "--imu-topic") o.bag.imu = next("--imu-topic");
        else if (a == "--gps-topic") o.bag.gps = next("--gps-topic");
        else if (a == "--lidar-topic") o.bag.lidar = next("--lidar-topic");
        else if (a == "--lidar-imu-topic") o.bag.lidar_imu = next("--lidar-imu-topic");
        else if (a == "--no-bag-calibration") o.bag.calibration = false;
        else if (a == "--no-bag-rig") o.bag.rig = false;
        else if (a == "--sensor-dir") o.bag.sensor_dir = next("--sensor-dir");
        else if (a == "--topic-model") {
            std::string list = next("--topic-model"), cur;
            for (char ch : list + ",") {
                if (ch != ',') {
                    cur += ch;
                    continue;
                }
                if (cur.empty()) continue;
                const size_t eq = cur.rfind('=');
                bool known = eq != std::string::npos && eq > 0;
#ifdef SS_TOOL_SFM
                sfm::CamModel m;
                known = known && sfm::parseCamModelName(cur.substr(eq + 1), m);
#endif
                if (!known) {
                    std::fprintf(stderr, "%s\n",
                                 spirula::i18n::format(spirula::i18n::msg::cli::sam_unexpected_argument,
                                                       {"--topic-model " + cur}).c_str());
                    return false;
                }
                o.bag.models[cur.substr(0, eq)] = cur.substr(eq + 1);
                cur.clear();
            }
        }
        else if (a == "--slam") o.slam = true;
        else if (a == "--lenses") o.lenses = std::atoi(next("--lenses"));
        else if (a == "--slam-overlap")
            o.slam_overlap = std::strtof(next("--slam-overlap"), nullptr);
        else if (a == "--slam-focal")
            o.slam_lens.focal_px = std::strtod(next("--slam-focal"), nullptr);
        else if (a == "--slam-fisheye") o.slam_lens.fisheye = true;
        else if (a == "--slam-equirect") o.slam_lens.equirect = true;
        else if (a == "--slam-lens-exact") o.slam_lens.exact = true;
        else if (a == "--slam-mask") o.slam_mask = next("--slam-mask");
        else if (a == "--track-file") o.track_file = next("--track-file");
        else if (a == "--blur-reject")
            o.blur_reject = std::strtof(next("--blur-reject"), nullptr);
        else if (a == "--similar")
            o.similar = std::atoi(next("--similar"));
        else if (a == "--skipped-dir")
            o.skipped_dir = next("--skipped-dir");
        else if (a == "--report")
            o.report = next("--report");
        else if (a == "--threads") o.threads = std::atoi(next("--threads"));
        else if (a == "--decoder") {
            const std::string d = next("--decoder");
            if (d == "auto") o.decoder = app::FrameDecoder::Auto;
            else if (d == "builtin") o.decoder = app::FrameDecoder::Builtin;
            else if (d == "ffmpeg") o.decoder = app::FrameDecoder::Ffmpeg;
            else {
                std::fprintf(stderr, "%s\n",
                             spirula::i18n::format(
                                 spirula::i18n::msg::cli::sam_unexpected_argument,
                                 {"--decoder " + d}).c_str());
                return false;
            }
        }
        else if (a == "--ffmpeg") o.ffmpeg = next("--ffmpeg");
        else if (a == "--360") {
            o.pano_mode = next("--360");
            o.pano_mode_given = true;
        }
        else if (a == "--360-layout") {
            const std::string l = next("--360-layout");
            if (l == "auto") o.pano.read = app::Pano360Read::Auto;
            else if (l == "cubemap") o.pano.read = app::Pano360Read::Eac;
            else if (l == "pair") o.pano.read = app::Pano360Read::Sphere;
            else {
                std::fprintf(stderr, "%s\n",
                             spirula::i18n::format(
                                 spirula::i18n::msg::cli::sam_unexpected_argument,
                                 {"--360-layout " + l}).c_str());
                return false;
            }
        }
        else if (a == "--360-lenses") {
            const std::string l = next("--360-lenses");
            if (l == "auto") o.pano_lenses = 0;
            else if (l == "both") o.pano_lenses = app::kBothLenses;
            else if (l == "front") o.pano_lenses = 1;
            else if (l == "back") o.pano_lenses = 2;
            else {
                std::fprintf(stderr, "%s\n",
                             spirula::i18n::format(
                                 spirula::i18n::msg::cli::sam_unexpected_argument,
                                 {"--360-lenses " + l}).c_str());
                return false;
            }
        }
        else if (a == "--360-size") o.pano.size = std::atoi(next("--360-size"));
        else if (a == "--360-orient") {
            const char* v = next("--360-orient");
            if (std::sscanf(v, "%f,%f,%f", &o.pano.yaw, &o.pano.pitch,
                            &o.pano.roll) != 3) {
                std::fprintf(stderr, "%s\n",
                             spirula::i18n::format(
                                 spirula::i18n::msg::cli::sam_flag_needs_value,
                                 {"--360-orient"}).c_str());
                return false;
            }
        }
        else if (a == "--model") o.model = next("--model");
        else if (a == "--text") o.text = next("--text");
        else if (a == "--neg-text") o.neg_text = next("--neg-text");
        else if (a == "--mask-mode") o.mask_mode = next("--mask-mode");
        else if (a == "--mask-keep") o.keep_subject = std::strcmp(next("--mask-keep"), "subject") == 0;
        else if (a == "--detector") o.detector = next("--detector");
        else if (a == "--detector-threshold")
            o.detector_threshold = std::strtof(next("--detector-threshold"), nullptr);
        else if (a == "--mask-out") o.mask_dir = next("--mask-out");
        else if (a == "--detect-every") o.detect_every = std::atoi(next("--detect-every"));
        else if (a == "--memory-frames") o.memory_frames = std::atoi(next("--memory-frames"));
        else if (a == "--max-size") o.max_size = std::atoi(next("--max-size"));
        else if (a == "--threshold") o.threshold = std::strtof(next("--threshold"), nullptr);
        else if (a == "--nms") o.nms = std::strtof(next("--nms"), nullptr);
        else if (a == "--dilate-ratio")
            o.dilate_ratio = std::strtof(next("--dilate-ratio"), nullptr);
        else if (a == "--overlay") o.overlay = true;
        else if (a == "--device") o.device = next("--device");
        else if (a == "--profile") o.profile = true;
        else if (a == "--validate") o.validate = true;
        else if (a == "-h" || a == "--help") return false;
        else if (a[0] == '-') {
            std::fprintf(stderr, "%s\n",
                         spirula::i18n::format(
                             spirula::i18n::msg::cli::sam_unknown_option,
                             {a}).c_str());
            return false;
        } else if (o.input.empty()) {
            o.input = a;
        } else {
            std::fprintf(stderr, "%s\n",
                         spirula::i18n::format(
                             spirula::i18n::msg::cli::sam_unexpected_argument,
                             {a}).c_str());
            return false;
        }
    }
    if (o.input.empty()) return false;
    if (o.skip < 1) o.skip = 1;
    if (o.keep < 0) o.keep = (int)(0.5 * o.skip + 0.5);
    if (o.rotate % 90 != 0) {
        std::fprintf(stderr, "%s\n",
                     spirula::i18n::msg::cli::sam_rotate_multiple_of_90.get());
        return false;
    }
    return true;
}

}  // namespace

// Declared in sam_main.cpp's dispatcher.
int sam_cli_extract(int argc, char** argv);

int sam_cli_extract(int argc, char** argv) {
    Options o;
    if (!parse_args(argc, argv, o)) {
        usage();
        return 2;
    }
    // The device is NOT set here: a native selection is explicit in the job
    // below, which freezes it before the first decode or model load. Writing
    // SS_VK_DEVICE would leak the choice into unrelated children.
    if (o.validate) set_env("SS_VK_VALIDATION", "1");
    if (o.profile) set_env("SS_PROFILE", "1");

    const fs::path input(o.input);
    const bool is_bag = spirula::rosbag::Bag::probe(o.input);
    // A rosbag2 folder is not written into: the frames go beside it.
    std::error_code dir_ec;
    const fs::path named = fs::is_directory(input, dir_ec) && input.filename().empty()
                               ? input.parent_path() : input;
    const fs::path stem = fs::is_directory(named, dir_ec)
                              ? named.parent_path() / (named.filename().string() + "-frames")
                              : named.parent_path() / named.stem();
    const fs::path base = o.out_dir.empty() ? stem / "images" : fs::path(o.out_dir);

    app::FrameExtractJob job;
    job.input = o.input;
    job.image_dir = base.string();
    job.mask_dir = o.mask_dir;
    // The one device request, from the one flag: the job freezes it before the
    // decoder probe, so the decoder, the masker and the trackers agree.
    job.device = o.device;
    job.skip = o.skip;
    job.keep = o.keep;
    job.max_frames = o.max_frames;
    job.clip_start = o.clip_start;
    job.clip_end = o.clip_end;
    job.quality = o.quality;
    job.rotate = o.rotate;
    job.auto_rotate = o.auto_rotate;
    job.scale = o.scale;
    if (o.lut == "auto") job.lut = app::detect_log_lut(o.input);
    else if (app::find_builtin_lut(o.lut)) job.lut = app::builtin_lut_spec(o.lut);
    else job.lut = o.lut;
    job.track = o.track;
    job.sync_tracks = o.sync;
    job.adaptive = o.adaptive;
    job.adaptive_range = o.adaptive_range;
    job.slam = o.slam;
    job.slam_overlap = o.slam_overlap;
    job.slam_lens = o.slam_lens;
    if (!o.slam_mask.empty()) {
        // As `sam mask --shape` spells shapes, or a set the app saved.
        app::MaskSet set;
        std::string bad, title;
        const bool svg = o.slam_mask.size() > 4 && o.slam_mask.compare(o.slam_mask.size() - 4, 4, ".svg") == 0;
        if (svg ? !app::load_mask_svg_set(o.slam_mask, set, title, bad)
                : !app::parse_mask_shapes(o.slam_mask, set.shapes, bad)) {
            std::fprintf(stderr, "%s\n",
                         spirula::i18n::format(spirula::i18n::msg::cli::sam_slam_mask_bad, {bad}).c_str());
            return 2;
        }
        app::apply_mask_set(job.slam_drawn, set);
    }
    job.track_lenses = o.lenses >= 2 ? o.lenses : 0;
    job.track_file = o.track_file;
    job.blur_reject = o.blur_reject;
    job.similar_bits = o.similar;
    job.skipped_dir = o.skipped_dir;
    job.threads = o.threads;
    job.decoder = o.decoder;
    job.ffmpeg_exe = o.ffmpeg;
    job.write_overlay = o.overlay;
    job.bag = o.bag;
    // A 360 file is recognised by its packing, not by its name, and only then
    // is there anything for --360 to select.
    if (o.pano_mode != "off" && !is_bag) {
        const std::atomic<bool> never{false};
        app::Pano360BuiltinGate builtin;
        if (o.decoder != app::FrameDecoder::Ffmpeg)
            builtin = [&](const std::function<void()>& decode) {
                std::string err;
                if (!sam::freeze_device(o.device, err)) return false;
                decode();
                return true;
            };
        const app::Pano360Probe probe = app::pano360_probe(o.input, o.ffmpeg, builtin, never);
        // A layout asked for is read as asked: only a cube map's room is checked.
        if (!probe.fit.fits(o.pano.read)) {
            std::fprintf(stderr, "%s\n",
                         spirula::i18n::format(spirula::i18n::msg::cli::sam_360_no_cube_room,
                                               {probe.fit.sphere.track_w, probe.fit.sphere.track_h})
                             .c_str());
            return 2;
        }
        // A dual fisheye's tracks are its lenses as recorded unless --360 says.
        if (!probe.fit.fisheye.valid() || o.pano_mode_given)
            job.eac = probe.fit.chosen(o.pano.read, o.pano_lenses);
        if (job.eac.valid()) {
            o.pano.mode = o.pano_mode == "equirect" ? app::Pano360Mode::Equirect
                                                    : app::Pano360Mode::Faces;
            job.views = app::pano360_views(job.eac, o.pano);
            float strip = -1.0f, repeat = 0.0f;
            for (const app::Pano360Evidence& e : probe.evidence) {
                strip = std::max(strip, e.strip);
                repeat += e.repeat / (float)probe.evidence.size();
            }
            const bool asked = o.pano.read != app::Pano360Read::Auto && !job.eac.is_fisheye();
            const bool fisheye = job.eac.is_fisheye();
            const char* lenses[] = {"", fisheye ? "cam0 lens" : "front lens",
                                    fisheye ? "cam1 lens" : "back lens", "both lenses"};
            std::fprintf(stderr, "360: %d x %d %s, %s, %s%s -> %zu view(s) of %dx%d\n",
                         job.eac.track_w, job.eac.track_h, job.eac.packed ? "frames" : "tracks",
                         fisheye ? "dual fisheye stitched by its calibration"
                         : job.eac.sphere() ? "panorama pair" : "cube map",
                         lenses[job.eac.lenses & 3],
                         asked                    ? " (as asked)"
                         : probe.evidence.empty() ? ""
                         : probe.undecided        ? " (frames did not tell)"
                                                  : " (by its frames)",
                         job.views.size(), job.views[0].width, job.views[0].height);
            if (!probe.evidence.empty())
                std::fprintf(stderr, "360: seam echo %.2f, lens repeat %.2f, %zu frame(s)\n",
                             strip, repeat, probe.evidence.size());
        }
    }
    if (!o.model.empty()) {
        job.mask.model = o.model;
        job.mask.device = o.device;
        job.mask.text = o.text;
        job.mask.neg_text = o.neg_text;
        job.mask.video = o.mask_mode == "video";
        job.mask.keep_prompted = o.keep_subject.value_or(
            birefnet::find_model_source(o.model) || birefnet::is_checkpoint(o.model));
        job.mask.detector = o.detector;
        job.mask.detector_threshold = o.detector_threshold;
        job.mask.threshold = o.threshold;
        job.mask.nms = o.nms;
        job.mask.dilate_ratio = o.dilate_ratio;
        job.mask.detect_every = o.detect_every;
        job.mask.memory_frames = o.memory_frames;
        job.mask.max_size = o.max_size;
        job.mask.validate = o.validate;
    }

    app::FrameExtractSinks sinks;
    sinks.log = [](const std::string& l) { std::fprintf(stderr, "%s\n", l.c_str()); };
    // One line a chosen frame, for a script: English and stable on purpose.
    FILE* report = nullptr;
    if (!o.report.empty()) {
        std::error_code ec;
        const fs::path dir = fs::path(o.report).parent_path();
        if (!dir.empty()) fs::create_directories(dir, ec);
        report = std::fopen(o.report.c_str(), "w");
        if (!report) {
            std::fprintf(stderr, "%s\n",
                         spirula::i18n::format(spirula::i18n::msg::cli::sam_report_unwritable,
                                               {o.report}).c_str());
            return 1;
        }
    }
    if (report) {
        std::fprintf(report, "frame,edge_width_px,blur_px,verdict\n");
        sinks.judged = [report](const app::FramePick& p, const nn::Image&) {
            static const char* const kVerdict[] = {"kept", "blurry", "similar"};
            std::fprintf(report, "%lld,%.2f,%.2f,%s\n", (long long)p.index, p.width, p.blur,
                         kVerdict[(int)p.verdict]);
        };
    }

    app::FrameExtractStats stats;
    std::string error;
    int rc = 0;
#ifdef SS_TOOL_SFM
    if (const char* dump = spirula::env("SLAM_SCAN")) return scan_only(job, sinks, dump);
#endif
    if (!app::extract_frames(job, sinks, stats, error)) {
        std::fprintf(stderr, "%s\n",
                     spirula::i18n::format(spirula::i18n::msg::cli::error_line,
                                           {error}).c_str());
        rc = 1;
    }
    if (report) std::fclose(report);
    // A panorama with a lens off is black over that half: masked as the GUI's
    // fixed areas mask it, folding in any masks the run wrote.
    if (rc == 0 && job.eac.valid() && !job.views.empty() && job.views[0].fov == 0.0f) {
        if (const auto region = app::equirect_lens_region(job.views[0].rot, job.eac.lenses)) {
            app::FrameStencilRun run;
            run.image_dir = base.string();
            run.mask_dir = o.mask_dir.empty() ? (base.parent_path() / "masks").string() : o.mask_dir;
            run.skip_dirs = {run.mask_dir};
            run.stencil.mask.border = *region;
            std::string mask_error;
            const int64_t n = app::apply_frame_stencil(run, app::FrameStencilSinks{}, mask_error);
            if (n < 0) {
                std::fprintf(stderr, "%s\n",
                             spirula::i18n::format(spirula::i18n::msg::cli::error_line, {mask_error})
                                 .c_str());
                rc = 1;
            } else {
                std::fprintf(stderr, "360: the lens not read masked in %lld frame(s) -> %s\n",
                             (long long)n, run.mask_dir.c_str());
            }
        }
    }
    std::printf("%s", app::format_extract_stats(stats, base.string(),
                                                !o.model.empty()).c_str());
    if (stats.write_failures) {
        std::fprintf(stderr, "%s %s\n",
                     spirula::i18n::msg::data::word_warning.get(),
                     spirula::i18n::format(
                         spirula::i18n::msg::data::write_failures,
                         {stats.write_failures}).c_str());
        rc = 1;
    }
    return rc;
}
