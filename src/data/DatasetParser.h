#pragma once

// Dataset readers produce per-input cameras in the source frame, translated
// by scene centering. PostSplit.cpp expands them into the engine's camera table.

#include "data/SceneCenter.h"
#include "data/SceneTransform.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>


// ===========================================================================
// Raw COLMAP records (mirrors colmap_utils.py Camera / Image / Point3D)
// ===========================================================================

struct ColmapCamera {
    int32_t              camera_id = -1;
    std::string          model;       // e.g. "OPENCV", "OPENCV_FISHEYE"
    uint64_t             width  = 0;
    uint64_t             height = 0;
    std::vector<double>  params;      // model-specific, COLMAP order
};

// What a COLMAP camera record means to the renderer: which model, which
// distortion tier, and its coefficients. Exposed for a caller that only wants
// to DRAW the camera -- the live SfM preview, whose model is not on disk yet.
struct PreviewIntrins {
    float fx = 0, fy = 0, cx = 0, cy = 0;
    int32_t model = 0;         // CameraModelType
    int32_t distortion = 0;    // CameraDistortionType
    // kCameraDistortionParams wide; the literal is here because core/Common.cuh
    // defines the same constant for the device side and the two headers cannot
    // both be included in one translation unit.
    std::array<float, 8> dist{};
};

// False for a model id this reader does not know or a parameter count that
// does not match it. A lens no tier represents is FITTED here, exactly as the
// loader fits it, which costs ~25 ms -- cache on the camera record.
bool colmap_preview_intrins(int model_id, int width, int height,
                            const std::vector<double>& params,
                            PreviewIntrins& out);

struct ColmapImage {
    int32_t                image_id  = -1;
    std::array<double, 4>  qvec{};    // (w, x, y, z), world->camera
    std::array<double, 3>  tvec{};
    int32_t                camera_id = -1;
    std::string            name;      // path relative to the image dir
};

// xyz stays double: a geo-referenced model puts the cloud millions of units
// from the origin, where float has a resolution of a metre.
struct ColmapPoints3D {
    std::vector<double>   xyz;        // [N, 3] flat
    std::vector<uint8_t>  rgb;        // [N, 3] flat
    int64_t num() const { return (int64_t)xyz.size() / 3; }
};

// Low-level readers. Throw std::runtime_error on missing/corrupt files.
std::map<int32_t, ColmapCamera> read_cameras_binary(const std::string& recon_dir);
std::map<int32_t, ColmapImage>  read_images_binary(const std::string& recon_dir);
ColmapPoints3D                  read_points3D_binary(const std::string& recon_dir);

// Text-format equivalents (cameras.txt / images.txt / points3D.txt).
std::map<int32_t, ColmapCamera> read_cameras_text(const std::string& recon_dir);
std::map<int32_t, ColmapImage>  read_images_text(const std::string& recon_dir);
ColmapPoints3D                  read_points3D_text(const std::string& recon_dir);

// PLY point-cloud reader (ascii + binary_little_endian; x/y/z of any float
// or double type, red/green/blue uchar or float). NerfstudioParser.cpp. A
// vertex element of zero rows reads as an empty cloud.
ColmapPoints3D read_ply_points(const std::string& path);

// The vertex element of a PLY held in memory, in the formats above, walked
// row by row. NerfstudioParser.cpp; `what` names the source in errors.
class PlyVertexReader {
public:
    PlyVertexReader(std::string bytes, std::string what);
    int64_t count() const { return count_; }
    int column(const char* name) const;   // -1 when the vertex has none
    bool is_float(int column) const;
    // row(v) once per vertex, v[k] the value of column cols[k].
    void each(const std::vector<int>& cols,
              const std::function<void(const double*)>& row) const;

private:
    std::string bytes_, what_;
    size_t data_ = 0;
    int64_t count_ = 0;
    bool binary_ = false;
    std::vector<std::string> names_;
    std::vector<uint8_t> types_;
};


// The exotic camera a fitted camera stands in for, so the re-distort kernel
// can evaluate the true source projection rather than an approximation of it.
// `source_model` and `params` are as data/SourceCamera.h defines them; ignored
// when `source_model < 0`.
struct RedistortSource {
    int32_t source_model = -1;
    float   params[16]{};
    float   fit_max_px = 0.0f;   // reported near-minimax error of the fit
};


// ===========================================================================
// Parser config + baked dataset
// ===========================================================================

struct DatasetParserConfig {
    // COLMAP reconstruction dir relative to the dataset dir. Empty =
    // auto-detect over {sparse/0, colmap/sparse/0, sparse, colmap, .}.
    std::string recon_dir;

