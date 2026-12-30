#pragma once

// FrameExtract -- video in, a folder of sharp (optionally masked) frames out.
//
// Decoding (app/FrameDecode.h: Vulkan Video, or an ffmpeg child) composed with
// the sharpness pick and src/sam/ masking, driven identically by `spirula sam
// extract` and by the GUI's dataset preparation, so the two cannot drift.
//
// The frame-selection arithmetic reproduces
// reference/scripts/extract_frames.py's -- a window of `keep` frames, one
// written every `skip` -- and files are named by source frame index whichever
// decoder ran.

#include "app/BagSelect.h"
#include "app/FfmpegVideo.h"
#include "app/FrameClip.h"
#include "app/FrameLook.h"
#include "app/FrameMask.h"
#include "app/FramePick.h"
#include "app/FrameMotion.h"
#include "nn/io/Image.h"
#include "sam/Masking.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace app {

class TrackLive;

// Auto uses native decoding when startup succeeds, otherwise software ffmpeg.
enum class FrameDecoder { Auto, Builtin, Ffmpeg };

// What every frame goes through is the base class, so a preview can be handed
// it whole (app/FrameLook.h); this adds which frames are kept and where.
struct FrameExtractJob : FrameLook {
    std::string input;             // video file
    std::string image_dir;         // written here (cam0/, cam1/ ... if multi-track)
    std::string mask_dir;          // only when masking is on

    // The device request for this job, in the spelling
    // core/VulkanDeviceSelection.h parses. Frozen before the decode probe and
    // any Masker::init; a bad value fails the job.
    std::string device;

    FrameDecoder decoder = FrameDecoder::Auto;
    std::string ffmpeg_exe = "ffmpeg";
    FfmpegPathAt ffmpeg_path_at = FfmpegPathAt::Flag;   // named so in errors

    // The part of the video read, in seconds of it; `clip_end` 0 is its end.
    // Frames keep their source index as their name, so a clip's frames meet
    // the capture's IMU and GPS where the whole video's would.
    double clip_start = 0.0, clip_end = 0.0;

    // Selection
    int   skip = 1;                // write one frame every n source frames
    float fps = 0.0f;              // ... or at this rate, of the file's own; 0 = by `skip`
    int   keep = -1;               // sharpest of the last n; -1 = round(skip/2)
    int   max_frames = 0;          // 0 = no cap
    int   quality = 95;            // JPEG quality; outside 0..100 writes PNG
    int   track = -1;              // -1 = every track
    int   threads = 0;             // encoder threads; 0 = cores - 1
    // A multi-track file decoded in lockstep, every track keeping the same
    // instants (one sharpness window over all of them), so the frames of one
    // stem are a rig. Off picks each track's sharpest frame on its own.
    bool  sync_tracks = false;
    // Space the kept frames by view change instead of by time
    // (app/FrameMotion.h): `skip` then sets the average and the rate stays
    // within `adaptive_range` of it. Costs one extra pass over the first track.
    bool  adaptive = false;
    float adaptive_range = 4.0f;
    // Follow the camera through the whole video first (app/FrameTrack.h) and
    // keep frames by how far the view moved, neighbours sharing `slam_overlap`
    // of it; `skip` and `adaptive` are then not read. Needs the SfM library.
    bool  slam = false;
    float slam_overlap = 0.8f;
    // The lens as given by hand, where the file calibrates none.
    StatedLens slam_lens;
    // Where the camera could not be followed: a frame every this many source
    // frames. 0 = two a second.
    int   slam_fallback = 0;
    // Areas drawn as never scene, by the folder each lens is written to: the
    // camera is not followed through them either.
    FrameStencil slam_drawn;
    // Lenses packed into each frame of a one-track file (an .lrv, a QooCam
    // .mp4), which that pass follows as separate lenses. The frames are still
    // written whole; whoever cuts them apart names the halves cam0/, cam1/.
    int   track_lenses = 0;
    // Where that pass's camera track is written for the reconstruction to
    // start from; empty = <image_dir>/../tracks/<image_dir's name>.track.
    std::string track_file;
    // Which chosen frames are left out after all (app/FramePick.h, PickRule):
    // blurred across more than `blur_reject` pixels, or too like the last one
    // kept. 0 = off.
    float blur_reject = 0.0f;
    bool  blur_neighbour = true;
    int   similar_bits = 0;
    // Where a frame left out is written, as it would have been to image_dir,
    // so it can still be looked at. Empty writes none. One track, no 360.
    std::string skipped_dir;
    // The spacing to keep, when the caller has already worked it out: several
    // videos on one rate share a budget, and that plan cannot be made from one
    // of them. Empty lets the run measure and plan its own.
    std::vector<int64_t> plan;

