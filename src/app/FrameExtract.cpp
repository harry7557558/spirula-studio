// FrameExtract.cpp -- see app/FrameExtract.h.
//
// Which decoder runs, and what happens to a frame once it has chosen one
// (app/FrameDecode.h): the select/mask/write loop is the part worth having
// exactly once, whichever decoder and front end drive it.

#include "app/FrameExtract.h"
#include "app/BagDecode.h"
#include "app/CubeLut.h"

#include "app/FrameDecode.h"
#include "app/FrameMotion.h"
#include "app/GreyQueue.h"
#ifdef SS_TOOL_SFM
#include "app/BagLidar.h"
#include "app/BagRig.h"
#include "app/LidarDataset.h"
#include "app/FrameTrack.h"
#include "app/TrackFile.h"
#endif
#include "app/WriterPool.h"
#include "app/gui/Subprocess.h"
#include "core/Env.h"
#include "core/HardwareThreads.h"
#include "i18n/catalog/Data.h"
#include "i18n/catalog/Log.h"
#include "i18n/catalog/MaskEdit.h"
#include "i18n/catalog/Rosbag.h"
#include "nn/core/Log.h"
#include "nn/Device.h"
#include "nn/io/Image.h"
#include "sam/Sam.h"
#include "sfm/core/Exif.h"
#include "sfm/core/Telemetry.h"
#ifdef SS_HAVE_VIDEO
#include "video/Video.h"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <filesystem>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace app {

namespace lmsg = spirula::i18n::msg::log;

void log_line(const FrameExtractSinks& sinks, const std::string& s) {
    if (sinks.log) sinks.log(s);
    else NN_LOG_ERROR("%s\n", s.c_str());
}

// What the plan came out as, for the log and for whatever is drawing it.
void report_plan(const FrameExtractSinks& sinks, const std::vector<int64_t>& plan,
                 int64_t frames, double fps, bool tracked) {
    if (plan.empty()) return;
    int64_t tightest = frames, widest = 0;
    for (size_t i = 1; i < plan.size(); i++) {
        const int64_t gap = plan[i] - plan[i - 1];
        tightest = std::min(tightest, gap);
        widest = std::max(widest, gap);
    }
    auto rate = [&](int64_t gap) {
        return std::round((gap > 0 ? fps / (double)gap : fps) * 100.0) / 100.0;
    };
    log_line(sinks,
             spirula::i18n::format(tracked ? lmsg::track_plan : lmsg::motion_plan,
                                   {(long long)plan.size(), rate(widest), rate(tightest)}));
    if (sinks.planned) sinks.planned(plan, frames);
}

namespace {

using app::WriteJob;
using app::WriterPool;

// ---------------------------------------------------------------------------
// Which decoder
// ---------------------------------------------------------------------------

struct Decoder {
    bool builtin = false;
    std::unique_lock<std::mutex> video_lock;
    VideoFacts facts;                          // ffmpeg's probe, when not built-in
    std::vector<std::pair<int, int>> sizes;    // one per track
};

bool cancelled(const FrameExtractSinks& sinks, std::string& error) {
    if (!sinks.cancel || !sinks.cancel->load()) return false;
    error = "cancelled";
    return true;
}

#ifdef SS_HAVE_VIDEO
// `run`, an in-process decode. A lost device sets `lost` and gets no ffmpeg
// in its place: the user picks the remedy. The driver's words go to the log.
template <class Run>
bool builtin_decode(const FrameExtractSinks& sinks, std::string& error, bool& lost,
                    Run&& run) {
    bool ok = false;
    try {
        ok = run();
    } catch (const std::exception& e) {
        if (!nn::device_lost()) throw;
        error = e.what();
    }
    lost = !ok && nn::device_lost();
    if (lost) {
        log_line(sinks, error);
        error = lmsg::err_video_gpu_lost.get();
    }
    return ok;
}
#endif

bool use_ffmpeg(const FrameExtractJob& job, const FrameExtractSinks& sinks,
                Decoder& d, const std::string& why, std::string& error) {
    // ffmpeg still uses the shared GPU stream for blur scoring and masking.
    if (d.video_lock.owns_lock() && job.blur_reject <= 0 && job.mask.model.empty())
        d.video_lock.unlock();
    if (cancelled(sinks, error)) return false;
    if (!gui::command_exists(job.ffmpeg_exe)) {
        error = ffmpeg_missing_text(job.ffmpeg_exe, job.ffmpeg_path_at,
                                    job.decoder == FrameDecoder::Ffmpeg ? "" : why);
        return false;
    }
    if (job.decoder == FrameDecoder::Auto)
        log_line(sinks, spirula::i18n::format(lmsg::decode_fallback_ffmpeg, {why}));
    error.clear();
    Decoder ff;
    ff.video_lock = std::move(d.video_lock);
    static const std::atomic<bool> never{false};
    ffmpeg_probe_video(job.ffmpeg_exe, job.input, ff.facts,
                       sinks.cancel ? *sinks.cancel : never);
    if (cancelled(sinks, error)) return false;
    ff.sizes = ff.facts.tracks;
    if (ff.sizes.empty()) {
        error = ffmpeg_failure_text(job.ffmpeg_exe, ff.facts.error, job.ffmpeg_path_at,
                                    sinks.cancel ? *sinks.cancel : never);
        if (error.empty()) error = "no video track in " + job.input;
        return false;
    }
    d = std::move(ff);
    return true;
}

// Freeze the requested device before availability() creates its context.
bool pick_decoder(const FrameExtractJob& job, const FrameExtractSinks& sinks,
                  Decoder& d, std::string& error) {
    if (cancelled(sinks, error)) return false;
    std::string why = "this build has no in-process video decoder"
                      " (-DSS_ENABLE_PATENTED=OFF)";
    bool uses_gpu = job.blur_reject > 0 || !job.mask.model.empty();
#ifdef SS_HAVE_VIDEO
    uses_gpu = uses_gpu || job.decoder != FrameDecoder::Ffmpeg;
#endif
    if (uses_gpu) {
        static std::mutex video_mutex;
        d.video_lock = std::unique_lock<std::mutex>(video_mutex);
        if (cancelled(sinks, error)) return false;
    }
    if (job.decoder != FrameDecoder::Ffmpeg) {
#ifdef SS_HAVE_VIDEO
        why = video_decode_availability();
        if (cancelled(sinks, error)) return false;
        if (why.empty()) {
            d.sizes = video_track_sizes(job.input, why);
            if (cancelled(sinks, error)) return false;
            if (!d.sizes.empty()) {
                d.builtin = true;
                return true;
            }
            if (why.empty()) why = "no video track in " + job.input;
        }
#endif
        if (job.decoder == FrameDecoder::Builtin) {
            error = why;
            return false;
        }
    }
    return use_ffmpeg(job, sinks, d, why, error);
}

// A rate asked for, as this file's spacing.
bool apply_rate(FrameExtractJob& job, const Decoder& d, bool keep_given, std::string& error) {
    if (!(job.fps > 0)) return true;
    double source = d.facts.fps;
#ifdef SS_HAVE_VIDEO
    if (d.builtin) {
        video::VideoProbe probe;
        if (!video::probe_video(job.input, probe, error)) return false;
        source = probe.fps;
    }
#else
    (void)error;
#endif
    job.skip = frame_skip(job.fps, source > 1.0 ? source : 30.0);
    if (!keep_given) job.keep = (int)(0.5 * job.skip + 0.5);
    return true;
}

// A grey scan through whichever decoder `d` is; a built-in one that cannot
// start falls back to ffmpeg, as the extraction itself does.
bool decode_grey(const FrameExtractJob& job, const FrameExtractSinks& sinks, Decoder& d,
                 const std::vector<int>& tracks, const GreyPlan& plan, const GreySink& on_frame,
                 int64_t& last, std::string& error) {
#ifdef SS_HAVE_VIDEO
    if (d.builtin) {
        bool startup_failed = false, lost = false;
        if (builtin_decode(sinks, error, lost, [&] {
                return decode_grey_vulkan(job, sinks, tracks, plan, on_frame, last, error,
                                          startup_failed);
            }))
            return true;
        if (lost || !startup_failed || job.decoder != FrameDecoder::Auto) return false;
        const std::string why = error;
        if (!use_ffmpeg(job, sinks, d, why, error)) return false;
    }
#endif
    return decode_grey_ffmpeg(job, sinks, d.facts, tracks, plan, on_frame, last, error);
}

// Pass one of an adaptive run: the view change along ONE track, measured as
// the frames arrive (app/FrameMotion.h).
using GreyRun = std::function<bool(const std::vector<int>& tracks, const GreyPlan& plan,
                                   const GreySink& on_frame, int64_t& last, std::string& error)>;

// `counted`: the decoder states the source's frame count, which then stands.
bool measure_motion_by(const FrameExtractJob& job, const FrameExtractSinks& sinks,
                       const GreyRun& run, bool counted, int track, int tracks,
                       MotionPlanInput& out, FrameExtractStats& t, std::string& error) {
    if (cancelled(sinks, error)) return false;
    const double t_start = nn::now_ms();
    MotionOptions mo;
    std::unique_ptr<MotionTracker> tracker;
    GreySource source;
    const GreyPlan plan = [&](const GreySource& src) {
        source = src;
        // A capture that sees the whole sphere: the 360 packing, or the two
        // square tracks every dual-fisheye camera writes.
        if (job.eac.valid()) mo.view = MotionView::Packed360;
        else if (tracks >= 2 && src.sizes[0].first == src.sizes[0].second)
            mo.view = MotionView::Fisheye;
        mo.eac = job.eac;
        mo.out_fov = mo.view == MotionView::Fisheye ? mo.circle_fov : motion_out_fov(job.views);
        motion_frame_size(mo.view, src.sizes[0].first, src.sizes[0].second, mo.width, mo.height);
        tracker = std::make_unique<MotionTracker>(mo);
        GreyFormat fmt;
        fmt.sizes = {{mo.width, mo.height}};
        // 15 samples a second is enough to follow a walk, but never coarser than
        // a third of the spacing being planned: a gap can only land on a sample.
        fmt.stride = std::max(
            1, std::min((int)std::lround(src.fps / 15.0), std::max(1, job.skip / 3)));
        return fmt;
    };
    size_t reported = 0;
    GreyQueue queue(
        [&](GreyInstant& at) {
            const int64_t index = at.index;
            tracker->track(at.grey[0].data(), index);
            ++t.analyzed;
            // Read on the thread that appended them; finish() may still revise
            // what is already out.
            if (sinks.measured)
                for (; reported < tracker->costs().size(); reported++)
                    sinks.measured(tracker->ends()[reported], source.frames,
                                   tracker->costs()[reported]);
        },
        3);
    int64_t last = -1;
    const bool ok = run({track}, plan, queue.sink(), last, error);
    queue.finish();
    if (!ok) return false;
    if (!tracker) {
        error = "no frame of " + job.input + " could be read";
        return false;
    }
    tracker->finish();
    out.cost = tracker->costs();
    out.step = tracker->steps();
    out.ends = tracker->ends();
    // The container's count where it states one; a clip's end stops an ffmpeg
    // decode short of the whole video's.
    const FrameSpan& span = source.span;
    if (counted) out.frames = source.frames > 0 ? source.frames : last + 1;
    else out.frames = span.end >= 0 ? std::max<int64_t>(span.end, source.frames) : last + 1;
    if (span.first > 0 || span.end >= 0) out.span = span.length(out.frames);
    out.skip = job.skip;
    out.window = std::max(job.keep, 1);
    out.max_frames = job.max_frames;
    out.fps = source.fps;
    out.view = mo.view;
    out.out_fov = mo.out_fov;
    t.plan = nn::now_ms() - t_start;
    return true;
}

bool measure_motion(const FrameExtractJob& job, const FrameExtractSinks& sinks,
                    Decoder& d, int track, int tracks, MotionPlanInput& out,
                    FrameExtractStats& t, std::string& error) {
    if (track < 0 || track >= (int)d.sizes.size()) {
        error = "no video track " + std::to_string(track) + " in " + job.input;
        return false;
    }
    const GreyRun run = [&](const std::vector<int>& tr, const GreyPlan& plan,
                            const GreySink& on_frame, int64_t& last, std::string& err) {
        return decode_grey(job, sinks, d, tr, plan, on_frame, last, err);
    };
    return measure_motion_by(job, sinks, run, d.builtin, track, tracks, out, t, error);
}

// The tracks' chosen instants, from whichever decoder `d` is.
using Decode = std::function<bool(const std::vector<int>& tracks, bool convert,
                                  const InstantSink& on_frame)>;

// The exposure the camera logged for a source frame, as the EXIF block its
// JPEG carries for --ppisp-exposure-from-exif. Timed on the telemetry's
// clock as SfM times the same frame (sfm/core/Telemetry.h).
class FrameExposure {
public:
    explicit FrameExposure(const std::string& video) {
#ifdef SS_TOOL_SFM
        sfm::Telemetry t;
        std::string err;
        if (!sfm::telemetry_read(video, t, err) || !(t.video_fps > 0)) return;
        fps_ = t.video_fps;
        frame_times_ = std::move(t.frame_times);
        exp_ = std::move(t.exposure);
        std::stable_sort(exp_.begin(), exp_.end(),
                         [](const sfm::TelemetryExposure& a,
                            const sfm::TelemetryExposure& b) { return a.t < b.t; });
#else
        (void)video;
#endif
    }
    bool empty() const { return exp_.empty(); }
    std::vector<uint8_t> exif(int64_t index) const {
        if (exp_.empty()) return {};
        const double t = sfm::telemetry_frame_time(frame_times_, fps_, index);
        auto it = std::lower_bound(exp_.begin(), exp_.end(), t,
                                   [](const sfm::TelemetryExposure& e, double v) {
                                       return e.t < v;
                                   });
        if (it == exp_.end() || (it != exp_.begin() && t - (it - 1)->t < it->t - t)) --it;
        if (std::fabs(it->t - t) > 0.5) return {};
        return sfm::exifExposureSegment(it->shutter, it->fnum, it->iso);
    }

private:
    std::vector<sfm::TelemetryExposure> exp_;
    std::vector<double> frame_times_;
    double fps_ = 0;
};

}  // namespace

