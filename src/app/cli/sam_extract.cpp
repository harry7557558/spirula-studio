// `spirula-sam extract` -- the sharpest frames of a video, optionally masked.
//
// Decode is Vulkan Video where the build and device have it and ffmpeg where
// they do not (app/FrameDecode.h). Selection is extract_frames.py's -- a
// window of `keep` frames, one written every `skip` -- so every decoder names
// the same source frames alike.
//
//   spirula-sam extract clip.mp4 --skip 10
//   spirula-sam extract a.mp4 b.mp4 -o data/images --fps 2 --for b.mp4 --slam
//   spirula-sam extract clip.mp4 --skip 10 --model sam3-f16.ggml --text "person; car"

#include "app/FfmpegVideo.h"
#include "app/FrameExtract.h"
#include "app/FrameMask.h"
#include "app/FrameMaskSvg.h"
#include "app/FrameMotion.h"
#include "app/Pano360Probe.h"
#include "app/SphereLenses.h"
#include "app/LogLuts.h"
#include "app/Tools.h"
#include "app/cli/UsageError.h"
#include "core/AtomicFile.h"
#include "core/FileLock.h"
#include "core/FileStamp.h"
#include "data/rosbag/RosBag.h"
#include "i18n/catalog/Cli.h"
#include "i18n/catalog/Data.h"
#include "i18n/catalog/Log.h"
#include "i18n/catalog/SamHelp.h"
#include "nn/core/Log.h"
#include "birefnet/BiRefNet.h"
#include "sam/Masking.h"
#include "sam/Sam.h"
#ifdef SS_TOOL_SFM
#include "app/FrameTrack.h"
#include "core/Env.h"
#include "core/RelativePath.h"
#include "sfm/core/Camera.h"
#include "sfm/core/Manifest.h"
#include "sfm/core/Telemetry.h"
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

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
    std::fprintf(stderr, "%s <video...> [options] [--for <video...> [options]]...\n\n",
                 app::program_name().c_str());

    std::fprintf(stderr, "%s\n", H::xh_frame_selection.get());
    help_row("-o, --out <dir>", H::xh_out);
    help_row("-s, --skip <n>", H::xh_skip);
    help_row("    --fps <n>", H::xh_fps);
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

    std::fprintf(stderr, "\n%s\n", H::xh_several_section.get());
    help_row("-o, --out <dir>", H::xh_several_out);
    help_row("    --for <video...>", H::xh_for);
    help_row("    --no-slam, --no-adaptive", H::xh_no_slam);
    help_row("    --adaptive-group <name>", H::xh_adaptive_group);
    help_row("    --manifest <file>", H::xh_manifest);
    std::fprintf(stderr, "  %s walk.mp4 pan.mp4 drone.mp4 -o data/images \\\n"
                         "      --fps 2 --adaptive --for drone.mp4 --slam --for pan.mp4 --fps 1\n",
                 app::program_name().c_str());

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
    std::vector<std::string> inputs;
    std::string out_dir, mask_dir, manifest;
    int    skip = 1, keep = -1, max_frames = 0;
    float  fps = -1.0f;   // 0 every frame, < 0 by `skip`
    double clip_start = 0.0, clip_end = 0.0;
    int    quality = 95, rotate = 0;
    bool   auto_rotate = true;
    float  scale = 1.0f;
    std::string lut;
    int    track = -1;
    bool   sync = false;
    bool   adaptive = false;
    float  adaptive_range = 4.0f;
    std::string adaptive_group;   // "" the one every video is in, "own" alone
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
    int    detect_every = 1, memory_frames = 0;
    float  threshold = 0.5f, nms = 0.1f;
    float  dilate_ratio = 0.05f;   // sam::MaskOptions, same default
    bool   overlay = false, profile = false, validate = false;

    // What the arguments parsed last chose: a `--for` that states a rate and
    // not --slam takes its videos off --slam.
    bool   said_slam = false, said_rate = false;
};

// What is one for the run, whichever videos it covers.
bool run_option(const std::string& a) {
    static const std::set<std::string> k = {"-o", "--out", "--mask-out", "--manifest",
                                            "--adaptive-range", "--threads", "--ffmpeg",
                                            "--device", "--profile", "--validate"};
    return k.count(a) > 0;
}