    BagSelect bag;
    std::string image_subdir;     // image_dir relative to the dataset image root, for anchors

    // Masking. Empty model = no masks.
    sam::MaskOptions mask;
    bool  write_overlay = false;   // debug overlays next to the masks
};

inline FrameSpan clip_frames(const FrameExtractJob& o, double fps) {
    return clip_frames(o.clip_start, o.clip_end, fps);
}

struct FrameExtractStats {
    double decode = 0, sharpness = 0, convert = 0, mask = 0, submit = 0;
    double drain = 0, total = 0, encode_cpu = 0;
    double plan = 0;                 // the adaptive pass, decode included
    double track = 0;                // the camera-tracking pass, decode included
    int64_t tracked = 0;             // frames it posed
    int    track_chunks = 0;
    int64_t track_metric = 0;        // ... of them in metres, through a lens the file calibrated
    int64_t planned = 0;             // instants the plan kept; 0 where no plan was made
    int64_t decoded = 0, measured = 0, written = 0, analyzed = 0;
    int64_t blurry = 0, similar = 0; // chosen frames PickRule left out
    int    tracks = 1;
    bool   square = false;           // ... each as tall as wide, as a dual fisheye's two are
    int    encoder_threads = 0;
    int    write_failures = 0;
    std::string manifest;            // a bag's manifest.yaml (app/BagDecode.h); "" otherwise
    std::string lidar_cloud;         // a bag's LiDAR as a cloud (app/BagLidar.h); "" none
    int64_t lidar_posed = 0;         // frames the LiDAR's track posed
};

struct FrameExtractSinks {
    // One line of human-readable progress. May be called from a worker thread.
    std::function<void(const std::string&)> log;
    // (frames written so far, frames decoded so far). Called per written frame,
    // and every 32 decoded between them.
    std::function<void(int64_t, int64_t)> progress;
    // The adaptive pass, which writes nothing and runs before anything else
    // does: (frames looked at, frames in the track). Called as it goes.
    std::function<void(int64_t, int64_t)> scanning;
    // And the spacing it settled on: the source frame each kept frame ends at,
    // over a capture that many frames long.
    std::function<void(const std::vector<int64_t>&, int64_t)> planned;
    // Each step as it is measured, for a panel drawing the curve live: the
    // frame it ends at, how many the capture holds, and the view change across
    // it.
    std::function<void(int64_t, int64_t, float)> measured;
    // Each chosen frame as PickRule rules on it, kept or not, with its first
    // track's pixels as extraction would write them.
    std::function<void(const FramePick&, const nn::Image&)> judged;
    // Every image about to be written (each lens, each 360 view), RGB8 with its
    // file, on the extraction thread. Copy what you need and return, or decline
    // the pixels: the decoder does not wait.
    std::function<void(const uint8_t* rgb, int w, int h,
                       const std::string& path)> preview;
    // The camera-tracking pass as it goes (app/TrackLive.h), for a panel that
    // draws it; null where nobody is looking.
    TrackLive* tracking = nullptr;
    // A bag's LiDAR, read before its cameras (app/BagLidar.h): 0 following
    // its sweeps or 1 building the cloud, and the share of that done.
    std::function<void(int, double)> ranging;
    // Polled between frames; set it to stop early. Frames already written stay.
    const std::atomic<bool>* cancel = nullptr;
};

// Runs the whole thing. False with `error` set on failure; a cancellation
// returns false with error == "cancelled".
bool extract_frames(const FrameExtractJob& job, const FrameExtractSinks& sinks,
                    FrameExtractStats& stats, std::string& error);

