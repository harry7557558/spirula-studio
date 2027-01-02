#pragma once

// Dataset preparation shared by the built-in SfM and external COLMAP runners:
// streaming frame selection, multi-lens captures, masking and resume rules.
// SS_BUILD_SAM uses FrameExtract with native decode or software ffmpeg; builds
// without it use disk candidates and fixed-area stencils.

#include "app/BagSelect.h"
#include "app/FfmpegVideo.h"
#include "app/FrameClip.h"
#include "app/FrameLook.h"
#include "app/FrameMask.h"
#include "app/FramePick.h"
#include "app/Pano360.h"
#include "app/SphereLenses.h"
#include "app/Pano360Probe.h"
#include "app/gui/FilmReel.h"
#include "app/gui/PrepProgress.h"
#include "data/ImageColors.h"

#include <cstddef>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spirula::rosbag {
struct BagScan;
struct TopicScan;
}  // namespace spirula::rosbag
namespace sfm::resume { class WorkspaceLock; }

namespace gui {

// Each object tracks its own prompt and contributes to the unioned mask.
// `frame` is a streaming source index or a sorted photo index; `position`
// preserves the click through legacy resampled extraction.
struct MaskClick {
    float x = 0.0f, y = 0.0f;   // pixels of the frame as the run writes it
    bool  positive = true;      // "this is it" vs "not this"
    int   object = 0;
    long long frame = 0;
    float position = 0.0f;      // 0..1 through the capture
    // PrepInput::path of the input it was drawn on; empty is the only one. The
    // same coordinates on another capture point at something else, so a click
    // never crosses inputs.
    std::string source;
    // And which camera folder under it (app::frame_folders), for the same
    // reason: a click on cam0 says nothing about where cam1 was pointing.
    std::string camera;
};

// How the frame a click was drawn on is found among the files a run masks:
// one of their ids, the same share of the way through its camera's, or the
// frame number their names end with.
enum class ClickMatch { Id, Position, FrameNumber };
// The id that seeds a click, among its own camera's files (`cameras` per file;
// all of them when it has none). `numbers` per file, for FrameNumber.
int64_t click_seed_id(const MaskClick& c, const std::vector<std::string>& cameras,
                      const std::vector<int64_t>& ids, const std::vector<int64_t>& numbers,
                      ClickMatch match);

// Whether a lens model name the panel offers is a fisheye, as the camera
// track's stated lens needs to know it.
inline bool stated_fisheye(const std::string& camera_model) {
    return camera_model.find("fisheye") != std::string::npos;
}

// A lens's starting intrinsics as typed into the Mapping table (LensTable.h).
// Each box holds text: "" shows the automatic value, "^" the row above's.
// The table's first row lives in SfmReconSettings instead, as a preset saves it.
struct LensPrior {
    std::string focal;        // px
    std::string distortion;   // the model's coefficients, "k1,k2,..."
    std::string centre;       // principal point offset from the centre, "dx,dy" px
    int exact = -1;           // -1 automatic, else 0 / 1
    int factory = -1;         // -1 the file's calibration where it has one, 0 not
    bool operator==(const LensPrior& o) const {
        return focal == o.focal && distortion == o.distortion && centre == o.centre &&
               exact == o.exact && factory == o.factory;
    }
    bool empty() const { return *this == LensPrior{}; }
};

// One camera folder found INSIDE an input: a capture handed over already split
// into cam/, cam0/, cam1/ is several cameras in one folder, and one of them
// being a fisheye does not make the others one.
struct SubCamera {
    std::string rel;                 // "cam0", relative to the input's images
    std::string camera_model;        // empty = the input's own
    float focal_factor = 0.0f;       // 0 = no focal prior
    int rig = 0;                     // see PrepInput::rig
    bool rig_dual_fisheye = false;   // see PrepInput::rig_dual_fisheye
    LensPrior lens_prior;
};

// A row's rig choice: nothing, the lenses of its own input, or one of the
// shared letters that join rows across inputs (SfmRunner::build_rigs).
inline constexpr int kRigNone = 0, kRigOwn = 1, kRigFirstShared = 2;
// How many letters the rig picker may offer; it shows one per two rows.
inline constexpr int kRigShared = 32;

// A, B, ... Z, AA, AB, ...
inline std::string rig_letter(int letter) {
    std::string s;
    for (int n = letter + 1; n > 0; n = (n - 1) / 26)
        s.insert(s.begin(), (char)('A' + (n - 1) % 26));
    return s;
}

// A row of the fixed-areas table (StencilRows.h): whether its drawn areas
// follow the row above, and the lens circle it shares. Rows of a job with one
// nonzero `share` get one border fit over all their frames; 0 fits its own.
struct StencilFollow {
    int share = 0;
    bool areas = false;
};

// PrepInput::fps for "every frame" -- a 0 there already means "^", the rate
// of the row above. Everywhere else, a rate of 0 is every frame.
inline constexpr float kFpsEveryFrame = -1.0f;

// PrepInput::motion: "^", the rate as it is, the rate spread by the video's
// own motion, or one of the letters (rig_letter), whose videos share a budget.
inline constexpr int kMotionAbove = 0, kMotionOff = -1, kMotionOwn = 1, kMotionFirstShared = 2;

// Where a tracked video could not be followed, its frames are kept at this rate.
inline constexpr float kTrackFallbackFps = 2.0f;
// The overlaps a tracked video's row and the preset take.
inline constexpr float kTrackOverlapLow = 0.5f, kTrackOverlapHigh = 0.95f;

// PrepInput::lut for "no LUT", where empty would find one (input_lut).
inline constexpr const char* kLutNone = "none";

// One thing the user picked: a video file, or a folder of photos. A job holds
// a list of them, because a capture is often shot as several clips, or on a rig
// whose lenses each write their own file -- and those only reconstruct together
// if they end up in one image tree.
struct PrepInput {
    std::string path;                // video file, or a folder of photos
    bool is_video = false;
    // Where this input's images land, relative to the dataset's images/. Empty
    // means images/ itself, which is what a lone input gets so a one-video
    // dataset keeps the layout it has always had. A multi-track video (an
    // Insta360 .insv carries two fisheye streams) adds cam0/, cam1/ ... below.
    std::string subdir;
    // Masks that came WITH this input -- the `masks/` beside its photos, whose
    // tree mirrors the image tree (see resolve_photo_folder). Empty when it
    // brought none. An input that has its own masks is never AI-masked: the
    // files on disk are the answer, and generating over them would mean
    // writing into a folder the user only asked us to read.
    std::string mask_dir;
    // The lens these images were shot with, and where its focal length starts.
    // Preparation reads neither -- they are here because this list is the one
    // place the inputs are enumerated, and the reconstruction has to be told
    // which folder each setting describes (SfmRunner turns them into
    // `--camera-model DIR=MODEL` / `--focal DIR=PX`). An empty model means the
    // job's dataset-wide one; a factor of 0 means no focal prior.
    std::string camera_model;
    float focal_factor = 0.0f;       // fx = fy = factor * image width
    // That focal is the lens as measured: the camera track and every solve
    // hold it. Off, it is where they start.
    bool lens_exact = false;
    // Which rig this input's lenses belong to (kRig*). A multi-lens video
    // starts on its own; folders sharing a letter form one rig by file name.
    int rig = kRigNone;
    // That rig's two folders are the back-to-back lenses of one dual-fisheye
    // camera, so the reconstruction starts from their known relative rotation.
    // Any row of the rig saying so is enough. A video's file says it itself.
    bool rig_dual_fisheye = false;
    // How this video's frames are chosen (video_sampling). Each is "^" at 0,
    // the nearest video above that uses it; the first video's are PrepJob's.
    int track = 0;                   // 1 by the camera track, -1 at a rate
    float fps = 0.0f;                // kept a second, or kFpsEveryFrame
    float track_overlap = 0.0f;
    int motion = kMotionAbove;
    // The part of this video extracted, seconds into it; `clip_end` 0 is the
    // end.
    double clip_start = 0.0, clip_end = 0.0;
    bool clipped() const { return is_video && (clip_start > 0.0 || clip_end > 0.0); }
    // The colour LUT baked into this video's frames as they are extracted: a
    // spec (app/CubeLut.h), kLutNone, or empty for automatic (input_lut).
    std::string lut;
    std::optional<spirula::ImageColor> color;
    spirula::ImageColor detected_color;
    // The built-in the file's own metadata asks for (app::detect_log_lut).
    // Probed, never saved.
    std::string lut_detected;
    // Hand the reconstruction this input's frame order (SfmRunner::build_sequences).
    // Off by default for videos too: off came out more accurate on captures
    // with no repeated structure for the order to tell apart.
    bool sequential = false;
    // Whether the reconstruction reads this input's own sensors at all: a
    // video's IMU and GPS track, or a photo's recorded attitude and EXIF GPS.
    // How what is read is used is SfmJob's (sensor_gauge, metric_gps, ...).
    bool use_imu = true;
    bool use_gps = true;
    int video_tracks = 0;            // 0 = not probed yet
    // The one lens of a two-lens input kept, a track or a packed half, into
    // its own cam<k>/ as when all are; -1 for all of them.
    int active_lens = -1;
    // The camera folders found under this input, when it arrived with more
    // than one. Empty means the lens above describes all of it.
    std::vector<SubCamera> subcameras;
    // The 360 packing this file is read as, if any. Detected, so a capture
    // that is not one cannot be warped; where its tags fit both packings, its
    // read (input_pano) picks one of the probe's two.
    app::Pano360Layout pano360;
    // What this 360 file is unwrapped into, Off for PrepJob::pano's: the first
    // 360 row always takes the job's. `pano_follows` is the panel's "same as
    // above", which settle_source_pano copies down the 360 rows.
    app::Pano360Mode pano_mode = app::Pano360Mode::Off;
    app::Pano360Read pano_read = app::Pano360Read::Auto;
    bool pano_follows = true;
    // A dual fisheye's stitch, Off for its lenses as recorded: settled, the
    // first such row's being Pano360Options::stitch, the rest following as above.
    app::Pano360Mode stitch = app::Pano360Mode::Off;
    // Its own view width in px, 0 for input_pano_size's.
    int pano_size = 0;
    app::Pano360Fit pano360_fit;   // app::Pano360Probe's
    // Set instead when the file says it IS a 360 packing this build cannot
    // place, for the line that says its tracks are being left as they are.
    bool pano360_unsupported = false;
    // Fisheye circles packed into each frame of a proxy (.lrv, .lrf) or unstitched
    // QooCam .mp4, or each .insp of a folder (app::packed_lens_count); two become
    // cam0/, cam1/. 0 = not such an input, or not measured yet.
    int packed_lenses = 0;
    // The folder holds HEIC photos, which nothing downstream reads: they are
    // converted whatever the import mode, so it cannot be read in place.
    bool heif = false;
    // Areas of the frame that are never scene -- the fisheye border, a
    // watermark, the rig in shot. Per input because it describes a lens, and
    // resolved per camera folder when it asks for the border to be fitted
    // (app::FrameStencil), which is what gives a dual-fisheye file two circles.
    app::FrameStencil stencil;
    // Its rows' "same as above" and shared borders, by FrameStencil camera key
    // (settle_follow).
    std::map<std::string, StencilFollow> stencil_follow;
    // The laser scan these photographs came out of (LidarStep.h), "" for
    // anything else. Their drawn areas are the scan's, PrepJob::scan_stencils.
    std::string scan;
    // A ROS bag, a file or a rosbag2 folder: a video whose camera topics are
    // its lenses, a folder each (bag_folders). `is_video` is set too.
    bool is_bag = false;
    app::BagSelect bag;
    // Not saved: what reading it found (BagProbe), null until then.
    std::shared_ptr<const spirula::rosbag::BagScan> bag_scan;
    // Starting intrinsics by lens folder (lens_dirs, "" for a single lens), for
    // the Mapping table's rows after its first.
    std::map<std::string, LensPrior> lens_priors;
    // Not saved: the table's first row of this input as it resolved, which the
    // camera track starts from (GuiApp::sync_dataset_jobs). 0 = none given.
    float track_focal_px = 0.0f;
    bool track_focal_exact = false;
    // ... and false where the file states a calibration that row does not use.
    bool track_factory = true;
};

// The unwrap `in` is read with: the job's, with this file's own mode and
// packing where it has one. A face side is no panorama width, so a mode other
// than the job's takes its own default size, unless the file has its own.
inline app::Pano360Options input_pano(const app::Pano360Options& job,
                                      const PrepInput& in) {
    app::Pano360Options o = job;
    if (in.pano360_fit.fisheye.valid()) {
        o.mode = in.stitch;
        o.read = app::Pano360Read::Auto;
    } else if (in.pano_mode != app::Pano360Mode::Off) {
        o.mode = in.pano_mode;
        o.read = in.pano_read;
    }
    if (o.mode != job.mode) o.size = 0;
    if (in.pano_size > 0) o.size = in.pano_size;
    return o;
}

// The layout `in` is read with: its read of a 360 file, a dual fisheye's
// stitch where it is stitched, through the lenses its switches keep.
app::Pano360Layout input_layout(const app::Pano360Options& job, const PrepInput& in);
// The width in px its views come out at: its own, else the job's, else what its
// own packing and mode make, so inputs of different resolutions never share one.
int input_pano_size(const app::Pano360Options& job, const PrepInput& in);

// One row of the "Camera / lens per input" list. `rel` is the prefix
// `--camera-model PREFIX=MODEL` matches on, so the panel's rows and the
// reconstruction's overrides are one list (SfmRunner::append_camera_overrides).
struct CameraGroup {
    size_t input = 0;   // index into the job's inputs
    int sub = -1;       // index into that input's subcameras; -1 = the input
    std::string rel;    // under images/; "" is the whole capture
};

// The rows, in the order they are drawn and applied.
std::vector<CameraGroup> camera_groups(const std::vector<PrepInput>& inputs);

inline int& group_rig(std::vector<PrepInput>& in, const CameraGroup& g) {
    return g.sub < 0 ? in[g.input].rig : in[g.input].subcameras[(size_t)g.sub].rig;
}
inline int group_rig(const std::vector<PrepInput>& in, const CameraGroup& g) {
    return g.sub < 0 ? in[g.input].rig : in[g.input].subcameras[(size_t)g.sub].rig;
}
inline bool& group_rig_dual_fisheye(std::vector<PrepInput>& in, const CameraGroup& g) {
    return g.sub < 0 ? in[g.input].rig_dual_fisheye
                     : in[g.input].subcameras[(size_t)g.sub].rig_dual_fisheye;
}
void set_camera_group_rig(std::vector<PrepInput>& inputs,
                          const std::vector<CameraGroup>& groups,
                          const CameraGroup& group, int rig);

// Where a row's settings are stored.
inline std::string& group_model(std::vector<PrepInput>& in, const CameraGroup& g) {
    return g.sub < 0 ? in[g.input].camera_model
                     : in[g.input].subcameras[(size_t)g.sub].camera_model;
}
inline const std::string& group_model(const std::vector<PrepInput>& in,
                                      const CameraGroup& g) {
    return g.sub < 0 ? in[g.input].camera_model
                     : in[g.input].subcameras[(size_t)g.sub].camera_model;
}
inline float& group_focal(std::vector<PrepInput>& in, const CameraGroup& g) {
    return g.sub < 0 ? in[g.input].focal_factor
                     : in[g.input].subcameras[(size_t)g.sub].focal_factor;
}
inline float group_focal(const std::vector<PrepInput>& in, const CameraGroup& g) {
    const float f = g.sub < 0 ? in[g.input].focal_factor
                              : in[g.input].subcameras[(size_t)g.sub].focal_factor;
    return f > 0 ? f : in[g.input].focal_factor;
}

// The model each row is fitted with. EMPTY is "the same as the row above" -- a
// dozen clips off one camera are one decision -- the first's being `fallback`;
// a bag's later cameras are rows below its own (bag_folder_lenses).
std::vector<std::string> camera_group_models(const std::vector<PrepInput>& inputs,
                                             const std::vector<CameraGroup>& groups,
                                             const std::string& fallback);
// ... input `at`'s own row's.
std::string input_lens(const std::vector<PrepInput>& inputs, size_t at, const std::string& fallback);

// What a folder of photos does on its way into the dataset. Only `InPlace`
// leaves it pointing at a folder outside itself, saved in the dataset record.
enum class PhotoImport {
    ConvertJpeg,   // into images/, re-encoded as JPEG where that loses nothing
    Copy,          // into images/, unchanged
    Move,          // into images/, leaving nothing behind
    InPlace,       // read where they are; only a lone folder can
};
inline constexpr int kNumPhotoImports = 4;

// Quality of the re-encode. High enough that the artefacts are below what the
// photometric loss can tell from sensor noise.
inline constexpr int kPhotoJpegQuality = 95;

// A video's stem timing: fps 0 uses the source rate; a zero time_offset also
// means the stems are absolute source indices rather than clip-relative.
struct PrepCapture {
    std::string subdir;
    std::string path;
    double fps = 0;
    // Every track kept the same instants, so the frames of one stem are a rig.
    bool lockstep = false;
    // Seconds stem 0 stands for; legacy resampling starts at the clip's start.
    double time_offset = 0;
    std::string lidar_file{}, lidar_stamp{};  // cloud produced alongside these frames, under lidar/
    bool source_indices() const { return fps == 0.0 && time_offset == 0.0; }
};

// Where a tracked video's camera track is written, under the workspace.
std::string track_file(const std::string& workspace, const std::string& subdir);

// What the blur rule left out of images/, one path a line after a "# rule"
// line: "- path" as the frames were made (it has no camera), a bare path when
// moved aside since. A run that keeps the frames takes both out again.
inline constexpr const char* kSkippedListFile = ".spirula-skipped";

// The frame cap presets and records carried while it was on by default. It
// never bound in practice, so it reads as no cap.
inline constexpr int kRetiredMaxFrames = 100000;

struct PrepJob {
    std::vector<PrepInput> inputs;   // in the order the user added them
    // Drawn areas for a laser scan's photographs, by scan file: given to the
    // inputs they become (add_scan_photo_inputs) and recorded under the scan.
    std::map<std::string, app::FrameStencil> scan_stencils;
    // Each input's frame_source_identity, frozen by the runner before planning.
    std::vector<std::string> source_identity;
    std::string workspace;           // output dataset dir (created)
    bool resume = true;              // reuse what a previous run completed
    // Steps a re-run is redoing rather than reusing: their output is thrown
    // away even though `resume` would have kept it. Everything before them is
    // still reused, which is the whole point -- a bad mask prompt should not
    // cost the extraction as well.
    bool redo_frames = false;
    bool redo_masks = false;
    // The masks on disk are current (DatasetPlan.h): neither segmentation nor
    // the stencil pass runs, so not one mask file is rewritten.
    bool keep_masks = false;
    // The masks that came with the photos mark what to REMOVE, not what to
    // keep. Applied where those files are read, so everything this run writes
    // is in the one convention every reader uses (sfm/core/Mask.h).
    bool flip_found_masks = false;
    // How a photo input reaches images/. Videos ignore it -- their frames are
    // written into the dataset whatever this says.
    PhotoImport photo_import = PhotoImport::ConvertJpeg;

