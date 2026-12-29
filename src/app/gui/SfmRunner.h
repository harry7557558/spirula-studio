#pragma once

// SfmRunner -- turns raw images or a video into a trainable dataset using this
// repository's own structure-from-motion, with nothing else installed.
//
// Same public shape as ColmapRunner (start / cancel / state / stage / error /
// dataset_dir / image_dir / drain_log) plus a progress fraction, so GuiApp
// drives either one through the same code.
//
// Pipeline:
//   DatasetPrep  (frames, sharpest-frame selection, .insv track split, masks)
//   spirula sfm auto  ->  <workspace>/sparse/0/{cameras,images,points3D}.bin
//
// The reconstruction runs in this process (app/gui/SfmInProcess.h). `subprocess`
// runs it as a child of this same executable instead -- the escape hatch for a
// driver that resets under a long solve. Either way the screen reads the same
// typed status, from the event stream or from the snapshot the child writes.

#include "app/gui/DatasetPlan.h"
#include "app/gui/DatasetPrep.h"
#include "app/gui/LensTable.h"
#include "core/Env.h"
#include "app/gui/SfmProgress.h"
#ifdef SS_TOOL_SFM
// Reaches the Vulkan headers, which a build without the module may not have.
#include "sfm/core/Manifest.h"
#endif
#include "app/gui/FilmReel.h"
#include "app/gui/GeometryRunner.h"
#include "app/gui/LidarStep.h"
#include "app/gui/PrepProgress.h"
#include "i18n/catalog/Dataset.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace sfm::resume { class WorkspaceLock; }