// `args` into `o`; `for_some` when they follow a `--for`. 0 parsed, else the
// exit status of an error already printed.
int parse_args(const std::vector<const char*>& args, bool for_some, Options& o) {
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string a = args[i];
        auto next = [&](const char* what) -> const char* {
            if (i + 1 >= args.size()) std::exit(app::missing_value(what));
            return args[++i];
        };
        if (for_some && run_option(a))
            return app::usage_error(
                spirula::i18n::format(spirula::i18n::msg::cli::extract_for_run_option, {a}));
        if (a == "-o" || a == "--out") o.out_dir = next("--out");
        else if (a == "-s" || a == "--skip") {
            o.skip = std::atoi(next("--skip"));
            o.fps = -1.0f;
            o.said_rate = true;
        }
        else if (a == "--fps") {
            const char* v = next("--fps");
            char* end = nullptr;
            o.fps = std::strtof(v, &end);
            if (end == v || *end || !(o.fps >= 0.0f)) return app::unexpected_argument(a + " " + v);
            o.said_rate = true;
        }
        else if (a == "-k" || a == "--keep") o.keep = std::atoi(next("--keep"));
        else if (a == "-n" || a == "--max-frames") o.max_frames = std::atoi(next("--max-frames"));
        else if (a == "--start" || a == "--end") {
            const char* v = next(a.c_str());
            double t = 0.0;
            if (!parse_seconds(v, t)) {
                return app::unexpected_argument(a + " " + v);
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
        else if (a == "--adaptive") o.adaptive = o.said_rate = true;
        else if (a == "--no-adaptive") o.adaptive = false;
        else if (a == "--adaptive-group") {
            o.adaptive_group = next("--adaptive-group");
            o.adaptive = o.said_rate = true;
        }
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
                    return app::unexpected_argument("--topic-model " + cur);
                }
                o.bag.models[cur.substr(0, eq)] = cur.substr(eq + 1);
                cur.clear();
            }
        }
        else if (a == "--slam") o.slam = o.said_slam = true;
        else if (a == "--no-slam") {
            o.slam = false;
            o.said_slam = true;
        }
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
                return app::unexpected_argument("--decoder " + d);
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
                return app::unexpected_argument("--360-layout " + l);
            }
        }
        else if (a == "--360-lenses") {
            const std::string l = next("--360-lenses");
            if (l == "auto") o.pano_lenses = 0;
            else if (l == "both") o.pano_lenses = app::kBothLenses;
            else if (l == "front") o.pano_lenses = 1;
            else if (l == "back") o.pano_lenses = 2;
            else {
                return app::unexpected_argument("--360-lenses " + l);
            }
        }
        else if (a == "--360-size") o.pano.size = std::atoi(next("--360-size"));
        else if (a == "--360-orient") {
            const char* v = next("--360-orient");
            if (std::sscanf(v, "%f,%f,%f", &o.pano.yaw, &o.pano.pitch,
                            &o.pano.roll) != 3) {
                return app::unexpected_argument(a + " " + v);
            }
        }
        else if (a == "--model") o.model = next("--model");
        else if (a == "--text") o.text = next("--text");
        else if (a == "--neg-text") o.neg_text = next("--neg-text");
        else if (a == "--mask-mode") {
            o.mask_mode = next("--mask-mode");
            if (o.mask_mode != "image" && o.mask_mode != "video")
                return app::unexpected_argument(a + " " + o.mask_mode);
        }
        else if (a == "--mask-keep") {
            const std::string v = next("--mask-keep");
            if (v != "subject" && v != "background") return app::unexpected_argument(a + " " + v);
            o.keep_subject = v == "subject";
        }
        else if (a == "--detector") o.detector = next("--detector");
        else if (a == "--detector-threshold")
            o.detector_threshold = std::strtof(next("--detector-threshold"), nullptr);
        else if (a == "--mask-out") o.mask_dir = next("--mask-out");
        else if (a == "--manifest") o.manifest = next("--manifest");
        else if (a == "--detect-every") o.detect_every = std::atoi(next("--detect-every"));
        else if (a == "--memory-frames") o.memory_frames = std::atoi(next("--memory-frames"));
        else if (a == "--threshold") o.threshold = std::strtof(next("--threshold"), nullptr);
        else if (a == "--nms") o.nms = std::strtof(next("--nms"), nullptr);
        else if (a == "--dilate-ratio")
            o.dilate_ratio = std::strtof(next("--dilate-ratio"), nullptr);
        else if (a == "--overlay") o.overlay = true;
        else if (a == "--device") o.device = next("--device");
        else if (a == "--profile") o.profile = true;
        else if (a == "--validate") o.validate = true;
        else if (a == "-h" || a == "--help") { usage(); std::exit(0); }
        else if (a[0] == '-') {
            return app::unknown_option(a);
        } else if (!for_some) {
            o.inputs.push_back(a);
        } else {
            return app::unexpected_argument(a);
        }
    }
    return 0;
}

