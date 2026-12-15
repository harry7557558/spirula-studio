#pragma once

#include "core/Tensor.h"

#include <future>
#include <mutex>

#include "kernels/tile/IntersectTile.cuh"
#include "kernels/background/BackgroundSphericalHarmonics.cuh"
#include "kernels/loss/PerSplatLoss.cuh"
#include "kernels/loss/PerPixelLoss.cuh"
#include "kernels/pixelwise/PixelWise.cuh"
#include "kernels/loss/FusedSSIM.cuh"
#include "kernels/tile/SplatTileIntersector.cuh"
#include "kernels/projection/ProjectionFwd.cuh"
#include "kernels/projection/ProjectionBwd.cuh"
#include "kernels/projection/ProjectionPackedFwd.cuh"
#include "kernels/raster/RasterizationFwd.cuh"
#include "kernels/raster/RasterizationBwd.cuh"
#include "kernels/raster/RasterizationEval3DFwd.cuh"
#include "kernels/raster/RasterizationEval3DBwd.cuh"
#include "kernels/optim/Optimizer.cuh"
#include "kernels/optim/FusedProjectionBwdOptim.cuh"
#include "kernels/densify/Densify.cuh"
#include "kernels/bilagrid/BilagridUtils.cuh"
#include "kernels/visualize/Visualizer.cuh"

#include "data/DataManager.h"
#include "engine/EngineConfig.h"
#include "engine/StepTiming.h"

#include <map>
#include <memory>
#include <string>
#include <vector>


// ============================================================
// Engine API -- hand-written, unlike backend/api/
// ============================================================

// --- Lifecycle ---
//
// Reset the EngineState singleton to a freshly-constructed state and free all
// device memory owned by the global pool + scratch buffer. Must be called
// between training runs that swap datasets (a benchmark looping over scenes)
// -- without it the new run inherits the previous run's world splats,
// camera table, bilagrid / PPISP / background config, optimizer moments, and
// color-space matrices, which produces broken renders and wrong metrics.
void engine_reset();

// --- Setup ---

// features_sh is [N, K, 3]: SH bands, then `sb_lobes` lobes at the end of
// each row (core/ColorBasis.h).
void set_data_3dgs(
    int64_t num_splats,
    TorchTensorView means,
    TorchTensorView quats,
    TorchTensorView scales,
    TorchTensorView opacities,
    TorchTensorView features_dc,
    TorchTensorView features_sh,
    int sb_lobes
);

// The region the run may grow in (data/RegionProgram.h): program [n, 6, 4],
// field nodes [m, 8] and seeds [k, 4], a camera field (labels = index) for
// normals, sample pattern [s, 4]; copied now. Empty program clears it.
void engine_set_region(TorchTensorView program, TorchTensorView field_bvh,
                       TorchTensorView field_seeds, TorchTensorView camera_bvh,
                       TorchTensorView camera_seeds, TorchTensorView pattern,
                       float outside_weight, float outside_opacity_decay = 1.0f);

void set_camera_params(
    int width,
    int height,
    std::string camera_model,
    std::string distortion,
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs
);

void set_training_data(
    // RGB: float32 [0,1], uint8 [0,255], or uint16 [0,65535]. uint8/uint16
    // uploaded as raw bytes; converted to float on the GPU.
    TorchTensorView gt_rgb,          // [C, H, W, 3]
    // Depth: float32 (passthrough) or uint16 (cast on GPU, no scaling). Null OK.
    TorchTensorView gt_depth,        // [C, H, W, 1]
    // Normal: float32 (passthrough) or uint8 (x/127.5 - 1 on GPU). Null OK.
    TorchTensorView gt_normal,       // [C, H, W, 3]
    // External mask (per-pixel bool/uint8). Sets Buffers::has_mask. Null OK.
    // Drives the RGB mask + alpha-sup target inside per_pixel_losses.slang.
    TorchTensorView gt_alpha,        // [C, H, W, 1]
    // When false, the uploaded GT depth is treated as linear (z) depth and
    // converted to ray depth in place (the rasterizer renders ray depth).
    // True = the depth map already stores ray depth, no conversion.
    bool input_depth_is_ray_depth = true
);


// Warp-fused GT upload for a fisheye / equirectangular -> pinhole split: the
// byte GT is warped on GPU straight into post-split float buffers, through
// the camera table set_camera_params installed (call it FIRST).
void set_training_data_warped(
    std::string  input_model_name,    // "FISHEYE" / "EQUISOLID" / "EQUIRECTANGULAR"
    std::string  input_distortion,
    int B_in, int in_H, int in_W,
    int K, int out_H, int out_W,
    TorchTensorView gt_rgb,           // [B_in, in_H, in_W, 3] byte
    TorchTensorView gt_alpha,         // [B_in, mask_in_H, mask_in_W, 1] uint8 (nullable)
    int mask_in_H, int mask_in_W,
    TorchTensorView gt_depth,         // [B_in, depth_in_H, depth_in_W, 1] u16/f32 (nullable)
    int depth_in_H, int depth_in_W,
    TorchTensorView gt_normal,        // [B_in, normal_in_H, normal_in_W, 3] u8/f32 (nullable)
    int normal_in_H, int normal_in_W,
    bool input_depth_is_ray_depth,    // interpretation of the wide GT depth
    TorchTensorView input_intrins,    // [B_in, 4] float
    TorchTensorView input_dist_coeffs,// [B_in, 8] float
    TorchTensorView input_source_models,  // [B_in] int32 (nullable)
    TorchTensorView input_source_params,  // [B_in, 16] float
    TorchTensorView face_axes         // [B_in*K, 3, 3] float (host or device)
);

