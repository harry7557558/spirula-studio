#pragma once
#include "backend/api/Instant.h"

// EngineState -- all persistent device-resident state shared across the
// engine_* entrypoints. State is a singleton struct accessed via `engine()`.
// Sub-structs group related fields (world, camera, fwd, gt, grad, optim,
// bilagrid_rgb/depth/normal, ppisp). The singleton lives in EngineState.cpp.

#include "core/ColorBasis.h"
#include "core/PixelFormat.h"
#include "core/Tensor.h"

#include "kernels/background/BackgroundSphericalHarmonics.cuh"
#include "kernels/densify/Densify.cuh"
#include "kernels/optim/FusedProjectionBwdOptim.cuh"
#include "kernels/loss/FusedSSIM.cuh"
#include "kernels/tile/IntersectTile.cuh"
#include "kernels/optim/Optimizer.cuh"
#include "kernels/loss/PerPixelLoss.cuh"
#include "kernels/pixelwise/PixelWise.cuh"
#include "primitives/Primitive.cuh"
#include "engine/EngineConfig.h"

// Explicit primitive -> rendered channel set. The only place the engine encodes
// what each primitive renders; update here when adding a primitive. 3DGUT
// renders a normal only when asked; 2DGS always does.
inline RenderOutputType engine_primitive_pixel_type(const std::string& primitive,
                                                    bool want_normal = false) {
    if (primitive == "3dgs" || primitive == "mip")
        return RenderOutputType::RGB_D;
    if (primitive == "3dgut")
        return want_normal ? RenderOutputType::RGB_DN : RenderOutputType::RGB_D;
    if (primitive == "2dgs")
        return RenderOutputType::RGB_DN;
    throw std::runtime_error("engine_primitive_pixel_type: unknown primitive: " + primitive);
}

// The loss terms that read the rendered normal (the per-pixel loss in
// shaders/per_pixel_losses.slang).
inline bool engine_loss_reads_render_normal(
    const std::array<float, (int)LossWeightIndex::length>& w, bool has_gt_normal) {
    return w[(int)LossWeightIndex::NormalReg] != 0.0f ||
           w[(int)LossWeightIndex::NormalDistReg] != 0.0f ||
           w[(int)LossWeightIndex::MedianRenderNormalReg] != 0.0f ||
           (has_gt_normal && w[(int)LossWeightIndex::NormalSup] != 0.0f);
}

// 3DGUT and 2DGS rasterize per-pixel rays, write world-geometry gradients from
// the rasterizer, and share 3DGUT's projection backward and fused optimizer.
inline bool engine_primitive_eval3d(const std::string& primitive) {
    return primitive == "3dgut" || primitive == "2dgs";
}

// Pick the distortion channel set from the per-channel weights, restricted to
// the channels the primitive actually renders. Depth is always included when
// any distortion is active (it is the base 2DGS term, and the DistortionType
// enum has no rgb-/normal-only forms). A nonzero normal weight on a primitive
// that doesn't render normal is ignored.
inline DistortionType engine_distortion_type(
    RenderOutputType pt, float rgb_w, float depth_w, float normal_w
) {
    const bool want_rgb    = rgb_w != 0.0f;  // rgb is always rendered
    const bool want_depth  = depth_w != 0.0f && RenderOutput::has_depth(pt);
    const bool want_normal = normal_w != 0.0f && RenderOutput::has_normal(pt);
    if (!(want_rgb || want_depth || want_normal))
        return DistortionType::None;
    if (want_rgb && want_normal) return DistortionType::RGB_DN;
    if (want_normal)             return DistortionType::DN;
    if (want_rgb)                return DistortionType::RGB_D;
    return DistortionType::D;
}
#include "kernels/pixelwise/PixelWise.cuh"
#include "kernels/projection/ProjectionBwd.cuh"
#include "kernels/projection/ProjectionFwd.cuh"
#include "kernels/projection/ProjectionPackedFwd.cuh"
#include "kernels/raster/RasterizationBwd.cuh"
#include "kernels/raster/RasterizationEval3DBwd.cuh"
#include "kernels/raster/RasterizationEval3DFwd.cuh"
#include "kernels/raster/RasterizationFwd.cuh"
#include "kernels/tile/SplatTileIntersector.cuh"
#include "kernels/visualize/Visualizer.cuh"

#include <array>
#include <cstdint>
#include <memory>
#include <map>
#include <string>
#include <vector>


// Forward declaration so EngineState can hold a unique_ptr<DataManager>
// without dragging the (thread- / queue- / stb_image-heavy) DataManager.h
// into the dozens of TUs that include EngineState.h.
class DataManager;


// World splat parameters (allocated once at init; persistent on device).
//
// SH value quantization:
//   sh_value_bits == 32 -> canonical storage is `features_sh` (fp32 float3).
//   sh_value_bits in {8, 16} -> canonical storage is the packed buffer inside
//   `features_sh_quant`. Every consumer kernel decodes per-cell via the
//   QuantizedTensor<BITS, 256> codec; every writer (optim step, densify copy)
//   encodes + recomputes per-block bounds. `features_sh` is left empty in
//   that case so the device-side allocation tracks the canonical buffer.
struct WorldSplats {
    bool initialized = false;
    DeviceVector<float3>   means;
    DeviceVector<float4>   quats;
    DeviceVector<float3>   scales;
    DeviceVector<float>    opacities;
    DeviceVector<float3>   features_dc;
    DeviceTensor2D<float3> features_sh;   // [max_N, num_sh] when sh_value_bits == 32