// `name` against a pattern of `*` and `?`.
bool wild_match(const char* pattern, const char* name) {
    if (*pattern == '*')
        return wild_match(pattern + 1, name) || (*name && wild_match(pattern, name + 1));
    if (!*pattern || !*name) return *pattern == *name;
    return (*pattern == '?' || *pattern == *name) && wild_match(pattern + 1, name + 1);
}

// Whether a `--for` naming `pattern` means this video: by the path as given,
// or by the file's own name.
bool names_video(const std::string& pattern, const std::string& input) {
    std::error_code ec;
    return pattern == input || wild_match(pattern.c_str(), fs::path(input).filename().string().c_str()) ||
           wild_match(pattern.c_str(), input.c_str()) || fs::equivalent(pattern, input, ec);
}

// One video of the run: what was said for it, and the job that makes.
struct Item {
    std::string input, folder;   // `folder` under images/, masks/ and tracks/; "" alone
    Options o;
    app::FrameExtractJob job;
    app::FrameExtractStats done;
};

// The command line as videos, each with the options before the first `--for`
// under those of every `--for` that names it. 0, else an exit status.
int parse_items(int argc, char** argv, Options& base, std::vector<Item>& items) {
    struct Section {
        std::vector<std::string> names;
        std::vector<const char*> args;
    };
    std::vector<const char*> common;
    std::vector<Section> sections;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) != "--for") {
            (sections.empty() ? common : sections.back().args).push_back(argv[i]);
            continue;
        }
        sections.emplace_back();
        while (i + 1 < argc && argv[i + 1][0] != '-') sections.back().names.push_back(argv[++i]);
        if (sections.back().names.empty()) return app::missing_value("--for");
    }
    if (const int bad = parse_args(common, false, base)) return bad;
    if (base.inputs.empty()) {
        usage();
        return 2;
    }
    const bool several = base.inputs.size() > 1;
    namespace C = spirula::i18n::msg::cli;
    using spirula::i18n::format;
    if (several && base.out_dir.empty()) return app::usage_error(C::extract_several_need_out.get());
    // One file each, which several videos would write over one another.
    if (several && !base.report.empty())
        return app::usage_error(format(C::extract_per_video_option, {"--report"}));
    if (several && !base.track_file.empty())
        return app::usage_error(format(C::extract_per_video_option, {"--track-file"}));

    std::set<std::string> taken;
    for (const std::string& input : base.inputs) {
        Item item;
        item.input = input;
        item.o = base;
        if (several) {
            std::string stem = fs::path(input).stem().string();
            if (stem.empty() || stem == "." || stem == "..") stem = "video";
            // Told apart whatever the case, which some file systems ignore.
            for (int n = 1;; n++) {
                item.folder = n == 1 ? stem : stem + "_" + std::to_string(n);
                std::string key = item.folder;
                for (char& c : key) c = (char)std::tolower((unsigned char)c);
                if (taken.insert(key).second) break;
            }
        }
        items.push_back(std::move(item));
    }
    for (const Section& s : sections) {
        for (const std::string& name : s.names)
            if (std::none_of(items.begin(), items.end(),
                             [&](const Item& it) { return names_video(name, it.input); }))
                return app::usage_error(format(C::extract_for_no_match, {name}));
        for (Item& it : items) {
            if (std::none_of(s.names.begin(), s.names.end(),
                             [&](const std::string& n) { return names_video(n, it.input); }))
                continue;
            it.o.said_slam = it.o.said_rate = false;
            if (const int bad = parse_args(s.args, true, it.o)) return bad;
            if (it.o.said_rate && !it.o.said_slam) it.o.slam = false;
        }
    }
    for (Item& it : items) {
        Options& o = it.o;
        if (o.fps == 0.0f) {   // nothing left to space
            o.skip = 1;
            o.adaptive = false;
        }
        if (o.skip < 1) o.skip = 1;
        // Left to the extraction, which knows the file's rate, where one is stated.
        if (o.keep < 0 && (o.slam || !(o.fps > 0.0f))) o.keep = (int)(0.5 * o.skip + 0.5);
        if (o.rotate % 90 != 0)
            return app::usage_error(C::sam_rotate_multiple_of_90.get());
    }
    return 0;
}

