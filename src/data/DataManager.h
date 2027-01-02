#pragma once

// DataManager: decodes the dataset's images and batches them by image shape so
// each engine_train_step sees uniform [B,H,W,C] inputs. Formats are stb_image's:
// 8/16-bit PNG (1 channel for depth/masks, 3-4 for RGB/normals), JPEG, BMP, TGA.
//
//   CPU    every image is decoded up front (peak RAM ~ the decoded dataset plus
//          two batches); a thread gathers the next step's rows during this one.
//   DISK   nothing is pre-decoded. One bounded worker pool per modality
//          (RGB+MASK / DEPTH / NORMAL) keeps `prefetch_batches` in flight;
//          depth and normal decode cost would starve RGB in a shared pool.

#include "core/Common.cuh"
#include "core/Tensor.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>


// Thrown by next_train_step() when a decode worker is parked on a file it
// could not read. Answer with resolve_data_error().
class DataDecodeError : public std::runtime_error {
public:
    explicit DataDecodeError(const std::string& what)
        : std::runtime_error(what) {}
};


// ===========================================================================
// Public configuration
// ===========================================================================

enum class CacheMode {
    CPU,    // pageable host RAM, all images pre-decoded at construction
    DISK    // async per-modality prefetch pool, nothing pre-decoded
};

struct DataManagerConfig {
    CacheMode cache_mode = CacheMode::CPU;
    // fetch_one only: nothing preloaded or prefetched, each image decoded when
    // asked for. Eval and validation views, which a pass reads once each.
    bool fetch_only = false;

    // Decoded mask bytes are flags: bit 0 = RGB supervised, bit 1 = segment
    // (alpha target 0, background_mode drawn there). 0 ignore, 1 keep.
    bool load_masks   = true;
    // Interpret grayscale masks as 0-127 ignore, 128-250 segment, 251-255 keep.
    bool segment_and_ignore_masks = false;
    // A binary mask's 0 is a segment rather than an ignored pixel.
    bool segment_masks = false;
    // Segment pixels keep their RGB loss (preserve_background).
    bool segment_rgb = false;
    bool load_depths  = true;
    bool load_normals = true;

    // Train batch size. Picked per-group at next_train_batch() time — groups
    // with fewer than batch_size images yield a smaller batch.
    int  train_batch_size = 1;

    // RNG seed for the training shuffle. 0 lets the implementation pick
    // a nondeterministic value (steady_clock).
    uint64_t seed = 0;

    // Worker count per modality pool (DISK mode only). Defaults to a small
    // fixed number; tune up for fast disks / many CPU cores.
    int workers_rgb    = 16;
    int workers_depth  = 8;
    int workers_normal = 8;

    // How many batches to keep in flight in the prefetch pipeline (DISK only).
    // Hard upper bound on RAM consumed by ready / partially-ready batches.
    int prefetch_batches = 4;

    // Swap keep and ignore in every mask file, before mask_boundary_offset.
    // For masks that mark what to EXCLUDE, the other convention in the wild.
    bool flip_mask = false;

    // One flag per input image whose alpha channel is a cut-out
    // (data/ImageProbe.h). Its mask is the alpha, opaque from 128 up, ANDed
    // with its mask file if it has one; flip_mask turns only the file.
    std::vector<uint8_t> alpha_masks;

    // One flag per input image whose alpha is composited onto composite_color
    // (display-referred, 0..1) as its colour is decoded -- the constant
    // background it is rendered against, so a transparent pixel's GT is that.
    std::vector<uint8_t> composite_alpha;
    std::array<float, 3> composite_color{0.0f, 0.0f, 0.0f};

    // Quarter turns clockwise to load each image with, one per input camera
    // (ParsedDataset::exif_quarter_turns). Mask, depth and normal come from the
    // same frame and turn with it. Empty when no image asks for one.
    std::vector<uint8_t> exif_quarter_turns;