    // Packed value quantization (sh_value_bits in {8, 16}). Two layouts mirror
    // the optim-state quant pattern (see SplatOptim::sh_quant_state*):
    //
    //   features_sh_quant{8,16}      -- per-CELL-block layout (block_size=256
    //     cells per bound). Used by the non-FPBO Adam path (fused_adam_step)
    //     and by forward/backward kernels via Primitive3DGS::project*.
    //
    //   features_sh_quant{8,16}_fpbo -- per-SPLAT-block layout (1 bound per 256
    //     splats covering all 3*K cells per splat). Used by FPBO's inline
    //     SH read+write: one FPBO block = 256 threads = 256 splats, so a single
    //     bound per block keeps the writeback reduction one-shot.
    //
    // Only one of (cell-block, fpbo) is allocated per training run, selected
    // by cfg.use_fused_proj_bwd_optim at _ensure_optim_state(). The unused
    // half stays as a default-constructed (empty) tensor.
    QuantizedTensor<8,  256> features_sh_quant8;
    QuantizedTensor<16, 256> features_sh_quant16;
    QuantizedTensor<8,  256> features_sh_quant8_fpbo;
    QuantizedTensor<16, 256> features_sh_quant16_fpbo;
    int  sh_value_bits = 32;
    bool sh_value_quantize_enabled() const { return sh_value_bits != 32; }
    // features_sh was uploaded with values the codec must take over (lobes,
    // an --init-ply's bands) rather than the zeros its init assumes.
    bool features_sh_seeded = false;
};

// Camera table (re-copied each frame into pool).
struct CameraTable {
    int32_t num    = 0;
    int32_t width  = 0;
    int32_t height = 0;
    CameraModelType model = (CameraModelType)-1;
    CameraDistortionType distortion = CameraDistortionType::None;
    std::string model_str;
    std::string distortion_str = "NONE";
    DeviceTensor2D<float4> viewmats;      // [C, 4]
    DeviceVector<float4>   intrins;       // [C]
    DeviceTensor2D<float>  dist_coeffs;   // [C, 8]
};

// Forward-pass intermediates retained for backward.
struct ForwardCache {
    DeviceVector<int32_t>             camera_ids;
    DeviceVector<int32_t>             gaussian_ids;
    DeviceTensor2D<uint2>             aabb;         // [nnz,1] or [C,N]; core/AabbQuant.cuh
    std::vector<DeviceTensorFloat2D>  splats_w;
    std::vector<DeviceTensorFloat2D>  splats_s;
    DeviceTensor3D<int32_t>           tile_offsets;
    DeviceVector<int32_t>             flatten_ids;
    // Binning granularity the forward chose (core/Common.cuh). The backward
    // must bin the same way, so it reads this rather than assuming a default.
    int                               macro_log2 = kMacroLog2Default;
    // [C, tile_h, tile_w] of 0/1: tiles no pixel of the loss reads are left
    // out of the intersections, so the raster gets an empty range for them.
    // Empty unless a training step asked for it (engine_set_tile_skip_mask).
    DeviceVector<int32_t>             tile_active;
    DeviceTensor3D<float>             render_Ts;
    DeviceTensor3D<float>             render_median; // [C,H,W] median depth, empty if not requested
    DeviceTensor3D<int32_t>           last_ids;
    RenderOutput::TensorTuple         renders;
    // The rasterizer's own colour; renders.rgb is what the appearance stages
    // made of it, and the raster backward needs the former.
    DeviceTensor3D<float3>            raw_rgb;
    spirula::InstantFrame             instant_frame{};
    DeviceTensor3D<float3>            geometry_rgb;
    // A float16 copy of it, made by the appearance chain of a forward that
    // stores its images compact; the backward then reads only this one.
    DeviceTensor3D<float3>            raw_rgb16;
    // Armed by a training step none of whose terms reads the rendered depth,
    // and cleared by the forward it applies to.
    bool                              skip_depth_pending = false;
    // LossConfig::raster_kernel_cut of the training step in flight, for its forward and
    // backward; 0 outside one, so every other render is the full gaussian.
    float                             kernel_cut = 0.0f;
    // ProjEllipseView::wrap_x of the last forward, which its backward wraps by too.
    float                             wrap_x = 0.0f;
    // Armed like the above by a step that fits the learned densification
    // score; the forward then renders render_score (else leaves it empty).
    bool                              score_pending = false;
    DeviceTensor3D<float>             render_score;  // [C,H,W]
    // What the stages after the rasterizer write (armed like the above, by a
    // training step that stores its images compact), and how renders.rgb is
    // stored now; its shape holds whatever the format.
    PixelFormat                       image_fmt_pending = PixelFormat::F32;
    PixelFormat                       image_fmt = PixelFormat::F32;
    PixelFormat                       rgb_fmt = PixelFormat::F32;
    RenderOutput::TensorTuple         distortions;  // [C,H,W,...] D=W*S-C^2, only the dist_type channels allocated
    DistortionType                    dist_type = DistortionType::None;  // which distortion channels the forward emitted
    // [max_num_splats] per-splat score from raster bwd; lives in the RasterBwd
    // alias arena, cleared at step start, on forward, and after densify.
    DeviceVector<float>               accum_weight;
    // What produced accum_weight, so densify folds and finalizes it the same
    // way regardless of which train-step path filled it.
    DensifyAccumMode                  accum_mode = DensifyAccumMode::None;
    // [max_num_splats] per-splat ||dL/dmean_world|| * max post-exp world
    // scale, written by the splat optim step (both FPBO and non-FPBO paths)
    // when OptimConfig::write_densify_world_grad_score is set. Consumed by
    // engine_densify_step as the blend partner of accum_weight
    // (DensifyConfig::score_blend_world_grad). Empty when disabled.
    DeviceVector<float>               world_grad_score;
    // Screen-space gradient handed from rasterize_*_bwd. The default path
    // consumes this immediately inside projection_*_backward; the fused
    // projection-bwd+optim path stashes it here for the optim step.
    std::vector<DeviceTensorFloat2D>  v_splats_s;
};

// Training ground truth (re-copied each batch).
struct GTData {
    // [B, H, W, 3] in the form it was decoded in when that needs no colour
    // conversion, else float32 (core/PixelFormat.h); never widened in place.
    BufferView<4>           rgb;
    DeviceTensor3D<float>   depth;
    DeviceTensor3D<float3>  normal;
    DeviceTensor3D<uint8_t> alpha;
    bool has_gt   = false;
    bool has_mask = false;
};