// --- Forward ---

// Binning tile edge in pixels for subsequent forwards: a power of two in
// [8, 128], or 0 to choose from the splat footprint each forward measures.
// Sticky; throws on a size that is not a supported power of two.
void engine_set_bin_tile_size(int pixels);

// One training step's fwd+bwd wall time, which the automatic binning search
// compares between granularities. Training only -- a viewport render must not
// feed it. No-op when a size is forced.
void engine_bin_tile_observe(double step_seconds);

// Binning granularity the next forward at the current camera size will use.
// Anything sized against the tile grid before the forward -- the live-tile
// map -- has to ask, or it builds a grid the intersect then indexes wrongly.
int engine_bin_macro_log2();

// output_normal: 3DGUT also renders a normal (implied
// by a DN / RGB_DN dist_type); 2DGS always renders its normal.
void forward_3dgs(
    std::string primitive,
    int sh_degree,
    bool packed,
    bool output_median = false,
    int dist_type = 0,  // DistortionType (0=None,1=D,2=RGB_D,3=DN,4=RGB_DN)
    bool output_normal = false
);

// Hand back the per-splat SCREEN buffers the last forward filled (the
// projection's output layout). They are re-acquired, correctly shaped, by the
// next forward_3dgs -- so this is safe at any point between renders, and it
// is what makes switching primitive in a viewer cost the LARGER of the two
// layouts rather than their union: the layouts share pool slot names but not
// shapes, and the pool only grows.
//
// Not for the training loop: there the shape never changes, and handing the
// buffers back every iteration would trade a free reallocation for a real one.
void engine_release_screen_buffers();

// --- Loss + backward (combined) ---

std::map<std::string, float> engine_compute_loss_backward(
    // loss weights
    std::array<float, (int)LossWeightIndex::length> loss_weights,
    float w_ssim,
    int perceptual_loss,  // PerceptualLoss: what w_ssim weights
    int num_loss_scales,
    // When positive, overrides num_loss_scales based on the render resolution
    // (see LossConfig::loss_scale_min_pixels). Zero leaves it untouched.
    int loss_scale_min_pixels,
    bool compute_loss_map,
    int loss_map_mode,
    float robust_edge_aware_quantile,
    // Per-side survival factor for the *_nms modes (see LossConfig).
    float nms_falloff,
    // In-place post-processing of the finished loss map (see LossConfig).
    bool loss_map_normalize,
    float loss_map_clip_quantile,
    float loss_map_power,
    // DensifyAccumMode as an int (see LossConfig::loss_map_accum_mode).
    int loss_map_accum_mode,
    // Clipped-highlight cutoff (see LossConfig::saturation_threshold).
    float saturation_threshold,
    // Image-space overexposure regularization weight (see LossConfig).
    // Zero (default) disables the kernel launch entirely.
    float overexposure_reg_weight = 0.0f,
    // Color-shift regularizer for combined bilagrid + PPISP (see LossConfig).
    // Zero (default) disables the kernel launch entirely.
    float color_shift_reg_weight  = 0.0f,
    float color_shift_reg_beta    = 0.0f,
    bool segment_and_ignore_mask  = false
);

// The densification error map for the last forward -- the buffer
// engine_compute_loss_backward hands the raster backward -- into a host
// [C, H, W, 1]. Touches no gradient, optimizer or colour-transform state.
bool engine_preview_loss_map(const LossConfig& loss, TorchTensorView out);

// --- Backward from supplied output cotangents (no loss) ---
//
// Seeds the rasterization backward with caller-supplied per-pixel cotangents
// instead of a loss gradient, then runs raster + projection backward.
// Per-splat grads land in engine().grad.* (read with
// engine_copy_grads_to_host). The seeds may be host or device pointers
// (backend::MemcpyKind::Auto auto-detects). forward_3dgs must have run
// first. The 3dgs / mip path does not accumulate a viewmats gradient
// (projection bwd is called with v_viewmats = null).
void engine_backward_from_render_grad(
    TorchTensorView v_render_rgb,    // [C, H, W, 3] float32
    TorchTensorView v_render_depth,  // [C, H, W, 1] float32
    TorchTensorView v_render_Ts      // [C, H, W, 1] float32
);

// --- Optimizer step ---

void engine_optim_step(int step, const OptimConfig& cfg);

// --- Bilagrid (RGB / depth / normal) ---
// Allocates and identity-initializes a bilagrid per camera. Must be called
// after set_camera_params. RGB applies to the rendered prediction; depth and
// normal apply to GT.

// optim_bits: bit depth for the optimizer-state quantization. 32 = no quant
// (full fp32 g1/g2 for Adam; fp32 accum for AdaGrad). 4 or 8 = packed
// QuantizedAdamState<BITS, 256> for Adam OR QuantizedTensorLog<BITS, 256>
// for AdaGrad. Configurable per-type so RGB and geometry can be quantized
// independently.
//
// use_adagrad: if true, the bilagrid uses AdaGrad (lr_decay=0,
// weight_decay=0, initial_accumulator_value=0, eps=1e-15) instead of Adam.
void engine_init_bilagrid_rgb(int n_grids, std::string type, int L, int H, int W,
                              int optim_bits, int value_bits, bool use_adagrad);
void engine_init_bilagrid_depth(int n_grids, int L, int H, int W,
                                int optim_bits, int value_bits, bool use_adagrad);
void engine_init_bilagrid_normal(int n_grids, int L, int H, int W,
                                 int optim_bits, int value_bits, bool use_adagrad);