    // Load colour at half its file's size or less from a copy in <image_dir>_<f>/
    // (data/DownscaleCache.h); f runs d, 2d, 4d ... from the integer divisor
    // `downscale_cache_divisor`, or 2, 4, 8 ... when that is 0.
    bool        cache_downscaled_images = false;
    int         downscale_cache_divisor = 0;
    // Stop writing copies while their volume has under 4 GiB free. Off only
    // where a test has to write whatever room the machine has.
    bool        cache_disk_reserve = true;
    std::string image_dir;
    std::string downscale_rounding_mode = "floor";

    // Dilate (+) or erode (-) the final mask by this fraction of sqrt(W*H) of
    // the decoded mask, by an exact squared distance transform; 0 disables.
    float mask_boundary_offset = 0.0f;

    // Deficit view sampling: an image is drawn per pass in proportion to
    // ((median + 1) / (mean render count of the splats it showed + 1))^power,
    // clamped to [1/max_ratio, max_ratio]. Off, every image is drawn once.
    bool  deficit_sampling  = false;
    float deficit_power     = 0.5f;
    float deficit_max_ratio = 8.0f;

    // Draw weight per input image (data/ImageWeights.h), across the resolution
    // groups and on top of deficit sampling. Empty draws every image alike.
    std::vector<float> image_weights;

    // (first step, divisor) stages for training batches (data/ResolutionSchedule.h);
    // empty trains at the loaded size. `first_step` is the step a resumed run
    // continues from. fetch_one always uses divisor 1.
    std::vector<std::pair<int64_t, int>> resolution_stages;
    int64_t first_step = 0;
    // Views PGSR draws a step's second image from; 0 loads none.
    int planar_neighbors = 0;
};


// ===========================================================================
// Decoded batch
// ===========================================================================

// One run of the face axis at one size: faces [k0, k1) of every input image in
// a batch, rendered at width x height. A camera whose faces differ in size
// takes one render pass per entry (data/CameraMath.h, FaceFit).
struct WarpFacePass {
    int32_t k0 = 0, k1 = 0, width = 0, height = 0;
};


// Element-type tag, matching the engine's set_training_data inputs.
//   RGB:    UINT8 (sRGB 0..255), UINT16 (0..65535), or FLOAT32 (0..1).
//   MASK:   UINT8 (treated as bool; nonzero -> valid pixel).
//   DEPTH:  UINT16 (raw counts, no scaling) or FLOAT32.
//   NORMAL: UINT8 (x/127.5 - 1) or FLOAT32 (already in [-1, 1]).
enum class PixelDType : uint8_t { UINT8 = 1, UINT16 = 2, FLOAT32 = 4 };

// The lenses PGSR's losses handle; a panorama would need sampling across its seam.
inline bool planar_supports_camera(CameraModelType model) {
    return model == CameraModelType::PINHOLE || model == CameraModelType::FISHEYE ||
           model == CameraModelType::EQUISOLID;
}

inline uint32_t pixel_dtype_size(PixelDType t) { return (uint32_t)t; }


// A single ready-to-consume training batch: host `*_buffer`s and the
// channel-last `*_view`s over them the engine takes. An absent modality (no
// mask / depth / normal) leaves its view null, which reads as "not provided".
struct DecodedBatch {
    // Per-batch metadata, POST-split: `width`, `height`, `num`, `model`,
    // `viewmats`, `intrins`, `dist_coeffs` are what set_camera_params
    // consumes. The INPUT (unwarped) shape the GT warp reads is tracked below.
    int32_t                width  = 0;     // post-split W (= input W when K=1)
    int32_t                height = 0;     // post-split H
    int32_t                num    = 0;     // post-split B (= input B * K)
    // Progressive-resolution divisor this batch was scaled by (1 = loaded size).
    // Its RGB is the group's input image area-filtered to input_width x input_height.
    int32_t                resolution_divisor = 1;
    CameraModelType        model  = (CameraModelType)-1;   // PINHOLE when K>1
    CameraDistortionType   distortion = CameraDistortionType::None;  // None when K>1

