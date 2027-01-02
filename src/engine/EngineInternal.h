#pragma once

// EngineInternal -- declarations for engine-private helpers that cross file
// boundaries within the Engine.cpp split, plus extern declarations for raw
// device functions defined in other translation units (ImageConvert.cu,
// BilagridFusedAdam.cu, PpispInit.cu, BilagridInit.cu).
//
// Anything declared here is intentionally not part of the public Engine.h API.

#include "core/PixelFormat.h"
#include "core/Tensor.h"
#include "kernels/loss/PerPixelLoss.cuh"   // LossIndex / LossValues / PerPixelGrads
#include "kernels/pixelwise/PixelWise.cuh"      // PPISPRegLossIndex
#include "kernels/raster/RasterizationStochastic.cuh"

#include <array>
#include <cstdint>
#include <cstddef>
#include <functional>
#include <map>
#include <string>


struct DensifyConfig;
struct OptimConfig;
struct PcaRegConfig;

// The local-PCA regularizer's gradient, between the backward and the optim
// step that consumes it; its loss terms go into `loss_dict` (EnginePcaReg.cpp).
void engine_pca_reg_step(int step, const PcaRegConfig& cfg,
                         std::map<std::string, float>& loss_dict);

// Readies DeadCriterion::MaxWeight's buffer for `step`'s raster backward:
// set to opacity on first use, freed once nothing can relocate. Idempotent
// within a step (EngineDensify.cpp).
void engine_max_weight_begin_step(int step, int max_steps, const DensifyConfig& cfg);

// Score buffer selected for both the viewport and checkpoint PLY.
const DeviceVector<float2>& engine_refinement_score();

// Tests only: runs on each background checkpoint writer before it opens a file.
// A save submitted while one is set keeps that gate; pass {} to clear.
void engine_set_checkpoint_writer_gate(std::function<void()> gate);

// Hands the current image size's binning to the search (engine_bin_tile_observe);
// a training step calls it before its forward, so the search starts coarse.
void engine_bin_tile_claim();

// Encodes fp32 colour rows [count, K, 3] as splats [first, first + count) of
// a packed SH store sized for N, AoS or FPBO (docs/notes/sh-quant-layout.md).
// A run starts on a 256-splat boundary and ends on one or at N; count < 0 = to N.
void encode_sh_rows(QuantizedTensor<8, 256>& q, const float* rows, int64_t N, int K,
                    bool fpbo, int64_t first = 0, int64_t count = -1);
void encode_sh_rows(QuantizedTensor<16, 256>& q, const float* rows, int64_t N, int K,
                    bool fpbo, int64_t first = 0, int64_t count = -1);

// Moves the SH and its Adam state to the layout of the separate backward, in
// place on the device. Before the first forward of a step that has FPBO off.
void engine_leave_fused_path();

// Replace host views with device views for one photo's consecutive face passes.
void stage_warped_training_photo(BufferView<4>& rgb, BufferView<4>& mask,
                                 BufferView<4>& depth, BufferView<4>& normal);

// --- Raw-pointer image conversion helpers (ImageConvert.cu). ---
void uint8_image_to_float_raw (const uint8_t*  d_in, float* d_out,
                               int B, int H, int W, int C);
void uint16_image_to_float_raw(const uint16_t* d_in, float* d_out,
                               int B, int H, int W, int C);
void uint8_normal_to_float_raw(const uint8_t*  d_in, float* d_out,
                               int B, int H, int W, int C);
void uint16_depth_to_float_raw(const uint16_t* d_in, float* d_out,
                               int B, int H, int W, int C);