namespace gui {

// The camera models the dataset parser and renderer can also consume,
// EQUIRECTANGULAR included (ColmapParser reads model 17, 2:1 aspect checked).
// A capture can mix them: the manifest gives one input its own -- build_manifest().
inline const char* kSfmCameraModels[] = {
    "opencv", "pinhole", "simple-pinhole", "radial",
    "full-opencv", "opencv-fisheye", "thin-prism-fisheye", "equirectangular",
};
inline constexpr int kNumSfmCameraModels = 8;

// What the combo boxes show for each of the above, in the same order.
inline std::vector<const spirula::i18n::Msg*> sfm_camera_model_labels() {
    namespace m = spirula::i18n::msg::dataset;
    return {&m::lens_opencv, &m::lens_pinhole, &m::lens_simple_pinhole,
            &m::lens_radial, &m::lens_full_opencv, &m::lens_fisheye_opencv,
            &m::lens_fisheye_thin_prism, &m::lens_equirectangular};
}

// The sentence beside each of them: which physical camera it is for. The
// choice is the one thing on the screen a user cannot check afterwards -- a
// dual-fisheye 360 clip fitted with the panorama model reconstructs into
// nothing -- so the picker carries a description per row, not one per combo.
inline std::vector<const spirula::i18n::Msg*> sfm_camera_model_helps() {
    namespace m = spirula::i18n::msg::dataset;
    return {&m::lens_opencv_help, &m::lens_pinhole_help,
            &m::lens_simple_pinhole_help, &m::lens_radial_help,
            &m::lens_full_opencv_help, &m::lens_fisheye_opencv_help,
            &m::lens_fisheye_thin_prism_help, &m::lens_equirectangular_help};
}

// Does this model describe a fisheye circle rather than a rectilinear frame?
inline bool sfm_model_is_fisheye(const std::string& m) {
    return m == "opencv-fisheye" || m == "thin-prism-fisheye";
}

// What `spirula sfm` spells each of SfmJob's choices as, in index order.
inline const char* const kSfmQuality[] = {"low", "medium", "high", "extreme"};
inline const char* const kSfmCameraMode[] = {"single", "folder", "image"};
// Index 0 was "automatic" (by image count) and reads as pair selection now.
inline const char* const kSfmPairs[] = {"auto", "exhaustive", "sequential",
                                        "prefilter"};
inline constexpr int kPairsExhaustive = 1, kPairsSequential = 2, kPairsPrefilter = 3;
inline int sfm_pairs(int v) {
    return v == kPairsExhaustive || v == kPairsSequential ? v : kPairsPrefilter;
}
inline const char* const kSfmMapper[] = {"flat", "bottom-up", "global"};
inline const char* const kSfmFeatures[] = {"sift", "aliked-n16rot", "aliked-n32",
                                           "loma-b128", "loma-b"};
inline const char* const kSfmMetricGps[] = {"none", "horizontal", "full", "auto"};
inline const char* const kSfmSensorGauge[] = {"none", "up", "auto"};
inline const char* const kSfmExifAttitude[] = {"none", "up", "auto"};
inline const char* const kSfmTrackUse[] = {"none", "firm", "auto", "all"};

template <int N>
const char* sfm_pick(const char* const (&table)[N], int i, int fallback = 0) {
    return table[(i >= 0 && i < N) ? i : fallback];
}

// SfmJob::matcher: 0 brute force, 1 "the learned matcher for this frontend"
// (a learned matcher only reads the descriptors it was trained on, so which one
// follows --features), 2 FlexGlue, which reads pixels and takes any frontend.
inline const char* sfm_matcher_for(int features, int matcher) {
    if (matcher == 2) return "flexglue";
    if (features == 0 || matcher != 1) return "bruteforce";
    const std::string f = sfm_pick(kSfmFeatures, features);
    return f.rfind("loma", 0) == 0 ? sfm_pick(kSfmFeatures, features) : "lightglue";
}

// SS_SFM_SUBPROCESS=1 starts a session with the escape hatch below on.
inline bool sfm_subprocess_default() {
    const char* v = spirula::env("SFM_SUBPROCESS");
    return v && *v && *v != '0';
}

// `spirula sfm` options the panel edits without a member of their own, by flag
// name: only what differs from the default (SfmOptions.h).
using SfmOptionMap = std::map<std::string, std::string>;

// Everything the reconstruction step reads and no earlier step does. A live
// run takes the whole block when it reaches that step (SfmRunner::update), so
// a member added here cannot be left behind on the screen.
struct SfmReconSettings {
    // Keep feature detection out of the masked areas too, not only training.
    // Off still writes the masks -- worth it where what they cover holds still
    // and carries the finer detail the cameras converge on.
    bool mask_features = true;
    int quality = 2;                  // 0 low, 1 medium, 2 high, 3 extreme
    std::string camera_model = "opencv";
    int camera_mode = 1;              // 0 single, 1 per folder, 2 per image
    int pairs = kPairsPrefilter;      // kPairs*; see sfm_pairs()
    int overlap = 10;                 // sequential neighbours
    // Sequential pairing only: also match the pairs GPU pair selection finds,
    // so a capture that comes back on itself links across the seam instead of
    // breaking into one model per unbroken run of frames.
    bool loop_closure = true;
    // The Mapping table's first row (LensTable.h); later rows are kept on
    // the inputs. 0 / empty are its automatic values.
    float init_focal_px = 0.0f;       // px
    int init_focal_exact = -1;        // 1 held, 0 refined, -1 automatic (LensPrior::exact)
    bool init_factory = true;         // the file's lens calibration, where it has one
    // Starting distortion, "k1,k2,..." in the lens model's own order, or "^".
    std::string init_distortion;
    // Principal point offset from the frame's centre, "dx,dy" px.
    std::string init_centre;
    // When bundle adjustment fits the distortion: 0 throughout, 1 only in the
    // finishing pass, 2 never -- hold init_distortion as a calibration.
    int distortion_refine = 0;
    // One more bundle adjustment at the very end with every image on its own
    // intrinsics, whatever the camera sharing above says.
    bool final_per_image_intrinsics = false;
    // ... and one with the rigs released, every image on its own pose.
    bool final_free_rig = false;
    // 0 flat, 1 bottom-up. Flat for every capture, whatever its size: there is
    // no automatic switch, here or in `spirula sfm`.
    int mapper = 0;
    // An index into kSfmFeatures. A frontend choice, not a quality level: the
    // learned ones run on their own resolution ladder, so the quality preset
    // means something different for each.
    int features = 0;
    // 0 brute force, 1 the frontend's learned matcher (not for SIFT), 2
    // FlexGlue (any frontend). See sfm_matcher_for.
    int matcher = 0;
    // Any GPS, video or EXIF: 0 off, 1 latitude and longitude, 2 with altitude,
    // 3 (default) the CLI's `auto`. Saved in presets, so `auto` is appended.
    int metric_gps = 3;
    // The video's own IMU: 0 off, 1 orientation only, 2 (the default)
    // orientation and the accelerometer's scale where it passes its checks.
    int sensor_gauge = 2;
    // The camera track's chunks the reconstruction goes by: 0 none, 1 firm
    // ones, 2 those and any with no slip of scale, 3 (the default) all.
    int track_use = 3;
    // The camera attitude a drone writes into each photo: 0 off, 1 orientation
    // only, 2 (the default) orientation and north.
    int exif_attitude = 2;
    // Keep features/, matches.bin and .resume/ after a finished run. On by
    // default and remembered between sessions: they are what makes a cancelled
    // or failed reconstruction resumable (sfm/core/Resume.h).
    bool keep_intermediate = true;
    // Bundle adjustment on the host from the start. The escape hatch for a
    // driver that resets under a long solve: a run falls back by itself when
    // the device fails, but only after paying for the failure.
    bool ba_cpu = false;
    // Image size, feature count, pair-selection breadth, the selected
    // detector's and matcher's own knobs and the mapper's, where they differ
    // from the default.
    SfmOptionMap options;
    // Extra flags typed by the user, appended verbatim: the escape hatch for
    // what the panel does not surface (`spirula sfm auto --help` lists it).
    std::string extra_args;
};

struct SfmJob : SfmReconSettings {
    // ---- shared with ColmapRunner's path ----
    PrepJob prep;
    // ... and so is this: the depth and normal maps are written after the
    // reconstruction, from the dataset it produced, whichever engine made it.
    GeometryJob geometry;
    // Laser scans the model is aligned with; they replace the geometry step.
    LidarJob lidar;
    DenseJob dense;