// Per-splat gradients. `quantize_grad` (non-FPBO, quantization_level != 0) stores
// them 16-bit (SH 8-bit) with one bound per 256 splats; 3dgut and `fp32_geometry`
// keep means/quats/scales fp32. ProjectionBwdQuantGrad re-encodes each sub-batch.
struct SplatGrad {
    DeviceVector<float3>   means;
    DeviceVector<float4>   quats;
    DeviceVector<float3>   scales;
    DeviceVector<float>    opacities;
    DeviceVector<float3>   features_dc;
    DeviceTensor2D<float3> features_sh;

    // Block-wise quantized accumulators (populated only when quantize_grad).
    bool quantize_grad = false;
    bool fp32_geometry = false;
    QuantizedTensor<16, 256> means_q;         // 3 cells/splat
    QuantizedTensor<16, 256> quats_q;         // 4 cells/splat
    QuantizedTensor<16, 256> scales_q;        // 3 cells/splat
    QuantizedTensor<16, 256> opacities_q;     // 1 cell/splat
    QuantizedTensor<16, 256> features_dc_q;   // 3 cells/splat
    QuantizedTensor<8,  256> features_sh_q;   // 3*K cells/splat
};

// Adam moment + densify aux state (pool-backed, persistent across steps).
struct SplatOptim {
    ProjectiveDepthOptim observe_projective;
    bool projective_one_center = false;
    int32_t projective_center_id = -1, projective_step_center_id = -1;
    bool projective_step_one_center = false, projective_step_photometric = false;
    bool initialized = false;
    // SH Adam-state quantization bit depth (32 = off, 4 or 8 = packed). When
    // off, g1_features_sh / g2_features_sh hold full fp32 moments. When 4/8,
    // sh_quant_state (or sh_quant_state_fpbo) holds the joint-AoS encoded
    // bytes + per-block bounds. Storage holders are typed `<8, 256>` so the
    // packed buffer is sized pessimistically (8-bit footprint, 2 bytes/cell)
    // regardless of sh_optim_bits; runtime dispatch picks the right codec.
    int  sh_optim_bits = 32;
    // Non-SH Adam-state quantization bit depth (means, quats, scales,
    // opacities, features_dc). 32 = off; 16 = QuantizedAdamState<16, 256>
    // per-attribute. FPBO-only. When 16, the fp32 g1_/g2_ buffers below are
    // empty and the canonical store is the `*_quant_state_fpbo` packed buffer.
    int  non_sh_optim_bits = 32;
    bool use_per_splat_bias_correction = false;

    DeviceVector<float3>   g1_means,         g2_means;
    DeviceVector<float4>   g1_quats,         g2_quats;
    DeviceVector<float3>   g1_scales,        g2_scales;
    DeviceVector<float>    g1_opacities,     g2_opacities;
    DeviceVector<float3>   g1_features_dc,   g2_features_dc;
    DeviceTensor2D<float3> g1_features_sh,   g2_features_sh;       // when sh_optim_bits == 32
    QuantizedAdamState<8, 256> sh_quant_state;                     // when sh_optim_bits in {4, 8}
    // FPBO uses a different per-bound granularity (one float4 per 256 splats,
    // covering all 3*K cells per splat), so the kernel cannot reuse
    // `sh_quant_state`. Allocated only when use_fused_proj_bwd_optim + sh_optim_bits!=32.
    QuantizedAdamState<8, 256> sh_quant_state_fpbo;

    // Non-SH Adam-state quantization (FPBO-only). One quant state per
    // attribute; each holds (cells = N * primitives_per_splat) packed bytes
    // and (bounds = ceil(N / kFpboBlock)) float4 bounds. Allocated only when
    // use_fused_proj_bwd_optim + non_sh_optim_bits != 32.
    QuantizedAdamState<16, 256> means_quant_state_fpbo;            // 3 prim/splat
    QuantizedAdamState<16, 256> quats_quant_state_fpbo;            // 4 prim/splat
    QuantizedAdamState<16, 256> scales_quant_state_fpbo;           // 3 prim/splat
    QuantizedAdamState<16, 256> opacities_quant_state_fpbo;        // 1 prim/splat
    QuantizedAdamState<16, 256> features_dc_quant_state_fpbo;      // 3 prim/splat

    // Convenience flag mirroring `sh_optim_bits != 32`.
    bool sh_quantize_enabled() const { return sh_optim_bits != 32; }
    bool non_sh_quantize_enabled() const { return non_sh_optim_bits != 32; }

    DeviceVector<float>    radii;                  // [max_N]
    DeviceVector<float2>   accum_buffer;           // [max_N]
    DeviceVector<int32_t>  bias_correction_steps;  // [max_N], or empty
    DeviceVector<uint32_t> visit_counters;         // [max_N]; core/SplatVisitState.h
    // accum_buffer with DensifyConfig::final_score_power applied to lane 0.
    // Empty when that power is 1, which is when accum_buffer IS the score.
    DeviceVector<float2>   densify_sample_score;   // [cur_N], or empty
    // Summed log2(radii / max_screen_size) over the steps since the last
    // refine, zeroed with accum_buffer. Empty when the oversize split
    // channel is off.
    DeviceVector<float>    densify_oversize;       // [max_N], or empty
    // What the last refine step found and did, for the step's loss_dict.
    int64_t last_num_dead      = 0;
    int64_t last_num_relocated = 0;

    // Set per-step from cfg.optim.use_fused_proj_bwd_optim before forward/loss
    // so engine_compute_loss_backward knows to skip projection_*_backward and
    // stash v_splats_s for the subsequent fused projection-bwd-and-optim call.
    bool   use_fused_proj_bwd_optim = false;
    // Mirrors use_fused_proj_bwd_optim at the time _ensure_optim_state last
    // ran. Drives reallocation when the fused flag flips between steps (the
    // FPBO SH-quant layout differs from the regular FusedAppearanceOptim.cu layout).
    bool   fused_state_active       = false;