// The output folder without a trailing slash, so it has a parent and a name.
fs::path out_folder(const Options& o) {
    const fs::path out(o.out_dir);
    return out.filename().empty() ? out.parent_path() : out;
}

// Resolve every output before probing any video.
int set_outputs(Item& item) {
    Options& o = item.o;
    app::FrameExtractJob& job = item.job;
    const bool is_bag = spirula::rosbag::Bag::probe(item.input);
    if (item.folder.empty()) {
        // A rosbag2 folder is not written into: the frames go beside it.
        const fs::path input(item.input);
        std::error_code ec;
        const fs::path named = fs::is_directory(input, ec) && input.filename().empty()
                                   ? input.parent_path() : input;
        const fs::path stem = fs::is_directory(named, ec)
                                  ? named.parent_path() / (named.filename().string() + "-frames")
                                  : named.parent_path() / named.stem();
        job.image_dir = (o.out_dir.empty() ? stem / "images" : fs::path(o.out_dir)).string();
        job.mask_dir = o.mask_dir;
        job.track_file = o.track_file;
        job.skipped_dir = o.skipped_dir;
    } else {
        // A bag names its own folders and writes its own manifest.
        if (is_bag)
            return app::usage_error(spirula::i18n::format(
                spirula::i18n::msg::cli::extract_bag_alone, {item.input}));
        const fs::path out = out_folder(o), root = out.parent_path();
        job.image_dir = (out / item.folder).string();
        job.mask_dir = ((o.mask_dir.empty() ? root / "masks" : fs::path(o.mask_dir)) / item.folder).string();
        job.track_file = o.track_file.empty() ? (root / "tracks" / (item.folder + ".track")).string()
                                              : o.track_file;
        if (!o.skipped_dir.empty()) job.skipped_dir = (fs::path(o.skipped_dir) / item.folder).string();
    }
    job.input = item.input;
    job.quality = o.quality;
    if (job.mask_dir.empty()) job.mask_dir = (fs::path(job.image_dir).parent_path() / "masks").string();
    return 0;
}

int build_job(Item& item) {
    Options& o = item.o;
    app::FrameExtractJob& job = item.job;
    // The one device request, from the one flag: the job freezes it before the
    // decoder probe, so the decoder, the masker and the trackers agree.
    job.device = o.device;
    job.skip = o.skip;
    job.fps = std::max(o.fps, 0.0f);
    job.keep = o.keep;
    job.max_frames = o.max_frames;
    job.clip_start = o.clip_start;
    job.clip_end = o.clip_end;
    job.rotate = o.rotate;
    job.auto_rotate = o.auto_rotate;
    job.scale = o.scale;
    if (o.lut == "auto") job.lut = app::detect_log_lut(item.input);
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
    job.blur_reject = o.blur_reject;
    job.similar_bits = o.similar;
    job.threads = o.threads;
    job.decoder = o.decoder;
    job.ffmpeg_exe = o.ffmpeg;
    job.write_overlay = o.overlay;
    job.bag = o.bag;
    // A 360 file is recognised by its packing, not by its name, and only then
    // is there anything for --360 to select.
    if (o.pano_mode != "off" && !spirula::rosbag::Bag::probe(item.input)) {
        const std::atomic<bool> never{false};
        app::Pano360BuiltinGate builtin;
        if (o.decoder != app::FrameDecoder::Ffmpeg)
            builtin = [&](const std::function<void()>& decode) {
                std::string err;
                if (!sam::freeze_device(o.device, err)) return false;
                decode();
                return true;
            };
        const app::Pano360Probe probe = app::pano360_probe(item.input, o.ffmpeg, builtin, never);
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
        job.mask.validate = o.validate;
    }
    return 0;
}