    // Replaces the seed cloud before centering, in the source dataset frame.
    std::string seed_pointcloud;

    std::string image_dir  = "images";
    std::string mask_dir   = "masks";
    std::string depth_dir  = "depths";
    std::string normal_dir = "normals";

    // Training needs pixels; pose-only import keeps cameras with unresolved
    // photos and uses their declared paths or labels for identification.
    bool require_image_files = true;

    // Pixel-only tools can proceed without the PLY named by transforms.json.
    bool allow_missing_seed_pointcloud = false;

    // Require whole photo names when resolving Metashape cameras for geometry.
    bool require_resolved_metashape_photo = false;

    // Fraction of training images held out for validation (linspace-spread,
    // matching get_train_eval_split_fraction). 0 = no validation set.
    float validation_fraction = 0.0f;

    // Train/eval split:
    //   "all"      -> every image trains (default).
    //   "fraction" -> linspace-spread ceil(N * train_split_fraction) train.
    //   "interval" -> index % eval_interval == 0 is eval, rest train.
    //   "filename" -> basename contains "train" / "eval".
    std::string eval_mode = "all";
    float       train_split_fraction = 0.9f;
    int         eval_interval = 8;

    // Which side of that split to return. "train" is what training wants;
    // "eval" returns the complement. Everything derived from the camera set
    // -- train_frame_scale, train_to_normalized, the outlier filter -- is
    // computed over ALL frames BEFORE the split, so the two parses agree
    // frame-for-frame. "all" makes both sides the full set. An empty eval
    // split is legal (and the caller's cue to skip eval); an empty train
    // split is an error.
    std::string split = "train";

    // Reject frames whose camera position is more than this many MADs from
    // the geometric median of all camera positions. inf = off (default).
    float outlier_threshold = std::numeric_limits<float>::infinity();

    // Which point of the raw frame becomes the training frame's origin: a
    // dsparse::CenterMode name or `auto` (dsparse::resolve_scene_center). Over ALL
    // post-outlier frames and every seed point, in double, before any narrowing.
    std::string center_mode = "none";
    float center_auto_threshold = 20.0f;
    // Set: the centre a run already chose (its scene_transform.json), taken as
    // is under the name center_mode, which must then not be `auto`.
    std::optional<std::array<double, 3>> center;

    // Pixel size of an image file (data/ImageProbe.h). Set: every camera trains
    // at its own image's resolution. Null: a caller with no decoders -- the
    // WebAssembly viewer, given a dataset's cameras but never its pixels.
    bool (*probe_image_size)(const char* path, int* w, int* h) = nullptr;

    // Divide the training resolution by this factor, on top of that fit. 0 or
    // 1 trains at the images' own size.
    float       train_resolution_divisor = 0.0f;
    int         max_resolution = 0;
    std::string downscale_rounding_mode = "floor";   // floor | ceil | round

    // Metashape inputs, relative to the dataset dir; empty = its unique
    // candidate. With an .xml the .psx only disambiguates image filenames;
    // without one the .psx project itself is read.
    std::string metashape_xml;
    std::string metashape_ply;
    std::string metashape_psx;

    // What each image's EXIF Orientation is worth: "none", "orient" (the scene
    // is levelled by it, pixels untouched) or "apply" (images are loaded turned
    // and the reconstruction already describes that frame). docs/datasets.md.
    std::string exif_orientation = "none";

    // How the dataset's cameras are oriented and centered in the normalized
    // frame: orientation_method in {"up", "pca", "vertical", "none", "gsplat"},
    // center_method in {"poses", "focus", "none", "gsplat"}.
    std::string orientation_method = "up";
    std::string center_method = "poses";
    bool        auto_scale_poses = true;

    // Which <component> group to use when a Metashape export contains several.
    // -1 (default) keeps the historical behavior: train on the largest group.
    // >= 0 selects that component-group index (document order); the viewer uses
    // this to let the user pick a component.
    int metashape_component = -1;

    // Empty: discover all images as usual. Otherwise only probe these exact
    // slash-separated names under image_dir. The caller validates the list.
    std::set<std::string> image_names;
};

// Everything main.cpp needs, PER-INPUT camera (length N), sorted by image
// filename.
struct ParsedDataset {
    int64_t num_cameras = 0;

    // CameraModelType / CameraDistortionType as int, per input camera. The
    // distortion tier is the cheapest one that represents the source camera
    // exactly; `redistort` says when that required resampling the images.
    std::vector<int32_t>     camera_models;
    std::vector<int32_t>     camera_distortions;