    // Selected camera indices, in input batch order (length = input B).
    std::vector<int32_t>   indices;

    // Camera parameters at POST-split resolution, host-contiguous.
    // Length = 16 / 4 / 8 * num (= B*K).
    std::vector<float>     viewmats;
    std::vector<float>     intrins;
    std::vector<float>     dist_coeffs;

    // Per-camera post-split offset for bilagrid / per-image lookup. Length
    // = input B. bilagrid_cam_indices for the batch is built from this:
    // [post_offsets[j] + k for j in 0..B-1 for k in 0..K-1].
    std::vector<int32_t>   post_offsets;

    // Pixel buffers + their dtypes. `rgb_dtype` is the original on-disk dtype
    // (so 16-bit PNGs survive into the upload as uint16); the engine's GPU
    // converter handles the cast.
    std::vector<uint8_t>   rgb_buffer;
    PixelDType             rgb_dtype = PixelDType::UINT8;

    std::vector<uint8_t>   mask_buffer;    // uint8, empty if disabled / none
    std::vector<uint8_t>   depth_buffer;
    PixelDType             depth_dtype = PixelDType::UINT16;

    std::vector<uint8_t>   normal_buffer;
    PixelDType             normal_dtype = PixelDType::UINT8;

    // Per-modality (H, W). Mask / depth / normal images are allowed to be a
    // different resolution from the rendered RGB output — the engine's
    // fused per-pixel loss kernel bilinearly samples from these buffers,
    // so the data manager just exposes the raw on-disk shape and leaves the
    // resize to the loss path. Zero when the modality is disabled / absent.
    int32_t                mask_height   = 0;
    int32_t                mask_width    = 0;
    int32_t                depth_height  = 0;
    int32_t                depth_width   = 0;
    int32_t                normal_height = 0;
    int32_t                normal_width  = 0;

    // ---- Warp metadata (only meaningful when K > 1) -----------------------
    // `input_*` is the unwarped GT shape the warp reads the buffers at; `K`
    // the split factor (1 = pass-through); `input_model` picks the kernel.
    int32_t                input_width   = 0;
    int32_t                input_height  = 0;
    int32_t                input_num     = 0;   // = num / K
    int32_t                K             = 1;
    CameraModelType        input_model   = (CameraModelType)-1;
    CameraDistortionType   input_distortion = CameraDistortionType::None;

    // Each post camera's frame in its input camera's coordinates, rows (ax,
    // ay, az): the face the warp samples for. Length 9 * num; empty at K == 1.
    std::vector<float>     face_axes;

    // The face axis in runs of equal size, in order; one entry unless the
    // camera was split per face. `width` / `height` above are the first run's.
    std::vector<WarpFacePass> face_passes;

    // Per-INPUT intrins / dist_coeffs (length input_num). Populated when
    // K > 1 and the wide warp kernel (fisheye/equisolid) needs them. The
    // equirectangular path ignores these.
    std::vector<float>     input_intrins;       // 4 * input_num
    std::vector<float>     input_dist_coeffs;   // 8 * input_num

    // Per-INPUT source camera for the images that must be re-distorted.
    // Empty when the dataset has none; see ParsedDataset::redistort.
    std::vector<int32_t>   input_source_models;   // input_num
    std::vector<float>     input_source_params;   // 16 * input_num

    BufferView<2>          input_intrins_view;
    BufferView<2>          input_dist_coeffs_view;
    BufferView<1>          input_source_models_view;
    BufferView<2>          input_source_params_view;
    BufferView<3>          face_axes_view;

    // Engine-facing views. Lazily filled by `build_views()` once
    // the buffers are populated. The Engine consumes these directly via
    // set_camera_params / set_training_data.
    BufferView<3>          viewmats_view;
    BufferView<2>          intrins_view;
    BufferView<2>          dist_coeffs_view;
    BufferView<4>          rgb_view;
    BufferView<4>          mask_view;
    BufferView<4>          depth_view;
    BufferView<4>          normal_view;