    // Shared frame selection and masking device, frozen at the top of run().
    std::string device;
    std::string inference_devices;       // empty = existing serial implementation

    // ---- video extraction ----
    // What a 360 capture (PrepInput::pano360) becomes, unless the input says
    // otherwise (input_pano); size 0 leaves each input its own (input_pano_size).
    app::Pano360Options pano;

    // How the first video's frames are chosen; a later one follows it unless
    // its PrepInput says otherwise (video_sampling).
    // Kept frames per second, 0 = every frame.
    float video_fps = 2.0f;
    // Space them by view change rather than by time (app/FrameMotion.h): the
    // rate above becomes the average and stays within `adaptive_range` of it.
    bool  adaptive_fps = false;
    int   adaptive_group = kMotionFirstShared;   // kMotionOwn or a letter
    float adaptive_range = 4.0f;                 // every video's
    // Follow the camera through the video first (app/FrameTrack.h): frames
    // are kept by view overlap, the rate above unread, and the track is left
    // in <workspace>/tracks/ for the reconstruction to start from.
    bool  track_camera = false;
    float track_overlap = 0.8f;
    // The lens model the reconstruction is told for the whole capture, which
    // the camera track takes where an input names none of its own.
    std::string lens_model;
    int   sharp_window = 3;          // keep the sharpest of N (1 = off)
    // Which chosen frames are left out after all (pick_rule below): blurred
    // across more than `blur_px` pixels, or under `similar_bits` different
    // from the last one kept (0 = off). Photographs too.
    bool  skip_blurry = false;
    float blur_px = 8.0f;
    bool  blur_neighbour = true;
    int   similar_bits = 0;
    // The threshold is to be set at a pause, looking at the frames, rather
    // than taken as it stands.
    bool  blur_review = false;
    // Frames left out stay in images_skipped/ beside images/. On by default:
    // a threshold can then be eased without extracting again.
    bool  keep_skipped = true;
    // Stop once the frames are out and wait for run()'s `review_frames`: the
    // screen is there to look at them. Not a setting; a batch never waits.
    bool  review_frames = false;
    // Not a setting: this run makes the frames step (DatasetPlan) rather than
    // keeping an earlier run's. Kept photographs are not sorted again.
    bool  make_frames = true;
    // Not a setting either: the rule is applied to the frames where they lie
    // (DatasetPrep::sort_frames), as StepPlan::sort says.
    bool  sort_frames = false;
    // Every track keeps the same instants in the streaming extraction path.
    bool  sync_tracks = true;
    int   max_frames = 0;           // per video track; 0 = no cap
    // Turn every extracted frame by the rotation the capture asks for, so a
    // portrait clip lands upright and the written files need no metadata read
    // to be shown the right way up.
    bool  auto_rotate = true;
    bool  force_external_decode = false;
    std::string ffmpeg_exe = "ffmpeg";
    // How the frames already on disk were cut from each video, from the
    // workspace's record (DatasetPlan's recorded_captures). A run that keeps
    // them reports these, not what its own settings would have made.
    std::vector<PrepCapture> recorded_captures;

