// The one option surface of the SfM pipeline: an aggregate of the stage option
// structs, plus a descriptor table that every consumer reads instead of writing
// its own list.
//
// Why a table. The pipeline has ~90 knobs spread over eight option structs, and
// three consumers need the same view of them: the CLI parser, `--help`, and
// (port plan phase 5) the GUI's options editor. Written by hand that is three
// lists that drift; here the table is the source of truth and each consumer is
// one macro expansion over it -- the same shape as the trainer's generated
// SS_CONFIG_FIELDS / ConfigUI pair.
//
// What is NOT in the table: flags that do not name one scalar field.
// `--camera-model PREFIX=MODEL` and `--focal PREFIX=F` also feed a per-group
// override list, `--no-manage` moves four fields at once, `--check` / `--audit`
// pick what the command does rather than how, and `-o/--output` is positional
// in spirit. Those stay hand-parsed in the CLI, which tries them *before* the
// table, so a hand-parsed name always wins.
//
// Layering: the sub-option structs are untouched, and the pipeline-level knobs
// here are the ones that span stages (`--max-error` is one tolerance measured
// in one frame, D47, but two struct fields; `--device`, `--quiet` and the
// camera settings likewise). finalize() is what fans them out; nothing else
// may, or the CLI and the GUI would have to agree on the fan-out separately.
#pragma once

#include "data/ImageColors.h"

#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

#include "core/ColorSpace.h"
#include "sfm/core/CameraSetup.h"
#include "sfm/core/Sequence.h"
#include "sfm/feature/Matcher.h"
#include "sfm/feature/Extractor.h"
#include "sfm/feature/LearnedMatcher.h"
#include "sfm/feature/PairSelection.h"
#include "sfm/feature/Sift.h"
#include "sfm/geometry/TwoView.h"
#include "sfm/map/Bottomup.h"
#include "sfm/map/Mapper.h"
#include "sfm/map/Merge.h"

namespace spirula { namespace i18n { struct Msg; } }

namespace sfm {

// Which subcommands accept a flag. A name may be reused across commands as long
// as the masks are disjoint -- `--max-error` is the verification/mapping
// tolerance for auto/match/map and the *alignment* tolerance for merge, which
// are genuinely different quantities with the same spelling.
enum CmdMask : uint32_t {
    CMD_AUTO    = 1u << 0,
    CMD_EXTRACT = 1u << 1,
    CMD_MATCH   = 1u << 2,
    CMD_MAP     = 1u << 3,
    CMD_MERGE   = 1u << 4,
    CMD_ALL     = CMD_AUTO | CMD_EXTRACT | CMD_MATCH | CMD_MAP | CMD_MERGE,
};

// Basic is what a first-time user has to think about and what the GUI shows
// unfolded; Advanced is everything else; Alias is a second spelling of a field
// already listed (parsed, but not printed twice or offered to the GUI).
enum class Tier { Basic, Advanced, Expert, Alias };

// One video whose IMU and GPS cover the images under `prefix` ("" = all).
struct TelemetryInput {
    std::string prefix;
    std::string path;
    double fps = 0;           // stem index -> seconds; 0 = the file's own rate
    double time_offset = 0;   // seconds added to every frame time
    // Off drops that half of the file's readings before anything sees them;
    // the lens calibration it carries is still read.
    bool imu = true, gps = true;
    // The camera track extraction left for these frames (sfm/slam/Trajectory.h);
    // `path` may then be empty: a video with a track and no telemetry.
    std::string track;
    // Off: the frames are a stitch of the file's lenses, so its lens
    // calibration is left out (core/LensCalibration.h).
    bool lens = true;
};

// The aggregate. Sub-option structs are held unchanged so that library callers
// -- the tests, the mapper's own defaults -- are unaffected by anything here.
struct SfmConfig {
    // ---- pipeline-level knobs ----
    // Preset (auto only). Applied before the table's overrides, so an explicit
    // flag always wins; see applyPresets().
    std::string quality = "high";
    // Pair selection whatever the image count: one default, so two runs differ
    // only by what their flags say.
    std::string pairs = "prefilter";
    int overlap = 10;
    // Sequential only: adds the `--pairs prefilter` shortlist to the window, so a
    // walk that comes back on itself links across the seam (COLMAP's
    // loop_detection); see src/sfm/README.md.
    bool loop_closure = true;
    // Every sequential window also links i to i + 2^k for k < overlap
    // (COLMAP's SequentialMatching.quadratic_overlap).
    bool quadratic_overlap = false;
    // Match the rig-mates of every chosen pair of two rig frames, by what the
    // members' known rotations say faces what (sfm/feature/RigPairs.h).
    bool rig_pairs = true;
    double rig_pair_angle = 30.0;
    int rig_pair_min_inliers = 30;

    // The one geometric tolerance, in extraction pixels (D47): the two-view
    // verifier's inlier radius and the mapper's reprojection cap are the same
    // quantity in the same frame. finalize() writes both.
    double max_error = 3.0;
    // 0 means "whatever the selected frontend wants" -- 3200 for SIFT, 1600
    // for a learned one, mirroring COLMAP's EffMaxImageSize(). Resolved in
    // finalize(), so a command that applies no presets (extract, match) still
    // gets the right one instead of running ALIKED at SIFT's resolution and
    // spending four times the VRAM on it.
    int max_image_size = 0;
    std::string mask_dir;
    // Swap keep and ignore in every mask, for the exporters that paint the
    // region to REMOVE (sfm/core/Mask.h).
    bool flip_mask = false;
    // Drop keypoints only on mask_dir's segment band (the sky), keeping its 0s:
    // masks that hide people from training but not from SfM.
    bool mask_segment_only = false;

    // The input files' colour space. Pixels convert to sRGB on decode, which
    // is what the detectors and the AI models were trained on.
    spirula::ImageColors image_colors;
    std::optional<spirula::ImageColor> point_color;
    std::string image_gamut = "Rec.709";
    bool image_is_linear = false;
    // "auto" or stops, for what the detectors see; finalize() parses it.
    std::string image_exposure;
    colorspace::Exposure exposure;
    // "srgb" leaves point colours there (trainer: point_color_gamut Rec.709);
    // "image" writes them back in the photographs' space, the trainer's default.
    std::string point_color_space = "srgb";