    // ---- sub-batched training state ----
    // When the engine is mid-train-step in sub-batched mode, the per-splat
    // grad buffers must accumulate atomicAdds across sub-batches; only the
    // FIRST sub-batch zeroes them. After all sub-batches finish, the optim
    // step consumes the accumulated grad with grad_scale = 1/B (and zeroes
    // it back as a fused side effect so the next train step starts fresh).
    //
    // Set by engine_train_step's sub-batch dispatcher around the
    // forward+loss_bwd calls; engine_compute_loss_backward reads
    // skip_grad_zero, engine_optim_step reads grad_scale + zero_grad.
    bool   skip_grad_zero = false;     // _alloc_grad_buffers skips zeroing
    float  grad_scale     = 1.0f;      // multiplied into v_* inside optim
    bool   zero_grad_in_optim = false; // optim zeroes v_* after consuming
};

// One bilagrid channel (RGB / depth / normal).
//
// Two mutually exclusive optimizer paths:
//   use_adagrad=false  -> Adam: g1/g2 (float) OR quant_state (uint8 AoS)
//   use_adagrad=true   -> AdaGrad: accum_f (float) OR adagrad_quant (uint8 log)
struct BilagridRGB {
    DeviceTensor5D<float>      grids;
    DeviceTensor5D<float>      image_grad;
    // Adam state
    DeviceTensor5D<float>      g1, g2;
    QuantizedAdamState<8, 256> quant_state;
    // AdaGrad state
    DeviceTensor5D<float>      accum_f;
    QuantizedTensorLog<8, 256> adagrad_quant;
    // Bit depth for optimizer-state quantization: 32 = off, 4 or 8 = packed.
    // Storage holders above are typed `<8, 256>` so allocation is pessimistic;
    // runtime dispatch in the kernel launcher picks the codec template.
    int         optim_bits         = 32;
    // Value (grid-parameter) quantization. 32 = fp32 grids (canonical), 16 =
    // 16-bit linear-quant packed buffer + per-256-cell float2 bounds (the
    // canonical store; `grids` is left empty). Samplers read through
    // BilagridReader which dispatches on the populated buffer.
    int         value_bits         = 32;
    QuantizedTensor<16, 256>   grids_quant;
    bool        use_adagrad        = false;
    bool quantize_optim() const { return optim_bits != 32; }
    bool quantize_value() const { return value_bits != 32; }
    bool        enabled            = false;
    bool        optim_initialized  = false;
    DeviceTensor3D<float3>     fwd_pre;            // pre-bilagrid render
    PixelFormat                fwd_pre_fmt = PixelFormat::F32;
    // fwd_pre is the appearance chain's transient output, gone by the backward.
    bool                       fwd_pre_transient = false;
    std::string type;
    int         C = 0;
};

// The local-PCA regularizer's neighbour caches and this step's gradient
// (engine/EnginePcaReg.cpp). A cache is keyed by what built it; splat_epoch
// moves whenever densify relocates or adds splats, which reorders the rows.
struct PcaRegState {
    DeviceVector<int32_t> perm;    // rank -> splat at the last build
    DeviceVector<int32_t> nbrs;    // [N, k] splat ids by rank, for the cached kNN
    int64_t  cache_n     = 0;
    int      cache_k     = 0;
    int      cache_knn   = -1;
    int      cache_step  = 0;
    uint64_t cache_epoch = 0;
    uint64_t splat_epoch = 0;
    // A pass's device seconds over `timed_splats` (0: none to report), from a
    // probe's slope or a real pass: engine_pca_reg_take_timing.
    double   timed_seconds = 0.0;
    int64_t  timed_splats = 0;
    bool     timed_probe = false;
    bool     probed = false;        // a probe has run, so its pipelines exist
    // Arena slices the fused optim step adds for 3dgs / mip; empty otherwise.
    DeviceVector<float3> v_means;
    DeviceVector<float4> v_quats;
    DeviceVector<float3> v_scales;
    DeviceVector<float> v_opacities;
};

// Color-shift regularizer (design 1): EMA of mean_per_pixel(sign(post-pre))
// per channel, all on device. `steps` counts EMA updates so far (host int);
// the device-side EMA is not bias-corrected itself -- ColorShiftReg.cu applies
// (1 - beta^t) in the inject kernel's coefficient. `cur_weight` / `cur_beta`
// are stashed per step from LossConfig and read by the loss bwd just before
// the bilagrid / PPISP bwd hooks consume v_render_rgb. The state is shared
// across both transforms because the regularizer penalizes their composed
// effect, not either one in isolation.
struct ColorShiftRegState {
    DeviceVector<float> ema;        // [3]
    DeviceVector<float> batch_sum;  // [3] scratch (atomic-accumulated)
    int64_t steps        = 0;
    bool    initialized  = false;
    float   cur_weight   = 0.0f;
    float   cur_beta     = 0.0f;
};
// A step whose batch runs as several passes keeps each pass's grid gradient
// in its own rows of image_grad, for the one optimizer step at the end.
struct BilagridStepRows {
    int total = 0;               // cameras over all the passes; 0 = one pass
    int row = 0;                 // the current pass's first row
    uint32_t sized = 0;          // per grid type: image_grad holds this step's rows
    std::vector<int32_t> cams;   // [total] grid index per row, -1 until its pass
};
struct BilagridDepth {
    DeviceTensor5D<float>      grids;
    DeviceTensor5D<float>      image_grad;
    DeviceTensor5D<float>      g1, g2;
    QuantizedAdamState<8, 256> quant_state;
    DeviceTensor5D<float>      accum_f;
    QuantizedTensorLog<8, 256> adagrad_quant;
    int         optim_bits         = 32;
    int         value_bits         = 32;
    QuantizedTensor<16, 256>   grids_quant;
    bool        use_adagrad        = false;
    bool        enabled            = false;
    bool        optim_initialized  = false;
    DeviceTensor3D<float>      fwd_pre;
    DeviceVector<float>        scalars;            // per-camera median quantile
    bool quantize_optim() const { return optim_bits != 32; }
    bool quantize_value() const { return value_bits != 32; }
};
struct BilagridNormal {
    DeviceTensor5D<float>      grids;
    DeviceTensor5D<float>      image_grad;
    DeviceTensor5D<float>      g1, g2;
    QuantizedAdamState<8, 256> quant_state;
    DeviceTensor5D<float>      accum_f;
    QuantizedTensorLog<8, 256> adagrad_quant;
    int         optim_bits         = 32;
    int         value_bits         = 32;
    QuantizedTensor<16, 256>   grids_quant;
    bool        use_adagrad        = false;
    bool        enabled            = false;
    bool        optim_initialized  = false;
    DeviceTensor3D<float3>     fwd_pre;
    bool quantize_optim() const { return optim_bits != 32; }
    bool quantize_value() const { return value_bits != 32; }
};