    // Populate the *_view fields from the *_buffer fields. Idempotent.
    void build_views();
};


// A single optimizer step's worth of training data: one or more homogeneous
// sub-batches. Each `subs[i]` is internally uniform in (W, H, model). Steps
// with a single sub-batch are the common case (a single-resolution dataset,
// or a full B-image chunk of one resolution group) and are dispatched to the
// engine exactly as before. Steps with several sub-batches arise from
// cross-group remainder packing on datasets with many small resolution groups
// (e.g. an internet image collection); the engine consumes them via its
// heterogeneous grad-accumulation path (one optimizer step accumulating over
// sub-batches of differing resolution). Cross-group packing is restricted to
// non-warp (K == 1) groups, so a multi-sub-batch step never mixes warp faces.
struct TrainStep {
    std::vector<std::shared_ptr<DecodedBatch>> subs;
    std::shared_ptr<DecodedBatch> planar;   // PGSR's second view; null without one
};


// ===========================================================================
// Internal: per-modality prefetch worker pool (DISK mode)
//
// Forward-declared so DataManager can hold a unique_ptr<Impl>.
// ===========================================================================
class DataManagerImpl;


// ===========================================================================
// DataManager
// ===========================================================================
class DataManager {
public:

    // The constructor takes the parsed-out dataset arrays directly. The
    // dataparser port populates these — DataManager doesn't know anything
    // about transforms.json / COLMAP.
    //
    // All filename vectors are sized to the total dataset; `mask_filenames`
    // / `depth_filenames` / `normal_filenames` may be empty to indicate
    // "no modality of that kind on disk". An individual entry that is the
    // empty string indicates "this image has no mask/depth/normal" and the
    // corresponding batch row is left zero.
    //
    // `train_indices` / `val_indices` partition the dataset. They are NOT
    // required to be disjoint; that's the caller's concern.
    DataManager(
        DataManagerConfig          config,
        // Per-INPUT-camera (length N) ---------------------------------------
        std::vector<int32_t>       camera_models,
        std::vector<int32_t>       camera_distortions,
        std::vector<std::string>   image_filenames,
        std::vector<std::string>   mask_filenames,
        std::vector<std::string>   depth_filenames,
        std::vector<std::string>   normal_filenames,
        std::vector<int32_t>       widths,
        std::vector<int32_t>       heights,
        // Per-INPUT split factor (the faces bake_post_split gave camera i)
        // and its exclusive-prefix-sum offset into the POST-split arrays.
        // Pass empty vectors to disable the warp path.
        std::vector<int32_t>       K_per_camera,        // length N
        std::vector<int32_t>       post_offsets,        // length N
        // Per-POST-split-camera (length N_post = sum(K_per_camera)) -----------
        // N_post == N and the per-input params when the warp path is off;
        // otherwise bake_post_split (PostSplit.cpp) expanded them per face.
        std::vector<float>         viewmats,            // [N_post, 4, 4]
        std::vector<float>         intrins,             // [N_post, 4]
        std::vector<float>         dist_coeffs,         // [N_post, 8]
        // Face size and frame per POST camera; the K faces of one input share
        // a size. Empty when the warp path is inactive.
        std::vector<int32_t>       post_widths,         // [N_post]
        std::vector<int32_t>       post_heights,        // [N_post]
        std::vector<float>         face_axes,           // [N_post, 3, 3]
        // Per-INPUT intrins/dist_coeffs (length N). Needed by the wide warp
        // kernel (fisheye/equisolid projection). Pass empty vectors when
        // no fisheye-warp camera is in the dataset -- the kernel only reads
        // them on the fisheye path.
        std::vector<float>         input_intrins,       // [N, 4]
        std::vector<float>         input_dist_coeffs,   // [N, 8]
        // Per-INPUT source camera for images that must be re-distorted;
        // empty when the dataset has none. See PostSplitCameras.
        std::vector<int32_t>       redistort_models,    // [N]
        std::vector<float>         redistort_params,    // [N, 16]
        std::vector<int32_t>       train_indices,
        std::vector<int32_t>       val_indices);