    // Camera setup. The string forms are what the table and the GUI see; the
    // parsed forms live in `camera` after finalize(). `--camera-model` and
    // `--focal` also accept PREFIX=VALUE, which the CLI routes straight into
    // camera.overrides and never through these.
    std::string camera_mode = "folder";
    std::string camera_model = "opencv";
    double focal = 0;
    // Starting distortion coefficients, "k1,k2,..." in the camera model's BA
    // order. Empty starts at zero, as COLMAP does.
    std::string distortion;
    // "cx,cy" in pixels; empty is the image centre.
    std::string principal_point;
    // Whether camera_mode is pinned, by an explicit --camera-mode or a
    // manifest's (D20). Unpinned, buildCameras may still switch a Folder
    // default to Image for a set that is plainly a photo collection (D48).
    bool camera_mode_pinned = false;

    // Stage switches that are not a field of any stage's options.
    bool verify = true;                 // match: geometric verification
    bool compact_unused_features = true;   // compact stored-match feature rows
    bool final_principal_point = true;  // one PP-free global BA at the end (D51)
    bool final_extra_params = true;     // ... releasing the distortion too (D72)
    // One more, after those, with every image on its own intrinsics (D73).
    bool final_per_image_intrinsics = false;
    // Write the finished model in an upright, centred, unit-sized frame rather
    // than in whatever gauge the seed pair left it in (map/Orient.h).
    bool orient = true;
    // What levels a model nothing measured: "ground" (the plane its points
    // stand on, the walls and the footprint) or "cameras" (their mean up axis).
    std::string level = "ground";
    // What each image's EXIF Orientation is worth: "none", "orient" (the up
    // direction only, pixels untouched) or "apply" (turn the pixels).
    // docs/datasets.md, "EXIF orientation".
    std::string exif_orientation = "orient";
    // Instead: fix the gauge from an outside measurement in metres, so the
    // model is written metric (map/MetricGauge.h, D74).
    std::string metric_positions;       // one `image_name X Y Z` per line
    // The GPS a capture carries: "none", "horizontal" (latitude and longitude,
    // tilt left to the cameras), "full" (altitude as well), or "auto", which
    // resolves per capture before anything reads it (applyMetricGpsAuto).
    std::string metric_gps = "auto";
    double metric_max_error = 0;        // metres; 0 from the positions' own scatter
    // The camera attitude each image records (map/AttitudeGauge.h): "auto"
    // takes up and north, "up" the tilt alone, "none" ignores it.
    std::string exif_attitude = "auto";
    // The video's own IMU and GPS (map/SensorGauge.h). `telemetry` names one
    // file covering every image; the manifest lists several. "auto" takes
    // up, scale and place from whatever passes, "up" the orientation alone.
    std::string telemetry;
    std::string sensor_gauge = "auto";
    std::vector<TelemetryInput> telemetry_inputs;   // manifest entries + --telemetry
    // Image path prefixes whose own EXIF GPS / recorded attitude is ignored
    // (the manifest's `exif:`); "" covers every image.
    std::vector<std::string> exif_gps_off, exif_attitude_off;
    // The same sensors inside the reconstruction (sfm/map/SensorPriors.h):
    // verification with the gyro's rotation fixed, registrations and solves
    // held to the sensors, pairs within `sensor_pair_radius` metres of GPS.

    // The camera track extraction left beside the frames (map/TrackPriors.h):
    // `track` names one file covering every image; the manifest lists several.
    std::string track;
    // Which chunks are gone by at all: `all`; `auto` those that are firm
    // (the file's lens, the accelerometer's scale) or in which no slip of
    // the scale was found; `firm`; `none`.
    std::string track_use = "all";
    bool track_pairs = true;    // match the pairs the path makes neighbours
    bool track_verify = true;   // drop a pair matched to a place the path was not at
    bool track_seed = true;     // start each chunk's model from the tracked poses
    bool sensor_verify = true;
    bool sensor_map = true;
    bool sensor_pairs = false;   // on request only: extra matching, see src/sfm/README.md
    // An equirect camera declares camera -Y as up (a horizon-levelled stitch);
    // refused per solve when the images disagree (ExifGpsPriors).
    bool level_erp = true;
    double sensor_pair_radius = 20.0;
    double sensor_max_dt = 3.0;   // seconds a gyro rotation prior may span
    // Beside a fixed metric_max_error: cameras farther from the metric fit than this
    // fraction of the reference positions' RMS radius are outliers too, so a long
    // flight is not judged by a threshold made for a walk (map/MetricGauge.h).
    double metric_max_error_frac = 0.03;
    // Rigs (sfm/core/Rig.h): --rig and the manifest, resolved against the image
    // names once they are known. `final_free_rig` runs one last bundle
    // adjustment with every image on its own pose.
    std::vector<RigDef> rigs;
    bool final_free_rig = false;
    // Sequences (sfm/core/Sequence.h, D79): --sequence and the manifest, the
    // same way. Matching takes each one's temporal window; the mapper trusts
    // neighbours first. Empty leaves both exactly as they were.
    std::vector<SequenceDef> sequences;
    bool merge_ba = true;               // merge: bundle-adjust across the seams
    bool in_place = false;              // merge: write back over the input

    // Inputs the `map` subcommand names by flag (auto takes them positionally).
    std::string image_dir;
    std::string feature_dir;
    std::string resume;
    bool check = false;

    // `auto`: pick up what an interrupted run of the same settings left in the
    // workspace -- the feature files it wrote, the pair list it chose, the pairs
    // verification finished (sfm/core/Resume.h). Off starts every stage over.
    bool reuse = true;
    // Per stage, with `reuse` on: `keep` takes features/ or matches.bin as they
    // are, whatever made them, and records them as made with these settings;
    // `redo` makes them again even when they are current.
    std::string reuse_features = "auto";
    std::string reuse_matches = "auto";

    // Runtime.
    int threads = 0;           // host worker pools; 0 = hardware_threads()
    int decode_threads = 0;    // image decode pool; 0 = hardware_threads()
    int decode_budget_mb = 0;  // 0 = ImageLoadOptions default
    // Input spelling; downstream options carry the canonical UUID below.
    int device = -1;
    // Canonical UUID resolved at entry and fanned into each stage; empty means no
    // usable native device.
    std::string device_selector;
    bool quiet = false;
    // Raw --device spelling; request_set preserves an explicit empty value.
    std::string device_request;
    bool device_request_set = false;