bool scan_motion(const FrameExtractJob& job_in, const FrameExtractSinks& sinks,
                 MotionPlanInput& out, FrameExtractStats& stats,
                 std::string& error) {
    error.clear();
    if (cancelled(sinks, error)) return false;
    FrameExtractJob job = job_in;
    if (!sam::freeze_device(job.device, error)) return false;
    Decoder d;
    if (!pick_decoder(job, sinks, d, error)) return false;
    if (!apply_rate(job, d, job.keep >= 0, error)) return false;
    const int n = (int)d.sizes.size();
    stats.tracks = n;
    return measure_motion(job, sinks, d, job.track >= 0 ? job.track : 0, n, out,
                          stats, error);
}

std::string track_file_for(const FrameExtractJob& job) {
    if (!job.track_file.empty()) return job.track_file;
    fs::path dir(job.image_dir);
    if (dir.filename().empty()) dir = dir.parent_path();
    return (dir.parent_path() / "tracks" / (dir.filename().string() + ".track")).string();
}

#ifdef SS_TOOL_SFM
// The dataset a job's image folder is in.
static fs::path job_dataset_dir(const FrameExtractJob& job) {
    fs::path dir(job.image_dir);
    if (dir.filename().empty()) dir = dir.parent_path();
    return dir.parent_path();
}