// Background blending. Applied BEFORE bilagrid/PPISP. Noise and Pseudorandom
// are the same stateless blend over a different draw; Sh and Sv are trained
// skyboxes of the world ray direction, and carry the only persistent state here.
struct EngineBackground {
    // The base fill; `suppress` draws over it outside a bound mask's segments.
    enum class Mode { None = 0, Color = 1, Sh = 2, Sv = 3, Image = 4 };
    Mode mode    = Mode::None;
    BackgroundSuppression suppress = BackgroundSuppression::None;
    bool enabled = false;               // mode != None || suppress != None

    // Common config (set at init time)
    int  splat_transfer = 0;             // the draw: display -> working space
    bool splat_is_linear = false;

    // engine_background_view: a viewer render binds no mask, and draws grey
    // unless view_draw (the draw) or view_base (no draw, the base fill).
    bool view_active = false;
    bool view_draw   = false;
    bool view_base   = false;

    // What the last forward blended with, replayed by the per-stage backward.
    AppearanceChainParams fwd_params;

    // Color mode: the user's colour in the working space the blend wants.
    float3 color         = {0.0f, 0.0f, 0.0f};

    // Image mode, a viewer's picture (engine_scene_bind_fill): RGBA8 code
    // values, the table into the working space, and world -> its frame.
    int image_w = 0, image_h = 0;
    float image_rot[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    DeviceVector<uint32_t> image;
    DeviceVector<float> image_lut;

    // SH mode config
    int  sh_degree       = 0;            // 0..4

    // SH parameters: index 0 is DC (the "background_color"), 1..(deg+1)^2-1 are
    // higher-order SH bands. Stored once on device, persistent across steps.
    DeviceVector<float3> sh_coeffs;

    // SH Adam moments (allocated lazily on first optim_step when train_sh_color).
    DeviceVector<float3> sh_g1, sh_g2;
    bool sh_optim_initialized = false;

    // Spherical Voronoi: sites [K,3], log sharpness [K], colors [K,3] in one
    // array (shaders/spherical_voronoi.slang) and its Adam moments.
    int sv_cells = 0;
    int sv_version = 0;  // 0 `sv`, 1 `sv_1` (core/SphericalVoronoi.h)
    DeviceVector<float> sv_params, sv_g1, sv_g2;
    bool sv_optim_initialized = false;

    // Per forward: the per-stage backward's input and the skybox image (dead
    // at the loss). The backward's render of it and SV's log-sum-exp are
    // valid in pool phase instance bwd_epoch.
    DeviceTensor3D<float3> fwd_pre_blend_rgb;
    DeviceTensor3D<float3> fwd_background;
    DeviceTensor3D<float3> bwd_background;
    DeviceVector<float> bwd_lse;
    uint32_t bwd_epoch = 0;

    // Stashed at forward time so backward can reconstruct the random skybox
    // (Noise mode) and so the optim step can run after backward (both modes).
    uint32_t cur_seed             = 0;
    float    cur_randomize_weight = 0.0f;

    // The loss pyramid this step, as passed to engine_compute_loss_backward:
    // the randomized backgrounds draw a cell size uniformly over its levels,
    // so noise a level of the pyramid would average away still costs something.
    int      cur_num_loss_scales      = 1;
    int      cur_loss_scale_min_pixels = 0;
    // Resolved by the forward (it knows this batch's H/W) and read again by
    // the backward, which must reconstruct the same background.
    unsigned cur_block_px         = 0;

    // Per post-split camera slot: the reference image's mean display luma and
    // the power the randomized draw is raised to. Armed per training forward
    // (never for a viewer render), consumed into cur_match_luma for the bwd.
    std::vector<float>  luma_by_cam_host;
    std::vector<float>  exponent_by_cam_host;
    DeviceVector<float> exponent_by_cam;
    bool match_luma_pending = false;
    bool cur_match_luma     = false;
};

// Linear / wide-gamut color space conversion.
// Splat side: pred RGB (rendered in working color space) is converted to sRGB
// before loss; the loss-side gradient is converted back through the vjp.
// Image side: GT RGB is converted to sRGB once at upload time and kept that way.
struct ColorSpaceState {
    // Splat (per-frame fwd + bwd)
    bool                   splat_enabled    = false;
    int                    splat_transfer   = 0;   // colorspace::Transfer
    bool                   splat_is_linear  = false;
    DeviceTensor2D<float3> splat_color_matrix;   // [3, 3], stored as 3 float3 rows

    // Image (one-shot at upload)
    bool                   image_enabled    = false;
    int                    image_transfer   = 0;
    bool                   image_is_linear  = false;
    DeviceTensor2D<float3> image_color_matrix;   // [3, 3], stored as 3 float3 rows
    // The same matrix on the host: the mean-luma weight scale
    // (EngineDataManager.cpp) converts reference pixels on the CPU.
    std::array<float, 9>   image_color_matrix_host{};