    // The photographs' colour space. Frames convert to sRGB before the
    // segmenter sees them, which is what it was trained on.
    std::string image_gamut;
    std::optional<bool> image_is_linear;
    std::string image_exposure;      // --image-exposure: "", "auto" or stops

    // ---- masking ----
    bool mask_enable = false;
    std::string mask_prompt;         // "people; cars; ..."
    std::string mask_negative_prompt;
    // What reconstruction skips ("sky; cloud"): written into masks/ as 128,
    // the trainer's segment class (app::kMaskSegment). Needs a text model, and
    // is folded even into a copy of masks an input brought.
    std::string mask_feature_prompt;
    bool mask_keep_subject = false;  // prompt names what to KEEP, not remove
    // Share of its own size every matched object's boundary moves by before
    // the mask is written, so the PNGs on disk carry it. SIGNED as
    // sam::MaskOptions::dilate_ratio is: negative trims inward.
    float mask_dilate_ratio = 0.05f;
    float mask_threshold = 0.5f;     // detection score a match must reach
    // Box IoU above which the weaker of two detections of one phrase is
    // dropped. Low values thin out a crowd: two people who overlap by a fifth
    // of their boxes are one detection at 0.1.
    float mask_nms = 0.1f;
    // Follow the prompted objects through a video with the model's memory bank
    // rather than segmenting each frame alone: one extra model pass per live
    // instance per frame. Clicks turn it on whatever this says.
    bool mask_memory = false;
    // Both only bite with the bank on. The detector runs every Nth frame, the
    // bank carrying the instances in between; and each instance keeps at most
    // this many spatial memory frames, below the checkpoint's own (7) -- memory
    // attention is linear in it and is most of a tracked frame. 0 = the model's.
    int  mask_detect_every = 1;
    int  mask_memory_frames = 0;
    // Clicked objects, each tagged with its input (MaskClick::source). The only
    // way to prompt a SAM 2 checkpoint. Without a text prompt every input needs
    // its own, and run() refuses the job rather than half-mask the capture.
    std::vector<MaskClick> mask_clicks;