    ~DataManager();

    DataManager(const DataManager&)            = delete;
    DataManager& operator=(const DataManager&) = delete;

    // ---- Batch fetch ------------------------------------------------------

    // Block until the next training step is ready and return a reference to
    // it. The step holds one or more homogeneous sub-batches (see TrainStep).
    // The returned reference — and the DecodedBatch host buffers it points
    // into — stay valid only until the next call to `next_train_step()`.
    const TrainStep& next_train_step();

    // Block until the next training batch is ready and return a reference to
    // it. The returned reference is valid only until the next call to
    // `next_train_batch()`. Convenience wrapper over `next_train_step()` that
    // returns the first sub-batch; only meaningful when the active schedule is
    // known to produce single-sub-batch steps.
    const DecodedBatch& next_train_batch();

    // Decode one image by dataset index into a size-1 batch with the mask, warp
    // and resize training would apply. Synchronous; leaves the sampling cursors
    // and prefetch queues alone. Final eval and the GUI's ground-truth view.
    void fetch_one(int32_t index, DecodedBatch& out);
    // Returns false if the training split has no suitable second view.
    bool fetch_planar_neighbor(int32_t reference, int k, int step, DecodedBatch& out);
    // Starts decoding `index` on a thread of its own, for the fetch_one of it
    // that follows: an eval decodes the next view while this one renders.
    void prefetch_one(int32_t index);
    // Joins the disk-mode threads decoding training steps ahead, for good. Call
    // when training ends, or they decode on into process exit.
    void stop_prefetch();

    // ---- Decode faults ----------------------------------------------------

    // Non-empty while a decode worker is parked on a file it could not read
    // (moved, renamed, deleted, permissions). The pipeline stays paused, and
    // the batch in flight is untouched, until this is answered.
    std::string data_error() const;

    // true re-runs the parked decode -- the run continues where it stopped
    // once the file is back. false abandons the pipeline: the ready queue
    // closes, so the next fetch throws instead of blocking forever.
    void resolve_data_error(bool retry);

    // ---- Masks ------------------------------------------------------------

    // Training images whose mask, as decoded, keeps no pixel, so they have
    // nothing to train on. Each one is returned by the first call after a
    // decode finds it, and never again.
    std::vector<int32_t> take_empty_masks();

    // ---- View stats -------------------------------------------------------

    // Per POST-split camera: the sum and count of the render counters of the
    // splats it contributed to at its last render (engine_read_view_stats).
    // The next epoch's schedule draws on it under deficit_sampling.
    void set_view_stats(std::vector<float> cam_sum, std::vector<uint32_t> cam_cnt);

    // ---- Stats ------------------------------------------------------------

    int64_t num_train()     const;
    CacheMode cache_mode()  const;

    // Whether each modality is present in the dataset AND enabled.
    bool has_masks()        const;
    bool has_depths()       const;
    bool has_normals()      const;

    // Largest possible POST-split batch size (B_post) for a single training
    // step, computed as train_batch_size (clamped to train-set size) times
    // the max K_per_camera over train_indices. 1 means every train step
    // produces exactly one POST-split camera (so split_batch sub-batching
    // would be a no-op). Used by the engine to resolve the case where the
    // user has both `split_batch` and `use_fused_proj_bwd_optim` enabled.
    int64_t max_input_batch_size() const;

    // Most render passes one input image costs: 1 unless faces differ in size.
    int max_face_passes() const;

    // The progressive-resolution divisor of the last training step handed out.
    int last_train_divisor() const;

private:
    std::unique_ptr<DataManagerImpl> _impl;
};