    // What the user asked to redo or keep; the plan (DatasetPlan.h) decides
    // the rest, step by step, against what the workspace records.
    PlanRequest request;
    // Reconstruct in a child process instead of this one: the escape hatch for
    // a driver that resets under a long solve. SS_SFM_SUBPROCESS=1 starts a
    // session with it on.
    bool subprocess = sfm_subprocess_default();

    // Canonical UUID passed to in-process and child runs; empty uses shared
    // precedence.
    std::string device_selector;

    // What colour space the photographs are in. Everything that reads pixels --
    // SfM, AI masking, depth and normals -- converts to sRGB first, which is
    // what those detectors and models were trained on. Empty = Rec.709/sRGB.
    std::string image_gamut;
    std::optional<bool> image_is_linear;
    // What the detectors and models see, brightened in linear light: "", "auto"
    // or stops (core/ColorSpace.h). Training reads the files as they are.
    std::string image_exposure;
    // Each empty field selects the common source setting when it exists.
    spirula::ImageColor point_color;
};

// The Mapping table's first row as the job keeps it (LensTable.h).
inline LensPrior first_lens_prior(const SfmReconSettings& s) {
    LensPrior p;
    if (s.init_focal_px > 0) {
        char buf[32];   // all of a float's digits: this text is what the run reads
        std::snprintf(buf, sizeof buf, "%.8g", s.init_focal_px);
        p.focal = buf;
    }
    p.distortion = s.init_distortion;
    p.centre = s.init_centre;
    p.exact = s.init_focal_exact;
    p.factory = s.init_factory ? -1 : 0;
    return p;
}

inline spirula::ImageColor resolve_point_color(const SfmJob& job,
                                               const std::vector<PrepInput>& inputs) {
    const spirula::ImageColor fallback{job.image_gamut, job.image_is_linear};
    std::optional<spirula::ImageColor> common;
    for (const PrepInput& in : inputs) {
        if (in.path.empty()) continue;
        spirula::ImageColor color = in.color.value_or(fallback);
        if (color.gamut.empty()) color.gamut = in.detected_color.gamut;
        if (color.gamut.empty()) color.gamut = "Rec.709";
        color.linear = color.linear.value_or(in.detected_color.linear.value_or(false));
        if (!common) {
            common = std::move(color);
        } else {
            if (common->gamut != color.gamut) common->gamut = "Rec.709";
            if (common->linear != color.linear) common->linear = false;
        }
    }
    spirula::ImageColor output = job.point_color;
    if (output.gamut.empty()) output.gamut = common ? common->gamut : "Rec.709";
    if (!output.linear) output.linear = common && common->linear.value_or(false);
    return output;
}

// Whether `overlap` and `loop_closure` mean anything.
inline bool sequential_pairing(const SfmReconSettings& j) {
    return sfm_pairs(j.pairs) == kPairsSequential;
}

// What a learned frontend still has to fetch, in order; empty for SIFT with
// brute force, and empty once both artifacts are cached or chosen.
std::vector<PendingDownload> sfm_feature_downloads(int features, int matcher);
// The downloadable models it reads (ALIKED, LightGlue), which a chosen file
// can stand in for, and whether one has neither a file chosen nor its download.
std::vector<std::string> sfm_fetched_weights(int features, int matcher);
bool sfm_weights_missing(const std::string& id);
// The weights files it reads that the user brings (LoMa, FlexGlue), chosen or not.
std::vector<std::string> sfm_own_weights(int features, int matcher);
// Everything downloaded and every own file chosen.
bool sfm_features_cached(int features, int matcher);

class SfmRunner {
public:
    enum class State { Idle, Running, Done, Failed, Cancelled };