// Apply forward bilagrid for the current batch. cam_indices is a [C_batch]
// int32 tensor of per-image camera-table indices; pass null/empty for identity
// (image i uses grid slot i). Must be called between forward_3dgs and
// engine_compute_loss_backward.
void engine_bilagrid_forward(TorchTensorView cam_indices);

// Adam step + optional TV-loss regularization for each enabled bilagrid type.
void engine_bilagrid_optim_step(int step, const BilagridStepConfig& cfg);

// --- PPISP (RGB only; PpispStepConfig picks where in the chain it runs) ---
// ppisp_param_spec (kernels/pixelwise/PixelWise.cuh) owns the param_type list.

// exposure_init optionally seeds params[:, 0] with [n_grids] log2 gains;
// exposure_arithmetic_mean regularizes log2(mean gain), else mean(log2 gain).
void engine_init_ppisp(int n_grids, std::string param_type, bool use_adagrad,
                       bool exposure_arithmetic_mean,
                       const std::vector<float>& exposure_init = {});

// Apply PPISP forward in place on the current rendered RGB; saves a pre-PPISP
// copy used by backward. cam_indices: [C_batch] int32, null/empty for identity.
// After forward_3dgs -- the before-color-space order runs inside it instead.
void engine_ppisp_forward(TorchTensorView cam_indices);

// Optimizer step over the PPISP parameter table (Adam or AdaGrad depending on
// use_adagrad at init). Also folds in the 6 PPISP regularization-loss gradients
// (using the provided per-loss weights) before the update. Pass loss weights
// in PPISPRegLossIndex order.
void engine_ppisp_optim_step(int step, const PpispStepConfig& cfg);

// Per-image warp of the ground truth onto the render (docs/notes/calib-warp.md);
// one table row per post camera, none when n_cams is 0.
void engine_init_calib_warp(int n_cams, const CalibWarpConfig& cfg);
bool engine_calib_warp_wants_depth();
// eval_align: `src`, one render [H, W, 3] on the host, warped onto `gt` into `out`
// by a flow fitted on `est`, its colour-corrected copy. Pixels the mask clears
// (bit 0) are left out of the fit; they and those sampled off the image take the GT.
void engine_calib_warp_align(const float* gt, const float* est, const float* src,
                             const uint8_t* mask, const float intrins[4], int H, int W,
                             float* out);

// --- Held-out view scoring on the device (EngineEvalScore.cpp) ---
// Images are [H, W, 3]: f32, or a reference in any pixel format; masks [H, W]
// bytes, bit 0, or null. Sums come back as per-workgroup partials added in double.

// What color_correct_into computes, in float with centred rows (core/ColorFit.h),
// the 10x10 solves on the host.
void engine_color_correct_device(TorchTensorView img, TorchTensorView ref, TorchTensorView mask,
                                 TorchTensorView out, int iters = 5, float eps = 0.5f / 255.0f);
struct EngineImageScores { float l1 = 0.0f, psnr = 0.0f, ssim = 0.0f; };
// L1, PSNR and SSIM of `pred` against `ref`, over the mask's pixels when there is one.
EngineImageScores engine_image_scores_device(TorchTensorView ref, TorchTensorView pred,
                                             TorchTensorView mask);

struct EngineScoreConfig {
    // Which of "", "cc_", "al_", "alcc_" to score, by metrics.json prefix.
    std::vector<std::string> variants{""};
    bool images = false;   // host copies of gt, pred, al and the mask, for LPIPS and PNGs
};
struct EngineScoredView {
    bool skip = false;        // its mask keeps no pixel
    bool full_mask = false;   // its mask keeps every pixel, so it is scored whole
    bool masked = false;      // a partial mask: each variant's `masked` is filled
    struct Variant { std::string prefix; EngineImageScores whole, masked; };
    std::vector<Variant> variants;
    int H = 0, W = 0;
    std::vector<float> gt, pred, al;   // with `images`: [H, W, 3], clamped; al with alignment
    std::vector<uint8_t> mask;         // with `images` and a mask: [H, W], 1 where scored
};
// Every view of the batch the last engine_eval_forward / engine_val_forward
// staged, scored as render_and_score scores it on the host. Clamps the render
// in place; its scratch is the Loss phase's slice of the arena.
std::vector<EngineScoredView> engine_score_views(const EngineScoreConfig& cfg);
// Device bytes engine_score_views needs for views of `pixels`, beyond the arena already held.
size_t engine_score_extra_bytes(int64_t pixels, bool mask, const EngineScoreConfig& cfg);

// --- Background blending (applied BEFORE bilagrid/PPISP) ---
// A base fill (black, a color or an SH skybox) plus an optional randomized draw
// against translucency, which a bound batch mask keeps off its segments.

void engine_init_background_suppression(BackgroundSuppression kind,
                                        int splat_transfer, bool splat_is_linear);
// `color` is display-referred RGB in [0, 1]; the engine converts it once, and
// all-black turns the background OFF instead of blending a no-op.
void engine_init_background_color(const float color[3], int splat_transfer,
                                  bool splat_is_linear);
// Skybox = SH(world ray dir); slot 0 is the DC color, and Adam updates the
// whole table.
void engine_init_background_sh(
    int sh_degree, int splat_transfer, bool splat_is_linear);
bool engine_has_background_sh(int* out_degree = nullptr);
// Skybox = a spherical Voronoi softmax over `cells` cells, seeded mid-grey on a
// Fibonacci sphere; Adam updates sites, sharpness and colors at their own rates.
// `version` picks the logit (sv_version_of in core/SphericalVoronoi.h).
void engine_init_background_sv(int cells, int version, int splat_transfer,
                               bool splat_is_linear);