    // Checkpoint files (ModelCache resolves them), with the text detector when
    // one is paired.
    std::string mask_model_path;
    std::string mask_detector_path;
    float mask_detector_threshold = 0.3f;   // sam::MaskOptions::detector_threshold
};

inline app::Pano360Options input_pano(const PrepJob& job, const PrepInput& in) {
    return input_pano(job.pano, in);
}

// Relative names, sizes and modification times of an input's files, its
// file-backed LUT included. Empty when a source cannot be listed or read.
std::string frame_source_identity(const PrepJob& job, const PrepInput& in,
                                  const std::atomic<bool>* cancel = nullptr);
bool snapshot_frame_sources(PrepJob& job, std::string& error);

// How a row's frames are chosen, every "^" followed. A setting its own mode
// does not use holds what a row below would take from it.
struct VideoSampling {
    bool track = false;
    float fps = 2.0f;                // 0 = every frame
    float overlap = 0.8f;
    int motion = kMotionOff;
    bool every_frame() const { return !track && !(fps > 0.0f); }
    bool at_rate() const { return !track && fps > 0.0f; }
    bool adaptive() const { return at_rate() && motion != kMotionOff; }
    // Frames a second, the untracked stretches' for a tracked one.
    float rate() const { return track ? kTrackFallbackFps : fps; }
};
VideoSampling video_sampling(const std::vector<PrepInput>& inputs, const PrepJob& job, size_t at);
// The first video of the budget row `at` spends: `at` itself, unless it shares
// a letter. A bag spaces its own cameras, so it never does.
size_t motion_group(const std::vector<PrepInput>& inputs, const PrepJob& job, size_t at);
// Whether any video is kept by the camera track.
bool tracks_any(const std::vector<PrepInput>& inputs, const PrepJob& job);
// Makes every video's sampling `want`, one per row, keeping what already says
// so and following the row above where that does.
void set_video_samplings(std::vector<PrepInput>& inputs, PrepJob& job,
                         const std::vector<VideoSampling>& want);
// The first video's own choices become the job's, which a preset saves.
void normalize_video_sampling(std::vector<PrepInput>& inputs, PrepJob& job);

// The row `in` is. Called with an input of `job`, so pointer identity answers.
inline size_t input_index(const PrepJob& job, const PrepInput& in) {
    for (size_t i = 0; i < job.inputs.size(); i++)
        if (&job.inputs[i] == &in) return i;
    return 0;
}

inline VideoSampling video_sampling(const PrepJob& job, const PrepInput& in) {
    return video_sampling(job.inputs, job, input_index(job, in));
}
inline float input_fps(const PrepJob& job, const PrepInput& in) {
    return video_sampling(job, in).rate();
}

// The LUT a row's frames go through, "" for none. Automatic is the file's own
// detected LUT, else the nearest choice above; a detected one never carries
// down -- a phone clip below a D-Log M one is not D-Log M.
inline std::string input_lut(const std::vector<PrepInput>& inputs, size_t at) {
    if (at >= inputs.size()) return {};
    if (inputs[at].lut.empty() && !inputs[at].lut_detected.empty())
        return inputs[at].lut_detected;
    for (size_t k = at + 1; k-- > 0;)
        if (!inputs[k].lut.empty())
            return inputs[k].lut == kLutNone ? std::string() : inputs[k].lut;
    return {};
}

inline std::string input_lut(const PrepJob& job, const PrepInput& in) {
    return input_lut(job.inputs, input_index(job, in));
}

inline std::string input_lens(const PrepJob& job, const PrepInput& in) {
    return input_lens(job.inputs, input_index(job, in), job.lens_model);
}

// The rule PrepJob's settings make (app/FramePick.h). Similar frames are one
// of its settings: nothing is left out unless skip_blurry is on.
inline app::PickRule pick_rule(const PrepJob& job) {
    if (!job.skip_blurry) return {};
    return app::PickRule{job.blur_px, job.blur_neighbour, job.similar_bits};
}

// The rule as kSkippedListFile's first line states it: what the frames on
// disk are sorted by. Empty when it is off.
inline std::string blur_rule_text(const PrepJob& job) {
    if (!job.skip_blurry) return {};
    char text[96];
    std::snprintf(text, sizeof text, "blur=%g neighbour=%d similar=%d%s", job.blur_px,
                  job.blur_neighbour ? 1 : 0, job.similar_bits,
                  job.blur_review ? " by-hand" : "");
    return text;
}

// No selection happens at all: no sharpness window, no motion plan.
inline bool every_frame(const PrepJob& job, const PrepInput& in) {
    return in.is_video && video_sampling(job, in).every_frame();
}

// Images read where they are instead of gathered into the dataset's own
// images/ (see DatasetPrep::run). Several inputs reconstruct from ONE image
// tree, so there is nowhere for a second one to be read in place from.
inline bool reads_photos_in_place(const std::vector<PrepInput>& inputs,
                                  PhotoImport mode) {
    return mode == PhotoImport::InPlace && inputs.size() == 1 &&
           !inputs[0].is_video && inputs[0].packed_lenses == 0 && !inputs[0].heif;
}

// Where a job's images will be, before it has run: what PrepResult::image_dir
// comes out as, for the panels that must read a dataset a previous run wrote.
std::string planned_image_dir(const std::vector<PrepInput>& inputs,
                              const std::string& workspace, PhotoImport mode);

#ifdef SS_BUILD_SAM
inline constexpr bool kStreamingFrameExtraction = true;
#else
inline constexpr bool kStreamingFrameExtraction = false;
#endif

// The numbering that wrote a capture, independent of today's decoder/device.
PrepCapture video_capture(const PrepJob& job, const PrepInput& in, bool source_indices);

inline bool has_source_colors(const std::vector<PrepInput>& inputs) {
    return std::any_of(inputs.begin(), inputs.end(),
                       [](const PrepInput& in) { return in.color.has_value(); });
}

inline spirula::ImageColors source_colors(const PrepJob& job, bool per_file = false) {
    spirula::ImageColors colors;
    if (!per_file && !has_source_colors(job.inputs)) return colors;
    const spirula::ImageColor fallback{job.image_gamut, job.image_is_linear};
    for (const PrepInput& in : job.inputs)
        colors[in.subdir.empty() ? "." : in.subdir] = in.color.value_or(fallback);
    return colors;
}

struct PrepResult {
    std::vector<PrepCapture> captures;
    std::string image_dir;           // absolute; what SfM should index
    std::string image_dir_cfg;       // what the trainer's image_dir should be
    std::string mask_dir;            // "" when there are no masks
    // ... and what the trainer's mask_dir should be: "masks" for masks the run
    // put in the dataset, an absolute path for masks it only read (photos used
    // where they are bring theirs with them).
    std::string mask_dir_cfg;
    // Those masks are still the other way round -- nonzero means REMOVE. True
    // only where the run handed them on untouched; what it wrote itself is in
    // the usual convention and the readers need no flag.
    bool mask_dir_flipped = false;
    // mask_dir carries PrepJob::mask_feature_prompt's 128 band, which SfM and
    // COLMAP must be told to drop even where 0 is not dropped.
    bool masks_segment = false;
    int  n_images = 0;
    // images/ came out holding one sub-folder per camera -- several inputs, or
    // a multi-track video -- so intrinsics must not be shared across them.
    bool per_folder_cameras = false;
    // Of those, a file's own lenses, which differ however alike they look; the
    // built-in engine shares the rest by lens, size and EXIF (CameraSetup.h).
    bool lens_folders = false;
    // The frames were extracted again over ones already there, so anything a
    // reconstruction left describes pictures that are no longer in images/.
    bool frames_rebuilt = false;
};

// What this build can do in-process. `*_reason` names the missing option or
// device feature, for a log or a tooltip; the screen says what happens instead
// (`video_note`, dataset::mask_objects_need_segmentation).
struct Backends {
    // Build-level answers only. The runtime answers (can THIS device decode?)
    // are not here: probing them creates the inference context, which must wait
    // until the device is frozen.
    bool builtin_video = false;
    std::string video_reason;
    std::string video_note;
    bool builtin_masking = false;
    std::string masking_reason;
    bool builtin_tracking = false;   // follows a video's camera (app/FrameTrack.h)
    std::string tracking_reason;
};
// What this binary was built with. Creates no device, so it is safe on the UI
// thread and before a GPU choice exists.
const Backends& backends();

// Video container extensions the GUI offers, in the file dialog and for
// drag-and-drop. Sized here so a range-for over it works from another TU.
inline constexpr int kNumVideoExtensions = 21;
extern const char* const kVideoExtensions[kNumVideoExtensions];

// Does this path name one of them? (Extension only; the file need not exist.)
bool is_video_path(const std::string& path);
// A ROS bag: a .bag, .mcap or .db3 by its name, or a rosbag2 folder.
bool is_bag_path(const std::string& path);
// The folders a bag input's camera topics go to, in order; none before its scan.
std::vector<std::string> bag_folders(const PrepInput& in);
// The topic a bag's folder comes from when its CameraInfo is used (the first
// calibrated one for ""), else nullptr.
const spirula::rosbag::TopicScan* bag_folder_topic(const PrepInput& in, const std::string& folder);
// The camera topic a bag's folder comes from, nullptr for none.
const spirula::rosbag::TopicScan* bag_camera_topic(const PrepInput& in, const std::string& folder);
// The first camera's model, by its CameraInfo or its name (rosbag::topic_lens_model),
// which the input's lens starts as; "" when neither says.
std::string bag_lens_model(const PrepInput& in);
// The model each camera folder is fitted with, in bag_folders order: the first
// is the input's row, `own`; a later one its BagSelect::models entry, an empty
// one being "same as above".
std::vector<std::string> bag_folder_lenses(const PrepInput& in, const std::string& own);
std::string bag_folder_lens(const PrepInput& in, const std::string& folder, const std::string& own);
// Gives each later camera with no entry yet what its topic states, else "same
// as above", or opencv below one that states a model.
void bag_start_lenses(PrepInput& in);
// After the cameras it writes changed from `before`, each keeps its lens.
void bag_keep_lenses(PrepInput& in, const app::BagSelect& before, const std::string& own);
// Whether any two of the cameras it writes were triggered together.
bool bag_has_rig(const PrepInput& in);
// Its rigs as their folders, when it makes any (app::BagSelect::rig).
std::vector<std::vector<std::string>> bag_rigs(const PrepInput& in);
// Where its sensor logs and manifest.yaml go: <ws>/sensors/<subdir or images>.
std::string bag_sensor_dir(const std::string& workspace, const PrepInput& in);

// A dual-fisheye file (Insta360 .insv, DJI .osv, Xtra .xtv): two video tracks,
// one per lens, and a lens the default camera model does not fit.
bool is_dual_fisheye_path(const std::string& path);
// A GoPro MAX .360 by its name. The packing itself is what probe_pano360
// confirms; this only decides whether it is worth asking.
bool is_pano360_path(const std::string& path);
// Whether probe_pano360 is worth asking at all: a .360, or a dual fisheye whose
// file may calibrate its lenses (tracks, a proxy, a Kandao recording).
bool may_be_360(const std::string& path);
// An Insta360 .insp photo or a 360 proxy (.lrv, .prx, .lrf, .xrf): one or two
// fisheye circles packed into each frame, which PrepInput::packed_lenses counts.
bool is_packed_lens_path(const std::string& path);

// The fisheye circles cut apart out of each frame: none once they are stitched.
inline int cut_lenses(const PrepInput& in) { return in.pano360.valid() ? 0 : in.packed_lenses; }
// Two fisheye lenses back to back, as tracks or packed into one frame, both
// kept as recorded.
inline bool is_dual_lens(const PrepInput& in) {
    return in.active_lens < 0 && !in.pano360.valid() &&
           (is_dual_fisheye_path(in.path) || in.packed_lenses >= 2);
}
// What a file says about its camera: the model and serial, and the factory
// calibration's focal over the frame width, which a lens mode that crops the
// sensor changes and one that only scales it does not. Empty, 0 when unsaid.
struct LensCamera {
    std::string name;
    double focal = 0;
};
LensCamera lens_camera(const std::string& path);
// The camera and lens mode behind a dual-fisheye input: `cam`, or where its
// file names none, the type and frame size (0 when not measured). Only inputs
// of one setup share a lens circle by default (settle_follow). "" for any other.
std::string lens_setup(const PrepInput& in, int width = 0, int height = 0,
                       const LensCamera& cam = {});
// The video track the lens kept is decoded from; -1 for every track, which is
// also a packed frame's case: its lens is cut out of the picture afterwards.
inline int kept_track(const PrepInput& in) {
    return in.packed_lenses >= 2 || in.pano360.valid() ? -1 : in.active_lens;
}
// A lens the default camera model does not fit, kept as recorded.
inline bool has_fisheye_lens(const PrepInput& in) {
    return !in.pano360.valid() &&
           (is_dual_fisheye_path(in.path) || is_packed_lens_path(in.path) || in.packed_lenses > 0);
}
// Whether the input arrives cutting its lens border, or a probe turns it on.
inline bool cuts_border_by_default(const PrepInput& in) {
    return has_fisheye_lens(in) || (!in.pano360.valid() && in.pano360_fit.fisheye.valid());
}
// Two fisheye circles packed side-by-side or stacked in a single video track.
inline bool has_packed_fisheye(const PrepInput& in) {
    return in.video_tracks == 1 && in.pano360_fit.fisheye.valid() &&
           in.pano360_fit.fisheye.packed;
}
// The lenses of the first .insp under `dir`, or 0 when it holds none.
int probe_packed_lenses(const std::string& dir);
// The first .insp under `dir` (or `dir` itself), whose trailer states the lenses; "" for none.
std::string first_packed_photo(const std::string& dir);
// The stitch one packed photo's own calibration gives it at its size; invalid
// for a photo that states none, and in a build without the SfM library.
app::Pano360Layout packed_photo_stitch(const std::string& photo);
// A 360 input unwrapped to a panorama with a lens switched off is black over
// that half: its fixed areas cut it, a lens border known rather than fitted.
void apply_lens_borders(std::vector<PrepInput>& inputs, const app::Pano360Options& pano);
// The lens border apply_lens_borders gives `in`; nothing for an input it leaves.
std::optional<app::MaskShape> input_lens_border(const app::Pano360Options& pano, const PrepInput& in);

// ---- the ffmpeg fallback, for callers that are not a preparation run -------
// A capture's length and one frame of it, without the built-in decoder or a
// run (app/FfmpegVideo.h).

using app::VideoFacts;
using app::ffmpeg_probe_video;

// What one still has to reproduce of the run's own ffmpeg invocation.
struct FfmpegStillOpts {
    int  track = 0;
    // ffmpeg turns the picture by the container's matrix unless told not to,
    // which is what the built-in decoder's auto_rotate matches.
    bool auto_rotate = true;
    // A 360 capture: both tracks are decoded and the overlap strips cut out,
    // so what lands in `out_path` is the EAC canvas (app::pano360_graph).
    app::Pano360Layout eac;
    // The sync sample at or before `seconds` instead: one decode, for a thumbnail.
    bool keyframe = false;
    int max_side = 0;   // scaled down to fit a square this size; 0 = as decoded
};

// One frame, `seconds` into the file, written to `out_path` as a JPEG.
// False when ffmpeg is missing, was cancelled, or wrote nothing.
bool ffmpeg_extract_frame(const std::string& ffmpeg_exe, const std::string& video,
                          double seconds, const std::string& out_path,
                          const std::atomic<bool>& cancel,
                          const FfmpegStillOpts& opts = {});
// Track `tracks[i]` to `out_paths[i]` from ONE run, so a rig's streams cost one
// seek. `opts.track` is unused; a 360 canvas fills `out_paths[0]` alone. `said`
// is the first thing ffmpeg complained of when it fails.
bool ffmpeg_extract_frames(const std::string& ffmpeg_exe, const std::string& video,
                           double seconds, const std::vector<int>& tracks,
                           const std::vector<std::string>& out_paths,
                           const std::atomic<bool>& cancel,
                           const FfmpegStillOpts& opts = {}, std::string* said = nullptr);

// The 360 packing a video carries (app/Pano360Probe.h). `builtin` lets its
// frames be decoded in process where a MAX 2's tags fit both packings.
using Pano360Probe = app::Pano360Probe;
Pano360Probe probe_pano360(const std::string& ffmpeg_exe,
                           const std::string& path,
                           const std::atomic<bool>& cancel,
                           const app::Pano360BuiltinGate& builtin = {});

// How many video tracks a file carries (0 when it cannot be read).
int probe_video_tracks(const std::string& ffmpeg_exe, const std::string& path,
                       const std::atomic<bool>& cancel);

// The folders under images/<input> a video's frames go to: one per lens of a
// dual-fisheye file or per view of a 360 plan, none for a single lens.
std::vector<std::string> lens_dirs(const app::Pano360Options& pano, const PrepInput& in);
inline std::vector<std::string> lens_dirs(const PrepJob& job, const PrepInput& in) {
    return lens_dirs(job.pano, in);
}

// Per-file frame picking across separate videos on one rig breaks stem pairing.
struct SharedRigVideoSync {
    bool per_file_selection = false;
    bool mismatched = false;   // their frames are asked for in different ways
    bool any() const { return per_file_selection || mismatched; }
};
SharedRigVideoSync shared_rig_video_sync(const std::vector<PrepInput>& inputs,
                                         const PrepJob& settings, int rig_id);
std::vector<size_t> shared_rig_videos(const std::vector<PrepInput>& inputs,
                                       const PrepJob& settings, int rig_id);
// Default rig_dual_fisheye when assigning two single-track dual-fisheye videos to a shared rig.
void maybe_default_dual_fisheye(std::vector<PrepInput>& sources,
                                const std::vector<CameraGroup>& groups,
                                const PrepJob& prep, int rig_id);

// Separate non-bag videos sharing a rig whose frames track one instant per step.
struct SyncedVideoRig {
    int rig_id = kRigNone;
    std::vector<size_t> inputs;  // inputs[0] leads frame selection
};
std::vector<SyncedVideoRig> synced_video_rigs(const std::vector<PrepInput>& inputs,
                                              const PrepJob& settings);
inline std::vector<SyncedVideoRig> synced_video_rigs(const PrepJob& job) {
    return synced_video_rigs(job.inputs, job);
}

// The cameras the fixed-areas table gives `in` a row each, as FrameStencil
// keys them: its camera folders or lenses, plus any camera its stencil already
// names. {""} for one camera. A 360 file's views share one row until split.
std::vector<std::string> stencil_cameras(const PrepJob& job, const PrepInput& in);

// The frame sequences a `sequential` input is, as folders under images/: a
// video's lens folders, or one per camera folder of a photo folder, where a
// rig's lenses, or cam0, cam1, ... under one top folder, are one (a/cam0 + a/cam1).
std::vector<std::vector<std::string>> input_sequences(const PrepJob& job,
                                                      const PrepInput& in);

// What a picked folder of photos actually means, by the layout conventions the
// rest of the project already uses -- `spirula sfm auto`'s own probing and the
// dataparsers' `mask_dir = "masks"`:
//
//   <picked>/images + <picked>/masks   a dataset folder: index images/, and the
//                                      masks beside it are already made
//   <picked> + <picked>/masks          photos at the top with their masks under
//                                      them (the masks folder is NOT indexed)
//   <picked> + <picked>/../masks       ... or the images folder was picked
//                                      directly and its sibling holds the masks
//
// `images` comes back as the folder to index and `masks` as the mask tree, or
// empty when there is none. Either half may be a symlink into the raw capture,
// which is why every walk in here follows directory symlinks.
void resolve_photo_folder(const std::string& picked, std::string& images,
                          std::string& masks);

// In-memory preflight: no destination path is mirrored into worker scratch.
class MaskOutputOwners {
public:
    void claim(const std::filesystem::path& path);
private:
    struct Less {
        bool operator()(const std::filesystem::path& a, const std::filesystem::path& b) const;
    };
    std::set<std::filesystem::path, Less> paths;
};

// Every folder under `dir` holding images DIRECTLY, '/'-separated, parents
// before children, "" being `dir` itself -- exactly the groups `--camera-mode
// folder` will make, grouping an image on its parent path (core/CameraSetup.h).
std::vector<std::string> camera_subfolders(const std::string& dir);

// Bounds on that walk: it runs on the UI thread and each entry becomes a panel
// row. Past them a folder still reconstructs, sharing the nearest listed
// folder's lens by the overrides' longest-prefix rule.
inline constexpr int kMaxCameraFolderDepth = 4;
inline constexpr size_t kMaxCameraFolders = 64;

// Does this folder hold any image at all, at any depth? Follows directory
// symlinks (a prepared capture's images/ is often a link into the raw one) and
// stops at the first hit, so it is cheap enough for the UI thread.
bool folder_has_images(const std::string& dir);
// ... and a HEIC photo, on the same terms.
bool folder_has_heif(const std::string& dir);
// The videos an Android capture app's session folder stands for (VideoIMUCapture,
// AI Capture), or a photo-less folder of sessions; none for any other path.
std::vector<std::string> capture_session_videos(const std::string& path);
// The session folder such a video sits in, with how many videos it holds; empty
// and 0 for any other video.
std::string capture_session_of(const std::string& video, size_t* videos = nullptr);

// The photo extensions an input folder is indexed for.
bool is_image_file(const std::filesystem::path& p);
spirula::ImageColor probe_photo_color(const std::string& path, const std::atomic<bool>& cancel);

// Is this folder an already-reconstructed dataset -- something the trainer's
// dataparsers can read -- rather than raw input? True for a Nerfstudio
// transforms.json, a COLMAP sparse/ or colmap/, or a Metashape camera .xml
// next to a point-cloud .ply, which is what the parsers themselves probe for.
//
// Cheap and deliberately shallow: it decides where a dropped folder is routed
// and whether a batch row is worth starting, not whether the parse will
// succeed. It says nothing about raw photos -- a folder of JPEGs is not a
// dataset until something has reconstructed it.
bool folder_looks_like_dataset(const std::string& dir);

// What the output folder already holds, so the screen can say what a run would
// reuse and what it would replace.
//
// `inputs` is part of the question: the natural output folder for a capture
// whose images/ is already on disk is that folder itself, and its own images
// and masks are the input -- not leftovers from a previous run.
struct WorkspaceState {
    bool frames = false;    // images/ this run would extract into
    bool features = false;  // features/, matches.bin, database.db -- reusable
    bool masks = false;     // masks/ this run would generate into
    bool input_masks = false;  // masks an input came with (PrepInput::mask_dir)
    // A reconstruction any dataset reader can open: this run's own sparse/, or
    // the transforms.json, root-level COLMAP files or Metashape export of a
    // dataset that arrived finished. A run pointed at one ADDS to it.
    bool model = false;
    bool geometry = false;  // normals/ or depths/, which a run adds to
    bool dense = false;
    // The folder says what built it (DatasetRecord.h).
    bool record = false;
    // features/ and matches.bin under the signatures `spirula sfm` checks
    // before reusing them, and the journal of a matching it did not finish.
    bool extracted = false, matched = false, matching_part = false;
    // The image folder the extraction signed, absolute: a moved dataset's
    // features are extracted again.
    std::string extracted_images;
    // sparse/0 aligned to laser scans by `spirula lidar`, and with what.
    bool aligned = false;
    std::vector<std::string> aligned_clouds;
    std::string aligned_bag_settings;
    bool aligned_kept_frame = false;
    // blur_rule_text of the rule the frames are sorted by; "" for none.
    std::string sorted_rule;
    // Something a resumed run can pick up instead of redoing.
    bool resumable() const { return frames || features || masks; }
};
WorkspaceState probe_workspace(const std::string& workspace,
                               const std::vector<PrepInput>& inputs);

// Polling only looks for ownership markers; the dialog needs full verification.
std::vector<std::string> workspace_artifacts(const std::string& workspace,
                                             const std::vector<PrepInput>& inputs,
                                             bool verify_sources = true);

void clear_workspace_artifacts(const sfm::resume::WorkspaceLock& lock,
                               const std::vector<PrepInput>& inputs,
                               const std::vector<std::string>& shown,
                               const std::function<void(const std::string&)>& log);

// Keep non-replaceable views in place unless rendering needs their folder.
bool prepare_scan_views_output(const std::filesystem::path& dir,
                               const std::filesystem::path& workspace, bool rebuild,
                               const std::function<void(const std::string&)>& log,
                               std::string& error);

// Is this the mask half of one of those layouts, rather than an input of its
// own? By name, which is what makes it a convention: `--mask-dir masks` is the
// SfM default and `mask_dir = "masks"` the dataparsers'.
bool is_mask_folder(const std::string& path);

// The correction editor's layer folder (app/gui/mask/MaskLayer.h), which a
// finished dataset carries beside images/ and masks/ and which holds PNGs.
bool is_mask_edits_folder(const std::string& path);

// Where older runs put PrepJob::mask_feature_prompt's masks. Nothing reads it;
// it is skipped as a camera and cleared with the project.
inline constexpr const char* kLegacyFeatureMaskDirName = "feature_masks";
bool is_feature_mask_folder(const std::string& path);

// One counter for a whole step, rather than one per input: a job with three
// videos in it should fill the bar once and never wind it back, which is the
// only thing a user watching a long extraction is reading it for.
//
// `total` is a sum of estimates -- what a container says it holds, which is
// what the step can know before it runs -- and each input replaces its own
// share of it with what it actually produced as it finishes.
struct StageTally {
    int64_t done = 0;      // items produced so far, over every input
    int64_t total = 0;     // over every input, an estimate until they are done
    int64_t started = 0;   // `done` when the input now running began