// --- Fused bilagrid (image-grad + TV + Adam) kernel (BilagridFusedAdam.cu). ---
// quant_bits: 4 or 8 -- selects QuantizedAdamState<BITS, 256> codec when
// quantize=true. Ignored when quantize=false.
void fused_bilagrid_tv_adam(
    float*    grids,                    // null when value_quantize
    uint16_t* grids_q16,                // when value_quantize
    float2*   value_bounds,             // when value_quantize
    float*    g1_f,    float*  g2_f,
    uint8_t*  packed,                   // AoS packed (u, sqrt_g2) when quantize
    float4*   quant_bounds,
    const float* image_grad,
    const int*   cam_indices,
    int N_grids, int C_batch, int C,
    int L, int H, int W,
    float lr,
    float tv_weight,
    float grad_scale,                   // on the image gradient only
    int32_t adam_step,
    bool quantize,
    int  quant_bits,
    bool value_quantize,
    backend::Stream stream
);

// --- One-shot encode of an fp32 bilagrid grid into 16-bit packed + bounds
// (BilagridFusedAdam.cu). Called once after init when value-quant is on;
// after this the fp32 buffer can be freed.
void bilagrid_encode_q16_launch(
    const float* grids,
    uint16_t* grids_q16,
    float2* value_bounds,
    int64_t total_cells,
    backend::Stream stream
);

// --- Color-shift regularizer for bilagrid + PPISP (ColorShiftReg.cu). ---
// Injects design (1) gradient on the POST-transforms v_render_rgb buffer and
// updates an on-device per-channel EMA of mean(sign(post - pre)). `pre` is
// the splat-side rendered RGB (input to whichever of bilagrid / PPISP runs
// first); `post` is the final post-both-transforms image. All on `stream`;
// no D->H readbacks.
void color_shift_reg_step(
    float* v_render_rgb,
    const float* post_rgb,
    const float* pre_rgb,
    float* shift_reg_ema,           // [3] device
    float* shift_reg_batch_sum,     // [3] device scratch
    int N_pixels,                   // B * H * W
    float weight,
    float beta,
    int64_t step,                   // # of EMA updates done BEFORE this call
    backend::Stream stream
);

// --- Fused bilagrid (image-grad + TV + AdaGrad) kernel (BilagridFusedAdam.cu). ---
// Same gradient pipeline as fused_bilagrid_tv_adam, but applies an AdaGrad
// update with lr_decay=0, weight_decay=0, initial_accumulator_value=0,
// eps=1e-15. The accumulator is float (one per cell) or, when quantize=true,
// log-encoded uint8 via QuantizedTensorLog<BITS, 256> with BITS selected by
// `quant_bits` (4 or 8). 4-bit serializes the byte-shared write between
// odd/even thread partners with a __syncthreads inside the kernel.
void fused_bilagrid_tv_adagrad(
    float*    grids,                    // null when value_quantize
    uint16_t* grids_q16,                // when value_quantize
    float2*   value_bounds,             // when value_quantize
    float*    accum_f,                  // when !quantize
    uint8_t*  packed,                   // when quantize (log-encoded |accum|)
    float2*   quant_bounds,             // when quantize, [n_blocks]
    const float* image_grad,
    const int*   cam_indices,
    int N_grids, int C_batch, int C,
    int L, int H, int W,
    float lr,
    float tv_weight,
    float grad_scale,
    bool quantize,
    int  quant_bits,
    bool value_quantize,
    backend::Stream stream
);

// --- Bilagrid affine identity init (BilagridInit.cu). ---
void bilagrid_affine_identity_init(
    float* grids, int N, int L, int H, int W, backend::Stream stream);

// --- PPISP "original" default initializer (PpispInit.cu). ---
void ppisp_original_default_init(
    float* params, int N, backend::Stream stream);

// --- PPISP elementwise grad accumulation (PpispInit.cu): ---
// dst = dst * dst_scale + src; a null src only scales.
void ppisp_add_into_grad(
    const float* src, float* dst, float dst_scale, size_t n,
    backend::Stream stream);

// --- Scatter per-image scalars into a per-camera table (BilagridInit.cu). ---
void bilagrid_scatter_floats(
    const float* src, const int* indices, int n,
    float* dst, backend::Stream stream);


// --- Cross-section helpers within the Engine split. ---

// Stash cam_indices for the current step (used by both bilagrid and PPISP).
void _set_cur_cam_indices(BufferView<1> cams);