    // Absolute file paths. mask/depth/normal are all-N with "" for images
    // that have no such auxiliary file, or empty vectors when no image has
    // one (the DataManager convention).
    std::vector<std::string> image_filenames;
    std::vector<std::string> mask_filenames;
    std::vector<std::string> depth_filenames;
    std::vector<std::string> normal_filenames;

    std::vector<int32_t>     widths;
    std::vector<int32_t>     heights;

    // Camera-to-world, [N, 3, 4] flat, OpenGL/nerfstudio convention.
    std::vector<float>       c2w;

    std::vector<float>       intrins;      // [N, 4]  (fx, fy, cx, cy)
    // [N, 8]; slot meaning is per-tier, see core/CameraModel.h
    std::vector<float>       dist_coeffs;

    // Cameras whose source model no tier represents exactly (COLMAP FOV /
    // DIVISION / EUCM / RAD_TAN_THIN_PRISM_FISHEYE, Metashape affinity-skew).
    // Empty when every camera mapped exactly. Indexed like the arrays above;
    // `source_model < 0` marks a camera that needs no resampling.
    std::vector<RedistortSource> redistort;

    // Per-INPUT train/val partition (validation_fraction).
    std::vector<int32_t>     train_indices;
    std::vector<int32_t>     val_indices;

    // Seed point cloud in the training frame. Empty when the dataset has
    // none, which is the trainer's cue to draw one (--random-init).
    ColmapPoints3D           points;
    std::string              point_color_gamut;
    std::optional<bool>      point_color_is_linear;

    // p_train = p_raw - center, where p_raw is the frame the files came in
    // (COLMAP's own, or nerfstudio's with applied_transform undone).
    // center_mode names the statistic it is, never `auto`.
    std::array<double, 3>    center{0.0, 0.0, 0.0};
    std::string              center_mode = "none";

    // Pre-applied raw frame -> stored file frame; identity except transforms.json's applied_transform.
    std::array<double, 16>   raw_to_file{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};

    // 1 / scale_factor of the would-be normalized frame. Computed over ALL
    // frames, before the eval_mode subset is dropped.
    float                    train_frame_scale = 1.0f;

    // orientation_method / center_method `gsplat` needed seed points and had
    // none usable, so `up` / `poses` were used for the normalized frame.
    bool                     pose_normalization_fell_back = false;

    // inv(T_n_from_train), row-major 4x4: normalized frame -> training frame,
    // what the viewers remap their c2w through. A train_frame_scale of 1 does
    // not make it the identity -- R_align and the centring can remain.
    std::array<float, 16>    train_to_normalized{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};

    // The up->+Z rotation inside train_to_normalized, row-major 3x3, so a
    // viewer can undo just that and leave any axis convention the file came
    // with (applied_transform) alone. Identity when none was applied.
    std::array<float, 9>     normalized_rotation{1,0,0, 0,1,0, 0,0,1};

    // Quarter turns clockwise each image is loaded with, under
    // exif_orientation="apply". Empty when no image asks for one.
    std::vector<uint8_t>     exif_quarter_turns;

    // What the model's own frame is worth, from the gauge.txt a reconstruction
    // leaves beside it (sfm/Pipeline.h ModelGauge). Both false when there is no
    // such file, which is every dataset that did not come from this tool.
    bool                     gauge_oriented = false;   // +Z is up, measured
    bool                     gauge_metric = false;     // one unit is one metre
    spirula::GeoReference    gauge_geo;                // where (0,0,0) is, from GPS

    // An editor save left `<name>.orig` beside the files it replaced
    // (data/SparseEdit.h): the frame is one somebody chose, not one to guess at.
    bool                     edited_in_place = false;
};

ParsedDataset parse_colmap_dataset(const std::string& dataset_dir,
                                   const DatasetParserConfig& cfg);
ParsedDataset parse_nerfstudio_dataset(const std::string& dataset_dir,
                                       const DatasetParserConfig& cfg);
ParsedDataset parse_metashape_dataset(const std::string& dataset_dir,
                                      const DatasetParserConfig& cfg);

// Nerfstudio back-end over an already-built transforms.json-shaped meta
// (NerfstudioParser.cpp; used by the Metashape front-end). A non-null
// `points` is the seed cloud in the meta's frame, in place of its ply_file_path.
struct JsonValue;
ParsedDataset parse_nerfstudio_meta(const JsonValue& meta,
                                    const std::string& dataset_dir,
                                    const DatasetParserConfig& cfg,
                                    const ColmapPoints3D* points = nullptr);