    // Which frontend runs. "sift" is the GPU one; aliked-* and loma-* are the
    // learned ones and need the inference layer. Two flags and not one because
    // learned descriptors can also be matched brute-force.
    std::string features = "sift";
    std::string matcher = "bruteforce";

    // ---- the stage option structs, unchanged ----
    SiftOptions sift;
    AlikedOptions aliked;
    LomaOptions loma;
    LightGlueOptions lightglue;
    LomaMatchOptions loma_match;
    FlexGlueMatchOptions flexglue;
    MatchOptions match;
    PairSelectionOptions prefilter;
    TwoViewOptions twoview;
    CameraSetupOptions camera;
    MapperOptions mapper;
    ManagerOptions manager;
    MergeOptions merge;
    BottomUpOptions bup;
    // The schedule both mappers run once they have models: merge levels with
    // growth and a joint solve between them, then the finishing passes
    // (sfm/map/Assemble.h). Its flags are spelled --bup-* for history; they are
    // not the bottom-up mapper's alone.
    AssembleOptions assemble;
    // How the mapper is scheduled: "flat" is one incremental reconstruction of
    // the whole capture, "bottom-up" reconstructs small atoms of the view graph
    // and merges them upwards (D57). "hierarchical" is accepted as the old name
    // for "bottom-up".
    //
    // Flat whatever the capture is, and there is deliberately no size-based
    // switch: bottom-up has not been measured on enough captures to pick it for
    // a user, and a schedule that changes under you at some image count makes
    // every comparison between two runs a question about which one ran.
    std::string mapper_mode = "flat";

    // Fan the pipeline knobs out into the structs above and validate what the
    // table's ranges cannot. Returns an empty string, or the error to print.
    // Call once, after parsing and after the presets.
    std::string finalize(uint32_t cmd);

    // Resolve the request into one canonical UUID and fan it into every stage.
    // Selection errors fail before hardware creation; empty means no usable
    // Vulkan device.
    std::string resolveDevice();

    // Resolve a --device value for direct BA without mutating this config.
    // `request_set` preserves an explicit Auto when the value is empty.
    static std::string selectorForDevice(const std::string& request,
                                         bool request_set, std::string& error);