    void plan(int64_t estimate) { total += estimate; }
    // An input's share is known better than it was: a plan's frames counted.
    void replan(int64_t was, int64_t now) {
        total += now - was;
        clamp();
    }
    void settle(int64_t produced, int64_t estimated) {
        done = std::max(done, started + produced);
        total += produced - estimated;
        clamp();
        started = done;
    }
    // A planned pass that turned out not to be needed.
    void drop(int64_t estimated) {
        total -= estimated;
        clamp();
    }
    void clamp() { total = std::max(total, done); }
};

class DatasetPrep {
public:
    DatasetPrep(RunProgress* progress, RunFilms films,
                const std::atomic<bool>& cancel)
        : _prog(progress), _films(films), _cancel(cancel) {}

    // Called once, immediately before masking starts, and free to replace the
    // job's mask_* fields with the screen's -- so masking stays editable while
    // frames are extracted -- and to decide redo_masks / keep_masks.
    using RefreshFn = std::function<void(PrepJob&)>;
    // Called as the frames, then the masks, are finished.
    using DoneFn = std::function<void(Stage, const PrepJob&)>;

    // False with `error` set on failure ("cancelled" when the token was set).
    bool run(const PrepJob& job, PrepResult& out, std::string& error,
             const RefreshFn& refresh_masks = {}, const DoneFn& done = {},
             const RefreshFn& review_frames = {});