namespace {

bool track_with(const FrameExtractJob& job, const FrameExtractSinks& sinks, Decoder& d,
                TrackScan& out, std::string& error) {
    const GreyDecode decode = [&](const std::vector<int>& tracks, const GreyPlan& plan,
                                  const GreySink& on_frame, int64_t& last, std::string& err) {
        return decode_grey(job, sinks, d, tracks, plan, on_frame, last, err);
    };
    FrameLook look = job;
    look.packed_lenses = std::max(look.packed_lenses, job.track_lenses);
    const bool equirect = job.slam_lens.equirect && look.packed_lenses < 2 && !look.eac.valid() &&
                          d.sizes.size() == 1;
    // Nobody said: the file does, as it does for whoever cuts its frames apart.
    if (!equirect && look.packed_lenses < 2 && d.sizes.size() == 1 && !look.pano())
        look.packed_lenses = file_packed_lenses(job.input, d.sizes[0].first, d.sizes[0].second);
    if (look.packed_lenses < 2) look.packed_lenses = 0;
    // ffmpeg turns the picture by the container's matrix itself, so the
    // job's turn lacks it; the track is told the whole turn of what is written.
    const size_t first = (size_t)std::max(job.track, 0);
    if (!d.builtin && look.auto_rotate && !look.pano() && first < d.facts.turns.size())
        look.rotate = (look.rotate + d.facts.turns[first]) % 360;
    if (equirect && look.rotate % 360 == 0)
        pano360_place(Pano360Packing::Sphere, d.sizes[0].first, d.sizes[0].second, {},
                      look.eac);
    return track_camera(job.input, d.sizes, job.track, look, job.slam_lens, decode, out, error,
                        sinks.tracking, job.slam_drawn.empty() ? nullptr : &job.slam_drawn);
}

// What the reconstruction will make of a track, said where the user is
// looking: a track that only suggests pairs looks the same in the list.
void say_track_use(const FrameExtractSinks& sinks, const TrackScan& scan,
                   FrameExtractStats& stats) {
    const sfm::slam::Trajectory& tr = scan.trajectory;
    int64_t posed = 0, metric = 0;
    for (const sfm::slam::TrackedFrame& f : tr.frames) {
        if (f.chunk < 0 || f.status != sfm::slam::FrameStatus::Tracked) continue;
        posed++;
        metric += tr.chunks[(size_t)f.chunk].metric ? 1 : 0;
    }
    if (tr.ranged && metric > 0) {
        stats.track_metric += metric;
        log_line(sinks, spirula::i18n::format(spirula::i18n::msg::rosbag::lidar_track_poses, {(long long)metric}));
    } else if (!tr.lens_from_file || metric == 0) {
        log_line(sinks, spirula::i18n::format(lmsg::track_poses_unscaled, {(long long)posed}));
    } else {
        stats.track_metric += metric;
        log_line(sinks, spirula::i18n::format(lmsg::track_poses,
                                              {(long long)metric, (long long)posed}));
    }
}

// How the frames will be kept, for a panel that draws the plan as the track grows.
void say_plan_rule(const FrameExtractJob& job, bool keep_given, const FrameExtractSinks& sinks) {
    if (!sinks.tracking) return;
    TrackLivePlanRule rule;
    rule.overlap = std::min(0.98, std::max(0.0, (double)job.slam_overlap));
    rule.keep = keep_given ? std::max(job.keep, 1) : 1;
    rule.fallback = job.slam_fallback;
    sinks.tracking->setPlanRule(rule);
}

// The frames a tracked video keeps, and its track on disk. `keep` is the
// sharpness window, settled here when the caller left it to the spacing.
using FollowCamera = std::function<bool(TrackScan& out, std::string& error)>;
// `restate`, when given, has the followed track before anything goes by it.
using RestateTrack = std::function<void(TrackScan& scan)>;
bool plan_from_track(FrameExtractJob& job, bool keep_given, const FrameExtractSinks& sinks,
                     const FollowCamera& follow, const std::string& file,
                     std::vector<int64_t>& plan, FrameExtractStats& stats, std::string& error,
                     const RestateTrack& restate = nullptr) {
    TrackScan scan;
    say_plan_rule(job, keep_given, sinks);
    if (!follow(scan, error)) return false;
    log_line(sinks, spirula::i18n::format(
                        lmsg::track_summary,
                        {(long long)scan.stats.tracked, (long long)scan.stats.frames,
                         (long long)scan.trajectory.chunks.size(), std::round(scan.seconds * 10.0) / 10.0}));
    if (restate) restate(scan);
    const sfm::slam::Trajectory& tr = scan.trajectory;
    stats.track += scan.seconds * 1000.0;
    stats.tracked += scan.stats.tracked;
    stats.track_chunks += (int)tr.chunks.size();
    const double fps = scan.fps > 1.0 ? scan.fps : 30.0;
    if (!keep_given) job.keep = std::max(1, (int)std::lround(0.1 * fps));
    const int64_t min_gap = std::max<int64_t>(std::max(job.keep, 1), (int64_t)std::ceil(fps / 10.0));
    const int64_t fallback = std::max<int64_t>(
        min_gap, job.slam_fallback > 0 ? job.slam_fallback : (int64_t)std::lround(0.5 * fps));
    // A cap on the count is met by sharing less: the spacing stays by view.
    double overlap = std::min(0.98, std::max(0.0, (double)job.slam_overlap));
    plan = sfm::slam::planByOverlap(tr, overlap, scan.fov, min_gap, fallback);
    for (int it = 0; it < 24 && job.max_frames > 0 && (int)plan.size() > job.max_frames; it++) {
        overlap = 1.0 - (1.0 - overlap) * 1.15;
        plan = sfm::slam::planByOverlap(tr, overlap, scan.fov, min_gap, fallback);
    }
    if (plan.empty()) {
        error = "the camera could not be followed through " + job.input;
        return false;
    }
    say_track_use(sinks, scan, stats);
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);
    if (!sfm::slam::writeTrajectory(file, tr))
        log_line(sinks, spirula::i18n::format(lmsg::track_unwritable, {file}));
    stats.planned += (int64_t)plan.size();
    if (sinks.tracking) {
        // Only for looking at: a run without it loses nothing.
        write_track_map(file, *sinks.tracking);
        sinks.tracking->setPlan(plan, true);
    }
    report_plan(sinks, plan, scan.frames, fps, /*tracked=*/true);
    // The plan names the frame the picture moved least in; the sharpness
    // window closes after it, so that frame sits in the window's middle.
    for (int64_t& end : plan) end += (std::max(job.keep, 1) - 1) / 2;
    return true;
}

}  // namespace

bool scan_track(const FrameExtractJob& job, const FrameExtractSinks& sinks,
                TrackScan& out, std::string& error) {
    error.clear();
    if (cancelled(sinks, error)) return false;
    if (!sam::freeze_device(job.device, error)) return false;
    Decoder d;
    if (!pick_decoder(job, sinks, d, error)) return false;
    FrameExtractJob turned = job;
#ifdef SS_HAVE_VIDEO
    bool mixed = false;
    if (d.builtin) fold_auto_rotate(job.input, {}, turned, mixed);
#endif
    return track_with(turned, sinks, d, out, error);
}
#endif