    PairMode pairMode() const;
    // Whether the GPS sets the written metric frame; an unresolved "auto" does not.
    bool metricGps() const { return metric_gps == "horizontal" || metric_gps == "full"; }
};

// F(member, name, cmds, tier, group, lo, hi, choices, help)
// G also supplies localized labels and help for GUI folds.
// See src/sfm/README.md for column definitions.
#define SFM_CONFIG_FIELDS(F, G)                                                                    \
    /* ---- pipeline ---- */                                                                       \
    F(quality, "quality", CMD_AUTO, Tier::Basic, "pipeline", 0, 0, "low|medium|high|extreme",      \
      quality)                                                                                     \
    F(pairs, "pairs", CMD_AUTO | CMD_MATCH, Tier::Basic, "pipeline", 0, 0,                         \
      "exhaustive|sequential|prefilter", pairs)                                                    \
    F(overlap, "overlap", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "pipeline", 1, 1000000,  \
      "",                                                                                          \
      overlap)                                                                                     \
    F(loop_closure, "loop-closure", CMD_AUTO | CMD_MATCH, Tier::Advanced, "pipeline", 0, 0, "",    \
      loop_closure)                                                                                \
    F(quadratic_overlap, "quadratic-overlap", CMD_AUTO | CMD_MATCH, Tier::Advanced, "pipeline", 0, \
      0, "", quadratic_overlap)                                                                    \
    F(rig_pairs, "rig-pairs", CMD_AUTO | CMD_MATCH, Tier::Advanced, "pipeline", 0, 0, "",          \
      rig_pairs)                                                                                   \
    F(rig_pair_angle, "rig-pair-angle", CMD_AUTO | CMD_MATCH, Tier::Advanced, "pipeline", 0, 180,  \
      "", rig_pair_angle)                                                                          \
    F(rig_pair_min_inliers, "rig-pair-min-inliers", CMD_AUTO | CMD_MATCH, Tier::Advanced,          \
      "pipeline", 0, 100000, "", rig_pair_min_inliers)                                             \
    F(max_error, "max-error", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "pipeline", 0.1,     \
      100, "", max_error)                                                                          \
    F(max_image_size, "max-image-size", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "pipeline", 0,     \
      20000, "", max_image_size)                                                                   \
    F(mask_dir, "masks", CMD_AUTO | CMD_EXTRACT, Tier::Basic, "pipeline", 0, 0, "", masks)         \
    F(mask_dir, "mask-dir", CMD_AUTO | CMD_EXTRACT, Tier::Alias, "pipeline", 0, 0, "", mask_dir)   \
    F(flip_mask, "flip-mask", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "pipeline", 0, 0, "",        \
      flip_mask)                                                                                   \
    F(mask_segment_only, "mask-segment-only", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "pipeline",  \
      0, 0, "", mask_segment_only)                                                                 \
    /* ---- colour ---- */                                                                         \
    F(image_gamut, "image-gamut", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "colour", 0, 0,          \
      "Rec.709|ACES2065-1|ACEScg|Rec.2020|AdobeRGB|ProPhotoRGB|DCI-P3", image_gamut)                 \
    F(image_is_linear, "image-linear", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "colour", 0, 0, "", \
      image_linear)                                                                                \
    F(image_exposure, "image-exposure", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "colour", 0, 0,    \
      "", image_exposure)                                                                          \
    F(point_color_space, "point-color", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "colour", 0, 0,    \
      "srgb|image", point_color)                                                                   \
    /* ---- camera ---- */                                                                         \
    F(camera_mode, "camera-mode", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Basic, "camera", 0, 0,     \
      "single|folder|image", camera_mode)                                                          \
    F(camera_model, "camera-model", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Basic, "camera", 0, 0,   \
      "simple-pinhole|pinhole|radial|opencv|full-opencv|opencv-fisheye|thin-prism-fisheye|equirectangular", \
      camera_model)                                                                                \
    F(focal, "focal", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Basic, "camera", 0, 10000000, "",      \
      focal)                                                                                       \
    F(distortion, "distortion", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "camera", 0, 0,    \
      "", distortion)                                                                              \
    F(principal_point, "principal-point", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced,          \
      "camera", 0, 0, "", principal_point)                                                         \
    F(camera.exif_focal, "exif-focal", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "camera",   \
      0, 0, "", exif_focal)                                                                        \
    F(camera.exact, "exact-intrinsics", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "camera",  \
      0, 0, "", exact_intrinsics)                                                                  \
    F(camera.exif_groups, "exif-groups", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "camera", \
      0, 0, "", exif_groups)                                                                       \
    F(camera.exif_focal_tol, "exif-focal-tol", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced,     \
      "camera", 0.001, 1.0, "", exif_focal_tol)                                                    \
    F(exif_orientation, "exif-orientation", CMD_AUTO | CMD_EXTRACT | CMD_MAP | CMD_MERGE,          \
      Tier::Advanced, "camera", 0, 0, "none|orient|apply", exif_orientation)                       \
    /* ---- features ---- */                                                                       \
    F(features, "features", CMD_AUTO | CMD_EXTRACT, Tier::Basic, "features", 0, 0,                 \
      "sift|aliked-n16rot|aliked-n32|loma-b128|loma-b", features)                                  \
    F(sift.max_num_features, "max-features", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "features/sift", \
      128, 1000000, "", max_features)                                                              \
    F(aliked.max_num_features, "aliked-max-features", CMD_AUTO | CMD_EXTRACT, Tier::Advanced,      \
      "features/aliked", 128, 1000000, "", aliked_max_features)                                    \
    G(aliked.min_score, "aliked-min-score", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "features/aliked", 0, \
      1, "", aliked_min_score)                                                                     \
    F(aliked.model, "aliked-model", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "features/aliked", 0, 0, "", \
      aliked_model)                                                                                \
    F(loma.max_num_features, "loma-max-features", CMD_AUTO | CMD_EXTRACT, Tier::Advanced,          \
      "features/loma", 128, 1000000, "", aliked_max_features)                                      \
    G(loma.min_score, "loma-min-score", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "features/loma", 0, \
      1, "", aliked_min_score)                                                                     \
    F(loma.detector_model, "loma-detector-model", CMD_AUTO | CMD_EXTRACT, Tier::Advanced,          \
      "features/loma", 0, 0, "", loma_model)                                                       \
    F(loma.descriptor_model, "loma-descriptor-model", CMD_AUTO | CMD_EXTRACT, Tier::Advanced,      \
      "features/loma", 0, 0, "", loma_model)                                                       \
    G(sift.num_octaves, "octaves", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "features/sift", 1, 8, "", \
      octaves)                                                                                     \
    G(sift.peak_threshold, "peak-threshold", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "features/sift", \
      0, 1, "", peak_threshold)                                                                    \
    G(sift.edge_threshold, "edge-threshold", CMD_AUTO | CMD_EXTRACT, Tier::Expert, "features/sift", \
      1, 1000, "", edge_threshold)                                                                 \
    G(sift.max_num_orientations, "max-orientations", CMD_AUTO | CMD_EXTRACT, Tier::Expert,         \
      "features/sift", 1, 8, "", max_orientations)                                                 \
    F(sift.profile, "profile", CMD_EXTRACT, Tier::Advanced, "features/sift", 0, 0, "", profile)    \
    F(sift.spv_path, "spv-path", CMD_EXTRACT, Tier::Advanced, "features/sift", 0, 0, "", spv_path) \
    /* ---- matching ---- */                                                                       \
    F(matcher, "matcher", CMD_AUTO | CMD_MATCH, Tier::Basic, "matching", 0, 0,                     \
      "bruteforce|lightglue|flexglue|loma-b128|loma-b|loma-r|loma-l|loma-g", matcher)              \
    G(lightglue.min_score, "lightglue-min-score", CMD_AUTO | CMD_MATCH, Tier::Advanced,            \
      "matching/lightglue", 0, 1, "", lightglue_min_score)                                         \
    F(lightglue.model, "lightglue-model", CMD_AUTO | CMD_MATCH, Tier::Advanced, "matching/lightglue", 0, 0, \
      "", lightglue_model)                                                                         \
    G(flexglue.min_covisibility, "flexglue-min-covisibility", CMD_AUTO | CMD_MATCH,                \
      Tier::Advanced, "matching/flexglue", 0, 1, "", flexglue_min_covisibility)                    \
    G(flexglue.min_score, "flexglue-min-score", CMD_AUTO | CMD_MATCH, Tier::Advanced,              \
      "matching/flexglue", 0, 1, "", flexglue_min_score)                                           \
    G(flexglue.max_distance, "flexglue-max-distance", CMD_AUTO | CMD_MATCH, Tier::Advanced,        \
      "matching/flexglue", 0, 512, "", flexglue_max_distance)                                      \
    G(flexglue.early_stop_decay, "flexglue-early-stop-decay", CMD_AUTO | CMD_MATCH,                \
      Tier::Expert, "matching/flexglue", 0, 1, "", flexglue_early_stop_decay)                      \
    G(flexglue.cache_size, "flexglue-cache", CMD_AUTO | CMD_MATCH, Tier::Expert, "matching/flexglue", 2, \
      1000000, "", flexglue_cache)                                                                 \
    F(flexglue.model, "flexglue-model", CMD_AUTO | CMD_MATCH, Tier::Advanced, "matching/flexglue", 0, 0, \
      "", flexglue_model)                                                                          \
    F(flexglue.image_dir, "flexglue-images", CMD_MATCH, Tier::Advanced, "matching/flexglue", 0, 0, "", \
      flexglue_images)                                                                             \
    G(loma_match.min_score, "loma-min-match-score", CMD_AUTO | CMD_MATCH, Tier::Advanced,          \
      "matching/loma", 0, 1, "", loma_min_match_score)                                             \
    F(loma_match.model, "loma-matcher-model", CMD_AUTO | CMD_MATCH, Tier::Advanced, "matching/loma", \
      0, 0, "", loma_model)                                                                        \
    G(match.max_ratio, "ratio", CMD_AUTO | CMD_MATCH, Tier::Advanced, "matching/bruteforce", 0, 1, "", ratio) \
    G(match.min_similarity, "min-similarity", CMD_AUTO | CMD_MATCH, Tier::Expert, "matching/bruteforce", 0, \
      1, "", min_similarity)                                                                       \
    G(match.cross_check, "cross-check", CMD_AUTO | CMD_MATCH, Tier::Advanced, "matching/bruteforce", 0, 0, \
      "", cross_check)                                                                             \
    F(match.max_num_matches, "max-matches", CMD_AUTO | CMD_MATCH, Tier::Advanced, "matching", 0, \
      1000000000, "", max_matches)                                                                 \
    F(verify, "verify", CMD_MATCH, Tier::Advanced, "matching", 0, 0, "", verify)                   \
    F(twoview.min_num_inliers, "min-inliers", CMD_AUTO | CMD_MATCH, Tier::Advanced, "matching", 4, \
      1000000, "", min_inliers)                                                                    \
    F(prefilter.num_features, "prefilter-features", CMD_AUTO | CMD_MATCH, Tier::Advanced,          \
      "matching/prefilter", 16, 100000, "", prefilter_features)                                    \
    F(prefilter.train_features, "prefilter-train", CMD_AUTO | CMD_MATCH, Tier::Advanced,           \
      "matching/prefilter", 0, 1000000, "", prefilter_train)                                       \
    F(prefilter.num_neighbors, "prefilter-neighbors", CMD_AUTO | CMD_MATCH, Tier::Advanced,        \
      "matching/prefilter", 1, 100000, "", prefilter_neighbors)                                    \
    F(prefilter.min_score, "prefilter-min-score", CMD_AUTO | CMD_MATCH, Tier::Advanced,            \
      "matching/prefilter", 0, 1000000, "", prefilter_min_score)                                   \
    F(prefilter.ratio, "prefilter-ratio", CMD_AUTO | CMD_MATCH, Tier::Advanced, "matching/prefilter", 0, 1, \
      "", prefilter_ratio)                                                                         \
    /* ---- mapper ---- */                                                                         \
    G(compact_unused_features, "compact-unused-features", CMD_AUTO | CMD_MAP, Tier::Expert,      \
      "mapper", 0, 0, "", compact_unused_features)                                                 \
    G(mapper.focal_trials, "focal-trials", CMD_AUTO | CMD_MAP, Tier::Advanced, "mapper", 0, 1000,  \
      "", focal_trials)                                                                            \
    G(mapper.refine_principal_point, "refine-principal-point", CMD_AUTO | CMD_MAP, Tier::Expert, \
      "mapper", 0, 0, "", refine_principal_point)                                                  \
    G(final_principal_point, "final-principal-point", CMD_AUTO | CMD_MAP, Tier::Expert,          \
      "mapper", 0, 0, "", final_principal_point)                                                   \
    G(mapper.pp_min_images, "pp-min-images", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 2,      \
      1000000, "", pp_min_images)                                                                  \
    F(mapper.refine_extra_params, "refine-extra-params", CMD_AUTO | CMD_MAP, Tier::Advanced,       \
      "mapper", 0, 0, "", refine_extra_params)                                                     \
    F(final_extra_params, "final-extra-params", CMD_AUTO | CMD_MAP, Tier::Advanced, "mapper", 0,   \
      0, "", final_extra_params)                                                                   \
    F(final_per_image_intrinsics, "final-per-image-intrinsics", CMD_AUTO | CMD_MAP,                \
      Tier::Advanced, "mapper", 0, 0, "", final_per_image_intrinsics)                              \
    G(orient, "orient", CMD_AUTO | CMD_MAP | CMD_MERGE, Tier::Advanced, "mapper", 0, 0, "",        \
      orient)                                                                                      \
    G(level, "level", CMD_AUTO | CMD_MAP | CMD_MERGE, Tier::Advanced, "mapper", 0, 0,              \
      "ground|cameras", level)                                                                     \
    G(metric_positions, "metric-positions", CMD_AUTO | CMD_MAP | CMD_MERGE, Tier::Expert,        \
      "mapper", 0, 0, "", metric_positions)                                                        \
    F(metric_gps, "metric-gps", CMD_AUTO | CMD_MAP | CMD_MERGE, Tier::Advanced, "mapper", 0, 0,    \
      "auto|none|horizontal|full", metric_gps)                                                     \
    F(exif_attitude, "exif-attitude", CMD_AUTO | CMD_MAP | CMD_MERGE, Tier::Advanced, "mapper", 0, \
      0, "auto|up|none", exif_attitude)                                                            \
    G(metric_max_error, "metric-max-error", CMD_AUTO | CMD_MAP | CMD_MERGE, Tier::Expert,        \
      "mapper", 0, 1000000, "", metric_max_error)                                                  \
    G(metric_max_error_frac, "metric-max-error-frac", CMD_AUTO | CMD_MAP | CMD_MERGE,              \
      Tier::Expert, "mapper", 0, 1, "", metric_max_error_frac)                                   \
    F(telemetry, "telemetry", CMD_AUTO | CMD_MATCH | CMD_MAP | CMD_MERGE, Tier::Advanced,          \
      "mapper", 0, 0, "", telemetry)                                                               \
    F(sensor_gauge, "sensor-gauge", CMD_AUTO | CMD_MAP | CMD_MERGE, Tier::Advanced, "mapper", 0,   \
      0, "auto|up|none", sensor_gauge)                                                             \
    F(track, "track", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "mapper", 0, 0, "", track)  \
    F(track_use, "track-use", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "mapper", 0, 0,      \
      "all|auto|firm|none", track_use)                                                             \
    F(track_pairs, "track-pairs", CMD_AUTO | CMD_MATCH, Tier::Expert, "mapper", 0, 0, "",          \
      track_pairs)                                                                                 \
    F(track_verify, "track-verify", CMD_AUTO | CMD_MATCH, Tier::Expert, "mapper", 0, 0, "",        \
      track_verify)                                                                                \
    F(track_seed, "track-seed", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 0, "", track_seed)  \
    G(sensor_verify, "sensor-verify", CMD_AUTO | CMD_MATCH, Tier::Expert, "mapper", 0, 0, "",    \
      sensor_verify)                                                                               \
    G(sensor_map, "sensor-map", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 0, "",            \
      sensor_map)                                                                                  \
    G(level_erp, "level-erp", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 0, "",              \
      level_erp)                                                                                   \
    G(sensor_pairs, "sensor-pairs", CMD_AUTO | CMD_MATCH, Tier::Expert, "mapper", 0, 0, "",      \
      sensor_pairs)                                                                                \
    G(sensor_pair_radius, "sensor-pair-radius", CMD_AUTO | CMD_MATCH, Tier::Expert, "mapper",    \
      0, 100000, "", sensor_pair_radius)                                                           \
    G(sensor_max_dt, "sensor-max-dt", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Expert, "mapper",    \
      0.01, 1000, "", sensor_max_dt)                                                               \
    G(mapper.min_tri_angle_deg, "min-tri-angle", CMD_AUTO | CMD_MAP, Tier::Advanced, "mapper", 0,  \
      90, "", min_tri_angle)                                                                       \
    G(mapper.init_min_tri_angle_deg, "init-min-tri-angle", CMD_AUTO | CMD_MAP, Tier::Expert,     \
      "mapper", 0, 90, "", init_min_tri_angle)                                                     \
    G(mapper.min_num_pnp_inliers, "min-pnp-inliers", CMD_AUTO | CMD_MAP, Tier::Advanced, "mapper", \
      4, 1000000, "", min_pnp_inliers)                                                             \
    G(mapper.min_pnp_inlier_ratio, "min-pnp-ratio", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper",  \
      0, 1, "", min_pnp_ratio)                                                                     \
    G(mapper.min_image_points, "min-image-points", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper",   \
      1, 1000000, "", min_image_points)                                                            \
    G(mapper.ba_loss, "ba-loss", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 0,               \
      "trivial|huber|cauchy", ba_loss)                                                             \
    G(mapper.ba_loss_param, "ba-loss-param", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0,      \
      1000, "", ba_loss_param)                                                                     \
    G(mapper.seed_homography, "seed-homography", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0,  \
      0, "", seed_homography)                                                                      \
    F(mapper.ba_real, "ba-real", CMD_AUTO | CMD_MAP, Tier::Advanced, "mapper", 0, 0,               \
      "float|double|df|cpu", ba_real)                                                              \
    F(mapper.ba_real_coarse, "ba-real-coarse", CMD_AUTO | CMD_MAP, Tier::Advanced, "mapper", 0, 0, \
      "float|double|df|cpu", ba_real_coarse)                                                       \
    G(mapper.ba_solver, "ba-solver", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 0,           \
      "auto|dense|cg", ba_solver)                                                                  \
    G(mapper.retri_scale, "retri-scale", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 10, "",  \
      retri_scale)                                                                                 \
    G(mapper.merge_tracks, "merge-tracks", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 0, "", \
      merge_tracks)                                                                                \
    G(mapper.seam_weld_frac, "seam-weld", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 1, "",  \
      seam_weld)                                                                                   \
    G(mapper.gps_scale_band, "gps-scale-band", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 1, \
      "", gps_scale_band)                                                                          \
    G(mapper.rank_by_visibility, "rank-by-visibility", CMD_AUTO | CMD_MAP, Tier::Expert,         \
      "mapper", 0, 0, "", rank_by_visibility)                                                      \
    G(mapper.seed_blocking, "seed-blocking", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 0,   \
      "", seed_blocking)                                                                           \
    F(mapper_mode, "mapper", CMD_AUTO | CMD_MAP, Tier::Basic, "mapper", 0, 0, "flat|bottom-up|global", \
      mapper)                                                                                      \
    G(bup.partition.leaf_max_images, "bup-atom-size", CMD_AUTO | CMD_MAP, Tier::Advanced,          \
      "mapper/bottom-up", 8, 100000, "", bup_atom_size)                                            \
    G(bup.partition.overlap, "bup-overlap", CMD_AUTO | CMD_MAP, Tier::Advanced,                    \
      "mapper/bottom-up", 0, 100000, "", bup_overlap)                                              \
    G(assemble.max_rounds, "bup-rounds", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 1, 100, "", \
      bup_rounds)                                                                                  \
    G(bup.atom.threads, "bup-atom-threads", CMD_AUTO | CMD_MAP, Tier::Expert,                    \
      "mapper/bottom-up", 0, 1024, "", bup_atom_threads)                                           \
    G(bup.atom.ba_growth, "bup-atom-ba-growth", CMD_AUTO | CMD_MAP, Tier::Expert,                \
      "mapper/bottom-up", 1, 1000000, "", bup_atom_ba_growth)                                      \
    G(assemble.joint_every, "bup-joint-every", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 1,    \
      100, "", bup_joint_every)                                                                    \
    G(bup.atom.tight_final_ba, "bup-atom-tight-final", CMD_AUTO | CMD_MAP, Tier::Expert,         \
      "mapper/bottom-up", 0, 0, "", bup_atom_tight_final)                                          \
    G(assemble.coarse_joint_ba, "bup-coarse-ba", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0,  \
      0, "", bup_coarse_ba)                                                                        \
    G(bup.atom.init_trials, "bup-atom-init-trials", CMD_AUTO | CMD_MAP, Tier::Expert,            \
      "mapper/bottom-up", 1, 1000, "", bup_atom_init_trials)                                       \
    G(bup.atom.min_model_fraction, "bup-atom-min-fraction", CMD_AUTO | CMD_MAP, Tier::Expert,    \
      "mapper/bottom-up", 0, 1, "", bup_atom_min_fraction)                                         \
    G(assemble.joint_intrinsics, "bup-joint-intrinsics", CMD_AUTO | CMD_MAP, Tier::Expert,       \
      "mapper", 0, 0, "", bup_joint_intrinsics)                                                    \
    G(assemble.grow_every, "bup-grow-every", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 100, \
      "", bup_grow_every)                                                                          \
    G(assemble.grow_budget_frac, "bup-grow-budget", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper",  \
      0, 1000, "", bup_grow_budget)                                                                \
    G(mapper.ba_growth_ratio, "ba-growth", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 1, 100,   \
      "", ba_growth)                                                                               \
    G(mapper.ba_growth_rtol, "ba-growth-rtol", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0, 1, \
      "", ba_growth_rtol)                                                                          \
    G(mapper.ba_growth_patience, "ba-growth-patience", CMD_AUTO | CMD_MAP, Tier::Expert,         \
      "mapper", 1, 1000, "", ba_growth_patience)                                                   \
    G(mapper.max_num_models, "max-models", CMD_AUTO | CMD_MAP, Tier::Advanced, "mapper", 1,        \
      100000, "", max_models)                                                                      \
    G(mapper.max_model_overlap, "model-overlap", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper", 0,  \
      1000000, "", model_overlap)                                                                  \
    G(mapper.model_overlap_ratio, "model-overlap-ratio", CMD_AUTO | CMD_MAP, Tier::Expert,       \
      "mapper", 0, 1000, "", model_overlap_ratio)                                                  \
    G(mapper.min_model_size, "min-model-size", CMD_AUTO | CMD_MAP, Tier::Advanced, "mapper", 2,    \
      1000000, "", min_model_size)                                                                 \
    G(mapper.pnp_ratio_visible_only, "pnp-ratio-visible", CMD_AUTO | CMD_MAP, Tier::Expert,      \
      "mapper", 0, 0, "", pnp_ratio_visible)                                                       \
    G(mapper.strong_pnp_inliers, "strong-pnp-inliers", CMD_AUTO | CMD_MAP, Tier::Expert,         \
      "mapper", 0, 1000000, "", strong_pnp_inliers)                                                \
    G(mapper.strong_pnp_max_rival, "strong-pnp-max-rival", CMD_AUTO | CMD_MAP, Tier::Expert,     \
      "mapper", 0, 1, "", strong_pnp_max_rival)                                                    \
    G(mapper.audit_min_evidence, "audit-evidence", CMD_AUTO | CMD_MAP, Tier::Expert, "mapper",   \
      0, 1000000, "", audit_evidence)                                                              \
    /* ---- rigs ---- */                                                                           \
    F(mapper.use_rigs, "rigs", CMD_AUTO | CMD_MAP, Tier::Advanced, "rig", 0, 0, "", rigs)          \
    F(mapper.refine_rigs, "refine-rigs", CMD_AUTO | CMD_MAP, Tier::Advanced, "rig", 0, 0, "",      \
      refine_rigs)                                                                                 \
    F(mapper.rig_complete_blind, "rig-blind", CMD_AUTO | CMD_MAP, Tier::Advanced, "rig", 0, 0,     \
      "", rig_blind)                                                                               \
    F(mapper.rig_calib.min_frames, "rig-min-frames", CMD_AUTO | CMD_MAP, Tier::Advanced, "rig",    \
      2, 1000000, "", rig_min_frames)                                                              \
    F(mapper.rig_calib.max_spread_deg, "rig-max-spread", CMD_AUTO | CMD_MAP, Tier::Advanced,       \
      "rig", 0, 180, "", rig_max_spread)                                                           \
    F(final_free_rig, "final-free-rig", CMD_AUTO | CMD_MAP, Tier::Advanced, "rig", 0, 0, "",       \
      final_free_rig)                                                                              \
    /* ---- assembling the models ---- */                                                          \
    F(assemble.max_rounds, "rounds", CMD_AUTO | CMD_MAP, Tier::Alias, "manage", 1, 1000, "",       \
      rounds)                                                                                      \
    F(assemble.max_bridges, "max-bridges", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 0, 1000,  \
      "", max_bridges)                                                                             \
    F(manager.do_merge, "merge", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 0, 0, "", merge)    \
    F(manager.do_grow, "grow", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 0, 0, "", grow)       \
    F(manager.do_reseed, "reseed", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 0, 0, "", reseed) \
    F(manager.do_audit, "audit", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 0, 0, "", audit)    \
    F(manager.do_split, "split", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 0, 0, "", split)    \
    F(manager.do_duplicate_split, "fold-split", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 0,   \
      0, "", fold_split)                                                                           \
    F(manager.duplicate.max_cut_fraction, "fold-max-cut", CMD_AUTO | CMD_MAP, Tier::Advanced,      \
      "manage", 0, 1, "", fold_max_cut)                                                            \
    F(manager.duplicate.min_fold_overlap, "fold-min-overlap", CMD_AUTO | CMD_MAP, Tier::Advanced,  \
      "manage", 0, 1, "", fold_min_overlap)                                                        \
    F(assemble.joint_intrinsics, "joint-ba", CMD_AUTO | CMD_MAP, Tier::Alias, "manage", 0, 0, "",  \
      joint_ba)                                                                                    \
    F(manager.seam_min_agreement, "seam-min-agreement", CMD_AUTO | CMD_MAP, Tier::Advanced,        \
      "manage", 0, 1, "", seam_min_agreement)                                                      \
    F(manager.seam_relative_bar, "seam-relative-bar", CMD_AUTO | CMD_MAP, Tier::Advanced,          \
      "manage", 0, 10, "", seam_relative_bar)                                                      \
    F(manager.seam_min_pairs, "seam-min-pairs", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 1,   \
      100000, "", seam_min_pairs)                                                                  \
    F(manager.seam_rescue_frac, "seam-rescue", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage", 0, 1, \
      "", seam_rescue)                                                                             \
    F(manager.seam_max_rescues, "seam-max-rescues", CMD_AUTO | CMD_MAP, Tier::Advanced, "manage",  \
      0, 100000, "", seam_max_rescues)                                                             \
    /* ---- merging ---- */                                                                        \
    F(merge.max_reproj_error, "max-error", CMD_MERGE, Tier::Advanced, "merge", 0.1, 1000, "",      \
      merge_align_max_error)                                                                       \
    F(merge.max_reproj_error, "merge-max-error", CMD_AUTO | CMD_MAP, Tier::Advanced, "merge", 0.1, \
      1000, "", merge_max_error)                                                                   \
    F(merge.min_common_images, "min-common", CMD_MERGE, Tier::Advanced, "merge", 2, 1000000, "",   \
      min_common)                                                                                  \
    F(merge.min_common_images, "merge-min-common", CMD_AUTO | CMD_MAP, Tier::Advanced, "merge", 2, \
      1000000, "", merge_min_common)                                                               \
    F(merge.splice_arbitrate_inliers, "merge-arbitrate", CMD_AUTO | CMD_MAP | CMD_MERGE,           \
      Tier::Advanced, "merge", 0, 1000000, "", merge_arbitrate)                                    \
    F(merge.min_inlier_ratio, "min-inlier-ratio", CMD_MERGE, Tier::Advanced, "merge", 0, 1, "",    \
      min_inlier_ratio)                                                                            \
    F(merge.filter_reproj_error, "filter-error", CMD_MERGE, Tier::Advanced, "merge", 0, 1000, "",  \
      filter_error)                                                                                \
    F(merge.min_tri_angle_deg, "min-tri-angle", CMD_MERGE, Tier::Advanced, "merge", 0, 90, "",     \
      merge_min_tri_angle)                                                                         \
    F(merge_ba, "ba", CMD_MERGE, Tier::Advanced, "merge", 0, 0, "", ba)                            \
    F(in_place, "in-place", CMD_MERGE, Tier::Advanced, "merge", 0, 0, "", in_place)                \
    /* ---- inputs ---- */                                                                         \
    F(image_dir, "images", CMD_MAP | CMD_MERGE, Tier::Advanced, "input", 0, 0, "", images)         \
    F(feature_dir, "features", CMD_MAP, Tier::Advanced, "input", 0, 0, "", feature_dir)            \
    F(resume, "resume", CMD_MAP, Tier::Advanced, "input", 0, 0, "", resume)                        \
    F(reuse, "resume", CMD_AUTO, Tier::Basic, "input", 0, 0, "", auto_resume)                      \
    F(reuse_features, "reuse-features", CMD_AUTO, Tier::Advanced, "input", 0, 0, "auto|keep|redo", \
      reuse_features)                                                                              \
    F(reuse_matches, "reuse-matches", CMD_AUTO, Tier::Advanced, "input", 0, 0, "auto|keep|redo",   \
      reuse_matches)                                                                               \
    F(check, "check", CMD_MAP, Tier::Advanced, "input", 0, 0, "", check)                           \
    /* ---- runtime ---- */                                                                        \
    F(threads, "threads", CMD_AUTO | CMD_MATCH | CMD_MAP, Tier::Advanced, "runtime", 0, 4096, "",  \
      threads)                                                                                     \
    F(decode_threads, "decode-threads", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "runtime", 0,      \
      4096, "", decode_threads)                                                                    \
    F(decode_budget_mb, "decode-budget", CMD_AUTO | CMD_EXTRACT, Tier::Advanced, "runtime", 0,     \
      1048576, "", decode_budget)                                                                  \
    F(device_request, "device", CMD_ALL, Tier::Advanced, "runtime", 0, 0, "", device)              \
    F(quiet, "quiet", CMD_ALL, Tier::Advanced, "runtime", 0, 0, "", quiet)

// ---------------------------------------------------------------------------
// Consumers
// ---------------------------------------------------------------------------

// Outcome of offering one command-line token to the table.
enum class FieldResult { Unknown, Ok, Error };

// Try to consume argv[i] (and its value, if the field takes one) as a table
// field of `cmd`. `arg` is the whole token, leading dashes included; `seen`
// collects the names that were set, which is what makes an explicit flag beat a
// preset and what tells `map` whether the command line said anything about
// cameras. Returns Unknown if no field of this command has that name.
FieldResult setConfigField(SfmConfig& cfg, uint32_t cmd, const std::string& arg, int argc,
                           char** argv, int& i, std::set<std::string>& seen, std::string& error);

// One field the presets moved, for the "which options a preset changed" report.
struct PresetChange {
    std::string flag, from, to;
};

// Apply --quality and what the chosen frontend implies. Fields in `seen` are
// left alone, so an explicit flag always wins; every move is logged.
std::string applyPresets(SfmConfig& cfg, const std::set<std::string>& seen,
                         std::vector<PresetChange>& moved);

// What declared sequences imply, once the manifest has named them: ordered
// frames subtend less angle, so the seed pair is held to half the threshold.
void applySequenceDefaults(SfmConfig& cfg, const std::set<std::string>& seen,
                           std::vector<PresetChange>& moved);

// One row of the table at run time, for an editor that is not a macro
// expansion (the GUI's option folds).
enum class FieldType { Switch, Integer, Real, Text };
struct FieldInfo {
    const char* name;
    uint32_t cmds;
    Tier tier;
    const char* group;
    double lo, hi;
    const char* choices;
    FieldType type;
    const spirula::i18n::Msg* label;
    const spirula::i18n::Msg* help;
};
const std::vector<FieldInfo>& configFields();
// The `auto` row of that name, or null. Aliases resolve like any other row.
const FieldInfo* findConfigField(const std::string& name);
// A group spelled "base/owner" files its row under one detector, matcher, pair
// mode or mapper schedule, which an editor offers only while that one is
// selected: "sift" of "features/sift". Empty for a row they all share.
std::string fieldOwner(const FieldInfo& f);
// The first stage whose signature carries the row: CMD_EXTRACT, CMD_MATCH or
// CMD_MAP. A row only `auto` has (--quality) counts from extraction.
uint32_t fieldStage(const FieldInfo& f);
// The row's value in `cfg` as a flag would spell it: "on"/"off" for a switch,
// "" for an unset string. False when `auto` has no such row.
bool configFieldValue(const SfmConfig& cfg, const std::string& name, std::string& out);
// `--name value` (or `--name` / `--no-name` for a switch) checked against the
// row's type, range and choices. Empty, or what is wrong with it.
std::string checkConfigValue(const FieldInfo& f, const std::string& value);

// The option block of `--help` for one subcommand: the table's rows for `cmd`,
// grouped, with each field's current value as the printed default.
void printConfigOptions(FILE* out, uint32_t cmd, const SfmConfig& defaults);

// One option line in that same layout, for the flags a CLI parses by hand.
// `flag` carries its own metavar ("-o, --output DIR"); `value` is the bracketed
// note after it, empty for a switch.
void printOptionLine(FILE* out, const std::string& flag, const std::string& value,
                     const std::string& help);

// Everything a stage's output depends on, as text: the table's rows for `cmd`
// minus the ones that cannot change a byte of it, plus the camera overrides.
// An interrupted run's leftovers are reusable exactly when this still matches.
std::string stageSignature(const SfmConfig& cfg, uint32_t cmd,
                           const std::string& workspace = {});

}  // namespace sfm