    // Recursive, matching what COLMAP's feature_extractor indexes. `skip` is a
    // sub-folder not to descend into: a masks/ nested under the images is full
    // of PNGs that are not views, and counting them doubles the dataset with
    // garbage (the guard `spirula sfm auto` has for the same layout).
    static int count_images(const std::string& dir, const std::string& skip = "");
    // Dimensions of the first image found, for the focal-length prior.
    static bool first_image_dims(const std::string& dir, int& w, int& h);
    // Every image under `dir`, named relative to it, with its pixel size --
    // zero when nothing here reads that format's header (stb has no TIFF or
    // WebP decoder; COLMAP's FreeImage does).
    struct ImageSize { std::string name; int w = 0, h = 0; };
    static std::vector<ImageSize> image_sizes(const std::string& dir,
                                              const std::string& skip = "");

private:
    void log(const std::string& s, bool detail = true);
    void enter(Stage s, const std::string& text);

    // One input's frames into `images` (images/<subdir>).
    bool extract_video(const PrepJob& job, const PrepInput& in,
                       const std::string& images, PrepResult& out,
                       std::string& error);
#ifdef SS_BUILD_SAM
    bool extract_video_streaming(const PrepJob& job, const PrepInput& in,
                                 const std::string& images,
                                 PrepResult& out, std::string& error);
#else
    // The row's LUT appended to an ffmpeg filter chain, once the file has been
    // read as one; false with `error` set when it cannot be.
    bool append_lut_filter(const PrepJob& job, const PrepInput& in,
                           std::string& chain, std::string& error);
    bool extract_video_ffmpeg(const PrepJob& job, const PrepInput& in,
                              const std::string& images, PrepResult& out,
                              std::string& error);
    // A 360 capture through ffmpeg: one decode writing the EAC canvas, frame
    // selection over those, then our own resampler into the views. ffmpeg is
    // never asked to warp -- see app/Pano360.h.
    bool extract_360_ffmpeg(const PrepJob& job, const PrepInput& in,
                            const std::string& images, PrepResult& out,
                            std::string& error);
#endif
    // A packed video's frames, written whole into `images`, cut into one
    // folder per lens. Each frame goes once its lenses are written, so a
    // resumed run finishes an interrupted pass.
    bool split_packed_frames(const PrepJob& job, const PrepInput& in, const std::string& images,
                             PrepResult& out, std::string& error);
    // Photos into the dataset's own images/<subdir>, by whichever of
    // PhotoImport the job asked for -- and the masks they came with into the
    // matching masks/<subdir>, so the two trees still mirror each other.
    bool judge_photos(const PrepJob& job, const PrepInput& in, const std::string& images,
                      std::string& error);
    bool sort_frames(const PrepJob& job, const PrepInput& in, const std::string& images,
                     std::string& error);
    bool gather_photos(const PrepJob& job, const PrepInput& in,
                       const std::string& images, const std::string& masks,
                       bool& have_masks, std::string& error);
    // ONE input's masks, so a memory bank or a click never crosses captures.
    // `folded`: the stencil went in here. `features` adds the sky as 128; with
    // `train` false, into the input's own masks (`merge_from`, "" = `masks`).
    bool generate_masks(const PrepJob& job, const PrepInput& in,
                        const std::string& images, const std::string& masks,
                        const std::string& merge_from, bool features, bool train,
                        bool& folded, std::string& error);
    bool generate_masks_builtin(const PrepJob& job, const PrepInput& in,
                                const std::string& images, const std::string& masks,
                                const std::string& merge_from, bool features, bool train,
                                bool& folded, std::string& error);
    // The static stencil on its own, for the masks segmentation did not make.
    // `merge_from` names the masks it folds in when they are not the ones it
    // writes -- the tree the photos arrived with; "" is `masks` itself.
    bool apply_stencil(const PrepJob& job, const PrepInput& in,
                       const std::string& images, const std::string& masks,
                       const std::string& merge_from, std::string& error);
    // Each lens circle rows share (StencilFollow::share), fitted once over all
    // their frames and drawn into their stencils. `images`/`masks` by input.
    void fit_shared_borders(PrepJob& job, const std::vector<std::string>& images,
                            const std::vector<std::string>& masks);
    int exec(const std::vector<std::string>& argv,
             const std::function<void(const std::string&)>& on_line = {});
    // What this input is expected to put in images/, for the step's bar: the
    // container's frame count at the run's sampling rate for a video, the file
    // count for photos, and what is already there for an input a resumed run
    // is going to keep.
    int64_t estimate_frames(const PrepJob& job, const PrepInput& in,
                            const std::string& images);
    // Measures every video on `at`'s rate together, once per adaptive group.
    bool plan_group(const PrepJob& job, size_t at, std::string& error);