// The Metashape front-end's half, exposed so an edited reconstruction is
// written out as the Nerfstudio dataset it already turns into. A lone .psx
// has no cloud file to name: its tie points come back in `psx_points`.
JsonValue metashape_meta(const std::string& dataset_dir,
                         const DatasetParserConfig& cfg,
                         ColmapPoints3D* psx_points = nullptr);

struct ColmapTableFile {
    std::filesystem::path path;
    bool text = false;
};

struct ColmapModelFiles {
    ColmapTableFile cameras, images, points;
};

// The model the parser would read, provided it has a points3D table.
std::string find_colmap_model(const std::string& dataset_dir,
                              const std::string& recon_dir_hint,
                              ColmapModelFiles* files = nullptr);

// Auto-detect (format = "") or dispatch ("colmap" / "nerfstudio" /
// "metashape").
ParsedDataset parse_dataset(const std::string& dataset_dir,
                            const DatasetParserConfig& cfg,
                            const std::string& format);


// ===========================================================================
// POST-split camera bake
// ===========================================================================

// Per-input split factor K: the faces camhost::plan_split_faces returns for a
// FISHEYE / EQUISOLID camera when warp_to_pinhole, and for an EQUIRECTANGULAR
// one when warp_spherical_to_pinhole (else K=1 direct-equirect); 1 otherwise.

// One size for every face (one render pass), or each face cropped to its own
// lens (one pass per size, for VRAM). data/CameraMath.h, FaceFit.
enum class WarpFaceFit { Uniform = 0, PerFace };

struct PostSplitCameras {
    int64_t n_post = 0;
    bool any_warp        = false;   // any K > 1
    bool any_fov_mask    = false;   // a split face reaches past what its lens
                                    // holds (DataManager synthesizes FOV masks)
    bool direct_equirect = false;   // un-split equirect present

    std::vector<int32_t> K_per_camera;   // [N]  (empty vectors passed to the
    std::vector<int32_t> post_offsets;   // [N]   engine when !any_warp)

    // Engine-convention world-to-camera (R/T inverse + Y/Z flip pre-baked),
    // POST-split.
    std::vector<float>   viewmats;       // [N_post, 4, 4]
    std::vector<float>   intrins;        // [N_post, 4]
    std::vector<float>   dist_coeffs;    // [N_post, 8]
    std::vector<int32_t> post_distortions;   // [N_post] CameraDistortionType

    // Viewer (engine_viewer_init) arrays, POST-split: camera-to-world in the
    // y/z-flipped form the blit kernel expects, plus per-post W/H/model.
    std::vector<float>   c2w_flip;       // [N_post, 3, 4]
    std::vector<int32_t> post_widths;    // [N_post]
    std::vector<int32_t> post_heights;   // [N_post]
    std::vector<int32_t> post_models;    // [N_post] CameraModelType (faces = PINHOLE)

    // Each post camera's frame in its INPUT camera's coordinates, rows (ax,
    // ay, az); identity at K == 1. The GT warp samples `az + u*ax + v*ay`.
    std::vector<float>   face_axes;      // [N_post, 3, 3]
    // Which entry of camhost::fisheye_face_axes / equirect_face_axes that
    // frame is, -1 at K == 1; the GUI's unfolded-cube layout reads it.
    std::vector<int32_t> post_faces;     // [N_post]

    // Per-INPUT copies for the wide-warp kernel; empty when !any_warp.
    std::vector<float>   input_intrins;      // [N, 4]
    std::vector<float>   input_dist_coeffs;  // [N, 8]
    std::vector<int32_t> input_distortions;  // [N] CameraDistortionType

    // Flattened ParsedDataset::redistort, per INPUT camera; empty when none
    // needs resampling, -1 marks one that does not. Any of these sets
    // any_warp: the re-distort shares the warp path's staging even at K == 1.
    std::vector<int32_t> redistort_models;   // [N]
    std::vector<float>   redistort_params;   // [N, 16]
};

PostSplitCameras bake_post_split(const ParsedDataset& ds,
                                 bool warp_to_pinhole,
                                 bool warp_spherical_to_pinhole,
                                 WarpFaceFit fit = WarpFaceFit::Uniform,
                                 bool back_face = false);