// The view change across this video's first track, which is what an adaptive
// plan is made of (app/FrameMotion.h). One decode of that track and nothing
// else: for a caller planning several videos against one budget.
bool scan_motion(const FrameExtractJob& job, const FrameExtractSinks& sinks,
                 MotionPlanInput& out, FrameExtractStats& stats,
                 std::string& error);

// The camera followed through the whole video (app/FrameTrack.h): one decode
// of its lenses, nothing written. Only in builds with the SfM library.
struct TrackScan;
bool scan_track(const FrameExtractJob& job, const FrameExtractSinks& sinks,
                TrackScan& out, std::string& error);
// Where extract_frames() writes a job's camera track.
std::string track_file_for(const FrameExtractJob& job);

// What a plan came out as: the log line, and `sinks.planned`.
void report_plan(const FrameExtractSinks& sinks, const std::vector<int64_t>& plan,
                 int64_t frames, double fps, bool tracked = false);

// The timing table `spirula-sam extract` prints, so the CLI and the GUI log
// agree on what the numbers mean.
std::string format_extract_stats(const FrameExtractStats& s,
                                 const std::string& out_dir, bool masked);

// ---- only in SS_HAVE_VIDEO builds (app/FrameDecodeVulkan.cpp) ----

// "" when in-process decoding is available on this device, otherwise the
// reason it is not. CREATES the inference context, so freeze the device first;
// backends() keeps the build-level answer for a UI that must not probe yet.
std::string video_decode_availability();

// Number of video tracks in the file, or 0 with `error` set. Cheap: the
// demuxer alone, no decode session.
int video_track_count(const std::string& path, std::string& error);

// Each of those tracks' pixel size, in the same order.
std::vector<std::pair<int, int>> video_track_sizes(const std::string& path,
                                                   std::string& error);

// Each track's container display transform, in the same order (video::TrackInfo).
std::vector<sfm::ExifTransform> video_track_turns(const std::string& path,
                                                  std::string& error);

// The display transform `auto_rotate` folds into `look.rotate` for these
// tracks (empty = all of them). The mirror is reported and NOT applied: the
// pose that fits mirrored pixels is the mirror image of the real one.
sfm::ExifTransform fold_auto_rotate(const std::string& path,
                                    const std::vector<int>& tracks,
                                    FrameLook& look, bool& mixed);

// The frames at `indices`, as extract_frames() would write them, served by
// ONE forward pass -- the decoder cannot seek, so asking one at a time
// re-reads the file each time. `folder` indexes frame_folders().
using FrameAtSink = std::function<void(nn::Image& img, int64_t index)>;
bool extract_frames_at(const std::string& input, const FrameLook& look,
                       const std::vector<int64_t>& indices, int folder,
                       const FrameAtSink& on_frame,
                       const std::atomic<bool>* cancel, std::string& error,
                       const std::string& device = {});

bool extract_one_frame(const std::string& input, const FrameLook& look,
                       int64_t index, int folder, nn::Image& out,
                       const std::atomic<bool>* cancel, std::string& error,
                       const std::string& device = {});

// A video held open for a player: every track decoded in step, so the next
// frame costs a decode per track rather than extract_one_frame's open and
// seek. One owner; it holds decoder memory on the device until close().
class FrameCursor {
public:
    FrameCursor();
    ~FrameCursor();
    FrameCursor(const FrameCursor&) = delete;
    FrameCursor& operator=(const FrameCursor&) = delete;

    bool open(const std::string& input, std::string& error,
              const std::string& device = {});
    void close();
    bool is_open() const;
    int tracks() const;
    // Every track brought to `index`. With `exact` false it settles for the
    // sync sample at or before it: one decode, for a thumbnail.
    bool go(int64_t index, bool exact, const std::atomic<bool>* cancel,
            std::string& error);
    int64_t index() const;   // where go() landed; -1 before it has
    // That instant as extract_frames_at writes `folder` of `look`.
    bool image(const FrameLook& look, int folder, nn::Image& out, std::string& error);

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

}  // namespace app