    RunProgress* _prog;
    RunFilms _films;
    const std::atomic<bool>& _cancel;
    // The spacing chosen per input, and which of them have one: an adaptive
    // plan covers a whole rate group, so it is made before any of the group is
    // extracted rather than per video.
    std::vector<std::vector<int64_t>> _plans;
    std::vector<bool> _planned;
    std::vector<bool> _exact_plans;        // _plans[row] holds final kept indices (keep=0)
    std::vector<bool> _synced_rig_member;  // video joined in a cross-file SyncedVideoRig
    StageTally _frames_tally, _masks_tally;
    int _frame_threads = 0;
    // (frames written, where the bar stands): the second is ahead of the
    // first while a planned video reads through a stretch it keeps nothing of.
    std::function<void(int64_t, int64_t)> _frame_progress;
    // An input's plan came out at this many images: the step's total, which
    // was guessed from the frame rate, takes it. Set while frames are made.
    std::function<void(size_t row, int64_t images)> _replan;
    // Two videos read side by side share one bar: where each one's pass over
    // its clip (following the camera, measuring motion) reports instead.
    std::function<void(int64_t done)> _scan_hook;
    std::vector<std::string> _left_out;   // kSkippedListFile, as this run sorts
    std::vector<std::string> _unbuilt;    // ... and its "- " lines
    std::vector<bool> _streamed;          // ruled on by streaming extraction as it went
    bool _split_later = false;            // packed lenses wait for the review
    bool _sorted = false;                 // sort_frames ran on some input
};

}  // namespace gui