bool engine_has_background_sv(int* out_cells = nullptr, int* out_version = nullptr);

// Per-iter values for the next forward_3dgs blend. The loss scale pair is the
// LossConfig's, because the randomized backgrounds size their cells over the
// same pyramid. All-zero is the flicker-free viewer/eval default.
void engine_set_background_step_params(uint32_t seed, float randomize_weight,
                                       int num_loss_scales,
                                       int loss_scale_min_pixels);
// Viewer renders between engine_background_view(true, ...) and (false, ...)
// bind no mask and draw grey, or the base fill with `show_base`, or this
// step's draw with `show_draw`.
void engine_background_view(bool active, bool show_draw, bool show_base = false);

// Adam step over the skybox parameters; a no-op without a skybox.
void engine_background_optim_step(int step, const BackgroundStepConfig& cfg);

// --- Linear / wide-gamut color space ---
//
// Configure linear / wide-gamut handling for both the splat (predicted) RGB
// and the GT image color space. When enabled, the splat-side conversion
// (linear or wide-gamut -> sRGB) runs at the end of every forward, and is
// inverted through the vjp on the loss-side gradient before raster bwd. The
// image-side conversion (same direction) runs once per upload in
// set_training_data. Pass row-major 3x3 source->Rec.709 matrices, or empty
// matrices when the corresponding side is not enabled.
void engine_init_color_space(
    bool splat_enabled,
    int splat_transfer,                       // colorspace::Transfer
    bool splat_is_linear,                     // splats store linear light
    std::vector<float> splat_color_matrix,    // [9], row-major
    bool image_enabled,
    int image_transfer,
    bool image_is_linear,
    std::vector<float> image_color_matrix     // [9], row-major
);

// --- Densification step ---

// Returns: number of splats added (0 if no densification this step)
int engine_densify_step(int step, int max_steps, const DensifyConfig& cfg);

// --- Fused training step (set_camera + set_training + forward + loss/bwd + optim + densify) ---
//
// Bilagrid + PPISP entries in `cfg` are no-ops when the corresponding
// engine_init_* was never called. `bilagrid_cam_indices` is a [C_batch] int32
// tensor for per-image grid-slot lookup (null/empty -> identity).
std::map<std::string, float> engine_train_step(
    int step, int max_steps,
    std::string primitive,
    int sh_degree,
    bool packed,
    int width, int height, std::string camera_model, std::string distortion,
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs,
    TorchTensorView gt_rgb,
    TorchTensorView gt_depth,
    TorchTensorView gt_normal,
    TorchTensorView gt_alpha,
    TorchTensorView bilagrid_cam_indices,
    const EngineStepConfig& cfg
);


// Warp-fused fused train step. Used by engine_train_step_managed when a batch
// needs fisheye/equirectangular -> pinhole splitting. Camera table is set up
// at POST-split (B*K) PINHOLE; GT is byte-warped on GPU into a float
// post-split buffer with no intermediate full-res float image.
std::map<std::string, float> engine_train_step_warped(
    int step, int max_steps,
    std::string primitive, int sh_degree, bool packed,
    int out_W, int out_H,
    TorchTensorView post_viewmats,
    TorchTensorView post_intrins,
    TorchTensorView post_dist_coeffs,
    std::string input_camera_model,
    std::string input_distortion,
    int B_in, int in_H, int in_W, int K,
    TorchTensorView input_intrins,
    TorchTensorView input_dist_coeffs,
    TorchTensorView input_source_models,
    TorchTensorView input_source_params,
    TorchTensorView gt_rgb_byte,
    TorchTensorView gt_alpha_byte,
    int mask_in_H, int mask_in_W,
    TorchTensorView gt_depth_byte,
    int depth_in_H, int depth_in_W,
    TorchTensorView gt_normal_byte,
    int normal_in_H, int normal_in_W,
    TorchTensorView face_axes,
    // Runs of equal-size faces (DecodedBatch::face_passes). Empty or a single
    // entry renders every face in one pass at out_W x out_H; more than one
    // needs the accumulating path, so the fused optimizer must be off.
    const std::vector<WarpFacePass>& face_passes,
    TorchTensorView bilagrid_cam_indices,
    const EngineStepConfig& cfg
);


// One homogeneous, non-warp sub-batch of a heterogeneous training step: all its
// cameras share (width, height, camera_model, distortion). The views point at
// host buffers that must outlive the whole engine_train_step_hetero call.
struct HeteroSubBatch {
    int width  = 0;
    int height = 0;
    int num    = 0;                       // number of cameras in this sub-batch
    std::string     camera_model;
    std::string     distortion;
    TorchTensorView viewmats{0, 0, {}};
    TorchTensorView intrins{0, 0, {}};
    TorchTensorView dist_coeffs{0, 0, {}};
    TorchTensorView gt_rgb{0, 0, {}};
    TorchTensorView gt_depth{0, 0, {}};
    TorchTensorView gt_normal{0, 0, {}};
    TorchTensorView gt_alpha{0, 0, {}};
    TorchTensorView bilagrid_cam_indices{0, 0, {}};
};


// Heterogeneous (mixed-resolution) training step: one optimizer step whose
// gradient is accumulated over `subs` sub-batches of differing (W, H, model),
// then applied in a single optim + densify pass with grad_scale = 1 / (total
// cameras). Requires the non-fused (split_batch) path -- FPBO folds grads into
// the optim kernel and cannot span sub-batches. Used by
// engine_train_step_managed for cross-group-packed steps. `subs` must contain
// at least one entry (callers use the plain engine_train_step for a single
// sub-batch).
std::map<std::string, float> engine_train_step_hetero(
    int step, int max_steps,
    std::string primitive,
    int sh_degree,
    bool packed,
    const std::vector<HeteroSubBatch>& subs,
    const EngineStepConfig& cfg
);