// Viewer thumbnail capture (no-op until engine_viewer_init() is called or
// once all post-cameras have been seen). Called from the fused train step
// right after _set_cur_cam_indices and after set_training_data{,_warped}
// has populated engine().gt.rgb; downsamples each post-camera slot's GT
// into the device-side thumbnail cache and marks the host seen-mask bit.
void engine_viewer_capture_thumbnails(BufferView<1> cam_indices_tv);

// Bilagrid: backward hook + state setup + TV readout. The hook overwrites
// v_render_rgb (post->pre bilagrid) when RGB bilagrid is enabled, and
// accumulates per-type sparse image grads.
void _engine_bilagrid_backward_hook(
    const DeviceTensor3D<float3>& v_render_rgb,
    const DeviceTensor3D<float>& v_ref_depth,
    const DeviceTensor3D<float3>& v_ref_normal);
void _ensure_bilagrid_optim_state();
// Split-batch steps: `total` cameras over the step's passes (0 ends it), then
// each pass's first row, after its set_camera_params. See BilagridStepRows.
void _engine_bilagrid_step_rows(int64_t total);
void _engine_bilagrid_pass_rows(int64_t row, BufferView<1> cam_indices);
void _engine_bilagrid_tv_into(float* tv_buf3_device);

// How many pyramid levels the per-pixel loss will actually use at this render
// resolution. The randomized backgrounds size their cells off the same count,
// so the two must not drift.
int engine_resolve_num_loss_scales(int num_loss_scales,
                                   int loss_scale_min_pixels,
                                   int64_t H, int64_t W);

// The armed stochastic frame of forward_3dgs: its channel's running sum, and
// whether the sum carries on (engine/EngineStochastic.cpp).
StochasticFrame _engine_stochastic_frame(const std::string& primitive, int sh_degree,
                                         bool output_normal, bool depth_sorted);
// Whether its tile lists are depth-sorted, which lets a walk end early
// (SS_VIEWER_STOCHASTIC_SORTED).
bool _engine_stochastic_depth_sorted();

// Background blend: forward runs inside forward_3dgs, out of place, so viewer
// renders blend too. The backward hook adds v_T, rewrites v_render_rgb, and
// folds in overexposure_reg -- which needs the blend composite.
void _engine_background_forward();
void _engine_background_backward_hook(
    const DeviceTensor3D<float3>& v_render_rgb,
    const DeviceTensor3D<float>& v_render_Ts,
    float overexposure_reg_weight);

// The background's share of the appearance chain. Its skybox image dies at
// the loss, so a backward renders it again (_engine_background_bwd_image),
// then takes its gradient from the v_render_rgb chain `p`'s backward left.
void _engine_background_chain_params(AppearanceChainParams& p);
const float* _engine_background_bwd_image();
void _engine_background_skybox_backward(const AppearanceChainParams& p,
                                        const float* v_render_rgb);
void _ensure_bg_skybox_optim_state();

// Background blend, PPISP and the display encode in one kernel each way, from
// forward_3dgs; engine().appearance says whether this step's forward took it.
// The forward returns false when the per-stage kernels are to run instead.
bool _engine_appearance_forward(AppearancePpisp ppisp);
void _engine_appearance_backward(const DeviceTensor3D<float3>& v_render_rgb,
                                 const DeviceTensor3D<float>& v_render_Ts,
                                 float overexposure_reg_weight);
// The chain's output again, in the ImageBwd phase, for a step whose forward
// kept it only transiently (AppearanceState::transient_post).
DeviceTensor3D<float3> _engine_appearance_replay();

// What a training step's forward renders (the channels its loss reads), in which
// formats and fused stages -- armed after the GT is installed. A preview arms the
// same, filling the buffers the step sized rather than float32 twins of them.
struct EngineStepConfig;
struct DecodedBatch;
void engine_planar_setup(const DecodedBatch& batch, const DecodedBatch* neighbor,
                         const EngineStepConfig& cfg, const std::string& primitive, bool packed);