    // Per-iter scratch: pre-conversion render kept for the backward vjp
    // (working_to_display_backward consumes the working-space input).
    DeviceTensor3D<float3> fwd_pre;
};

// PPISP (RGB-only photometric correction; applied AFTER bilagrid).
//
// Optimizer selection (set at engine_init_ppisp):
//   use_adagrad=false -> Adam: g1 (1st moment) + g2 (2nd moment), both fp32.
//   use_adagrad=true  -> unscheduled AdaGrad: accum_f (squared-grad sum), fp32.
// No quantization path for PPISP (parameter table is small: N_cam x ~36 fp).
struct PpispState {
    DeviceTensor2D<float>  params;
    DeviceTensor2D<float>  grads;
    DeviceTensor2D<float>  g1, g2;        // Adam (use_adagrad=false)
    DeviceTensor2D<float>  accum_f;       // AdaGrad (use_adagrad=true)
    DeviceTensor3D<float3> fwd_pre;
    std::string param_type;
    int  num_params         = 0;
    bool enabled            = false;
    bool optim_initialized  = false;
    bool use_adagrad        = false;
    bool exposure_arithmetic_mean = false;
    // Per-iteration mirror of the PpispStepConfig order flags, stashed by the
    // forward path so the backward hooks in EngineLoss.cpp can invert the
    // order they picked. Reset each step.
    bool cur_run_before_bilagrid = false;
    bool cur_run_before_color_space = false;
    // Armed by the step that wants PPISP inside forward_3dgs (before the
    // working->display conversion) and cleared there, so an eval or viewer
    // render never picks the transform up off stale cam indices.
    bool forward_pending = false;
    // The same for PPISP after the encode and ahead of the bilateral grid,
    // which only the fused appearance chain takes inside the forward.
    bool forward_pending_after_encode = false;
};

// Per-image warp of the ground truth onto the render (engine/EngineCalibWarp.cpp,
// table layout in kernels/pixelwise/CalibWarp.cuh).
struct CalibWarpState {
    bool  enabled = false;
    int   grid_n = 9, D = 2;
    int   start_step = 1000;
    float step = 0.5f, smooth = 0.05f;
    DeviceTensor2D<float> params;     // [N, n*n*D]
    DeviceTensor2D<float> grad, hess; // [C, ...] for the step's images
    int64_t zeroed_rows = 0;
    // While gt points at the warped copies: the step's own ground truth.
    BufferView<4> src_gt;
    DeviceTensor3D<float>   src_depth;
    DeviceTensor3D<float3>  src_normal;
    DeviceTensor3D<uint8_t> src_alpha;
    bool swapped = false;
    bool active_this_step = false;
};

// What the fused appearance chain did in this step's forward, for the backward
// to replay. `fused` false means the per-stage kernels ran instead.
struct AppearanceState {
    bool fused = false;
    // Cleared by a step whose color-shift regularizer reads a stage's input,
    // which the fused chain never stores.
    bool allow = true;
    // Armed by a training step whose bilateral grid reads the chain's float16
    // output: the output is then a tile-intersect slice of the arena, and the
    // grid's backward replays the chain from the float16 raw render.
    bool transient_pending = false;
    DeviceTensor3D<float3> transient_post;
    AppearanceChainParams params;
};


// Compile-time thumbnail resolution. Square RGBA uint8; stored in
// device-side cache populated during training data ingestion (set_training_data
// / set_training_data_warped) and consumed by the viewer's blit kernel.
#ifndef VIEWER_THUMBNAIL_SIZE
#define VIEWER_THUMBNAIL_SIZE 64
#endif

// The thumbnails' side for n cameras: the full size while they all fit 64 MiB,
// then smaller. 16 KiB a camera was 350 MiB of a 22k-image capture.
inline int viewer_thumbnail_size(int64_t n) {
    int s = VIEWER_THUMBNAIL_SIZE;
    while (s > 16 && n * s * s * 4 > ((int64_t)64 << 20)) s -= 8;
    return s;
}


// Viewer state: device-side per-post-camera thumbnail cache, BVH cache for
// the training-camera frustum visualization, and a copy of the static
// dataset-wide camera arrays (intrins / dist_coeffs + tier / c2w / model /
// W / H).
// All allocated lazily on engine_viewer_init(); kernels gated on
// `initialized` so the training loop pays zero cost until the viewer asks.
struct EngineViewerState {
    bool   initialized = false;
    int    N_post      = 0;   // total post-split training cameras

    // Per-post-camera dataset arrays (uploaded once at init).
    DeviceVector<float>   d_intrins;          // [N_post, 4]
    DeviceVector<int32_t> d_widths;           // [N_post]
    DeviceVector<int32_t> d_heights;          // [N_post]
    DeviceVector<int32_t> d_camera_models;    // [N_post]
    DeviceVector<float>   d_dist_coeffs;      // [N_post, 8]
    DeviceVector<int32_t> d_distortions;      // [N_post] CameraDistortionType
    DeviceVector<float>   d_camera_to_worlds; // [N_post, 3, 4] (y/z-flipped form)
    float  camera_size = 0.0f;                // frustum render scale, world units

    // Thumbnail cache: [N_post, S, S, 4] uint8, S = thumb_size. done_mask[i]
    // = 1 once cam i's is written; `pending_thumb` counts the ids no batch
    // has brought yet, and at 0 the hook short-circuits.
    int    thumb_size = VIEWER_THUMBNAIL_SIZE; // viewer_thumbnail_size(N_post)
    DeviceVector<uint8_t> thumbnails;         // [N_post * S * S * 4]
    DeviceVector<uint8_t> thumbnail_done_mask;// [N_post]
    std::vector<uint8_t>  host_seen_mask;     // [N_post], 1 if id was ever passed
    int    pending_thumb = 0;                 // N_post - sum(host_seen_mask)

    // Overlay line segments (axes / grid): world-frame capsules appended
    // after the camera frusta in the LSS buffer at BVH build, with
    // per-segment colors (frusta keep their adaptive black/white).
    // Uploaded via engine_viewer_set_overlay; gated per request by
    // engine_blit_view's show_overlay.
    DeviceVector<float> d_overlay_segs;    // [M, 2, 4] endpoint xyzr pairs
    DeviceVector<float> d_overlay_colors;  // [M, 3]
    int    num_overlay = 0;
    float  grid_radius = 0.0f;             // scene radius (engine frame)
    float  grid_spacing = 0.0f;            // minor cell size the overlay was built at
    int    grid_half = 0;                  // half-extent (in minor cells) ditto
    float  grid_center[2] = {0, 0};        // patch center (lattice-snapped) ditto