// ===========================================================================
// Shared parser internals (DatasetCommon.cpp) -- used by both format
// parsers; exposed here so they stay in one place.
// ===========================================================================
namespace dsparse {

ColmapPoints3D read_seed_pointcloud(const std::string& dataset_dir,
                                   const std::string& path);

// A present ply_file_path suppresses discovery even when empty or missing.
std::string nerfstudio_ply_path(const JsonValue& meta, const std::filesystem::path& root);

// Stray cameras past this many median distances (a failed registration
// 1700x out on a RealityScan export) are kept but set no scale. Must match
// kStrayOverMedian in data/FrustumSize.h.
constexpr float kStrayCameraThreshold = 20.0f;

// T_n_from_camera = scale * [R_align | -R_align @ center]; returns scale_factor.
// `gsplat` reads seed points in the `c2w` frame; without usable points it falls
// back to up/poses with *gsplat_fell_back set (docs/notes/pose-normalization.md).
double compute_normalized_transform(const double* c2w, int64_t n,
                                    double T_out[16], double R_out[9] = nullptr,
                                    // [N]: level by the up each image's EXIF
                                    // names, not by the image's own.
                                    const uint8_t* exif_orientation = nullptr,
                                    const std::string& orientation_method = "up",
                                    const std::string& center_method = "poses",
                                    bool auto_scale_poses = true,
                                    const double* points_xyz = nullptr,
                                    int64_t n_points = 0,
                                    bool* gsplat_fell_back = nullptr);

// Each image's EXIF Orientation, 1 where the file carries none. Empty when
// `mode` is "none" or nothing in the set asks for a turn, which is the test
// every caller makes.
std::vector<uint8_t> read_exif_orientations(const std::string& mode,
                                            const std::vector<std::string>& paths);

// inv([A|b; 0 1]) for a general invertible 3x3 A (row-major 4x4 in/out).
void invert_affine4x4(const double in[16], double out[16]);

// inv(ds.train_to_normalized): training frame -> the normalized frame the
// viewers navigate.
void train_to_normalized_inverse(const ParsedDataset& ds, double out[16]);

// Every centering mode over a parsed dataset, in its NORMALIZED frame --
// which is what both viewers navigate.
CenterTable scene_centers(const ParsedDataset& ds);

// The parse's origin over c2w [N,3,4] and the seed points: cfg.center when set,
// else what cfg.center_mode resolves to.
ResolvedCenter parse_center(const DatasetParserConfig& cfg, const double* c2w,
                            int64_t n, const ColmapPoints3D& points);

// eval_mode subset over N sorted frames, honouring cfg.split; identity for
// "all". `names` are image filenames (used by eval_mode="filename").
std::vector<int64_t> train_subset(int64_t n, const std::vector<std::string>& names,
                                  const DatasetParserConfig& cfg);

// validation_fraction partition of 0..N-1 into ds.train_indices/val_indices.
void assign_val_split(ParsedDataset& ds, float validation_fraction);

// gauge.txt in `dir` (sfm/Pipeline.h writes one, and so does an E57 import):
// what the frame is worth. Absent, both flags stay false.
void read_gauge(const std::string& dir, ParsedDataset& ds);

// Auxiliary mask/depth/normal discovery by filename convention. "" when
// `rel_name` is empty or would leave `aux_dir`.
std::string find_aux_file(const std::string& aux_dir, const std::string& rel_name,
                          const char* suffix_tag);

// find_aux_file of each name, in parallel; "" names cost nothing.
std::vector<std::string> find_aux_files(const std::string& aux_dir,
                                        const std::vector<std::string>& rel_names,
                                        const char* suffix_tag);

// `path` relative to `dir`, both folded lexically; "" when it is not under `dir`.
std::string relative_under(const std::string& path, const std::string& dir);

// Outlier-frame mask via geometric median of camera positions. Returns
// keep-flags, all-true when threshold is inf. positions = [N, 3].
std::vector<char> outlier_keep_mask(const std::vector<double>& positions,
                                    int64_t n, float threshold);

struct ImageSize { int w = 0, h = 0; };

// cfg.probe_image_size of each path, in parallel: on a cold disk the opens are
// the wait. {0, 0} where there is no probe or it fails.
std::vector<ImageSize> probe_image_sizes(const DatasetParserConfig& cfg,
                                         const std::vector<std::string>& paths);

// The resolution one camera trains at: `probed` (probe_image_sizes) divided
// by train_resolution_divisor. W/H and the intrinsics come in as the
// reconstruction's and leave scaled to that; `src` (may be null) too.
void fit_camera_resolution(const DatasetParserConfig& cfg,
                           const std::string& image_path, ImageSize probed,
                           double& W, double& H,
                           double& fx, double& fy, double& cx, double& cy,
                           RedistortSource* src, int turns_cw = 0);

}  // namespace dsparse