    ~SfmRunner();

    // "" when spirula-sfm is available, otherwise why it is not.
    static std::string availability();

    // `films` are the screen's picture reels, null for a caller with no
    // screen; they outlive the run.
    void start(const SfmJob& job, RunFilms films = {}, MaskRecordDraft mask_draft = {});
    // Replace the settings no stage has read yet, so the screen's masking and
    // reconstruction options stay live while an earlier stage works. The
    // inputs, the output folder and the frame settings define the run and are
    // never taken from here.
    void update(const SfmJob& job);
    void cancel();

    State state() const { return _state.load(); }
    // The frames are out and the run is waiting to be told they are the ones
    // wanted (PrepJob::review_frames). The settings that sort them are read
    // when it is told.
    bool reviewing() const { return _reviewing.load(); }
    void continue_review() { _review_go = true; }
    // Which step the run is on, how far through, and its lines -- everything
    // the dataset screen draws.
    RunProgress& steps() { return _prog; }
    std::string stage();
    std::string error();
    std::string dataset_dir();
    // The scans as one cloud, when they were all the run was given: there is
    // no dataset to train on then. "" otherwise.
    std::string made_cloud();
    std::pair<int, int> cloud_scans();
    std::string image_dir();
    // What the trainer's mask_dir should be, or "" when the dataset has no
    // masks. Usually "masks" (the parser default); an absolute path when the
    // masks were only read, which is what photos used where they are do.
    std::string mask_dir();
    // Are those masks white where the image is REMOVED? Only ones the run
    // handed on untouched can be; what it wrote is the usual way round.
    bool mask_flipped() const;
    // 0..1 within the current stage, or -1 when it cannot be estimated.
    float progress() const;
    // Where the child is writing its snapshots, and the two folders the screen
    // reads alongside them. Set once the run has decided its workspace; empty
    // before that and for a run that produced neither.
    std::string progress_dir();
    // The extractor's downscaled copies, for a screen drawing the frames.
    std::string thumbs_dir();
    // The matches the verification stage has produced so far.
    std::string live_matches_path();
    std::string features_dir();
    std::string matches_path();
    // The two folders the reconstruction is reading, absolute: what the
    // previews draw their pictures from. `sfm_mask_dir` is "" when the dataset
    // has none.
    std::string sfm_image_dir();
    std::string sfm_mask_dir();
    // Throw away what the last run left for the screen to read: the snapshot
    // directory, the feature files and matches.bin. Deliberately NOT done when
    // the run ends -- going back to the features or the match map after a
    // reconstruction finishes is the ordinary thing to do, and they are the
    // only copy of what it found. Call it when the screen is done with them:
    // leaving the dataset screen, or closing the app. A no-op while a run is
    // going, and for a job that asked to keep them.
    void sweep_intermediates(const sfm::resume::WorkspaceLock* held = nullptr);
    // Never sweeps them: the matches were edited by hand, and a run that
    // matched again would throw the edit away.
    void keep_intermediates();
    // Done, but under half the images registered (or a high reprojection
    // error). The dataset is usable; the user should know it has gaps.
    bool partial() const { return _partial.load(); }
    // Done, but the metric frame asked for could not be fitted: the model is
    // in its own units, not metres.
    bool not_metric() const { return _not_metric.load(); }

#ifdef SS_TOOL_SFM
    // Capture-relative groups, shared by the local manifest and Machines.
    static std::vector<sfm::SequenceDef> build_sequences(const SfmJob& job);
    static std::vector<sfm::RigDef> build_rigs(const PrepJob& prep,
                                               const PrepResult* res = nullptr);
#endif

private:
    friend void prepare_machine_capture(const std::filesystem::path&, const std::filesystem::path&);
    using PrepareOnly = std::function<void(const SfmJob&, const PrepResult&, const LidarPrep&)>;
    static void require_capture_plan(const WorkspaceState& prior, const DatasetPlan& plan);
    void run(SfmJob job, MaskRecordDraft mask_draft, const PrepareOnly& prepare_only = {});
    // The three parts of update(), applied where the run reaches them.
    void take_reconstruction(SfmJob& job);
    void take_masking(PrepJob& prep);
    void take_selection(PrepJob& prep);
    void take_geometry(SfmJob& job);
    void take_dense(SfmJob& job);
    void log(const std::string& line, bool detail = true);
    void set_stage(Stage st, const std::string& s);
    // Stage changes driven by the child's output, which repeats a stage's
    // lines many times over. `relabel` keeps the running step's bar.
    void set_stage_if_new(Stage st, const char* s, bool relabel = false);
    // Where the run is: polled from the child's status.bin, or handed over
    // by the in-process run. apply_status is what both feed.
    void poll_status();
    void apply_status(const RunStatus& st);
#ifdef SS_TOOL_SFM
    // The panel's per-input lens and focal rows, as the file the run reads.
    sfm::Manifest build_manifest(const SfmJob& job, const PrepResult& prep);
    void append_lens_rows(const SfmJob& job, const PrepResult& prep, sfm::Manifest& man);
    void append_bag_captures(const SfmJob& job, const PrepInput& in, sfm::Manifest& man);
#endif
    std::vector<std::string> recon_args(const SfmJob& job,
                                        const PrepResult& prep);

    std::thread _worker;
    std::atomic<State> _state{State::Idle};
    std::atomic<bool> _cancel{false};
    std::atomic<bool> _reviewing{false}, _review_go{false};
    std::atomic<bool> _partial{false};
    std::atomic<bool> _not_metric{false};
    // The child said how it ended, so the exit code need not be interpreted.
    bool _have_status = false;
    int64_t _status_mtime = 0;
    MappingWork _map_work;
    RunProgress _prog;
    RunFilms _films;
    std::mutex _mu;
    std::string _error, _dataset_dir, _image_dir, _mask_dir, _made_cloud;
    std::pair<int, int> _cloud_scans;
    std::atomic<bool> _mask_flipped{false};
    // Absolute; what the screen polls while the run is going.
    std::string _progress_dir, _features_dir, _matches_path;
    std::string _sfm_image_dir, _sfm_mask_dir;
    // The workspace whose intermediates are still on disk, "" when there are
    // none to sweep (see sweep_intermediates).
    std::string _sweep_dir;
    SfmJob _live;                        // guarded by _mu; see update()
};

}  // namespace gui