// --- DataManager-driven training step --------------------------------------
//
// Two-call setup + fused per-step pull. `engine_setup_data_manager` installs
// (or replaces) the engine's DataManager from a parsed dataset; subsequent
// `engine_train_step_managed(...)` calls pull the next training batch
// internally and run the same fused forward + loss/bwd + optim + densify
// pipeline as `engine_train_step`.
//
// This is the "engine handles data loading" entrypoint: the caller does not
// construct per-step GT/camera tensors.

void engine_setup_data_manager(
    DataManagerConfig         cfg,
    // Per-camera model enum value (int; cast to CameraModelType internally).
    // Mixed pinhole + fisheye datasets just produce extra index groups.
    std::vector<int32_t>      camera_models,
    std::vector<int32_t>      camera_distortions,
    std::vector<std::string>  image_filenames,
    std::vector<std::string>  mask_filenames,
    std::vector<std::string>  depth_filenames,
    std::vector<std::string>  normal_filenames,
    std::vector<int32_t>      widths,
    std::vector<int32_t>      heights,
    // Per-input split factor + exclusive-prefix-sum offset into the
    // POST-split camera arrays below. Pass empty vectors to skip the warp
    // path entirely (K defaults to 1 per camera).
    std::vector<int32_t>      K_per_camera,
    std::vector<int32_t>      post_offsets,
    // POST-split camera params (length sum(K_per_camera) along the first dim).
    std::vector<float>        viewmats,
    std::vector<float>        intrins,
    std::vector<float>        dist_coeffs,
    // POST-split face size and frame (PostSplitCameras::post_widths /
    // post_heights / face_axes); empty when the warp path is off.
    std::vector<int32_t>      post_widths,
    std::vector<int32_t>      post_heights,
    std::vector<float>        face_axes,
    // Per-INPUT intrins / dist_coeffs (length N). Required for the wide
    // warp kernel (fisheye / equisolid); pass empty when no fisheye-warp
    // camera is in the dataset.
    std::vector<float>        input_intrins,
    std::vector<float>        input_dist_coeffs,
    std::vector<int32_t>      redistort_models,
    std::vector<float>        redistort_params,
    std::vector<int32_t>      train_indices,
    std::vector<int32_t>      val_indices);

std::map<std::string, float> engine_train_step_managed(
    int step, int max_steps,
    std::string primitive,
    int sh_degree,
    bool packed,
    const EngineStepConfig& cfg);

// The progressive-resolution divisor of the last managed step (1 = loaded size).
int engine_train_resolution_divisor();
// Seconds managed steps waited for the DataManager since the last call; resets it.
double engine_take_data_wait_seconds();

// Answer the DataDecodeError a managed step threw: true re-runs the decode
// the worker is parked on, false abandons the pipeline. See DataManager.h.
void engine_resolve_data_error(bool retry);
// Training images newly found to keep no pixel of their mask (DataManager::take_empty_masks).
std::vector<int32_t> engine_take_empty_masks();
// When training ends (DataManager::stop_prefetch); the fetches still work.
void engine_stop_train_prefetch();

// Render one eval image by dataset index, using the training decode and warp path.
// The installed GT remains available to the host-copy functions. Returns face count.
int engine_eval_forward(int index, std::string primitive, int sh_degree, bool packed);

// Render one held-out validation pass during training. Both forwards score: the
// base background, no suppression draw, no depth, no stale step flags.
int engine_val_forward(int index, std::string primitive, int sh_degree,
                       bool packed, int pass = 0, int* out_passes = nullptr);
// A manager over the validation views alone that engine_val_forward reads
// instead, `index` then counting its images; null goes back to the training one.
void engine_set_val_data_manager(std::unique_ptr<DataManager> dm);
// Starts decoding the view a later engine_eval_forward / engine_val_forward of
// `index` will fetch, so it decodes while the current one renders and scores.
void engine_prefetch_eval_view(int index);
void engine_prefetch_val_view(int index);

// Same, for ONE image (the GUI's compare view), one pass of its faces as step `cfg`
// renders it: returns its views, `out_passes` the image's count. `apply_calib_warp`
// stages the GT the loss reads. Overwrites a step's GT and camera -- BETWEEN steps.
int engine_preview_forward(int index, std::string primitive, int sh_degree,
                           bool packed, bool apply_color_correction,
                           bool apply_calib_warp, const EngineStepConfig& cfg,
                           int pass = 0, int* out_passes = nullptr);

// --- Debug rendering ---

void engine_debug_forward(
    TorchTensorView override_features_dc,  // [max_N, 3] custom DC color, or null to use original
    int override_sh_degree,                 // -1 to use original
    TorchTensorView out_rgb                 // [C, H, W, 3] output
);

// --- Query internal state ---

void engine_copy_accum_buffer(TorchTensorView dst);
// Per-camera visit stats for deficit view sampling: accumulated after every
// backward once enabled, read back as [num_post] sums and counts.
void engine_set_view_stats(bool enabled);
void engine_read_view_stats(std::vector<float>& cam_sum, std::vector<uint32_t>& cam_cnt);

int64_t engine_get_cur_num_splats();
int64_t engine_get_max_num_splats();
int engine_get_num_sh();   // float3 per features_sh row: SH bands, then lobes
int engine_get_sb_lobes();