    // BVH cache for training-camera + overlay visualization. Built on the
    // first engine_blit_view call that needs it; rebuilt when camera_size
    // or the overlay changes (training cameras themselves are static).
    bool   bvh_built = false;
    float  bvh_camera_size = -1.0f;        // camera_size the BVH was built at
    int    bvh_num_cam_lss = 0;            // frustum capsules before overlay
    DeviceVector<float>   bvh_lss_buffer;     // [num_lss * 2 * 4]
    DeviceVector<float>   bvh_tri_buffer;     // [num_tri * 4 * 4]
    DeviceVector<int32_t> bvh_lss_nodes;      // [num_lss * 2]  (int2)
    DeviceVector<float>   bvh_lss_aabb;       // [num_lss * 2 * 3] (float3)
    DeviceVector<int32_t> bvh_tri_nodes;      // [num_tri * 2]
    DeviceVector<float>   bvh_tri_aabb;       // [num_tri * 2 * 3]
    int    bvh_num_lss = 0;
    int    bvh_num_tri = 0;

    // Raw pointers to the BVH nodes/aabb that build_bvh() actually allocated.
    // build_bvh() stores them in the string-keyed *dynamic* pool; engine_blit_view()
    // must read that SAME allocation. Re-acquiring by a static PoolSlot enum returns
    // a different, uninitialized buffer -- the string->enum pool-key refactor
    // (7632e51) made the two diverge and silently broke "show training cameras".
    const void* bvh_lss_nodes_ptr = nullptr;  // int2*
    const void* bvh_lss_aabb_ptr  = nullptr;  // float3*
    const void* bvh_tri_nodes_ptr = nullptr;  // int2*
    const void* bvh_tri_aabb_ptr  = nullptr;  // float3*
};


// Per post-split camera: the render counters of the splats it contributed to,
// from its last render. The DataManager turns these into view draw weights.
struct VisitStats {
    bool    enabled  = false;
    int32_t num_post = 0;
    DeviceVector<float>    cam_sum;   // [num_post]
    DeviceVector<uint32_t> cam_cnt;   // [num_post]
};

struct EngineState {
    DeviceVector<float4> projective_state, projective_centers;
    DeviceVector<float> projective_information;
    DeviceVector<float> projective_angular_bound;
    std::vector<float4> projective_centers_host;
    // Top-level scalars + flags shared across sections.
    std::string primitive;
    int64_t cur_num_splats = 0;
    int64_t max_num_splats = 0;
    // features_sh row: num_sh float3, the last 2 * sb_lobes of them lobes
    // (core/ColorBasis.h). The current step evaluates sh_degree bands and the
    // first sb_active lobes.
    int     num_sh         = 0;
    int     sh_degree      = 0;
    int     sb_lobes       = 0;
    int     sb_active      = ColorBasis::kMaxSbLobes;
    bool    packed         = false;
    VisitStats visit;
    // Binning tile edge in pixels the caller asked for, or 0 to let the
    // forward choose from the measured splat footprint (engine_set_bin_tile_size).
    int     bin_tile_request = 0;
    // The most (camera, gaussian) and splat-tile pairs one forward has made,
    // for the VRAM forecast: what the intersector's bands are cut from.
    int64_t isect_peak_pairs = 0, isect_peak_count = 0;
    int64_t isect_last_count = 0;   // the last forward's
    // The same for training steps' forwards alone (engine_train_step_managed).
    bool    in_train_step = false;
    int64_t isect_train_pairs = 0, isect_train_count = 0, isect_train_last = 0;
    // Keyed by (width << 32 | height): a viewport render at another
    // resolution measures another footprint and must not retune training's.
    // Search: docs/notes/binning-tile-size.md.
    struct BinTileChoice {
        int macro_log2 = kMacroLog2Start;
        int floor      = kMacroLog2Min;  // coarsest the intersect fell back to
        int from       = kMacroLog2Start;  // setting a running probe came from
        int probing    = 0;                // 0 base, 1 trial, 2 base again
        int dir        = -1;               // -1 finer, +1 coarser
        // Steps discarded before the first baseline: image decode and
        // first-touch allocation make the opening steps unrepresentative,
        // and they would otherwise inflate the cost of the starting size.
        int warmup     = 8;
        int have       = 0;
        int wait       = 1;                // windows before the next probe
        double sum     = 0.0;
        double slowest = 0.0;              // of the window's steps: left out of its cost
        double base    = 0.0;              // bracketing cost at `from`
        double trial   = 0.0;              // cost measured at `from + dir`
        // Splat-tile pairs per visible splat at `macro_log2`, last measured
        // outside a trial; gates the coarser probes.
        double pairs_per_splat = 0.0;
        // The same averaged over the forwards at `typical_at`: one view's is
        // noise (a masked face makes under one pair a splat).
        double pairs_typical = 0.0;
        int    typical_at = -1;
        // Per size: the finer trials from it that lost by twice the margin, in
        // a row, and the pairs per splat at the last. And the baseline windows'
        // mean splat-tile pairs a step: what a trial would ask of the pool.
        int    finer_losses[kMacroLog2Max + 1] = {};
        double finer_loss_pairs[kMacroLog2Max + 1] = {};
        double pairs_sum = 0.0, step_pairs = 0.0;
        // The pool and the pair peak as a finer trial found them: what a
        // rejected one hands back (DevicePool::arena_release).
        DevicePool::ArenaMark mark;
        int64_t mark_isects = 0, mark_train_isects = 0;
        // A training step bins at this size, so the search owns it; until
        // then renders use kMacroLog2Render.
        bool searched = false;
    };
    std::map<uint64_t, BinTileChoice> bin_tile_auto;
    // PoolSlot::EngVLosses (the per-pixel loss cotangent seed) is uploaded
    // once. Not a function-local static: engine_reset() frees the pool, and a
    // flag outliving it leaves the next scene reading the reallocated buffer.
    bool    v_losses_uploaded = false;

    // Stochastic viewer renders (engine/EngineStochastic.cpp): a running sum per
    // channel (engine_arm_stochastic), restarted whenever its key moves.
    struct Stochastic {
        struct Sum {
            uint64_t key = 0;
            uint32_t frames = 0;
        };
        std::map<int, Sum> sums;
        bool     armed = false;
        int      arm_channel = 0;
        uint64_t arm_key = 0;
        uint32_t last_frames = 0;  // what the last forward averaged; 0: not stochastic
        uint64_t revision = 0;     // moves whenever the splats change outside a train step
    } stochastic;