// Adaptive videos of one group are measured first and share the frames their
// rates come to (app::plan_by_motion); one alone plans for itself.
int plan_groups(std::vector<Item>& items, float range, const app::FrameExtractSinks& sinks) {
    std::map<std::string, std::vector<Item*>> groups;
    for (Item& it : items)
        if (it.o.adaptive && !it.o.slam && it.o.adaptive_group != "own")
            groups[it.o.adaptive_group].push_back(&it);
    auto fail = [](const std::string& why) {
        std::fprintf(stderr, "%s\n",
                     spirula::i18n::format(spirula::i18n::msg::cli::error_line, {why}).c_str());
        return 1;
    };
    for (auto& [name, members] : groups) {
        if (members.size() < 2) continue;
        std::vector<app::MotionPlanInput> measured(members.size());
        for (size_t k = 0; k < members.size(); k++) {
            app::FrameExtractStats stats;
            std::string error;
            if (!app::scan_motion(members[k]->job, sinks, measured[k], stats, error)) return fail(error);
            const float fps = members[k]->o.fps;
            measured[k].rate = fps > 0.0f ? fps : measured[k].fps / std::max(measured[k].skip, 1);
        }
        const std::vector<std::vector<int64_t>> plans = app::plan_by_motion(measured, range);
        for (size_t k = 0; k < members.size(); k++) {
            if (plans[k].empty())
                return fail(members[k]->input + ": " + spirula::i18n::msg::log::err_capture_too_short.get());
            members[k]->job.plan = plans[k];
            std::fprintf(stderr, "%s: ", members[k]->folder.c_str());
            app::report_plan(sinks, plans[k], measured[k].frames, measured[k].fps);
        }
    }
    return 0;
}

#ifdef SS_TOOL_SFM
// The folders of a video's lenses, where a stem is one instant in all of them.
sfm::RigDef lens_rig(const Item& it) {
    sfm::RigDef rig;
    if (!it.o.sync && !it.job.pano()) return rig;
    for (const std::string& dir : app::frame_folders(it.job, it.done.tracks)) {
        sfm::RigMemberDef m;
        m.prefix = dir.empty() ? it.folder : it.folder + "/" + dir;
        rig.members.push_back(m);
    }
    rig.name = it.folder;
    if (!it.job.pano() && it.done.square && rig.members.size() == 2) rig.kind = "dual-fisheye";
    return rig;
}

// The videos, their camera tracks and rigs for `sfm --manifest`. In a manifest
// already there only these videos' entries change.
int write_manifest(const std::vector<Item>& items, const Options& base) {
    namespace C = spirula::i18n::msg::cli;
    const fs::path out = out_folder(base);
    const fs::path path = base.manifest.empty() ? out.parent_path() / "manifest.yaml" : fs::path(base.manifest);
    std::error_code ec;
    const std::string dir = fs::absolute(path, ec).parent_path().string();
    sfm::Manifest m;
    if (fs::exists(path, ec)) {
        try {
            m = sfm::manifest_read(path.string());
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s\n",
                         spirula::i18n::format(C::extract_manifest_unread, {path.string(), e.what()}).c_str());
            return 1;
        }
    }
    m.image_dir = spirula::relative_to_dir(out.string(), dir);
    for (const Item& it : items) {
        sfm::ManifestCapture c;
        for (const sfm::ManifestCapture& was : m.captures)
            if (was.prefix == it.folder) c = was;
        m.captures.erase(std::remove_if(m.captures.begin(), m.captures.end(),
                                        [&](const sfm::ManifestCapture& was) { return was.prefix == it.folder; }),
                         m.captures.end());
        c.prefix = it.folder;
        // A plain clip says nothing about itself, which the reconstruction would warn of.
        sfm::Telemetry log;
        std::string none;
        const bool sensors = sfm::telemetry_read(it.input, log, none) && !log.empty();
        c.telemetry = sensors || !sfm::video_lenses(it.input).empty()
                          ? spirula::relative_to_dir(it.input, dir) : "";
        c.track = it.o.slam && fs::exists(it.job.track_file, ec)
                      ? spirula::relative_to_dir(it.job.track_file, dir) : "";
        c.lens = !it.job.eac.is_fisheye();
        if (!c.telemetry.empty() || !c.track.empty()) m.captures.push_back(std::move(c));
        sfm::RigDef rig = lens_rig(it);
        const bool stated = std::any_of(m.rigs.begin(), m.rigs.end(),
                                        [&](const sfm::RigDef& was) { return was.name == rig.name; });
        if (rig.members.size() > 1 && !stated) m.rigs.push_back(std::move(rig));
    }
    const std::string text = sfm::manifest_write(m);
    fs::create_directories(dir, ec);
    if (!spirula::write_file_atomic(path, text.data(), text.size())) {
        std::fprintf(stderr, "%s\n",
                     spirula::i18n::format(C::extract_manifest_unwritable, {path.string()}).c_str());
        return 1;
    }
    std::fprintf(stderr, "%s\n",
                 spirula::i18n::format(C::extract_manifest_written, {path.string()}).c_str());
    return 0;
}
#endif