// `out_rgb_raw` is the pre-color-space-conversion render (linear / wide-gamut)
// stashed by the color-space forward hook. Null OK; when the engine has no
// color space configured, `out_rgb` already holds the same values so the
// caller can pass null. When the engine has a color space, `out_rgb` is the
// sRGB post-conversion render and `out_rgb_raw` is the working-space version.
// Debug introspection: shape + D->H copy for engine().gt.rgb / gt.alpha and
// fwd.renders.rgb -- what the engine actually sees per step, which is worth
// looking at on the warp path.
std::tuple<int64_t, int64_t, int64_t, int64_t> engine_get_gt_rgb_shape();
std::tuple<int64_t, int64_t, int64_t, int64_t> engine_get_gt_alpha_shape();
std::tuple<int64_t, int64_t, int64_t, int64_t> engine_get_render_rgb_shape();
void engine_copy_gt_rgb_to_host(TorchTensorView out);   // float [B, H, W, 3]
void engine_copy_gt_alpha_to_host(TorchTensorView out); // bool  [B, H, W, 1]
void engine_copy_camera_intrins_to_host(float* out);    // [B, 4]: fx, fy, cx, cy

// The supervision modalities, at whatever resolution the files are -- the
// loss samples them rather than resizing them, so these need not be the
// render's shape. {0,0,0,0} when the DataManager was not asked for them.
std::tuple<int64_t, int64_t, int64_t, int64_t> engine_get_gt_depth_shape();
std::tuple<int64_t, int64_t, int64_t, int64_t> engine_get_gt_normal_shape();
void engine_copy_gt_depth_to_host(TorchTensorView out);  // float [B, H, W, 1]
void engine_copy_gt_normal_to_host(TorchTensorView out); // float [B, H, W, 3]

// The normal the loss derives from the rendered depth, with the same kernel
// and the camera the last forward installed.
void engine_copy_render_depth_normal_to_host(TorchTensorView out); // [B,H,W,3]

// The normal the rasterizer composited: camera frame, alpha-weighted, not
// unit length. `out` is left untouched when the last forward rendered none.
void engine_copy_render_normal_to_host(TorchTensorView out); // [B,H,W,3]
// Whether forward_3dgs's output_normal gives this primitive a normal.
bool engine_primitive_renders_normal(const std::string& primitive);

// Stochastic (sort-free, Monte Carlo) viewer renders, forced on by
// SS_VIEWER_STOCHASTIC=1 (docs/notes/stochastic-splats.md).
bool engine_stochastic_enabled();
// The next forward_3dgs renders one stochastic frame into `channel`'s running
// average, which restarts when `key` (the caller's view and settings) or the
// splats change. Channels are independent: one per pane, say.
void engine_arm_stochastic(int channel, uint64_t key);
// Frames the last forward averaged; 0 when it was not stochastic.
uint32_t engine_stochastic_frames();
// Frames after which a still view has converged (SS_VIEWER_STOCHASTIC_FRAMES),
// and the samples a pixel each frame takes (SS_VIEWER_STOCHASTIC_SPP).
uint32_t engine_stochastic_frame_target();
uint32_t engine_stochastic_spp();
// A pixel's samples split one uniform a splat (SS_VIEWER_STOCHASTIC_STRATIFIED).
bool engine_stochastic_stratified();


void engine_copy_render_to_host(
    TorchTensorView out_rgb,      // [C, H, W, 3] float32, CPU
    TorchTensorView out_depth,    // [C, H, W, 1] float32, CPU
    TorchTensorView out_Ts,       // [C, H, W, 1] float32, CPU
    TorchTensorView out_rgb_raw,  // [C, H, W, 3] float32, CPU, optional
    TorchTensorView out_median    // [C, H, W, 1] float32, CPU, optional
);

void engine_copy_distortion_to_host(
    TorchTensorView out_rgb_dist,   // [C, H, W, 3] float32, CPU, optional
    TorchTensorView out_depth_dist  // [C, H, W, 1] float32, CPU, optional
);

void engine_copy_splats_to_host(
    TorchTensorView means,
    TorchTensorView quats,
    TorchTensorView scales,
    TorchTensorView opacities,
    TorchTensorView features_dc,
    TorchTensorView features_sh
);

// Per-splat gradients from the most recent backward. Same layout as
// engine_copy_splats_to_host; buffers sized to max_num_splats.
void engine_copy_grads_to_host(
    TorchTensorView means,
    TorchTensorView quats,
    TorchTensorView scales,
    TorchTensorView opacities,
    TorchTensorView features_dc,
    TorchTensorView features_sh
);

// --- Viewer ---

// One-shot upload of the POST-split camera table (N_post rows, the
// DataManager's layout) and the thumbnail cache set_training_data fills.
// Idempotent (re-upload resets thumbnails). camera_size: frustum scale, world units.
void engine_viewer_init(
    TorchTensorView camera_models,   // [N_post]   int32
    TorchTensorView intrins,         // [N_post,4] float32
    TorchTensorView dist_coeffs,     // [N_post,8] float32
    TorchTensorView distortions,     // [N_post]   int32 CameraDistortionType
    TorchTensorView camera_to_worlds,// [N_post,3,4] float32 (y/z-flipped form)
    TorchTensorView widths,          // [N_post]   int32
    TorchTensorView heights,         // [N_post]   int32
    float camera_size);