    WorldSplats    world;
    std::shared_ptr<spirula::InstantCore> instant;
    int instant_pass_limit = 8, instant_pass_index = 0;
    float instant_pass_weight = 1.f;
    spirula::InstantWorld instant_world() {
        return {reinterpret_cast<float*>(world.means.data_ptr()),
                reinterpret_cast<float*>(world.quats.data_ptr()),
                reinterpret_cast<float*>(world.scales.data_ptr()), world.opacities.data_ptr(),
                reinterpret_cast<float*>(world.features_dc.data_ptr()),
                reinterpret_cast<float*>(world.features_sh.data_ptr())};
    }
    void allocate_instant_snapshot();
    void prepare_instant_pass(bool auxiliary, int degree, bool multi);
    void ensure_instant_snapshot() {
        if (instant) {
            allocate_instant_snapshot();
            instant->snapshot(instant_world());
        }
    }
    struct Geometry {
        DeviceVector<float3> means;
        DeviceVector<float4> quats;
        DeviceVector<float3> scales;
        DeviceVector<float> opacities;
    };
    Geometry training_geometry() {
        if (!instant) return {world.means, world.quats, world.scales, world.opacities};
        auto p = instant->parameters();
        return {{reinterpret_cast<float3*>(p.xyz), cur_num_splats},
                {reinterpret_cast<float4*>(p.quats), cur_num_splats},
                {reinterpret_cast<float3*>(p.scales), cur_num_splats}, {p.opacity, cur_num_splats}};
    }
    CameraTable    camera;
    ForwardCache   fwd;
    GTData         gt;
    SplatGrad      grad;
    SplatOptim     optim;

    // The region a run may grow in (engine_set_region), laid out as
    // shaders/region.slang reads it, and the per-splat draw weight the test
    // writes at every refine step. Empty program = no region.
    struct Region {
        DeviceVector<float4> program, field_bvh, field_seeds, camera_bvh, camera_seeds, pattern;
        DeviceVector<float>  weight;    // [max_N]
        float inside = 1.0f, outside = 1e-4f;
        float opacity_decay = 1.0f;   // kept share of opacity outside, per refine step
        bool active() const { return program.data_ptr() != nullptr; }
    } region;

    // Peak alpha * T per splat for DeadCriterion::MaxWeight, stored times
    // 2^((step - base_step) / half_life) so that forgetting needs no per-step
    // pass; densify rebases it to the true value. Empty when not tracked.
    struct MaxWeight {
        DeviceVector<float> value;  // [max_N]
        int   base_step  = 0;
        float half_life  = 0.0f;
        float step_scale = 1.0f;    // what this step's raster bwd multiplies by
        float dead_below = 0.0f;    // the next refine's dead test; 0 = min_weight
    } max_weight;

    // The learned densification score lives in optim.accum_buffer as
    // (s^power, update count); docs/notes/learned-densify-score.md. A splat
    // no update has reached renders and starts from exp(log_prior).
    struct LearnedScore {
        // Map power x score power: the fit is to the unpowered map.
        float power     = 1.0f;
        float log_prior = 0.0f;   // EMA of the mean ln s of updated splats
        bool  has_prior = false;
        // This step's map was divided by render_score, so the raster bwd
        // accumulated the ratio the update wants.
        bool  ratio_map = false;
        bool  stats_pending = false;  // issued this run, not read yet
        DeviceVector<float> stats;  // [2]: sum ln s, count; EngLearnedScoreStats
    } learned_score;

    BilagridRGB    bilagrid_rgb;
    struct InstantGridWindow {
        DeviceVector<int32_t> applied;
        int steps = 0;
        float lr = 0, tv = 0;
    } instant_grid;
    BilagridDepth  bilagrid_depth;
    BilagridNormal bilagrid_normal;
    // Per-image-in-batch camera indices for the current step (shared by
    // background, bilagrid, and PPISP). Empty -> kernels fall back to identity.
    DeviceVector<int32_t> bilagrid_cur_cam_indices;
    BilagridStepRows bilagrid_rows;

    EngineBackground background;
    PpispState       ppisp;
    ColorSpaceState  color_space;
    AppearanceState  appearance;
    CalibWarpState   calib_warp;
    ColorShiftRegState color_shift_reg;
    PcaRegState        pca_reg;

    // Viewer (BVH + thumbnail cache + dataset camera arrays).
    EngineViewerState viewer;

    // Host-side dataset orchestrator (RGB / mask / depth / normal decode +
    // batching). Set by engine_setup_data_manager(); when present, the new
    // engine_train_step_managed() entrypoint pulls per-step inputs from it.
    std::unique_ptr<DataManager> dm;
    // The validation views alone, unsplit (engine_set_val_data_manager); null
    // when engine_val_forward reads them from `dm`.
    std::unique_ptr<DataManager> val_dm;
    // Seconds managed steps spent blocked on dm->next_train_step(), since last taken.
    double data_wait_seconds = 0.0;

    // Mean sRGB luma per input camera, filled lazily by the photometric weight
    // normalization (EngineDataManager.cpp) and NaN until measured. An image's
    // pixels do not change between epochs, so one measurement stands for a run.
    std::vector<float> gt_mean_luma;

    // Out-of-line ctor/dtor (defined in EngineState.cpp) so the
    // std::unique_ptr<DataManager> deleter only needs the complete type at
    // one site. Move ops are defaulted so engine_reset() can assign a fresh
    // EngineState{} (rvalue); copy ops are deleted by the unique_ptr member.
    EngineState();
    ~EngineState();
    EngineState(EngineState&&) noexcept;
    EngineState& operator=(EngineState&&) noexcept;
};


// Function-local-static singleton. Future evolution: a second instance for
// eval / viewer / multi-model can be added by swapping the accessor's body.
EngineState& engine();

// What the projection launches evaluate this step.
inline ColorBasis engine_color() {
    return {engine().sh_degree, engine().sb_lobes, engine().sb_active};
}