bool digits(std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(),
                                       [](char c) { return c >= '0' && c <= '9'; });
}

std::string output_name(const fs::path& path) {
    std::string name = path.filename().string();
    for (char& c : name) c = (char)std::tolower((unsigned char)c);
    return name;
}

bool numbered(std::string_view name) {
    const size_t n = name.find_first_not_of("0123456789");
    if (n == name.npos || n < 5) return false;
    const auto suffix = name.substr(n);
    return suffix == ".jpg" || suffix == ".png" || suffix == "_overlay.png";
}

[[noreturn]] void protect(const fs::path& path) {
    throw std::runtime_error(spirula::i18n::format(spirula::i18n::msg::cli::extract_protected,
                                                  {path.string()}));
}

using Stamps = std::map<std::string, std::string>;
using Folders = std::map<fs::path, Stamps>;

struct DirectWrites {
    std::set<std::string> names;
    std::string error;
};

std::string frame_stamp(const fs::path& file) {
    if (!fs::is_regular_file(fs::symlink_status(file)) || fs::hard_link_count(file) != 1) protect(file);
    const auto stamp = spirula::size_time_stamp(file);
    if (stamp.empty()) protect(file);
    return stamp;
}

Stamps extracted_images(const fs::path& dir, bool staged = false, DirectWrites* written = nullptr) {
    Stamps listed, frames;
    const auto status = fs::symlink_status(dir);
    if (!fs::exists(status)) return frames;
    if (!fs::is_directory(status)) protect(dir);
    const auto list = dir / ".spirula-extracted";
    const auto file = fs::symlink_status(list);
    if (fs::exists(file)) {
        if (!fs::is_regular_file(file) || fs::hard_link_count(list) != 1 || staged) protect(list);
        std::ifstream in(list, std::ios::binary);
        std::string line;
        if (!std::getline(in, line) || line != "spirula-extracted 1" || in.eof()) protect(list);
        while (std::getline(in, line)) {
            const auto space = line.find(' ');
            const auto name = line.substr(0, space);
            if (in.eof() || space == line.npos || !numbered(name)) protect(list);
            if (!listed.emplace(name, line.substr(space + 1)).second) protect(list);
        }
        if (!in.eof() || in.bad()) protect(list);
    }
    for (const auto& entry : fs::directory_iterator(dir)) {
        try {
            const auto name = output_name(entry.path());
            if (!numbered(name)) continue;
            const auto stamp = frame_stamp(entry.path());
            if (!staged && !(written && written->names.count(name))) {
                const auto it = listed.find(name);
                if (it == listed.end()) protect(entry.path());
                const auto& allowed = it->second;
                const auto split = allowed.find(' ');
                if (stamp != allowed.substr(0, split) &&
                    (split == allowed.npos || stamp != allowed.substr(split + 1))) protect(entry.path());
            }
            if (!frames.emplace(name, stamp).second) protect(entry.path());
        } catch (const std::exception& e) {
            // A late conflict must not orphan other frames already written.
            if (!written) throw;
            if (written->error.empty()) written->error = e.what();
        }
    }
    return frames;
}

void record_images(const fs::path& dir, const Stamps& frames) {
    std::string text = "spirula-extracted 1\n";
    for (const auto& [name, stamp] : frames) text += name + " " + stamp + "\n";
    const auto path = dir / ".spirula-extracted";
    if (!spirula::write_file_atomic(path, text.data(), text.size())) protect(path);
}

Folders image_folders(const fs::path& root, bool bag = false, bool staged = false) {
    Folders result;
    result[{}] = extracted_images(root, staged);
    if (fs::exists(root)) {
        for (const auto& entry : fs::directory_iterator(root)) {
            const auto name = output_name(entry.path());
            if (!bag && (name.rfind("cam", 0) != 0 || !digits(std::string_view(name).substr(3)))) continue;
            if (entry.is_symlink()) protect(entry.path());
            if (entry.is_directory()) result[name] = extracted_images(entry.path(), staged);
        }
    }
    return result;
}

std::optional<app::MaskShape> lens_mask(const app::FrameExtractJob& job) {
    if (!job.eac.valid() || job.views.empty() || job.views[0].fov != 0.0f) return {};
    return app::equirect_lens_region(job.views[0].rot, job.eac.lenses);
}