// Update just the visualization-frustum scale without re-running
// engine_viewer_init (which would reset the thumbnail cache). No-op until
// engine_viewer_init has run. Host-only; safe from any thread. The cached
// visualization BVH is rebuilt on the next blit when the size changed.
void engine_viewer_set_camera_size(float camera_size);

// Build + upload the axes/grid overlay (capsule line segments appended to
// the camera-frustum BVH, drawn when engine_blit_view's show_overlay is
// set). Axis-aligned in the ENGINE's own frame -- the frame splats are
// trained and saved in -- so lines mark round coordinates of the exported
// model. radius = scene radius in that frame (grid extent); view_distance =
// initial nav distance for the power-of-10 cell size (<= 0 uses radius).
// Per-render zoom / recenter updates arrive via engine_blit_view's
// grid_dist / grid_target. No-op until engine_viewer_init has run.
void engine_viewer_set_grid(float radius, float view_distance);

// engine_blit_view: fused viewer-render annotation. Caches the BVH on the
// first call that shows cameras or the overlay (rebuilt when camera_size
// or the overlay changes); reads thumbnails out of the
// engine's device-side cache (no thumbnails arg). buffer_key selects which
// channel of the rendered output drives the colormap path:
//   "rgb"          render_rgbs is [H,W,3] float -- passed through.
//   "depth"        render_rgbs is [H,W,1] float -- turbo-colormapped.
//   "alpha"        render_rgbs is [H,W,1] float -- viridis-colormapped.
//   "normal"       [H,W,3] float in [0,1] -- passed through.
//   "depth_normal" [H,W,3] float in [0,1] -- passed through.
// depth + alpha are always [H,W,1] float and provide the occlusion test.
// view_* fields describe the visualization camera; out_rgb is [H,W,3] uint8
// (pre-allocated CUDA buffer).
void engine_blit_view(
    std::string     buffer_key,
    TorchTensorView render_buffer,   // [H,W,1|3] float (channel matches buffer_key)
    TorchTensorView render_depth,    // [H,W,1] float, may be null when buffer_key=="alpha"
    TorchTensorView render_alpha,    // [H,W,1] float
    bool            alpha_is_transmittance,  // render_alpha holds 1 - alpha
    int             view_camera_model,
    std::string     distortion,
    TorchTensorView view_intrins,    // [1,4]   float
    TorchTensorView view_viewmat,    // [4,4]   float
    TorchTensorView view_dist_coeffs,
    bool            show_training_cameras,
    bool            show_overlay,    // axes/grid from engine_viewer_set_grid
    float           grid_dist,       // nav distance (engine frame) for the
                                     // zoom-adaptive grid decade; <= 0 keeps
                                     // the current spacing
    float           grid_target_x,   // nav orbit target (engine frame); the
    float           grid_target_y,   // grid line patch recenters on it so it
    float           grid_target_z,   // stays under the viewer at any zoom
    TorchTensorView out_rgb          // [H,W,3] uint8, pre-allocated CUDA
);

// engine_blit_view of the last forward_3dgs's own rgb, depth and coverage,
// read where they are: no host round trip. False, drawing nothing, when that
// render is not one float32 rgb image (a training step's half images).
bool engine_blit_render(int view_camera_model, std::string distortion,
                        TorchTensorView view_intrins, TorchTensorView view_viewmat,
                        TorchTensorView view_dist_coeffs, bool show_training_cameras,
                        bool show_overlay, float grid_dist, float grid_target_x,
                        float grid_target_y, float grid_target_z,
                        TorchTensorView out_rgb);
// Ray depth (not normalized by coverage) and coverage of the last render at
// one pixel; false outside it or without a depth channel.
bool engine_render_sample(int x, int y, float& depth, float& alpha);

// --- Viewer scenes (docs/notes/compare-view.md) ---
//
// Several splat sets resident at once, one bound at a time; activating one is
// a pointer swap. Viewer-only: a slot has no optimizer or densify state.
constexpr int kMaxEngineScenes = 8;

// sh_value_bits is the slot's SH storage: 32, or 16 / 8 packed
// (docs/notes/sh-quant-layout.md). 0 picks 16, or 8 when the free VRAM
// could not also hold a render of every splat.
void engine_scene_set_data_3dgs(
    int slot,
    int64_t num_splats,
    TorchTensorView means,
    TorchTensorView quats,
    TorchTensorView scales,
    TorchTensorView opacities,
    TorchTensorView features_dc,
    TorchTensorView features_sh,
    int sb_lobes,
    int sh_value_bits = 0
);
// The same upload in pieces, for a model too big to hold on the host whole:
// begin sizes the slot, then runs of rows follow, each starting on a multiple
// of 256 splats. The slot activates once every row has arrived.
void engine_scene_begin_3dgs(int slot, int64_t num_splats, int num_sh, int sb_lobes,
                             int sh_value_bits = 0);
void engine_scene_upload_3dgs(int slot, int64_t first, TorchTensorView means,
                              TorchTensorView quats, TorchTensorView scales,
                              TorchTensorView opacities, TorchTensorView features_dc,
                              TorchTensorView features_sh);

// The model's own colour space, applied by engine_scene_activate. Two models
// trained in different spaces are converted each its own way, which is the
// whole point of carrying it here rather than in the engine's one slot.
void engine_scene_set_color_space(int slot, bool enabled, int transfer,
                                  bool is_linear,
                                  std::vector<float> color_matrix);

void engine_scene_set_background_sh(int slot, int sh_degree,
                                   TorchTensorView coeffs, int transfer = 0,
                                   bool is_linear = false);
// `params` is [7 * cells] floats (core/SphericalVoronoi.h); null clears it.
void engine_scene_set_background_sv(int slot, int cells, int version, TorchTensorView params,
                                   int transfer = 0, bool is_linear = false);