void engine_planar_loss(const EngineStepConfig& cfg);
void engine_planar_report(std::map<std::string, float>& losses);
enum class DistortionType;
struct StepRender {
    bool normal = false;
    DistortionType dist_type{};
};
StepRender _engine_arm_step_forward(const EngineStepConfig& cfg,
                                    const std::string& primitive,
                                    bool image_stages);
// PPISP and the colour grids the forward left to run, in the step's order.
void _engine_step_image_stages(BufferView<1> cam_indices);

// An image buffer of `fmt` for [C, H, W] pixels, typed as the float3 tensor the
// engine passes renders around as; fwd.rgb_fmt says how renders.rgb is stored.
DeviceTensor3D<float3> _engine_image(PoolSlot slot, int64_t C, int64_t H,
                                     int64_t W, PixelFormat fmt);
BufferView<4> _engine_image_view(const DeviceTensor3D<float3>& t, PixelFormat fmt);

// Color space, from forward_3dgs after the background blend: the forward
// encodes the render for display, the backward turns v_render_rgb back into
// working-space gradient before raster bwd. No-op when none is configured.
void _engine_color_space_forward();
void _engine_color_space_backward_hook(const DeviceTensor3D<float3>& v_render_rgb);
// Apply image-side conversion in-place on engine().gt.rgb. Called from
// set_training_data after the H->D upload.
void _engine_color_space_apply_to_gt();

// PPISP: backward hook + state setup + regularization-loss compute.
void _engine_ppisp_backward_hook(const DeviceTensor3D<float3>& v_render_rgb);
// PPISP forward on whatever cam indices are already installed.
void _engine_ppisp_forward_current();
void _ensure_ppisp_optim_state();

// Calibration warp: fit and swap gt.rgb for the warped copy before the loss,
// the loss-gradient update after it, and the swap undone after the backward.
// tiles_skipped: the forward left out tiles the unwarped mask excludes.
void _engine_calib_warp_before_loss(int step, bool tiles_skipped);
void _engine_calib_warp_after_loss(const DeviceTensor3D<float3>& v_render_rgb);
void _engine_calib_warp_restore_gt();
// The compare view's: gt.rgb as the loss reads it, but the unwarped photo, not
// the render, where the warp has no sample.
void _engine_calib_warp_preview();
// eval_align on one device view (gt [1,H,W,3] any format, mask bit 0 or null);
// `out` may alias `est`. Its pyramid and tables, _engine_calib_align_scratch
// bytes, come from the open Loss phase.
void _engine_calib_align_device(const DeviceTensor3D<float3>& est, const BufferView<4>& gt,
                                const DeviceTensor3D<float3>& src,
                                const DeviceTensor3D<uint8_t>& mask,
                                const DeviceVector<float4>& intr,
                                const DeviceTensor3D<float3>& out);
size_t _engine_calib_align_scratch(int64_t H, int64_t W);

// Force-allocate splat optimizer state to a given quant layout (checkpoint
// loader; no training step). Defined in EngineOptim.cpp.
void engine_ensure_optim_state(int sh_optim_bits, int sh_value_bits,
                               int non_sh_optim_bits,
                               bool use_per_splat_bias_correction);
// Returns a pool-backed [PPISPRegLossIndex::length] device buffer.
float* _engine_ppisp_reg_loss_into(
    const std::array<float, (int)PPISPRegLossIndex::length>& loss_weights,
    bool compute_grad);

// Brackets one of a step's splat stages while engine_step_timing_arm() is in
// force. Defined in EngineStepTiming.cpp.
struct SplatStageTimer {
    SplatStageTimer();
    ~SplatStageTimer();
    SplatStageTimer(const SplatStageTimer&) = delete;
    SplatStageTimer& operator=(const SplatStageTimer&) = delete;
    int _pair = -1;
};

void engine_prepare_projective_depth(const OptimConfig& cfg);
void engine_observe_projective_depth();
void engine_clear_projective_depth();