void check_masks(app::FrameExtractJob& job) {
    image_folders(job.mask_dir);
    if (fs::weakly_canonical(fs::absolute(job.image_dir)) == fs::weakly_canonical(fs::absolute(job.mask_dir))) {
        if (job.quality < 0 || job.quality > 100) protect(job.mask_dir);
        job.mask_dir = job.image_dir;
    }
}

// Extracts one video. 0, else an exit status.
int extract_item(Item& item, app::FrameExtractSinks sinks, const fs::path& staged_images = {}) {
    const Options& o = item.o;
    app::FrameExtractJob job = item.job;
    const auto region = lens_mask(job);
    if (region || !job.mask.model.empty()) check_masks(job);
    if (!job.skipped_dir.empty()) extracted_images(job.skipped_dir);
    if (!staged_images.empty()) {
        const fs::path image_dir = fs::weakly_canonical(fs::absolute(job.image_dir));
        for (std::string* path : {&job.mask_dir, &job.skipped_dir})
            if (!path->empty() && fs::weakly_canonical(fs::absolute(*path)) == image_dir)
                *path = staged_images.string();
        job.image_dir = staged_images.string();
    }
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

    std::map<fs::path, DirectWrites> written;
    app::FrameStencilRun run;
    if (region) run.frames[""] = {};
    auto remember = [&](const fs::path& path) {
        const auto dir = fs::weakly_canonical(fs::absolute(path.parent_path()));
        written[dir].names.insert(output_name(path));
    };
    const bool direct_masks = (region || !job.mask.model.empty()) &&
                              (staged_images.empty() || job.mask_dir != job.image_dir);
    if (staged_images.empty() || direct_masks || region) {
        sinks.preview = [&](const uint8_t*, int, int, const std::string& path) {
            const fs::path image(path);
            if (staged_images.empty()) remember(image);
            if (region) run.frames.at("").push_back(path);
            else if (direct_masks) {
                const auto rel = image.lexically_relative(job.image_dir);
                const auto dir = fs::path(job.mask_dir) / rel.parent_path();
                remember(dir / (image.stem().string() + ".png"));
                if (job.write_overlay) remember(dir / (image.stem().string() + "_overlay.png"));
            }
        };
    }
    if (!job.skipped_dir.empty() && (staged_images.empty() || job.skipped_dir != job.image_dir)) {
        sinks.judged = [&, report_pick = sinks.judged](const app::FramePick& p, const nn::Image& im) {
            if (report_pick) report_pick(p, im);
            if (p.verdict == app::PickVerdict::Kept) return;
            char name[64];
            std::snprintf(name, sizeof(name), "%05lld.%s", (long long)p.index,
                          job.quality >= 0 && job.quality <= 100 ? "jpg" : "png");
            remember(fs::path(job.skipped_dir) / name);
        };
    }

    app::FrameExtractStats& stats = item.done;
    std::string error;
    int rc = 0;
#ifdef SS_TOOL_SFM
    if (const char* dump = spirula::env("SLAM_SCAN")) return scan_only(job, sinks, dump);
#endif
    try {
        if (!app::extract_frames(job, sinks, stats, error)) rc = 1;
        if (!rc && region) {
            run.image_dir = job.image_dir;
            run.mask_dir = job.mask_dir;
            run.stencil.mask.border = *region;
            if (direct_masks) {
                const auto dir = fs::weakly_canonical(fs::absolute(job.mask_dir));
                auto& masks = written[dir];
                extracted_images(dir, false, &masks);
                if (!masks.error.empty()) throw std::runtime_error(masks.error);
                for (const auto& image : run.frames.at(""))
                    masks.names.insert(fs::path(image).stem().string() + ".png");
            }
            const int64_t n = app::apply_frame_stencil(run, app::FrameStencilSinks{}, error);
            if (n < 0) rc = 1;
            else std::fprintf(stderr, "360: the lens not read masked in %lld frame(s) -> %s\n",
                              (long long)n, run.mask_dir.c_str());
        }
    } catch (const std::exception& e) {
        error = e.what();
        rc = 1;
    }
    if (report) std::fclose(report);
    for (auto& [dir, files] : written) {
        try {
            const auto frames = extracted_images(dir, false, &files);
            if (!frames.empty()) record_images(dir, frames);
        } catch (const std::exception& e) {
            files.error = e.what();
        }
        if (!rc && !files.error.empty()) {
            error = files.error;
            rc = 1;
        }
    }
    if (rc) std::fprintf(stderr, "%s\n",
                         spirula::i18n::format(spirula::i18n::msg::cli::error_line, {error}).c_str());
    std::printf("%s", app::format_extract_stats(stats, item.job.image_dir,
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

int replace_item_images(Item& item, const app::FrameExtractSinks& sinks) {
    const fs::path destination(item.job.image_dir);
    struct Scratch {
        fs::path path;
        ~Scratch() { std::error_code ec; fs::remove_all(path, ec); }
    } scratch{spirula::reserve_file_directory(destination.parent_path() / ".spirula-extract")};
    if (const int bad = extract_item(item, sinks, scratch.path)) return bad;
#ifdef SS_TOOL_SFM
    if (spirula::env("SLAM_SCAN")) return 0;
#endif
    auto fresh = image_folders(scratch.path, false, true);
    const auto old = image_folders(destination);
    for (const auto& [folder, files] : old) fresh.try_emplace(folder);
    for (const auto& [folder, files] : fresh) {
        const auto dir = destination / folder;
        fs::create_directories(dir);
        const auto previous = old.find(folder);
        Stamps pending = files;
        if (previous != old.end()) {
            for (const auto& [name, stamp] : previous->second) {
                auto& entry = pending[name];
                if (!entry.empty()) entry += " ";
                entry += stamp;
            }
        }
        if (pending.empty()) continue;
        // Either version may be on disk if publication is interrupted.
        record_images(dir, pending);
        for (const auto& [name, stamp] : files) {
            const auto path = dir / name;
            if (fs::exists(fs::symlink_status(path)) &&
                (previous == old.end() || !previous->second.count(name) ||
                 frame_stamp(path) != previous->second.at(name))) protect(path);
            spirula::replace_file(scratch.path / folder / name, path);
        }
        if (previous != old.end()) {
            for (const auto& [name, stamp] : previous->second) {
                if (files.count(name)) continue;
                if (frame_stamp(dir / name) != stamp) protect(dir / name);
                fs::remove(dir / name);
            }
            record_images(dir, files);
        }
    }
    return 0;
}
}  // namespace

// Declared in sam_main.cpp's dispatcher.
int sam_cli_extract(int argc, char** argv);

int sam_cli_extract(int argc, char** argv) {
    app::program_name() += " extract";
    Options base;
    std::vector<Item> items;
    if (const int bad = parse_items(argc, argv, base, items)) return bad;
    // The device is NOT set here: a native selection is explicit in the job
    // below, which freezes it before the first decode or model load. Writing
    // SS_VK_DEVICE would leak the choice into unrelated children.
    if (base.validate) set_env("SS_VK_VALIDATION", "1");
    if (base.profile) set_env("SS_PROFILE", "1");
    app::FrameExtractSinks sinks;
    sinks.log = [](const std::string& l) { std::fprintf(stderr, "%s\n", l.c_str()); };
    try {
        std::optional<spirula::FileLock> lock;
        if (items.size() > 1) {
            const fs::path out = out_folder(base);
            fs::create_directories(out);
            lock.emplace(out / ".spirula-extract.lock");
        }
        for (Item& it : items) {
            if (const int bad = set_outputs(it)) return bad;
            image_folders(it.job.image_dir, spirula::rosbag::Bag::probe(it.input));
            if (!it.job.skipped_dir.empty()) extracted_images(it.job.skipped_dir);
            if (!it.o.model.empty()) check_masks(it.job);
        }
        for (Item& it : items) {
            if (const int bad = build_job(it)) return bad;
            if (lens_mask(it.job)) check_masks(it.job);
        }
        if (items.size() == 1) return extract_item(items.front(), sinks);
        if (const int bad = plan_groups(items, base.adaptive_range, sinks)) return bad;
        for (size_t i = 0; i < items.size(); i++) {
            std::fprintf(stderr, "[%zu/%zu] %s -> %s\n", i + 1, items.size(), items[i].input.c_str(),
                         items[i].job.image_dir.c_str());
            if (const int bad = replace_item_images(items[i], sinks)) return bad;
        }
#ifdef SS_TOOL_SFM
        return write_manifest(items, base);
#endif
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", spirula::i18n::format(spirula::i18n::msg::cli::error_line, {e.what()}).c_str());
        return 1;
    }
    return 0;
}