// An equirectangular picture a viewer can show in the slot's sky
// (engine_scene_bind_fill): RGBA8 display sRGB, row 0 the zenith, named by a
// non-zero `key`. Null frees it.
void engine_scene_set_background_image(int slot, const uint32_t* rgba, int w, int h,
                                       uint64_t key);
// The key of the picture the slot holds, 0 for none.
uint64_t engine_scene_background_image_key(int slot);
// After engine_scene_activate, for this render only: 1 `rgb` (display sRGB),
// 2 the slot's picture with `rot` (row-major) into its frame, 3 nothing.
// Else the slot's own sky.
void engine_scene_bind_fill(int slot, int mode, const float rgb[3], const float rot[9]);

// Overwrite one attribute array of a loaded slot in place, at the shape
// engine_scene_set_data_3dgs uploaded it with. `field` names one of means /
// quats / scales / opacities / features_dc / features_sh.
void engine_scene_update(int slot, const std::string& field,
                         TorchTensorView data);

// Bind `slot` to the world buffers. Throws when the slot holds nothing.
void engine_scene_activate(int slot);
bool engine_scene_loaded(int slot);
void engine_scene_free(int slot);
// Drop every slot without freeing (engine_reset has already freed the pool).
void engine_scenes_forget();

// Pool VRAM breakdown: [(key, used_bytes, cap_bytes), ...]
std::vector<std::tuple<std::string, size_t, size_t>> engine_get_pool_breakdown();
// Same, with an authoritative category tag: [(key, category, used, cap), ...]
std::vector<std::tuple<std::string, std::string, size_t, size_t>>
engine_get_pool_breakdown_categorized();
size_t engine_get_scratch_bytes();
// The most visible and splat-tile pairs one forward has made since the reset,
// and the splat-tile pairs of the last one; of training steps' forwards alone
// when `training`.
void engine_get_isect_peaks(int64_t& pairs, int64_t& isects, int64_t& last_isects,
                            bool training = false);
// The training peak at the finest binning tile the search may still try from
// here (one size down, or two), or 0 when it cannot go finer: a forced size,
// the floor, a size that keeps losing, too little free device memory.
int64_t engine_bin_finer_isects();
// A timed pass of the PCA regularizer whose device time is now known: the
// seconds one pass over `splats` takes -- a probe's per-splat slope times
// them, before the start step. False when there is none to report.
bool engine_pca_reg_take_timing(double& seconds, int64_t& splats, bool& probed);

// GPU seconds the next step spends in its splat stages (forward, raster and
// projection backward, optimizer, densify) for the trainer's ETA model. Arm
// before the step, read after; < 0 if not armed or the device has no timer.
void engine_step_timing_arm();
double engine_step_timing_read();
// Every kernel, fill and copy from arm to read, classified by StepTiming.h;
// false when the backend timed nothing (CUDA, or no device timestamps).
void engine_dispatch_timing_arm();
bool engine_dispatch_timing_read(StepCells& out);

// Formatted per-category pool report (SS_PROFILE). Reads the pool's
// high-water capacities, so it is a peak, not an instantaneous figure.
std::string engine_vram_report();
// Hand that report to the profiler, which prints it at process exit -- by
// which time the pool this reads is already destroyed. No-op unless
// SS_PROFILE is set.
void engine_profile_capture_vram();

// How a save names and orients its files.
struct CheckpointExport {
    int background_height = 512;   // pixels; background.webp is twice as wide
    std::string basename;          // empty: the legacy splat.ply/state.tar names
    bool y_up = false;             // PLY in SuperSplat's Y-up convention
    bool background_y_up = false;  // background.webp upright as SuperSplat shows the Y-up PLY
    std::string region_camera_hash;
    bool refinement_score = false;
};

// Writes basename.ply/.tar and, for skybox backgrounds, background.webp.
// full_dump includes optimizer state for resume; otherwise saves appearance only.
void engine_save_checkpoint(std::string output_dir, bool full_dump, int step,
                            const CheckpointExport& files = {});

struct CheckpointSubmission {
    std::future<void> pending;
    const char* reason;
};

// Captures under engine_mutex. An invalid future means the caller must save synchronously.
CheckpointSubmission engine_try_save_checkpoint_async(
    std::mutex& engine_mutex, double projected_device_peak,
    const std::string& output_dir, bool full_dump, int step, const CheckpointExport& files);

// Requires seeded world buffers and initialized appearance channels; returns the saved step.
int engine_load_checkpoint(std::string input_dir, bool restore_projective_depth = true);

// The model a non-full checkpoint holds (the PLY's splats and the appearance
// state), copied off the device without the optimizer, to put back later.
struct EngineModelSnapshot {
    int step = -1;               // -1: nothing captured
    int64_t splats = 0;
    bool refinement_score = false;
    bool score_was_transformed = false;
    std::vector<size_t> ranges;  // bytes per copied buffer, to check the layout on restore
    std::unique_ptr<char[]> host;
    size_t host_bytes = 0;       // capacity of `host`, reused across captures
    std::string file;            // when spilled: the copy is here instead
};

// Under engine_mutex. In host memory when its headroom allows (as the async
// checkpoint snapshot judges it), else streamed to `spill_path`.
void engine_capture_model(EngineModelSnapshot& snap, int step, const std::string& spill_path,
                          double projected_device_peak, bool refinement_score = false);
// Under engine_mutex. Throws when the buffers no longer match what was captured.
void engine_restore_model(const EngineModelSnapshot& snap);