namespace {

// ---------------------------------------------------------------------------
// What a chosen instant becomes
// ---------------------------------------------------------------------------

// One track into one folder, masked on the way when there is a masker.
bool extract_track(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                   const Decode& decode, int track, const fs::path& image_dir,
                   const fs::path& mask_dir, sam::Masker* masker,
                   const FrameExposure& exposure, WriterPool& pool,
                   FrameExtractStats& t) {
    fs::create_directories(image_dir);
    if (masker) fs::create_directories(mask_dir);
    const bool jpeg = o.quality >= 0 && o.quality <= 100;
    auto on_frame = [&](std::vector<nn::Image>& imgs, int64_t index, std::string&) {
        nn::Image& image = imgs[0];
        char stem[64];
        std::snprintf(stem, sizeof(stem), "%05lld", (long long)index);
        if (masker) {
            const double t0 = nn::now_ms();
            sam::Mask mask;
            sam::Result overlay;
            // The decoded index, not the written one: a click was drawn on a
            // frame of the video, and only one frame per sharpness window
            // survives to be written.
            if (masker->run(image, mask, o.write_overlay ? &overlay : nullptr, index)) {
                t.mask += nn::now_ms() - t0;
                WriteJob mj;
                mj.mask = std::move(mask);
                mj.path = (mask_dir / (std::string(stem) + ".png")).string();
                pool.submit(std::move(mj));
                if (o.write_overlay) {
                    const std::string path =
                        (mask_dir / (std::string(stem) + "_overlay.png")).string();
                    if (!sam::save_overlay_png(image, overlay, path))
                        log_line(sinks, spirula::i18n::format(
                                            spirula::i18n::msg::maskedit::err_write, {path}));
                }
            } else {
                log_line(sinks, "frame " + std::to_string(index) +
                                    ": masking failed: " + masker->lastError());
            }
        }
        WriteJob job;
        job.path = (image_dir / (std::string(stem) + (jpeg ? ".jpg" : ".png"))).string();
        if (sinks.preview && image.channels == 3)
            sinks.preview(image.data.data(), image.width, image.height, job.path);
        job.quality = o.quality;
        job.exif = exposure.exif(index);
        job.image = std::move(image);
        const double t0 = nn::now_ms();
        pool.submit(std::move(job));
        t.submit += nn::now_ms() - t0;
        ++t.written;
        return true;
    };
    return decode({track}, true, on_frame);
}

// A 360 file's tracks, laid out as one canvas and resampled into every view.
bool extract_pair(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                  const Decode& decode, const Decoder& d, const fs::path& image_dir,
                  const FrameExposure& exposure, WriterPool& pool,
                  FrameExtractStats& t, std::string& error) {
    const std::vector<int> want = pano360_needs_track1(o.eac)
                                      ? std::vector<int>{0, 1}
                                      : std::vector<int>{0};
    for (size_t k = 0; k < want.size(); k++) {
        if (k < d.sizes.size() && d.sizes[k].first == o.eac.track_w &&
            d.sizes[k].second == o.eac.track_h)
            continue;
        error = "track " + std::to_string(k) + " is not the size the 360 layout"
                " was detected at";
        return false;
    }
    std::vector<Pano360Remap> maps(o.views.size());
    for (size_t i = 0; i < o.views.size(); i++) {
        pano360_remap(o.eac, o.views[i], maps[i]);
        fs::create_directories(image_dir / o.views[i].dir);
    }
    std::vector<uint8_t> canvas((size_t)o.eac.canvasW() * o.eac.canvasH() * 3);
    const bool jpeg = o.quality >= 0 && o.quality <= 100;

    auto on_frame = [&](std::vector<nn::Image>& track, int64_t index, std::string& err) {
        for (size_t k = 0; k < track.size(); k++)
            if (track[k].width != o.eac.track_w || track[k].height != o.eac.track_h) {
                err = "track " + std::to_string(k) + " decoded at another size";
                return false;
            }
        double t0 = nn::now_ms();
        pano360_canvas(o.eac, track[0].data.data(),
                       track.size() > 1 ? track[1].data.data() : nullptr,
                       canvas.data());
        t.convert += nn::now_ms() - t0;
        char stem[64];
        std::snprintf(stem, sizeof(stem), "%05lld", (long long)index);
        const std::vector<uint8_t> exif = exposure.exif(index);
        for (size_t i = 0; i < o.views.size(); i++) {
            t0 = nn::now_ms();
            WriteJob job;
            job.image.width = maps[i].width;
            job.image.height = maps[i].height;
            job.image.channels = 3;
            job.image.data.resize((size_t)maps[i].width * maps[i].height * 3);
            pano360_apply(maps[i], canvas.data(), o.eac.canvasW(), o.eac.canvasH(), 0,
                          job.image.data.data());
            t.convert += nn::now_ms() - t0;
            job.path = (image_dir / o.views[i].dir /
                        (std::string(stem) + (jpeg ? ".jpg" : ".png"))).string();
            job.quality = o.quality;
            job.exif = exif;
            if (sinks.preview)
                sinks.preview(job.image.data.data(), job.image.width, job.image.height,
                              job.path);
            t0 = nn::now_ms();
            pool.submit(std::move(job));
            t.submit += nn::now_ms() - t0;
            // Per view, not per frame: the count is what the progress bar is
            // scaled against, and a plan writes six files here.
            ++t.written;
        }
        return true;
    };
    return decode(want, false, on_frame);
}

// Every track of a multi-lens file at the same instants, one folder per
// track: the rig the frames of one stem form is then a rig in fact.
bool extract_synced(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                    const Decode& decode, const std::vector<int>& tracks,
                    const fs::path& base, const FrameExposure& exposure,
                    WriterPool& pool, FrameExtractStats& t) {
    std::vector<fs::path> dirs;
    for (size_t k = 0; k < tracks.size(); k++) {
        dirs.push_back(base / ("cam" + std::to_string(k)));
        fs::create_directories(dirs.back());
        log_line(sinks, "track " + std::to_string(tracks[k]) + " -> " + dirs.back().string());
    }
    const bool jpeg = o.quality >= 0 && o.quality <= 100;
    auto on_frame = [&](std::vector<nn::Image>& imgs, int64_t index, std::string&) {
        char stem[64];
        std::snprintf(stem, sizeof(stem), "%05lld", (long long)index);
        const std::vector<uint8_t> exif = exposure.exif(index);
        for (size_t k = 0; k < imgs.size(); k++) {
            WriteJob job;
            job.path = (dirs[k] / (std::string(stem) + (jpeg ? ".jpg" : ".png"))).string();
            if (sinks.preview && imgs[k].channels == 3)
                sinks.preview(imgs[k].data.data(), imgs[k].width, imgs[k].height, job.path);
            job.quality = o.quality;
            job.exif = exif;
            job.image = std::move(imgs[k]);
            const double t0 = nn::now_ms();
            pool.submit(std::move(job));
            t.submit += nn::now_ms() - t0;
            ++t.written;
        }
        return true;
    };
    return decode(tracks, true, on_frame);
}

// A bag's camera topics, a folder each, group by group (app/BagDecode.h),
// with the sensor logs and manifest the reconstruction reads them by.
bool extract_bag(FrameExtractJob& job, bool keep_given, const FrameExtractSinks& sinks_in,
                 FrameExtractStats& stats, std::string& error) {
    namespace rb = spirula::rosbag;
    namespace rmsg = spirula::i18n::msg::rosbag;
    using spirula::i18n::format;
    if (job.pano() || job.packed_lenses >= 2 || job.track_lenses >= 2) {
        error = rmsg::err_bag_look.get();
        return false;
    }
    if (!job.mask.model.empty()) {
        error = rmsg::err_bag_mask.get();
        return false;
    }
    auto bag = std::make_shared<rb::Bag>();
    if (!bag->open(job.input, error)) return false;
    log_line(sinks_in, format(rmsg::scanning, {job.input}));
    auto scan = std::make_shared<rb::BagScan>();
    rb::ScanOptions so;
    so.cancel = sinks_in.cancel;
    if (!rb::scan_bag(*bag, *scan, error, so)) return false;
    for (const std::string& n : scan->notes) log_line(sinks_in, n);
    BagLayout layout;
    // A bag of a LiDAR alone has no pictures to write, only its cloud.
    bool lidar_only = false;
#ifdef SS_TOOL_SFM
    lidar_only = scan->cameras().empty() && job.bag.lidar != "none" &&
                 (job.bag.lidar != "auto" || rb::default_lidar(*scan) >= 0);
#endif
    if (!lidar_only && !bag_layout(bag, scan, job.bag, layout, error)) return false;
    const std::string sensor_dir = bag_sensor_dir(job);
    if (!lidar_only && !write_bag_sensors(layout, job, sensor_dir, error)) return false;
    for (const std::string& n : layout.notes) log_line(sinks_in, n);
    if (layout.imu >= 0)
        log_line(sinks_in, format(rmsg::imu_used, {scan->topics[(size_t)layout.imu].topic}));
    if (layout.gps >= 0)
        log_line(sinks_in, format(rmsg::gps_used, {scan->topics[(size_t)layout.gps].topic}));
    if (!job.lut.empty()) {
        std::shared_ptr<const CubeLut> lut = cube_lut_cached(job.lut, error);
        if (!lut) return false;
        log_line(sinks_in, format(lmsg::video_lut_applied, {lut_display_name(job.lut)}));
    }

    stats.tracks = 0;
    for (const BagTracks& g : layout.groups) stats.tracks += (int)g.topics.size();

    // The job as one group's frames are spaced: by the bag's rate where one was asked for.
    auto group_job = [&](const BagTracks& g) {
        FrameExtractJob gj = job;
        if (gj.fps > 0) {
            gj.skip = frame_skip(gj.fps, g.fps);
            gj.slam_fallback = gj.skip;
            if (!keep_given) gj.keep = (int)(0.5 * gj.skip + 0.5);
            if (!gj.slam) gj.keep = std::min(gj.keep, gj.skip);
        }
        return gj;
    };
    // ---- the LiDAR, with the cameras that ride it ----
#ifdef SS_TOOL_SFM
    BagLidarPass lidar;
    BagLidarRun lidar_run;
    std::unique_ptr<BagRigRide> rig;
    bool has_lidar = false;
    // A camera's own track over the whole bag, where placing it late already made one.
    std::vector<std::vector<std::shared_ptr<TrackScan>>> own_tracks(layout.groups.size());
    for (size_t gi = 0; gi < layout.groups.size(); gi++) own_tracks[gi].resize(layout.groups[gi].topics.size());
    const fs::path lidar_dir =
        job.bag.lidar_dir.empty() ? job_dataset_dir(job) / "lidar" : fs::path(job.bag.lidar_dir);
    // A camera's frame times, seconds from the LiDAR pass's epoch.
    auto lidar_times = [&](const BagTracks& g, size_t k) {
        const double shift = rb::clock_shift_s(*scan, lidar_run.pass.lidar, g.topics[k]);
        std::vector<double> at(g.stamps[k].size());
        for (size_t i = 0; i < at.size(); i++)
            at[i] = (double)(g.stamps[k][i] - lidar_run.pass.t0_ns) * 1e-9 + shift;
        return at;
    };
    // A camera is followed in the model given for it, else in what its
    // CameraInfo or name says; a shape stated for the job is the first's.
    auto camera_job = [&](size_t gi, size_t k) {
        const BagTracks& g = layout.groups[gi];
        const rb::TopicScan& topic = scan->topics[(size_t)g.topics[k]];
        FrameExtractJob kj = job;
        if (gi > 0 || k > 0) kj.slam_lens = StatedLens{};
        std::string model = job.bag.model_for(topic.topic, g.folders[k]);
        if (model.empty() && !kj.slam_lens.fisheye && !kj.slam_lens.equirect)
            model = rb::topic_lens_model(topic, job.bag.calibration);
        if (!model.empty()) {
            kj.slam_lens.fisheye = model.find("fisheye") != std::string::npos;
            kj.slam_lens.equirect = model == "equirectangular";
        }
        return kj;
    };
    auto sensor_log = [&](const BagTracks& g, size_t k) {
        return g.sensors.size() <= k || g.sensors[k].empty() ? job.input : g.sensors[k];
    };
    if (job.bag.lidar != "none" && (job.bag.lidar != "auto" || rb::default_lidar(*scan) >= 0)) {
        BagLidarOptions lo;
        if (job.bag.lidar != "auto") lo.lidar_topic = job.bag.lidar;
        if (job.bag.lidar_imu != "auto") lo.imu_topic = job.bag.lidar_imu;
        // The part of the bag kept is the LiDAR's too: its sweeps from a
        // second before the first frame read to a second past the last.
        int clip_lidar = -1, clip_imu = -1;
        std::string no_topic;
        if (lidar_only) {
            lo.begin_s = job.clip_start;
            lo.end_s = job.clip_end;
        } else if ((job.clip_start > 0 || job.clip_end > 0) && !layout.groups.empty() &&
                   bag_lidar_topics(*scan, lo, clip_lidar, clip_imu, no_topic)) {
            const BagTracks& g = layout.groups[0];
            const FrameSpan span = clip_frames(job, g.fps);
            const std::vector<int64_t>& lidar_stamps = scan->topics[(size_t)clip_lidar].stamps;
            const int64_t t0 = *std::min_element(lidar_stamps.begin(), lidar_stamps.end());
            const double shift = rb::clock_shift_s(*scan, clip_lidar, g.topics[0]);
            const int64_t stems = (int64_t)g.stamps[0].size();
            const int64_t last = (span.end >= 0 ? std::min(span.end, stems) : stems) - 1;
            auto second = [&](int64_t stem) { return (double)(g.stamps[0][(size_t)stem] - t0) * 1e-9 + shift; };
            if (span.first > 0 && span.first < stems) lo.begin_s = std::max(0.0, second(span.first) - 1.0);
            if (span.end >= 0 && last >= 0) lo.end_s = std::max(lo.begin_s + 1.0, second(last) + 1.0);
        }
        BagLidarSinks ls;
        ls.log = [&](const std::string& line) { log_line(sinks_in, line); };
        ls.progress = sinks_in.ranging;
        ls.cancel = sinks_in.cancel;
        auto stopped = [&] { return sinks_in.cancel && sinks_in.cancel->load(); };
        std::string why;
        const std::string name = fs::path(bag_cloud_path(job.input, lidar_dir.string(), !lidar_only)).stem().string();
        bool followed = open_bag_lidar(*bag, *scan, lo, ls, lidar_run, why);
        // Each camera is placed on the LiDAR by the recording's start, and the ones placed ride the pass.
        const bool tracked = job.slam && !lidar_only && (layout.groups.size() != 1 || job.plan.empty());
        std::vector<BagRigCamera> cameras;
        std::vector<FrameExtractJob> jobs;
        auto mount = [&] {
            // The first camera that rides is the one a panel follows: its group's frames are the plan it draws.
            for (const BagRigCamera& c : cameras)
                if (c.rides) {
                    say_plan_rule(group_job(layout.groups[(size_t)c.group]), keep_given, sinks_in);
                    break;
                }
            rig = std::make_unique<BagRigRide>(lidar_run, layout, cameras, jobs, sinks_in, sinks_in.tracking);
            if (!rig->any()) rig.reset();
        };
        // Another camera of its group, already placed, may lend its lens.
        auto alike = [&](const BagRigCamera& c) {
            const BagTracks& g = layout.groups[(size_t)c.group];
            const BagRigCamera* like = nullptr;
            for (const BagRigCamera& o : cameras)
                if (&o != &c && o.group == c.group && o.rides && g.sizes[(size_t)o.track] == g.sizes[(size_t)c.track])
                    like = &o;
            return like;
        };
        if (followed && tracked) {
            double least = 20.0;
            for (const BagTracks& g : layout.groups)
                if (g.fps > 0) least = std::max(least, std::min(100.0, 160.0 / g.fps));
            std::string start_error;
            // The start is drawn as it is followed, until what rides it draws the pass.
            ls.live = sinks_in.tracking;
            if (start_bag_lidar(lidar_run, least, ls, start_error)) {
                for (size_t gi = 0; gi < layout.groups.size(); gi++) {
                    const BagTracks& g = layout.groups[gi];
                    for (size_t k = 0; k < g.topics.size(); k++) {
                        BagRigCamera c;
                        c.group = (int)gi;
                        c.track = (int)k;
                        c.folder = g.folders[k];
                        c.times = lidar_times(g, k);
                        jobs.push_back(camera_job(gi, k));
                        if (sinks_in.ranging) sinks_in.ranging(3, (double)cameras.size() / std::max(1, stats.tracks));
                        // SS_LIDAR_LATE: no camera is placed by the start, to try the whole pass's placing.
                        if (!jobs.back().slam_lens.equirect && !spirula::env("LIDAR_LATE") &&
                            !place_bag_camera(lidar_run, jobs.back(), sinks_in, g, sensor_log(g, k), alike(c), c, error))
                            return false;
                        cameras.push_back(std::move(c));
                    }
                }
                // The rig is one throughout: a camera the part kept cannot place
                // is placed by the recording's own start, where that is another stretch.
                const bool other = lo.begin_s > 0 ||
                                   (lo.end_s > 0 && lidar_run.start.seconds > lidar_run.to - lidar_run.from - 1.0);
                const bool wanting = std::any_of(cameras.begin(), cameras.end(), [&](const BagRigCamera& c) {
                    return !c.rides && !jobs[(size_t)(&c - cameras.data())].slam_lens.equirect;
                });
                BagLidarOptions all = lo;
                all.begin_s = all.end_s = 0.0;
                BagLidarSinks quiet;
                quiet.progress = ls.progress;
                quiet.cancel = ls.cancel;
                quiet.live = ls.live;
                BagLidarRun whole;
                std::string unused;
                if (other && wanting && !spirula::env("LIDAR_LATE") &&
                    open_bag_lidar(*bag, *scan, all, quiet, whole, unused) &&
                    start_bag_lidar(whole, least, quiet, unused)) {
                    for (size_t i = 0; i < cameras.size(); i++) {
                        BagRigCamera& c = cameras[i];
                        if (c.rides || jobs[i].slam_lens.equirect) continue;
                        const BagTracks& g = layout.groups[(size_t)c.group];
                        FrameExtractJob unclipped = jobs[i];
                        unclipped.clip_start = unclipped.clip_end = 0.0;
                        if (!place_bag_camera(whole, unclipped, sinks_in, g, sensor_log(g, (size_t)c.track), alike(c),
                                              c, error))
                            return false;
                        if (c.rides) log_line(sinks_in, format(rmsg::lidar_placed_outside, {c.folder}));
                    }
                }
                if (stopped()) return false;
                for (const BagRigCamera& c : cameras)
                    if (!c.rides) log_line(sinks_in, format(rmsg::lidar_unplaced, {c.folder}));
                mount();
            } else if (stopped()) {
                return false;
            }
        }
        // SS_LIDAR_NO_SIGHT: the cameras are placed and decoded, and add nothing to the sweeps' fits.
        const bool blind = spirula::env("LIDAR_NO_SIGHT") != nullptr;
        // The pass once. With `late`, a camera the start left unplaced is
        // followed on its own once the sweeps are, and placed by all of them:
        // `again` then, and the pass is given up to be followed with it.
        bool again = false;
        auto pass = [&](bool late) {
            again = false;
            // Followed alone, the sweeps are what a panel shows of the pass.
            ls.live = rig ? nullptr : sinks_in.tracking;
            BagRide ride;
            if (rig) ride = rig->ride();
            if (blind) ride.rider = nullptr;
            ride.followed = [&, whole = ride.followed, late](const sfm::lidar::Odometry& odo) {
                if (whole && !whole(odo) && !blind) return false;
                if (rig) cameras = rig->cameras();
                for (size_t i = 0; late && i < cameras.size(); i++) {
                    BagRigCamera& c = cameras[i];
                    if (c.rides || jobs[i].slam_lens.equirect) continue;
                    const BagTracks& g = layout.groups[(size_t)c.group];
                    auto own = std::make_shared<TrackScan>();
                    bool whole_track = false;
                    // The one camera of the one group is the track a panel would show next anyway.
                    TrackLive* panel = layout.groups.size() == 1 && c.track == 0 ? sinks_in.tracking : nullptr;
                    if (!place_bag_camera_late(lidar_run, odo, jobs[i], sinks_in, g, sensor_log(g, (size_t)c.track),
                                               alike(c), panel, c, *own, whole_track, error))
                        return false;
                    if (whole_track) own_tracks[(size_t)c.group][(size_t)c.track] = own;
                    if (c.rides) log_line(sinks_in, format(rmsg::lidar_placed_whole, {c.folder}));
                    again = again || c.rides;
                }
                return !again;
            };
            return follow_bag_lidar(lidar_run, &ride, ls, lidar, why);
        };
        followed = followed && pass(tracked && !cameras.empty());
        if (rig) rig->stop();
        if (!followed && again && !stopped()) {
            mount();
            followed = pass(false);
            if (rig) rig->stop();
        }
        // A camera the whole pass put elsewhere than the start did was not
        // riding as one rig: the LiDAR again alone, the cameras after it.
        if (!followed && rig && !rig->held() && !stopped()) {
            log_line(sinks_in, rmsg::lidar_unheld.get());
            rig.reset();
            for (auto& group : own_tracks) group.assign(group.size(), nullptr);
            followed = pass(false);
        }
        for (const BagRigCamera& c : cameras) stats.track += c.seconds * 1000.0;
        if (followed && write_lidar_pass(lidar, lidar_dir.string(), name, stats.lidar_cloud, why)) {
            has_lidar = true;
            // The cameras' anchors in it are this run's to write.
            std::error_code gone;
            fs::remove(::app::lidar::cloud_anchors_path(stats.lidar_cloud), gone);
            log_line(sinks_in, format(rmsg::lidar_cloud, {stats.lidar_cloud}));
            // Only for looking at: a run without it loses nothing.
            if (ls.live) write_lidar_view(stats.lidar_cloud, lidar, *ls.live);
            // Where each camera that rode sits, as the whole pass has it.
            for (size_t i = 0; rig && i < rig->cameras().size(); i++) {
                const BagRigCamera& c = rig->cameras()[i];
                if (!c.rides) continue;
                const sfm::Vec3 t = c.eye.lens.t;
                const int src_w = layout.groups[(size_t)c.group].sizes[(size_t)c.track].first;
                auto cm = [](double m) { return std::round(m * 1000.0) / 10.0; };
                log_line(sinks_in, format(rmsg::lidar_placed,
                                          {c.folder, cm(t.x), cm(t.y), cm(t.z), std::round(c.eye.lag * 1e4) / 10.0,
                                           std::round(c.eye.lens.cam.focal() * src_w / std::max(1, c.gw) * 10.0) / 10.0,
                                           std::round(c.fit.error_px * 100.0) / 100.0}));
            }
            if (rig) log_line(sinks_in, format(rmsg::lidar_joint, {(long long)rig->sightings()}));
            // Followed apart, the camera's place on the LiDAR is left to the reconstruction.
            if (!job.slam) log_line(sinks_in, rmsg::lidar_slam_off.get());
        } else if (stopped()) {
            return false;
        } else if (job.bag.lidar != "auto" || lidar_only) {
            error = why;
            return false;
        } else {
            rig.reset();
            log_line(sinks_in, format(rmsg::lidar_failed, {why}));
        }
    }
    // The frames each camera left, to anchor them in the LiDAR's cloud.
    std::vector<std::vector<std::vector<int64_t>>> lidar_stems(layout.groups.size());
    std::vector<std::vector<sfm::lidar::RigFit>> lidar_fits(layout.groups.size());
    if (lidar_only) return has_lidar;
#endif

    FrameExtractSinks sinks = sinks_in;
    stats.encoder_threads = (int)bag_writer_threads(layout, job);
    WriterPool pool(stats.encoder_threads);
    const bool jpeg = job.quality >= 0 && job.quality <= 100;
    const fs::path base(job.image_dir);
    if (!job.skipped_dir.empty() && stats.tracks == 1) {
        fs::create_directories(job.skipped_dir);
        sinks.judged = [&](const FramePick& p, const nn::Image& im) {
            if (p.verdict != PickVerdict::Kept) {
                char stem[64];
                std::snprintf(stem, sizeof(stem), "%05lld", (long long)p.index);
                WriteJob w;
                w.image = im;
                w.path = (fs::path(job.skipped_dir) / (std::string(stem) + (jpeg ? ".jpg" : ".png"))).string();
                w.quality = job.quality;
                pool.submit(std::move(w));
            }
            if (sinks_in.judged) sinks_in.judged(p, im);
        };
    }

    const double t_start = nn::now_ms();
    std::vector<std::string> track_files(layout.groups.size());
    bool ok = true;
    for (size_t gi = 0; gi < layout.groups.size() && ok; gi++) {
        const BagTracks& g = layout.groups[gi];
        FrameExtractJob gj = group_job(g);
        std::vector<fs::path> dirs;
        std::string names;
        for (size_t k = 0; k < g.topics.size(); k++) {
            dirs.push_back(base / g.folders[k]);
            fs::create_directories(dirs.back());
            const rb::TopicScan& t = scan->topics[(size_t)g.topics[k]];
            log_line(sinks, format(rmsg::topic_folder, {t.topic, dirs.back().string()}));
            if (job.bag.calibration && t.calib.valid && job.rotate % 360 != 0)
                log_line(sinks, format(rmsg::calib_turned, {t.topic}));
            names += (k ? ", " : "") + g.folders[k];
        }
        if (g.topics.size() > 1) log_line(sinks, format(rmsg::rig_frames, {names}));
#ifdef SS_TOOL_SFM
        gj.slam_lens = camera_job(gi, 0).slam_lens;
#endif
        const GreyRun grey = [&](const std::vector<int>& tr, const GreyPlan& plan,
                                 const GreySink& on_frame, int64_t& last, std::string& err) {
            return decode_grey_bag(gj, sinks, g, tr, plan, on_frame, last, err);
        };
        // A plan the caller made is one video's: it stands for a bag of one camera alone.
        std::vector<int64_t> plan = layout.groups.size() == 1 ? job.plan : std::vector<int64_t>{};
        if (job.slam && plan.empty()) {
#ifdef SS_TOOL_SFM
            const fs::path one(track_file_for(job));
            track_files[gi] = layout.groups.size() == 1
                                  ? one.string()
                                  : (one.parent_path() / (one.stem().string() + "_" + g.folders[0] + ".track")).string();
            // The pass a panel shows is the LiDAR's where cameras rode it.
            FrameExtractSinks apart = sinks;
            if (rig) apart.tracking = nullptr;
            const FollowCamera follow = [&](TrackScan& scan_out, std::string& err) {
                if (own_tracks[gi][0]) {
                    scan_out = std::move(*own_tracks[gi][0]);
                    return true;
                }
                FrameLook look = gj;
                look.packed_lenses = 0;
                // A panorama is followed as the sphere, as a 360 video is.
                const auto [w, h] = g.sizes[0];
                if (gj.slam_lens.equirect && look.rotate % 360 == 0 && w == 2 * h)
                    pano360_place(Pano360Packing::Sphere, w, h, {}, look.eac);
                return track_camera(sensor_log(g, 0), {g.sizes[0]}, 0, look, gj.slam_lens, grey, scan_out, err,
                                    apart.tracking);
            };
            // Its frames are the pass's own where its first camera rode the LiDAR.
            const FollowCamera ridden = [&](TrackScan& scan_out, std::string& err) {
                if (!rig->trajectory((int)gi, lidar, gj.rotate, scan_out)) {
                    err = "the LiDAR's track holds no frame of " + g.folders[0];
                    return false;
                }
                stats.lidar_posed += scan_out.stats.tracked;
                lidar_fits[gi].assign(g.topics.size(), {});
                for (const BagRigCamera& c : rig->cameras())
                    if (c.group == (int)gi && c.rides) lidar_fits[gi][(size_t)c.track] = c.rig;
                return true;
            };
            // The LiDAR's track poses the frames of the cameras that moved with it.
            auto say_fused = [&](size_t k, const sfm::lidar::RigFit& fit, int64_t posed, int64_t frames) {
                log_line(sinks, format(rmsg::lidar_fused, {g.folders[k], (long long)posed, (long long)frames,
                                                           std::round(fit.lag * 1e4) / 10.0,
                                                           std::round(fit.turn_err_deg * 100.0) / 100.0}));
            };
            const RestateTrack fuse = [&](TrackScan& followed) {
                lidar_fits[gi].assign(g.topics.size(), {});
                const TrackFusion fu = fuse_camera_track(followed.trajectory, lidar, lidar_times(g, 0));
                lidar_fits[gi][0] = fu.fit;
                if (!fu.ok) {
                    log_line(sinks, format(rmsg::lidar_apart, {g.folders[0]}));
                    return;
                }
                stats.lidar_posed += fu.posed;
                say_fused(0, fu.fit, fu.posed, fu.frames);
                // The rig's other cameras, each followed for where it sits on the LiDAR.
                for (size_t k = 1; k < g.topics.size() && !(sinks.cancel && sinks.cancel->load()); k++) {
                    FrameExtractJob kj = gj;
                    kj.slam_lens = camera_job(gi, k).slam_lens;
                    FrameLook look = kj;
                    look.packed_lenses = 0;
                    const auto [w, h] = g.sizes[k];
                    if (kj.slam_lens.equirect && look.rotate % 360 == 0 && w == 2 * h)
                        pano360_place(Pano360Packing::Sphere, w, h, {}, look.eac);
                    const GreyRun grey_k = [&](const std::vector<int>&, const GreyPlan& plan, const GreySink& on_frame,
                                               int64_t& last, std::string& err) {
                        return decode_grey_bag(kj, sinks, g, {(int)k}, plan, on_frame, last, err);
                    };
                    TrackScan other;
                    std::string err;
                    sfm::lidar::RigFit fit;
                    const bool kept = own_tracks[gi][k] != nullptr;
                    if (kept) other = std::move(*own_tracks[gi][k]);
                    const bool tracked = kept || track_camera(sensor_log(g, k), {g.sizes[k]}, 0, look, kj.slam_lens,
                                                              grey_k, other, err, nullptr);
                    // A track cut short says nothing of the rig.
                    if (sinks.cancel && sinks.cancel->load()) break;
                    if (tracked) fit = fit_camera_rig(other.trajectory, lidar.slam.track, lidar_times(g, k));
                    stats.track += other.seconds * 1000.0;
                    lidar_fits[gi][k] = fit;
                    if (!fit.turns_agree) {
                        log_line(sinks, format(rmsg::lidar_apart, {g.folders[k]}));
                        continue;
                    }
                    add_rig_lens(followed.trajectory, fu.fit, g.folders[0], other.trajectory, fit, g.folders[k]);
                    say_fused(k, fit, fu.posed, fu.frames);
                }
            };
            const bool rode = rig && rig->leads((int)gi);
            // A track made while another group's was on the panel has no picture of its own there.
            if (own_tracks[gi][0] && layout.groups.size() != 1) apart.tracking = nullptr;
            if (!plan_from_track(gj, keep_given, rode ? sinks : apart, rode ? ridden : follow, track_files[gi], plan,
                                 stats, error, has_lidar && !rode ? fuse : RestateTrack()))
                return false;
#else
            (void)keep_given;
            error = "this build cannot follow the camera (it has no SfM library)";
            return false;
#endif
        } else if (job.adaptive && plan.empty()) {
            MotionPlanInput mi;
            if (!measure_motion_by(gj, sinks, grey, true, 0, 1, mi, stats, error)) return false;
            std::vector<std::vector<int64_t>> got = plan_by_motion({mi}, job.adaptive_range);
            if (!got.empty()) plan = std::move(got[0]);
            if (plan.empty()) {
                error = "the capture is too short to space frames by motion";
                return false;
            }
            report_plan(sinks, plan, mi.frames, mi.fps);
        }
        std::vector<int> all(g.topics.size());
        std::iota(all.begin(), all.end(), 0);
#ifdef SS_TOOL_SFM
        lidar_stems[gi].resize(g.topics.size());
#endif
        auto on_frame = [&](std::vector<nn::Image>& imgs, int64_t index, std::string&) {
            char stem[64];
            std::snprintf(stem, sizeof(stem), "%05lld", (long long)index);
            for (size_t k = 0; k < imgs.size(); k++) {
                if (imgs[k].empty()) continue;
#ifdef SS_TOOL_SFM
                if (has_lidar) lidar_stems[gi][k].push_back(index);
#endif
                WriteJob w;
                w.path = (dirs[k] / (std::string(stem) + (jpeg ? ".jpg" : ".png"))).string();
                if (sinks.preview && imgs[k].channels == 3)
                    sinks.preview(imgs[k].data.data(), imgs[k].width, imgs[k].height, w.path);
                w.quality = job.quality;
                w.image = std::move(imgs[k]);
                const double t0 = nn::now_ms();
                pool.submit(std::move(w));
                stats.submit += nn::now_ms() - t0;
                ++stats.written;
            }
            return true;
        };
        ok = decode_lockstep_bag(gj, sinks, g, all, true, plan, stats, error, on_frame);
    }

    const double t_drain = nn::now_ms();
    pool.finish();
    stats.drain = nn::now_ms() - t_drain;
    stats.total = nn::now_ms() - t_start;
    stats.encode_cpu = pool.busyMs();
    stats.write_failures = pool.failures();
    if (!ok) return false;
    if (stats.blurry > 0)
        log_line(sinks, format(lmsg::blurry_skipped, {(long long)stats.blurry}));
    if (stats.similar > 0)
        log_line(sinks, format(lmsg::similar_skipped, {(long long)stats.similar}));
    if (!write_bag_manifest(layout, job, sensor_dir, track_files, stats.manifest, error)) return false;
    if (!stats.manifest.empty()) log_line(sinks, format(rmsg::manifest_written, {stats.manifest}));
#ifdef SS_TOOL_SFM
    // Each camera's pictures as anchors in the LiDAR's cloud.
    for (size_t gi = 0; has_lidar && gi < layout.groups.size(); gi++) {
        const BagTracks& g = layout.groups[gi];
        for (size_t k = 0; k < g.topics.size(); k++) {
            const std::vector<double> at = lidar_times(g, k);
            const std::string folder = job.image_subdir.empty() ? g.folders[k] : job.image_subdir + "/" + g.folders[k];
            std::vector<RigPicture> pictures;
            for (int64_t stem : lidar_stems[gi][k]) {
                char name[64];
                std::snprintf(name, sizeof(name), "/%05lld", (long long)stem);
                pictures.push_back({folder + name + (jpeg ? ".jpg" : ".png"), at[(size_t)stem]});
            }
            const sfm::lidar::RigFit* fit =
                k < lidar_fits[gi].size() && lidar_fits[gi][k].turns_agree ? &lidar_fits[gi][k] : nullptr;
            if (!write_rig_anchors(::app::lidar::cloud_anchors_path(stats.lidar_cloud), stats.lidar_cloud, g.folders[k],
                                   pictures, lidar, fit, error))
                return false;
        }
    }
#endif
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------

bool extract_frames(const FrameExtractJob& job_in, const FrameExtractSinks& sinks_in,
                    FrameExtractStats& stats, std::string& error) {
    error.clear();
    if (cancelled(sinks_in, error)) return false;
    FrameExtractJob job = job_in;
    FrameExtractSinks sinks = sinks_in;
    if (job.skip < 1) job.skip = 1;
    const bool keep_given = job.keep >= 0;
    if (job.keep < 0) job.keep = (int)(0.5 * job.skip + 0.5);
    if (job.rotate % 90 != 0) {
        error = "rotation must be a multiple of 90 degrees";
        return false;
    }

    // Before the decoder probe, which creates the device and reports the video
    // queue family this job then decodes on. Everything after -- decoder,
    // Masker, Tracker -- inherits that identity.
    if (!sam::freeze_device(job.device.empty() ? job.mask.device : job.device,
                            error))
        return false;
    // Past this point the canonical UUID is what crosses into the decoder and
    // the masker; an ordinal only ever meant something in the resolution that
    // consumed it.
    job.device = nn::configured_device_selector();
    job.mask.device = job.device;
    if (spirula::rosbag::Bag::probe(job.input))
        return extract_bag(job, keep_given, sinks, stats, error);

    Decoder dec;
    if (!pick_decoder(job, sinks, dec, error) || !apply_rate(job, dec, keep_given, error)) return false;
    std::shared_ptr<const CubeLut> lut;
    if (!job.lut.empty()) {
        lut = cube_lut_cached(job.lut, error);
        if (!lut) return false;
        log_line(sinks, spirula::i18n::format(lmsg::video_lut_applied,
                                              {lut_display_name(job.lut)}));
    }

    const bool pano = job.eac.valid() && !job.views.empty();
    if (pano) {
        // The layout is measured in source pixels and the sphere is turned by
        // the plan's own yaw/pitch/roll, so neither of these can be honoured
        // quietly.
        if (job.scale != 1.0f || job.rotate != 0) {
            error = "--scale and --rotate do not apply to a 360 capture";
            return false;
        }
        // One masker cannot track six views at once: its memory bank is keyed
        // by frame, and six directions per frame are six videos to it.
        if (!job.mask.model.empty()) {
            error = "masking during extraction does not support a 360 capture;"
                    " mask the extracted frames instead";
            return false;
        }
    }
    if (job.sync_tracks && !job.mask.model.empty()) {
        error = "masking during extraction does not support synchronized tracks;"
                " mask the extracted frames instead";
        return false;
    }

    std::vector<int> tracks;
    if (job.track >= 0) {
        if (job.track >= (int)dec.sizes.size()) {
            error = "no video track " + std::to_string(job.track) + " in " + job.input;
            return false;
        }
        tracks.push_back(job.track);
    } else {
        for (int i = 0; i < (int)dec.sizes.size(); ++i) tracks.push_back(i);
    }
    stats.tracks = (int)tracks.size();
    stats.square = std::all_of(tracks.begin(), tracks.end(), [&](int t) {
        return dec.sizes[(size_t)t].first == dec.sizes[(size_t)t].second;
    });

    const int ffmpeg_rotate = job.rotate;
#ifdef SS_HAVE_VIDEO
    // ffmpeg turns the picture by the container's matrix itself.
    if (dec.builtin) {
        bool mixed = false;
        const sfm::ExifTransform turn =
            fold_auto_rotate(job.input, tracks, job, mixed);
        if (turn.turns_cw > 0) {
            log_line(sinks, spirula::i18n::format(
                                lmsg::video_autorotate,
                                {(long long)(90 * turn.turns_cw)}));
            if (mixed) log_line(sinks, lmsg::video_autorotate_mixed.get());
        }
        if (turn.mirror) log_line(sinks, lmsg::video_autorotate_mirror.get());
    }
#endif

    std::unique_ptr<sam::Masker> masker;
    if (!job.mask.model.empty()) {
        masker = std::make_unique<sam::Masker>();
        if (!masker->init(job.mask, error)) return false;
    }

    const FrameExposure exposure(job.input);
    if (!exposure.empty()) log_line(sinks, lmsg::video_exposure_exif.get());

    stats.encoder_threads =
        job.threads > 0 ? spirula::limit_threads(job.threads)
                        : std::max(1, (int)spirula::hardware_threads() - 1);
    WriterPool pool(stats.encoder_threads);

    const fs::path base(job.image_dir);
    const fs::path mask_base(job.mask_dir.empty() ? (base.parent_path() / "masks")
                                                  : fs::path(job.mask_dir));

    const double t_start = nn::now_ms();
    bool ok = true;
    const bool synced = !pano && job.sync_tracks && tracks.size() > 1;
    // Rejected frames arrive in the same colours as kept frames.
    if (!job.skipped_dir.empty() && !pano && tracks.size() == 1) {
        fs::create_directories(job.skipped_dir);
        const bool jpeg = job.quality >= 0 && job.quality <= 100;
        sinks.judged = [&, jpeg](const FramePick& p, const nn::Image& im) {
            if (p.verdict != PickVerdict::Kept) {
                char stem[64];
                std::snprintf(stem, sizeof(stem), "%05lld", (long long)p.index);
                WriteJob w;
                w.image = im;
                w.path = (fs::path(job.skipped_dir) /
                          (std::string(stem) + (jpeg ? ".jpg" : ".png"))).string();
                w.quality = job.quality;
                w.exif = exposure.exif(p.index);
                pool.submit(std::move(w));
            }
            if (sinks_in.judged) sinks_in.judged(p, im);
        };
    }
    // One plan for the whole file, measured on its first track: the tracks of
    // a rig see the same motion, and the ones that do not are still one camera
    // moving through one scene.
    std::vector<int64_t> plan = job.plan;
    if (job.slam && plan.empty()) {
#ifdef SS_TOOL_SFM
        const FollowCamera follow = [&](TrackScan& scan, std::string& err) {
            return track_with(job, sinks, dec, scan, err);
        };
        if (!plan_from_track(job, keep_given, sinks, follow, track_file_for(job), plan, stats,
                             error))
            return false;
        if (!dec.builtin) job.rotate = ffmpeg_rotate;
#else
        (void)keep_given;
        error = "this build cannot follow the camera (it has no SfM library)";
        return false;
#endif
    } else if (job.adaptive && plan.empty()) {
        MotionPlanInput mi;
        if (!measure_motion(job, sinks, dec, tracks[0], (int)tracks.size(), mi, stats,
                            error))
            return false;
        if (!dec.builtin) job.rotate = ffmpeg_rotate;
        std::vector<std::vector<int64_t>> got =
            plan_by_motion({mi}, job.adaptive_range);
        if (!got.empty()) plan = std::move(got[0]);
        if (plan.empty()) {
            error = "the capture is too short to space frames by motion";
            return false;
        }
        report_plan(sinks, plan, mi.frames, mi.fps);
    }

#ifdef SS_HAVE_VIDEO
    bool first_decode = true;
#endif
    const Decode decode = [&](const std::vector<int>& tr, bool convert,
                              const InstantSink& on_frame) {
        if (cancelled(sinks, error)) return false;
#ifdef SS_HAVE_VIDEO
        if (dec.builtin) {
            const bool may_retry = first_decode;
            first_decode = false;
            bool startup_failed = false, lost = false;
            if (builtin_decode(sinks, error, lost, [&] {
                    return decode_lockstep_vulkan(job, sinks, tr, convert, plan, stats,
                                                  error, on_frame, startup_failed);
                }))
                return true;
            // Earlier tracks may already have written images or changed a masker.
            if (lost || !may_retry || !startup_failed || job.decoder != FrameDecoder::Auto)
                return false;
            const std::string why = error;
            if (!use_ffmpeg(job, sinks, dec, why, error)) return false;
            job.rotate = ffmpeg_rotate;
        }
#endif
        return decode_lockstep_ffmpeg(job, sinks, dec.facts, tr, convert, plan, stats,
                                      error, on_frame);
    };
    if (pano) {
        stats.tracks = 2;
        ok = extract_pair(job, sinks, decode, dec, base, exposure, pool, stats, error);
    } else if (synced) {
        ok = extract_synced(job, sinks, decode, tracks, base, exposure, pool, stats);
    }
    for (size_t ti = 0; ti < tracks.size() && ok && !pano && !synced; ++ti) {
        // A multi-track file (an Insta360 .insv carries two fisheye streams)
        // becomes cam0/, cam1/, ... -- one camera per folder downstream.
        const bool multi = tracks.size() > 1;
        const fs::path image_dir = multi ? base / ("cam" + std::to_string(ti)) : base;
        const fs::path mask_dir =
            multi ? mask_base / ("cam" + std::to_string(ti)) : mask_base;
        if (multi)
            log_line(sinks, "track " + std::to_string(tracks[ti]) + " -> " +
                                image_dir.string());
        ok = extract_track(job, sinks, decode, tracks[ti], image_dir, mask_dir,
                           masker.get(), exposure, pool, stats);
    }

    const double t_drain = nn::now_ms();
    pool.finish();
    stats.drain = nn::now_ms() - t_drain;
    stats.total = nn::now_ms() - t_start;
    stats.encode_cpu = pool.busyMs();
    stats.write_failures = pool.failures();
    if (stats.blurry > 0)
        log_line(sinks, spirula::i18n::format(lmsg::blurry_skipped,
                                              {(long long)stats.blurry}));
    if (stats.similar > 0)
        log_line(sinks, spirula::i18n::format(lmsg::similar_skipped,
                                              {(long long)stats.similar}));
    return ok;
}

std::string format_extract_stats(const FrameExtractStats& s,
                                 const std::string& out_dir, bool masked) {
    namespace dmsg = spirula::i18n::msg::data;
    using spirula::i18n::format;
    using spirula::i18n::display_width;
    using spirula::i18n::pad_to;

    auto ms = [](double v) {
        char b[32];
        std::snprintf(b, sizeof b, "%.0f", v);
        return std::string(b);
    };
    auto rate = [](double per_ms_count, double ms_total) {
        char b[32];
        std::snprintf(b, sizeof b, "%.1f",
                      per_ms_count > 0 ? 1000.0 * per_ms_count /
                                             std::max(ms_total, 1e-6)
                                       : 0.0);
        return std::string(b);
    };

    // A label column and a value column. The labels are the translated ones,
    // so the column is as wide as the longest of THEM -- measured in terminal
    // columns, since a CJK label is half the characters and twice the width.
    struct Row { std::string label, value; bool gap_before; };
    std::vector<Row> rows;
    rows.push_back({dmsg::xs_decoded.get(),
                    std::to_string((long long)s.decoded), false});
    rows.push_back({dmsg::xs_measured.get(),
                    std::to_string((long long)s.measured), false});
    rows.push_back({dmsg::xs_written.get(),
                    format(dmsg::xs_written_to,
                           {(long long)s.written, out_dir}), false});
    if (s.analyzed > 0)
        rows.push_back({dmsg::xs_analyzed.get(),
                        std::to_string((long long)s.analyzed), false});
    rows.push_back({dmsg::xs_decode.get(),
                    format(dmsg::xs_ms_fps,
                           {ms(s.decode), rate((double)s.decoded, s.decode)}),
                    true});
    if (s.plan > 0)
        rows.push_back({dmsg::xs_motion.get(),
                        format(dmsg::xs_ms, {ms(s.plan)}), false});
    if (s.track > 0)
        rows.push_back({dmsg::xs_track.get(),
                        format(dmsg::xs_ms, {ms(s.track)}), false});
    rows.push_back({dmsg::xs_sharpness.get(),
                    format(dmsg::xs_ms, {ms(s.sharpness)}), false});
    rows.push_back({dmsg::xs_convert.get(),
                    format(dmsg::xs_ms, {ms(s.convert)}), false});
    if (masked)
        rows.push_back({dmsg::xs_segmentation.get(),
                        format(dmsg::xs_ms, {ms(s.mask)}), false});
    rows.push_back({format(dmsg::xs_encode, {s.encoder_threads}),
                    format(dmsg::xs_ms_cpu, {ms(s.encode_cpu)}), false});
    rows.push_back({dmsg::xs_stalled.get(),
                    format(dmsg::xs_ms, {ms(s.submit)}), false});
    rows.push_back({dmsg::xs_drain.get(),
                    format(dmsg::xs_ms, {ms(s.drain)}), false});
    rows.push_back({dmsg::xs_total.get(),
                    format(dmsg::xs_ms_written_rate,
                           {ms(s.total), rate((double)s.written, s.total)}),
                    false});

    int width = 0;
    for (const Row& r : rows) width = std::max(width, display_width(r.label));

    std::string out = "\n";
    for (const Row& r : rows) {
        if (r.gap_before) out += "\n";
        out += pad_to(r.label, width + 2);
        out += r.value;
        out += "\n";
    }
    return out;
}

}  // namespace app
