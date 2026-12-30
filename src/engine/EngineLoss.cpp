// Engine loss + combined backward pass.

#include "engine/Engine.h"
#include "backend/api/InstantImage.h"
#include "core/Env.h"
#include "engine/EngineCommon.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include "kernels/bilagrid/BilagridBindings.h"
#include "kernels/projection/ProjectionBwd.cuh"
#include "kernels/projection/ProjectionBwdQuantGrad.cuh"
#include "kernels/raster/RasterizationBwd.cuh"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <vector>


static void _alloc_grad_buffers() {
    int64_t N = engine().max_num_splats;
    int64_t K = engine().num_sh;

    // Fused projection-bwd+optim folds the world-grad accumulation directly
    // into the optimizer step's local registers. For 3dgs / mip, raster_*_bwd
    // writes only screen-space grads, so all world-grad buffers can be
    // skipped (the per-channel atomicStore guard on a null WorldBuffer turns
    // those writes into no-ops). For 3dgut, raster_*_bwd atomicAdds
    // mean / quat / scale into the WORLD buffer (see Primitive3DGUT.cuh
    // FragmentBwd::atomicStore), so those three slots must remain allocated;
    // opacity/dc/sh still go via the screen buffer or the fused optim path.
    if (engine().optim.use_fused_proj_bwd_optim) {
        bool need_world_geom = engine_primitive_eval3d(engine().primitive);
        if (need_world_geom) {
            engine().grad.means.resize(PoolSlot::EngVMeans, N);
            engine().grad.quats.resize(PoolSlot::EngVQuats, N);
            engine().grad.scales.resize(PoolSlot::EngVScales, N);
            engine().grad.means.zero();
            engine().grad.quats.zero();
            engine().grad.scales.zero();
        } else {
            engine().grad.means  = DeviceVector<float3>();
            engine().grad.quats  = DeviceVector<float4>();
            engine().grad.scales = DeviceVector<float3>();
        }
        engine().grad.opacities    = DeviceVector<float>();
        engine().grad.features_dc  = DeviceVector<float3>();
        engine().grad.features_sh  = DeviceTensor2D<float3>();
        return;
    }

    // Non-FPBO quantized accumulators, one float2 bound per 256 splats; 3dgut and
    // fp32_geometry keep means/quats/scales fp32. Only the first sub-batch zeroes
    // (skip_grad_zero); the projection backward decode-accumulates the rest.
    if (engine().grad.quantize_grad) {
        const bool fp32_geometry = engine().grad.fp32_geometry || engine_primitive_eval3d(engine().primitive);
        const int64_t n_bounds = (N + 255) / 256;
        const bool skip_zero = engine().optim.skip_grad_zero;

        if (fp32_geometry) {
            engine().grad.means.resize(PoolSlot::EngVMeans, N);
            engine().grad.quats.resize(PoolSlot::EngVQuats, N);
            engine().grad.scales.resize(PoolSlot::EngVScales, N);
            engine().grad.means_q  = QuantizedTensor<16, 256>();
            engine().grad.quats_q  = QuantizedTensor<16, 256>();
            engine().grad.scales_q = QuantizedTensor<16, 256>();
            if (!skip_zero) {
                engine().grad.means.zero();
                engine().grad.quats.zero();
                engine().grad.scales.zero();
            }
        } else {
            engine().grad.means  = DeviceVector<float3>();
            engine().grad.quats  = DeviceVector<float4>();
            engine().grad.scales = DeviceVector<float3>();
            engine().grad.means_q .resize(PoolSlot::EngVMeansQ,  (int64_t)N * 3, n_bounds);
            engine().grad.quats_q .resize(PoolSlot::EngVQuatsQ,  (int64_t)N * 4, n_bounds);
            engine().grad.scales_q.resize(PoolSlot::EngVScalesQ, (int64_t)N * 3, n_bounds);
            if (!skip_zero) {
                engine().grad.means_q.zero();
                engine().grad.quats_q.zero();
                engine().grad.scales_q.zero();
            }
        }
        engine().grad.opacities   = DeviceVector<float>();
        engine().grad.features_dc = DeviceVector<float3>();
        engine().grad.features_sh = DeviceTensor2D<float3>();
        engine().grad.opacities_q  .resize(PoolSlot::EngVOpacitiesQ,  (int64_t)N * 1, n_bounds);
        engine().grad.features_dc_q.resize(PoolSlot::EngVFeaturesDcQ, (int64_t)N * 3, n_bounds);
        engine().grad.features_sh_q.resize(PoolSlot::EngVFeaturesShQ, (int64_t)N * K * 3, n_bounds);
        if (!skip_zero) {
            engine().grad.opacities_q.zero();
            engine().grad.features_dc_q.zero();
            engine().grad.features_sh_q.zero();
        }
        return;
    }

    // Non-quantized fp32 grad path. Release any quantized holders (mode switch).
    engine().grad.means_q       = QuantizedTensor<16, 256>();
    engine().grad.quats_q       = QuantizedTensor<16, 256>();
    engine().grad.scales_q      = QuantizedTensor<16, 256>();
    engine().grad.opacities_q   = QuantizedTensor<16, 256>();
    engine().grad.features_dc_q = QuantizedTensor<16, 256>();
    engine().grad.features_sh_q = QuantizedTensor<8,  256>();

    engine().grad.means.resize(PoolSlot::EngVMeans, N);
    engine().grad.quats.resize(PoolSlot::EngVQuats, N);
    engine().grad.scales.resize(PoolSlot::EngVScales, N);
    engine().grad.opacities.resize(PoolSlot::EngVOpacities, N);
    engine().grad.features_dc.resize(PoolSlot::EngVFeaturesDc, N);
    engine().grad.features_sh.resize(PoolSlot::EngVFeaturesSh, N, K);
    // Sub-batched training: only the FIRST sub-batch zeroes the per-splat
    // grad accumulators; subsequent sub-batches atomicAdd into them. The
    // optim step then consumes the accumulated grad (with grad_scale = 1/B)
    // and zeroes the buffer as a fused side effect.
    if (!engine().optim.skip_grad_zero) {
        engine().grad.means.zero();
        engine().grad.quats.zero();
        engine().grad.scales.zero();
        engine().grad.opacities.zero();
        engine().grad.features_dc.zero();
        engine().grad.features_sh.zero();
    }
}


// Shared rasterization + projection backward tail. Consumes the per-pixel
// output cotangents (v_render_rgb [C,H,W,3], v_render_depth / v_render_Ts
// [C,H,W,1]; device pool buffers) and writes per-splat gradients into
// engine().grad.* (plus the fused-path screen-space stash where applicable).
// Callers must have run _alloc_grad_buffers() first. Used by the loss-driven
// backward and by the direct cotangent-injection entrypoint
// (engine_backward_from_render_grad).
static void _engine_raster_proj_backward(
    const DeviceTensor3D<float3>& v_render_rgb,
    const DeviceTensor3D<float>& v_render_depth,
    const DeviceTensor3D<float>& v_render_Ts,
    const DeviceTensor3D<float>& accum_weight_map,
    DensifyAccumMode accum_mode,
    const DeviceTensor3D<float>& v_median = DeviceTensor3D<float>(),
    const DeviceTensor3D<float3>& v_rgb_dist = DeviceTensor3D<float3>(),
    const DeviceTensor3D<float>& v_depth_dist = DeviceTensor3D<float>(),
    const DeviceTensor3D<float3>& v_normal_dist = DeviceTensor3D<float3>(),
    float v_dist_rgb_per_depth = 0.0f,
    const DeviceTensor3D<float3>& v_render_normal = DeviceTensor3D<float3>()
) {
    SplatStageTimer stage_timer;
    StepTimingScope timing(StepPart::Backward, StepScale::SplatsPixels);
    RenderOutput::TensorTuple v_render_outputs =
        std::make_tuple(v_render_rgb, v_render_depth, v_render_normal);

    // Distortion: route the forward distortion image D (for the backward's
    // S = (D + C^2)/W reconstruction) and its per-channel loss gradient to the
    // raster backward, templated on engine().fwd.dist_type. Per-channel grad
    // tensors are present only for the channels the forward emitted.
    const DistortionType dist_type = engine().fwd.dist_type;
    std::optional<RenderOutput::TensorTuple> distortion_fwd_opt = std::nullopt;
    std::optional<RenderOutput::TensorTuple> v_distortion_opt = std::nullopt;
    if (dist_any(dist_type)) {
        distortion_fwd_opt = engine().fwd.distortions;
        // Only the channels dist_type carries; e.g. dist_type=D has no rgb/normal.
        v_distortion_opt = std::make_tuple(
            dist_has_rgb(dist_type)    ? v_rgb_dist    : DeviceTensor3D<float3>(),
            dist_has_depth(dist_type)  ? v_depth_dist  : DeviceTensor3D<float>(),
            dist_has_normal(dist_type) ? v_normal_dist : DeviceTensor3D<float3>()
        );
    }

    // World-grad slots for rasterize_*_bwd: all six when non-fused and fp32; when
    // fused or quantized, empty for 3dgs/mip (screen-only raster) and mean/quat/
    // scale alone for 3dgut or quantized fp32_geometry.
    const bool grad_q = engine().grad.quantize_grad;
    std::vector<DeviceTensorFloat2D> v_splats_w;
    if (!engine().optim.use_fused_proj_bwd_optim && !grad_q) {
        v_splats_w = {
            DeviceTensorFloat2D(engine().grad.means),         // [N, 3]
            DeviceTensorFloat2D(engine().grad.quats),         // [N, 4]
            DeviceTensorFloat2D(engine().grad.scales),        // [N, 3]
            DeviceTensorFloat2D(engine().grad.opacities),     // [N, 1]
            DeviceTensorFloat2D(engine().grad.features_dc),   // [N, 3]
            DeviceTensorFloat2D(engine().grad.features_sh),   // [N, K, 3]
        };
    } else if (engine_primitive_eval3d(engine().primitive) || (grad_q && engine().grad.fp32_geometry)) {
        v_splats_w = {
            DeviceTensorFloat2D(engine().grad.means),         // [N, 3]
            DeviceTensorFloat2D(engine().grad.quats),         // [N, 4]
            DeviceTensorFloat2D(engine().grad.scales),        // [N, 3]
            DeviceTensorFloat2D(),                            // opacities -- null
            DeviceTensorFloat2D(),                            // features_dc -- null
            DeviceTensorFloat2D(),                            // features_sh -- null
        };
    }

    // The distortion terms rebuild their second moment from the rasterizer's
    // own colour, not from what the appearance stages made of it.
    RenderOutput::TensorTuple raster_out = engine().fwd.renders;
    if (engine().fwd.raw_rgb.data_ptr() != nullptr)
        std::get<0>(raster_out) = engine().fwd.raw_rgb;

    std::vector<DeviceTensorFloat2D> v_splats_w_out, v_splats_s_out;

    if (engine().primitive == "3dgs" || engine().primitive == "mip") {
        auto [vw, vs, accum_weight] = rasterize_to_pixels_3dgs_bwd(
            engine().cur_num_splats,
            engine().fwd.splats_w,
            engine().fwd.splats_s,
            engine().fwd.gaussian_ids,
            (uint32_t)engine().camera.width,
            (uint32_t)engine().camera.height,
            engine().fwd.tile_offsets,
            engine().fwd.flatten_ids,
            engine().fwd.macro_log2,
            engine().fwd.render_Ts,
            engine().fwd.last_ids,
            raster_out,
            distortion_fwd_opt,  // forward distortion D (for S reconstruction)
            dist_type,
            accum_weight_map,
            accum_mode,
            engine().max_weight.value,
            engine().max_weight.step_scale,
            engine().fwd.kernel_cut,
            engine().fwd.wrap_x,
            v_render_outputs,
            v_render_Ts,
            v_median,
            v_distortion_opt,  // gradient w.r.t. distortion image
            v_dist_rgb_per_depth,
            std::make_optional(v_splats_w),
            std::nullopt
        );
        v_splats_w_out = vw;
        v_splats_s_out = vs;
        if (accum_weight.data_ptr()) {
            engine().fwd.accum_weight = accum_weight;
            engine().fwd.accum_mode = accum_mode;
        } else {
            engine().fwd.accum_weight = DeviceVector<float>();
            engine().fwd.accum_mode = DensifyAccumMode::None;
        }
    } else if (engine_primitive_eval3d(engine().primitive)) {
        const bool rendered_normal = std::get<2>(engine().fwd.renders).data_ptr() != nullptr;
        auto bwd = engine().primitive == "2dgs" ? rasterize_to_pixels_2dgs_bwd
                   : rendered_normal            ? rasterize_to_pixels_3dgut_normal_bwd
                                                : rasterize_to_pixels_3dgut_bwd;
        auto [vw, vs, vviewmats, accum_weight] = bwd(
            engine().cur_num_splats,
            engine().fwd.splats_w,
            engine().fwd.splats_s,
            engine().fwd.gaussian_ids,
            engine().camera.viewmats,
            engine().camera.intrins,
            engine().camera.model_str,
        engine().camera.distortion_str,
            engine().camera.dist_coeffs,
            engine().fwd.aabb,
            (uint32_t)engine().camera.width,
            (uint32_t)engine().camera.height,
            engine().fwd.tile_offsets,
            engine().fwd.flatten_ids,
            engine().fwd.macro_log2,
            engine().fwd.render_Ts,
            engine().fwd.last_ids,
            raster_out,
            distortion_fwd_opt,  // forward distortion D (for S reconstruction)
            dist_type,
            DeviceTensor3D<float>(),  // loss_map
            accum_weight_map,
            accum_mode,
            engine().max_weight.value,
            engine().max_weight.step_scale,
            v_render_outputs,
            v_render_Ts,
            v_median,
            v_distortion_opt,  // gradient w.r.t. distortion image
            v_dist_rgb_per_depth,
            std::make_optional(v_splats_w),
            std::nullopt,
            false
        );
        v_splats_w_out = vw;
        v_splats_s_out = vs;
        if (accum_weight.data_ptr()) {
            engine().fwd.accum_weight = accum_weight;
            engine().fwd.accum_mode = accum_mode;
        } else {
            engine().fwd.accum_weight = DeviceVector<float>();
            engine().fwd.accum_mode = DensifyAccumMode::None;
        }
    } else {
        throw std::runtime_error("engine raster/proj backward: unknown primitive: " + engine().primitive);
    }

    // --- Projection backward ---
    // In fused-proj-bwd-optim mode the projection backward is folded into the
    // optimizer step; we just stash the screen-space gradients for that call.
    engine().fwd.v_splats_s = v_splats_s_out;
    engine_observe_projective_depth();
    StepTimingScope proj_timing(StepPart::Backward, StepScale::Splats);
    if (!engine().optim.use_fused_proj_bwd_optim) {
        // SH VALUE-quant: when active in non-FPBO mode, project_vjp reads
        // the source SH via the codec instead of fp32 features_sh (which is
        // unallocated). Pick the (packed, bounds) buffer + bounds-cell
        // stride based on which storage layout was set up at allocation
        // time (mirrors EngineForward.cpp).
        std::optional<DeviceVector<uint8_t>> vp_opt = std::nullopt;
        std::optional<DeviceVector<float2>> vb_opt = std::nullopt;
        int      sh_value_bits   = engine().world.sh_value_bits;
        uint32_t num_sh_buffer   = (uint32_t)engine().num_sh;
        int64_t  sh_bounds_stride = 0;
        if (sh_value_bits == 8) {
            auto pick = [&](auto& vq) {
                if (!vq.initialized()) return;
                vp_opt = DeviceVector<uint8_t>(vq.packed_ptr(), vq.packed_bytes());
                vb_opt = DeviceVector<float2>(vq.bounds_ptr(), vq.n_bounds);
            };
            if (engine().world.features_sh_quant8_fpbo.initialized()) {
                pick(engine().world.features_sh_quant8_fpbo);
                sh_bounds_stride = 0;  // FPBO layout
            } else {
                pick(engine().world.features_sh_quant8);
                sh_bounds_stride = 256;
            }
        } else if (sh_value_bits == 16) {
            auto pick = [&](auto& vq) {
                if (!vq.initialized()) return;
                vp_opt = DeviceVector<uint8_t>(vq.packed_ptr(), vq.packed_bytes());
                vb_opt = DeviceVector<float2>(vq.bounds_ptr(), vq.n_bounds);
            };
            if (engine().world.features_sh_quant16_fpbo.initialized()) {
                pick(engine().world.features_sh_quant16_fpbo);
                sh_bounds_stride = 0;  // FPBO layout
            } else {
                pick(engine().world.features_sh_quant16);
                sh_bounds_stride = 256;
            }
        }
        // Grad-quant path: block-wise requantize-accumulate projection backward
        // into engine().grad.*_q; with 3dgut or fp32_geometry, means/quats/scales
        // add onto the fp32 v_splats_w_out instead.
        if (grad_q) {
            GradQuantBuffers gq;
            auto& g = engine().grad;
            if (g.means_q.initialized())       { gq.means_packed  = g.means_q.packed_ptr();       gq.means_bounds  = g.means_q.bounds_ptr(); }
            if (g.quats_q.initialized())       { gq.quats_packed  = g.quats_q.packed_ptr();       gq.quats_bounds  = g.quats_q.bounds_ptr(); }
            if (g.scales_q.initialized())      { gq.scales_packed = g.scales_q.packed_ptr();      gq.scales_bounds = g.scales_q.bounds_ptr(); }
            if (g.opacities_q.initialized())   { gq.opac_packed   = g.opacities_q.packed_ptr();   gq.opac_bounds   = g.opacities_q.bounds_ptr(); }
            if (g.features_dc_q.initialized()) { gq.dc_packed     = g.features_dc_q.packed_ptr(); gq.dc_bounds     = g.features_dc_q.bounds_ptr(); }
            if (g.features_sh_q.initialized()) { gq.sh_packed     = g.features_sh_q.packed_ptr(); gq.sh_bounds     = g.features_sh_q.bounds_ptr(); }
            auto call_qg = [&](auto fn) {
                fn(engine().cur_num_splats, engine_color(), engine().fwd.splats_w,
                   engine().camera.viewmats, engine().camera.intrins,
                   (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                   engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                   engine().fwd.camera_ids, engine().fwd.gaussian_ids, engine().fwd.aabb,
                   v_splats_s_out, v_splats_w_out, gq,
                   vp_opt, vb_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
            };
            if (engine().primitive == "3dgs")       call_qg(projection_3dgs_backward_quantgrad);
            else if (engine().primitive == "mip")   call_qg(projection_mip_backward_quantgrad);
            else if (engine_primitive_eval3d(engine().primitive)) call_qg(projection_3dgut_backward_quantgrad);
            else throw std::runtime_error("grad-quant projection backward: unknown primitive: " + engine().primitive);
        } else if (engine().primitive == "3dgs") {
            projection_3dgs_backward(
                engine().cur_num_splats, engine_color(), engine().fwd.splats_w,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                engine().fwd.camera_ids, engine().fwd.gaussian_ids,
                engine().fwd.aabb, v_splats_s_out, v_splats_w_out, nullptr,
                vp_opt, vb_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
        } else if (engine().primitive == "mip") {
            projection_mip_backward(
                engine().cur_num_splats, engine_color(), engine().fwd.splats_w,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                engine().fwd.camera_ids, engine().fwd.gaussian_ids,
                engine().fwd.aabb, v_splats_s_out, v_splats_w_out, nullptr,
                vp_opt, vb_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
        } else if (engine_primitive_eval3d(engine().primitive)) {
            projection_3dgut_backward(
                engine().cur_num_splats, engine_color(), engine().fwd.splats_w,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                engine().fwd.camera_ids, engine().fwd.gaussian_ids,
                engine().fwd.aabb, v_splats_s_out, v_splats_w_out, nullptr,
                vp_opt, vb_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
        }
    }
}


// Backward from caller-supplied output cotangents (the vjp seed), bypassing the
// loss computation entirely. Mirrors the old per-kernel
// renderer.backward(v_render_colors, v_render_Ts): copies host (or device)
// v_render_* into pool buffers, then runs the shared raster + projection
// backward. Per-splat gradients land in engine().grad.* (read back with
// engine_copy_grads_to_host). forward_3dgs must have run first.
void engine_backward_from_render_grad(
    const float* v_render_rgb,    // [C, H, W, 3]
    const float* v_render_depth,  // [C, H, W]
    const float* v_render_Ts      // [C, H, W]
) {
    if (std::get<0>(engine().fwd.renders).data_ptr() == nullptr)
        throw std::runtime_error("engine_backward_from_render_grad: forward_3dgs must be called first");

    // Cotangent-injection / grad-readback path: keep grad fp32 so host readback
    // (engine_copy_grads_to_host) sees dense buffers, not the packed codec.
    engine().grad.quantize_grad = false;
    _alloc_grad_buffers();

    int64_t C = engine().camera.num;
    int64_t H = engine().camera.height;
    int64_t W = engine().camera.width;

    // Stage the cotangents into pool buffers. backend::MemcpyKind::Auto auto-detects
    // host vs device pointers (UVA), so the same entrypoint serves the
    // correctness path (CPU seeds) and the profiling path (CUDA seeds).
    DeviceTensor3D<float3> v_rgb_buf  = _pool_img<float3>(PoolSlot::EngVRgb,  C, H, W);
    DeviceTensor3D<float> v_depth_buf = _pool_img<float>(PoolSlot::EngVDepth, C, H, W);
    DeviceTensor3D<float> v_Ts_buf    = _pool_img<float>(PoolSlot::EngVTs,    C, H, W);
    backend::memcpy_sync(v_rgb_buf.data_ptr(),   v_render_rgb,
               (size_t)C * H * W * 3 * sizeof(float), backend::MemcpyKind::Auto);
    backend::memcpy_sync(v_depth_buf.data_ptr(), v_render_depth,
               (size_t)C * H * W * 1 * sizeof(float), backend::MemcpyKind::Auto);
    backend::memcpy_sync(v_Ts_buf.data_ptr(),    v_render_Ts,
               (size_t)C * H * W * 1 * sizeof(float), backend::MemcpyKind::Auto);

    DeviceTensor3D<float> accum_weight_map;  // empty: no loss-map weighting
    _engine_raster_proj_backward(v_rgb_buf, v_depth_buf, v_Ts_buf, accum_weight_map,
                                 DensifyAccumMode::None);
}


// loss_scale_min_pixels > 0 overrides num_loss_scales so the smallest image
// dimension halves down toward (not below) that count -- 2000 makes min dim
// 1999 one scale, 2000 two, 8000 four. Per step, so mixed resolutions adapt.
int engine_resolve_num_loss_scales(int num_loss_scales,
                                   int loss_scale_min_pixels,
                                   int64_t H, int64_t W) {
    if (loss_scale_min_pixels <= 0) return num_loss_scales;
    int64_t min_dim = std::min(H, W);
    int auto_scales = 1;
    if (min_dim >= (int64_t)loss_scale_min_pixels)
        auto_scales = (int)std::floor(
            std::log2((double)min_dim / (double)loss_scale_min_pixels)) + 2;
    // Clamp to the kernel's MAX_SCALES (see PerPixelLoss.cu) so extreme
    // resolutions saturate the scale count rather than throwing.
    return std::min(auto_scales, 4);
}


// Shared by engine_compute_loss_backward and engine_preview_loss_map: a host
// `map_out` stops after the per-pixel loss and copies the loss map there,
// before anything that mutates a gradient or an optimizer moment.
static std::map<std::string, float> _engine_loss(
    std::array<float, (int)LossWeightIndex::length> loss_weights,
    float w_ssim,
    int perceptual_loss,
    int num_loss_scales,
    int loss_scale_min_pixels,
    bool compute_loss_map,
    int loss_map_mode,
    float robust_edge_aware_quantile,
    float nms_falloff,
    bool loss_map_normalize,
    float loss_map_clip_quantile,
    float loss_map_power,
    int loss_map_accum_mode,
    float saturation_threshold,
    float overexposure_reg_weight,
    float color_shift_reg_weight,
    float color_shift_reg_beta,
    bool segment_and_ignore_mask,
    float* map_out  // host, [C, H, W]; null for a training step
) {
    const bool map_only = map_out != nullptr;
    // Validate that forward was run
    if (std::get<0>(engine().fwd.renders) .data_ptr() == nullptr)
        throw std::runtime_error("engine_compute_loss_backward: forward_3dgs must be called first");
    if (!engine().gt.has_gt)
        throw std::runtime_error("engine_compute_loss_backward: set_training_data must be called first");

    // Allocate and zero gradient buffers from pool
    if (!map_only) _alloc_grad_buffers();

    int64_t C = engine().camera.num;
    int64_t H = engine().camera.height;
    int64_t W = engine().camera.width;

    num_loss_scales = engine_resolve_num_loss_scales(
        num_loss_scales, loss_scale_min_pixels, H, W);

    // Pool-allocate intermediates for loss computation
    DeviceTensor3D<float> loss_map_buf = compute_loss_map ?
        _pool_img_zero<float>(PoolSlot::EngLossMap, C, H, W) : DeviceTensor3D<float>();

    // v_losses: constant vector [1, 0, 1, 1, ...] (1 for all, 0 for psnr slot).
    // Uploaded once per engine lifetime; the flag lives in EngineState so
    // engine_reset() clears it along with the buffer it describes.
    DeviceVector<float> v_losses_buf;
    v_losses_buf.resize(PoolSlot::EngVLosses, (int)LossIndex::length);
    if (!engine().v_losses_uploaded) {
        float h_v[(int)LossIndex::length];
        for (int i = 0; i < (int)LossIndex::length; i++) h_v[i] = 1.0f;
        h_v[(int)LossIndex::RgbPSNR] = 0.0f;
        backend::memcpy_sync(v_losses_buf.data_ptr(), h_v, sizeof(h_v), backend::MemcpyKind::HostToDevice);
        engine().v_losses_uploaded = true;
    }

    // Render outputs from forward pass (pool-backed, already populated)
    const BufferView<4> render_rgb = _engine_image_view(
        std::get<0>(engine().fwd.renders), engine().fwd.rgb_fmt);
    // Absent when the forward was told nothing reads it.
    const DeviceTensor3D<float> render_depth =
        _img_or_empty(std::get<1>(engine().fwd.renders).data_ptr(), C, H, W);
    const DeviceTensor3D<float> render_Ts(engine().fwd.render_Ts.data_ptr(), C, H, W);

    // Camera-space render normal (2DGS, or 3DGUT when asked); depth_normal is
    // derived below.
    const DeviceTensor3D<float3> render_normal =
        _img_or_empty(std::get<2>(engine().fwd.renders).data_ptr(), C, H, W);
    DeviceTensor3D<float3> depth_normal;

    // Distortion image D = W*S - C^2 from the forward, only the channels the
    // forward's dist_type emitted (depth always when active; rgb/normal
    // optional). Each present channel feeds the distortion regularizer in the
    // per-pixel loss, and its gradient flows to the raster backward (which
    // reconstructs S from D).
    const bool has_rgb_dist =
        std::get<0>(engine().fwd.distortions).data_ptr() != nullptr;
    const bool has_depth_dist =
        std::get<1>(engine().fwd.distortions).data_ptr() != nullptr;
    const bool has_normal_dist =
        std::get<2>(engine().fwd.distortions).data_ptr() != nullptr;
    const auto& dists = engine().fwd.distortions;
    const DeviceTensor3D<float3> rgb_dist = _img_or_empty(std::get<0>(dists).data_ptr(), C, H, W);
    const DeviceTensor3D<float> depth_dist = _img_or_empty(std::get<1>(dists).data_ptr(), C, H, W);
    const DeviceTensor3D<float3> normal_dist = _img_or_empty(std::get<2>(dists).data_ptr(), C, H, W);

    // Depth -> normal: derive depth_normal from rendered depth when gt_normal
    // is provided. Also needed (independently of gt_normal) by the
    // median-vs-depth-normal regularizer, which compares the median normal
    // against this depth normal.
    bool compute_depth_normal = (engine().gt.normal.data_ptr() != nullptr) ||
        loss_weights[(int)LossWeightIndex::MedianDepthNormalReg] > 0.0f ||
        (render_normal.data_ptr() != nullptr && loss_weights[(int)LossWeightIndex::NormalReg] > 0.0f);
    // bool is_ray_depth = (engine().primitive != "3dgs" && engine().primitive != "mip");
    bool is_ray_depth = true;
    if (compute_depth_normal) {
        depth_normal = _pool_img<float3>(PoolSlot::EngDepthNormal, C, H, W);
        depth_to_normal_forward(
            engine().camera.model_str,
        engine().camera.distortion_str,
            engine().camera.intrins,
            engine().camera.dist_coeffs,
            is_ray_depth,
            render_depth,
            depth_normal
        );
    }

    // Median depth (+ its normal) for the median-depth loss terms. Present
    // only when forward emitted it (output_median). The median normal is built
    // from the median depth the same way depth_normal is, and only when one of
    // the median-normal losses is active.
    DeviceTensor3D<float> median_depth;
    DeviceTensor3D<float3> median_normal;
    bool has_median = (engine().fwd.render_median.data_ptr() != nullptr);
    bool median_normal_active =
        loss_weights[(int)LossWeightIndex::MedianDepthNormalReg] > 0.0f ||
        loss_weights[(int)LossWeightIndex::MedianNormalSup] > 0.0f ||
        loss_weights[(int)LossWeightIndex::MedianRenderNormalReg] > 0.0f;
    if (has_median) {
        median_depth = DeviceTensor3D<float>(engine().fwd.render_median.data_ptr(), C, H, W);
        if (median_normal_active) {
            median_normal = _pool_img<float3>(PoolSlot::EngMedianNormal, C, H, W);
            depth_to_normal_forward(
                engine().camera.model_str,
        engine().camera.distortion_str,
                engine().camera.intrins,
                engine().camera.dist_coeffs,
                is_ray_depth,
                median_depth,
                median_normal
            );
        }
    }

    // The RGB distortion gradient is the depth one times w_rgb / (3 w_depth):
    // one mask, one normalizer. The raster backward derives it instead.
    const float w_rgb_dist = loss_weights[(int)LossWeightIndex::RgbDistReg];
    const float w_depth_dist = loss_weights[(int)LossWeightIndex::DepthDistReg];
    const bool derive_rgb_dist = has_rgb_dist && has_depth_dist && w_depth_dist != 0.0f;
    const float v_dist_rgb_per_depth =
        derive_rgb_dist ? w_rgb_dist / (3.0f * w_depth_dist) : 0.0f;

    std::vector<bool> needs_input_grad = {
        true,                                  // pred_rgb
        false,                                 // gt_rgb
        true,                                  // pred_depth
        engine().bilagrid_depth.enabled,       // gt_depth (true when bilagrid depth)
        true,                                  // pred_normal
        true,                                  // pred_depth_normal
        engine().bilagrid_normal.enabled,      // gt_normal (true when bilagrid normal)
        true,                                  // pred_transmittance
        has_rgb_dist && !derive_rgb_dist, has_depth_dist, has_normal_dist, // distortion
        has_median,                            // pred_median_depth
        has_median && median_normal_active,    // pred_median_normal
    };

    PerPixelGrads pixel_grads = {};

    // Allocate per-pixel gradient outputs. Once the appearance chain has its
    // float16 copy, only a distortion term reads the rasterizer's own colour
    // again, so without one v_rgb takes its buffer.
    if (engine().fwd.dist_type == DistortionType::None &&
        engine().fwd.raw_rgb16.data_ptr() != nullptr) {
        pixel_grads.v_render_rgb = engine().fwd.raw_rgb;
        engine().fwd.raw_rgb = DeviceTensor3D<float3>();
    } else {
        pixel_grads.v_render_rgb = _pool_img<float3>(PoolSlot::EngVRgb, C, H, W);
    }
    if (render_depth.data_ptr() != nullptr)
        pixel_grads.v_render_depth = _pool_img<float>(PoolSlot::EngVDepth, C, H, W);
    pixel_grads.v_render_Ts   = _pool_img<float>(PoolSlot::EngVTs,    C, H, W);
    if (compute_depth_normal) {
        pixel_grads.v_depth_normal = _pool_img<float3>(PoolSlot::EngVDepthNormal, C, H, W);
    }
    if (render_normal.data_ptr() != nullptr)
        pixel_grads.v_render_normal = _pool_img<float3>(PoolSlot::EngVRenderNormal, C, H, W);
    if (has_median) {
        pixel_grads.v_median_depth = _pool_img<float>(PoolSlot::EngVMedianDepth, C, H, W);
        if (median_normal_active)
            pixel_grads.v_median_normal = _pool_img<float3>(PoolSlot::EngVMedianNormal, C, H, W);
    }
    // GT-modality grads live at the GT's own resolution (which may differ
    // from render H, W). The per-pixel loss kernel bilinearly scatters into
    // these buffers via atomicAdd, and bilagrid backward then consumes them
    // at the GT's grid resolution. When the GT happens to match render shape
    // these allocations match the previous behavior exactly.
    if (engine().bilagrid_depth.enabled) {
        long Hd = engine().gt.depth.template size<1>();
        long Wd = engine().gt.depth.template size<2>();
        pixel_grads.v_ref_depth = _pool_img<float>(PoolSlot::EngVRefDepth, C, Hd, Wd);
    }
    if (engine().bilagrid_normal.enabled) {
        long Hn = engine().gt.normal.template size<1>();
        long Wn = engine().gt.normal.template size<2>();
        pixel_grads.v_ref_normal = _pool_img<float3>(PoolSlot::EngVRefNormal, C, Hn, Wn);
    }
    // Distortion gradient buffers (d loss / d D), consumed by the raster bwd.
    // RGB_D primitives: rgb + depth only; normal distortion grad stays null.
    if (has_rgb_dist && !derive_rgb_dist)
        pixel_grads.v_rgb_dist    = _pool_img<float3>(PoolSlot::EngVRgbDist,    C, H, W);
    if (has_depth_dist)
        pixel_grads.v_depth_dist  = _pool_img<float>(PoolSlot::EngVDepthDist,  C, H, W);
    if (has_normal_dist)
        pixel_grads.v_normal_dist = _pool_img<float3>(PoolSlot::EngVNormalDist, C, H, W);

    // --- Compute per-pixel losses + SSIM, get gradients ---
    const auto& e = engine();
    static const char* const fused_setting = spirula::env("INSTANTGS_FUSED_LOSS");
    static const bool enable_fusion = !fused_setting || fused_setting[0] != '0';
    static const bool force_strip = fused_setting && fused_setting[0] == '1' && !fused_setting[1];
    const bool instant_train = e.instant && e.in_train_step && !map_only;
    if (instant_train && force_strip && perceptual_loss == (int)PerceptualLoss::Ssim)
        perceptual_loss = (int)PerceptualLoss::InstantSsim3;
    const bool small_window = perceptual_loss == (int)PerceptualLoss::InstantSsim3;
    const bool instant_map = instant_train && loss_map_mode != 0 && e.instant->wants_error_map();
    if (instant_map && !compute_loss_map)
        loss_map_buf = _pool_img_zero<float>(PoolSlot::EngLossMap, C, H, W);

    // Map samples and auxiliary losses use the same 3x3 weights in the general kernel.
    const bool use_instant_loss = instant_train && enable_fusion && small_window &&
        num_loss_scales == 1 && !loss_map_buf.data_ptr() &&
        !has_rgb_dist && !has_depth_dist && !has_normal_dist && !compute_depth_normal &&
        !e.gt.has_mask && !e.calib_warp.enabled && !e.background.enabled && saturation_threshold <= 0.f &&
        !e.fwd.geometry_rgb.data_ptr() && !render_depth.data_ptr() && !render_normal.data_ptr() &&
        !e.bilagrid_depth.enabled && !e.bilagrid_normal.enabled && !has_median &&
        (render_rgb.elem_size == 2 || render_rgb.elem_size == 4) && e.gt.rgb.elem_size == 1 &&
        render_rgb.shape == e.gt.rgb.shape && render_rgb.data != pixel_grads.v_render_rgb.data_ptr() &&
        !e.gt.depth.data_ptr() && !e.gt.normal.data_ptr() &&
        std::all_of(loss_weights.begin() + (int)LossWeightIndex::YSupL1,
                    loss_weights.begin() + (int)LossWeightIndex::DepthSup, [](float x) { return x == 0.f; }) &&
        std::all_of(loss_weights.begin() + (int)LossWeightIndex::NormalReg, loss_weights.end(),
                    [](float x) { return x == 0.f; });
    LossValues lv{};
    bool fused_bt = false, weighted_rgb = false;
#ifndef SS_BACKEND_VULKAN
    const auto mode = (DensifyLossMapMode)loss_map_mode;
    fused_bt = instant_train && enable_fusion &&
        perceptual_loss == (int)PerceptualLoss::SsimBlurTolerant && num_loss_scales == 1 &&
        saturation_threshold <= 0.f && render_rgb.shape == e.gt.rgb.shape &&
        render_rgb.data != pixel_grads.v_render_rgb.data_ptr() &&
        !e.gt.depth.data_ptr() && !e.gt.normal.data_ptr() && !compute_depth_normal &&
        !e.bilagrid_depth.enabled && !e.bilagrid_normal.enabled && !has_median &&
        !has_rgb_dist && !has_depth_dist && !has_normal_dist && !render_normal.data_ptr() &&
        e.gt.has_mask == (e.gt.alpha.data_ptr() != nullptr) &&
        (!loss_map_buf.data_ptr() || (mode >= DensifyLossMapMode::LossFull &&
                                      mode <= DensifyLossMapMode::SsimStructure)) &&
        std::all_of(loss_weights.begin() + (int)LossWeightIndex::YSupL1,
                    loss_weights.begin() + (int)LossWeightIndex::DepthSup, [](float x) { return x == 0.f; }) &&
        std::all_of(loss_weights.begin() + (int)(e.gt.has_mask ? LossWeightIndex::AlphaSup :
                                                               LossWeightIndex::NormalReg),
                    loss_weights.end(), [](float x) { return x == 0.f; });
    if (fused_bt) {
        weighted_rgb = !e.calib_warp.active_this_step && color_shift_reg_weight == 0.f;
        lv = spirula::instant_rgb_bt(render_rgb, e.gt.rgb, as_view(e.gt.alpha),
            loss_weights[(int)LossWeightIndex::RgbSupL1], loss_weights[(int)LossWeightIndex::RgbSupL2],
            w_ssim, reinterpret_cast<float*>(pixel_grads.v_render_rgb.data_ptr()), loss_map_buf.data_ptr(), mode,
            weighted_rgb ? e.instant_pass_weight : 1.f, e.instant_pass_index);
        pixel_grads.v_render_Ts.zero();
        if (pixel_grads.v_render_depth.data_ptr()) pixel_grads.v_render_depth.zero();
    } else
#endif
    if (use_instant_loss) {
        const float l1 = loss_weights[(int)LossWeightIndex::RgbSupL1];
        const float l2 = loss_weights[(int)LossWeightIndex::RgbSupL2];
        float metrics[3];
        e.instant->rgb_loss(render_rgb.data, render_rgb.elem_size, static_cast<const uint8_t*>(e.gt.rgb.data),
                            reinterpret_cast<float*>(pixel_grads.v_render_rgb.data_ptr()), l1, l2, w_ssim, metrics);
        lv.rgb_loss = l1 * metrics[0] + l2 * metrics[1];
        lv.rgb_psnr = -10.f * std::log10(std::max(metrics[1], 1e-12f));
        lv.ssim = metrics[2];
        pixel_grads.v_render_Ts.zero();
    } else {
        if (instant_train) pixel_grads.instant_pass = e.instant_pass_index;
        lv = compute_multi_scale_per_pixel_losses(
            num_loss_scales,
            render_rgb,
            engine().gt.rgb,
            render_depth,
            engine().gt.depth,
            render_normal,
            depth_normal,
            engine().gt.normal,
            render_Ts,
            rgb_dist,
            depth_dist,
            normal_dist,
            median_depth,
            median_normal,
            engine().gt.alpha,
            engine().gt.has_mask,
            loss_weights,
            w_ssim,
            perceptual_loss,
            saturation_threshold,
            v_losses_buf,
            needs_input_grad,
            -1,  // num_train_images: -1 means use batch size
            DeviceVector<int64_t>(),  // camera_indices: null means identity
            loss_map_buf,
            loss_map_mode,
            robust_edge_aware_quantile,
            nms_falloff,
            pixel_grads,
            // The warped mask's 0 off the photo's edge is no label. A cut-out's
            // background is class 2 or 3 (DataManager), so 0 is free to mean ignore.
            segment_and_ignore_mask || engine().calib_warp.enabled
        );
    }

    // The one place the error map is conditioned, so the preview copy below
    // and the raster backward read the same picture; a learned-score step
    // divides it, unpowered, by the rendered score map for the bwd to average.
    DeviceTensor3D<float> score_fit;
    if (!map_only)
        score_fit = _img_or_empty(engine().fwd.render_score.data_ptr(), C, H, W);
    const bool has_map = compute_loss_map && loss_map_buf.data_ptr() != nullptr;
    if (has_map || instant_map)
        normalize_clip_map_inplace_tensor(loss_map_buf, loss_map_normalize,
                                          loss_map_clip_quantile,
                                          loss_map_power, score_fit);
    if (!map_only)
        engine().learned_score.ratio_map = has_map && score_fit.data_ptr() != nullptr;

    if (map_only) {
        backend::memcpy_sync(map_out,
                             loss_map_buf.data_ptr(),
                             (size_t)(C * H * W) * sizeof(float),
                             backend::MemcpyKind::DeviceToHost);
        return {};
    }

    _engine_calib_warp_after_loss(pixel_grads.v_render_rgb);

    // --- Color-shift regularizer (combined bilagrid + PPISP) ---
    // Inject the design-(1) gradient on v_render_rgb BEFORE either bilagrid /
    // PPISP bwd runs, so each transform's vjp routes the contribution to its
    // own parameter gradient. `pre` is the input to whichever of the two
    // ran first in fwd; `post` is the final post-both-transforms image, which
    // is still pointed to by engine().fwd.renders.rgb at this point (color
    // space bwd runs strictly after the PPISP/bilagrid hooks).
    {
        const bool bg_rgb_on = engine().bilagrid_rgb.enabled;
        const bool ppisp_on  = engine().ppisp.enabled;
        if (color_shift_reg_weight > 0.0f && (bg_rgb_on || ppisp_on)) {
            // "pre" is the input to the first forward transform that runs in
            // DISPLAY space, `post` being there too. With PPISP ahead of the
            // encode only the bilagrid qualifies; with neither, skip.
            const float* pre_ptr = nullptr;
            if (engine().ppisp.cur_run_before_color_space) {
                pre_ptr = bg_rgb_on
                    ? (const float*)engine().bilagrid_rgb.fwd_pre.data_ptr()
                    : nullptr;
            } else if (bg_rgb_on && ppisp_on) {
                pre_ptr = engine().ppisp.cur_run_before_bilagrid
                    ? (const float*)engine().ppisp.fwd_pre.data_ptr()
                    : (const float*)engine().bilagrid_rgb.fwd_pre.data_ptr();
            } else if (bg_rgb_on) {
                pre_ptr = (const float*)engine().bilagrid_rgb.fwd_pre.data_ptr();
            } else {
                pre_ptr = (const float*)engine().ppisp.fwd_pre.data_ptr();
            }
            const float* post_ptr =
                (const float*)std::get<0>(engine().fwd.renders).data_ptr();
            float* v_rgb_ptr = (float*)pixel_grads.v_render_rgb.data_ptr();
            if (pre_ptr != nullptr && post_ptr != nullptr && v_rgb_ptr != nullptr) {
                auto& cs = engine().color_shift_reg;
                if (!cs.initialized) {
                    cs.ema.resize(PoolSlot::EngColorShiftRegEma, 3);
                    cs.ema.zero();
                    cs.batch_sum.resize(PoolSlot::EngColorShiftRegBatchSum, 3);
                    cs.batch_sum.zero();
                    cs.steps = 0;
                    cs.initialized = true;
                }
                cs.cur_weight = color_shift_reg_weight;
                cs.cur_beta   = color_shift_reg_beta;
                int N_pixels = (int)(C * H * W);
                color_shift_reg_step(
                    v_rgb_ptr, post_ptr, pre_ptr,
                    cs.ema.data_ptr(),
                    cs.batch_sum.data_ptr(),
                    N_pixels,
                    cs.cur_weight,
                    cs.cur_beta,
                    cs.steps,
                    /*stream=*/(backend::Stream)0);
                cs.steps += 1;
            }
        }
    }

    // Each pass returned a mean. Weight before appearance VJPs and geometry backward.
    if (e.instant && e.instant_pass_weight != 1.f) {
        const float weight = e.instant_pass_weight;
        auto scale = [weight](auto& g) {
            if (auto* p = g.data_ptr())
                ppisp_add_into_grad(nullptr, reinterpret_cast<float*>(p), weight,
                                    g.numel() * sizeof(*p) / sizeof(float), backend::kDefaultStream);
        };
        if (!weighted_rgb) scale(pixel_grads.v_render_rgb);
        if (!fused_bt) {
            scale(pixel_grads.v_render_Ts);
            scale(pixel_grads.v_render_depth);
        }
        scale(pixel_grads.v_render_normal);
        scale(pixel_grads.v_depth_normal);
        scale(pixel_grads.v_median_depth);
        scale(pixel_grads.v_median_normal);
        scale(pixel_grads.v_ref_depth);
        scale(pixel_grads.v_ref_normal);
        scale(pixel_grads.v_rgb_dist);
        scale(pixel_grads.v_depth_dist);
        scale(pixel_grads.v_normal_dist);
        overexposure_reg_weight *= weight;
    }

    // Backward hooks, in the inverse of the forward order: each rewrites
    // v_render_rgb (post-<self> -> pre-<self>) so the next consumes the
    // rewrite. Depth/normal grids are GT-side, inside the bilagrid hook.
    auto _ppisp_bwd = [&]() {
        if (engine().ppisp.enabled) {
            _ensure_ppisp_optim_state();
            _engine_ppisp_backward_hook(pixel_grads.v_render_rgb);
        }
    };
    auto _bilagrid_bwd = [&]() {
        if (engine().bilagrid_rgb.enabled || engine().bilagrid_depth.enabled ||
            engine().bilagrid_normal.enabled) {
            _ensure_bilagrid_optim_state();
            _engine_bilagrid_backward_hook(
                pixel_grads.v_render_rgb,
                pixel_grads.v_ref_depth,
                pixel_grads.v_ref_normal);
        }
    };
    // --- Color space backward hook ---
    // Forward is render -> bg -> [PPISP] -> display encode -> bilagrid ->
    // [PPISP] -> loss, so it sits either after both hooks or between them.
    auto _color_space_bwd = [&]() {
        if (engine().color_space.splat_enabled)
            _engine_color_space_backward_hook(pixel_grads.v_render_rgb);
    };
    const bool fused = engine().appearance.fused;
    if (fused) {
        // The fused chain ends where the bilateral grid starts, so only a
        // PPISP after the grid is left outside it.
        if (engine().appearance.params.ppisp == AppearancePpisp::Off)
            _ppisp_bwd();
        _bilagrid_bwd();
        _engine_appearance_backward(pixel_grads.v_render_rgb,
                                    pixel_grads.v_render_Ts,
                                    overexposure_reg_weight);
    } else if (engine().ppisp.cur_run_before_color_space) {
        _bilagrid_bwd();
        _color_space_bwd();
        _ppisp_bwd();
    } else if (engine().ppisp.cur_run_before_bilagrid) {
        _bilagrid_bwd();
        _ppisp_bwd();
        _color_space_bwd();
    } else {
        _ppisp_bwd();
        _bilagrid_bwd();
        _color_space_bwd();
    }

    // --- Image-space overexposure regularization ---
    // Skipped under a blend: the blend backward applies it instead, on the
    // composite rather than on this pre-blend buffer.
    if (!fused && overexposure_reg_weight != 0.0f && !engine().background.enabled) {
        // Both buffers are in the splat working color space here. Whose
        // values v_render_rgb is the gradient OF is what picks between them:
        // the color-space bwd hook does not re-point fwd.renders.rgb.
        const BufferView<4> rgb_t =
            engine().ppisp.cur_run_before_color_space
                ? _engine_image_view(engine().ppisp.fwd_pre, PixelFormat::F32)
            : engine().color_space.splat_enabled
                ? _engine_image_view(engine().color_space.fwd_pre, PixelFormat::F32)
                : render_rgb;
        overexposure_grad_add(rgb_t, overexposure_reg_weight, pixel_grads.v_render_rgb);
    }

    // --- Background blend backward hook ---
    // After the color-space hook, per the forward order above. It ADDS the
    // blend's transmittance gradient into v_render_Ts, not overwrite.
    if (!fused && engine().background.enabled) {
        _engine_background_backward_hook(
            pixel_grads.v_render_rgb,
            pixel_grads.v_render_Ts,
            overexposure_reg_weight);
    }

    // Depth -> normal backward: propagate v_depth_normal grads into v_render_depth (in-place add)
    if (compute_depth_normal) {
        depth_to_normal_backward(
            engine().camera.model_str,
        engine().camera.distortion_str,
            engine().camera.intrins,
            engine().camera.dist_coeffs,
            is_ray_depth,
            render_depth,
            pixel_grads.v_depth_normal,
            pixel_grads.v_render_depth
        );
    }

    // Median depth -> normal backward: fold v_median_normal into v_median_depth
    // (in-place add), the same way as depth_normal above.
    if (has_median && median_normal_active) {
        depth_to_normal_backward(
            engine().camera.model_str,
        engine().camera.distortion_str,
            engine().camera.intrins,
            engine().camera.dist_coeffs,
            is_ray_depth,
            median_depth,
            pixel_grads.v_median_normal,
            pixel_grads.v_median_depth
        );
    }

    // --- Rasterization + projection backward ---
    // Build accum_weight_map from loss_map (pixel-space -> per-splat mapping in raster bwd)
    DeviceTensor3D<float> accum_weight_map;
    if (compute_loss_map) accum_weight_map = loss_map_buf;
    if (engine().instant && engine().in_train_step) {
        engine().instant->gradient(reinterpret_cast<const float*>(pixel_grads.v_render_rgb.data_ptr()),
                                   pixel_grads.v_render_depth.data_ptr(), pixel_grads.v_render_Ts.data_ptr(),
                                   instant_map ? loss_map_buf.data_ptr() : nullptr);
        if (engine().fwd.geometry_rgb.data_ptr()) {
            pixel_grads.v_render_rgb.zero();
            engine().fwd.raw_rgb = engine().fwd.geometry_rgb;
        }
    }
    if (!engine().instant || !engine().in_train_step || engine().fwd.geometry_rgb.data_ptr()) {
        _engine_raster_proj_backward(
            pixel_grads.v_render_rgb,
            pixel_grads.v_render_depth,
            pixel_grads.v_render_Ts,
            accum_weight_map,
            (DensifyAccumMode)loss_map_accum_mode,
            has_median ? pixel_grads.v_median_depth : DeviceTensor3D<float>(),
            pixel_grads.v_rgb_dist,
            pixel_grads.v_depth_dist,
            pixel_grads.v_normal_dist,
            v_dist_rgb_per_depth,
            pixel_grads.v_render_normal);
    }

    // --- Build loss dict for display ---
    auto sdiv = [](float x, float y) -> float { return y != 0.0f ? x / y : 0.0f; };

    std::map<std::string, float> loss_dict;
    if (instant_train && (small_window || perceptual_loss == (int)PerceptualLoss::SsimBlurTolerant))
        loss_dict["instantgs_ssim_window"] = small_window ? 3.f : 11.f;
    if (instant_map) loss_dict["instantgs_error_map"] = 1.f;
    if (use_instant_loss || fused_bt) loss_dict["instantgs_fused_loss"] = 1.f;
    loss_dict["psnr"] = lv.rgb_psnr;
    if (perceptual_loss == (int)PerceptualLoss::SCielab) {
        loss_dict["rgb_loss"] = lv.rgb_loss + w_ssim * kScielabLossPerDeltaE * lv.delta_e;
        loss_dict["delta_e"] = lv.delta_e;
    } else if (perceptual_loss == (int)PerceptualLoss::Flip) {
        loss_dict["rgb_loss"] = lv.rgb_loss + w_ssim * lv.flip;
        loss_dict["flip"] = lv.flip;
    } else {
        loss_dict["rgb_loss"] = lv.rgb_loss + w_ssim * (1.0f - lv.ssim);
        loss_dict["ssim"] = lv.ssim;
    }
    loss_dict["depth_loss"] = sdiv(lv.depth_sup,
        loss_weights[(int)LossWeightIndex::DepthSup]);
    loss_dict["normal_loss"] = sdiv(lv.normal_sup,
        loss_weights[(int)LossWeightIndex::NormalSup]);
    loss_dict["alpha_loss"] = sdiv(lv.alpha_sup,
        loss_weights[(int)LossWeightIndex::AlphaSup] + loss_weights[(int)LossWeightIndex::AlphaSupUnder]);
    loss_dict["normal_reg"] = sdiv(lv.normal_reg,
        loss_weights[(int)LossWeightIndex::NormalReg]);
    loss_dict["alpha_reg"] = sdiv(lv.alpha_reg,
        loss_weights[(int)LossWeightIndex::AlphaReg]);
    loss_dict["rgb_dist_reg"] = sdiv(lv.rgb_dist_reg,
        loss_weights[(int)LossWeightIndex::RgbDistReg]);
    loss_dict["depth_dist_reg"] = sdiv(lv.depth_dist_reg,
        loss_weights[(int)LossWeightIndex::DepthDistReg]);
    loss_dict["normal_dist_reg"] = sdiv(lv.normal_dist_reg,
        loss_weights[(int)LossWeightIndex::NormalDistReg]);
    loss_dict["mean_median_depth_loss"] = sdiv(lv.mean_median_depth_sup,
        loss_weights[(int)LossWeightIndex::MeanMedianDepthSup]);
    loss_dict["median_depth_normal_reg"] = sdiv(lv.median_depth_normal_reg,
        loss_weights[(int)LossWeightIndex::MedianDepthNormalReg]);
    loss_dict["median_normal_loss"] = sdiv(lv.median_normal_sup,
        loss_weights[(int)LossWeightIndex::MedianNormalSup]);
    loss_dict["median_render_normal_reg"] = sdiv(lv.median_render_normal_reg,
        loss_weights[(int)LossWeightIndex::MedianRenderNormalReg]);

    return loss_dict;
}


std::map<std::string, float> engine_compute_loss_backward(
    std::array<float, (int)LossWeightIndex::length> loss_weights,
    float w_ssim,
    int perceptual_loss,
    int num_loss_scales,
    int loss_scale_min_pixels,
    bool compute_loss_map,
    int loss_map_mode,
    float robust_edge_aware_quantile,
    float nms_falloff,
    bool loss_map_normalize,
    float loss_map_clip_quantile,
    float loss_map_power,
    int loss_map_accum_mode,
    float saturation_threshold,
    float overexposure_reg_weight,
    float color_shift_reg_weight,
    float color_shift_reg_beta,
    bool segment_and_ignore_mask
) {
    StepTimingScope timing(StepPart::Loss, StepScale::Pixels);
    return _engine_loss(loss_weights, w_ssim, perceptual_loss, num_loss_scales,
                        loss_scale_min_pixels, compute_loss_map, loss_map_mode,
                        robust_edge_aware_quantile, nms_falloff,
                        loss_map_normalize,
                        loss_map_clip_quantile, loss_map_power,
                        loss_map_accum_mode, saturation_threshold,
                        overexposure_reg_weight,
                        color_shift_reg_weight, color_shift_reg_beta,
                        segment_and_ignore_mask,
                        nullptr);
}


bool engine_preview_loss_map(const LossConfig& loss, float* out) {
    if (!loss.compute_loss_map || loss.loss_map_mode == 0) return false;
    if (!engine().gt.has_gt) return false;
    if (out == nullptr)
        throw std::runtime_error("engine_preview_loss_map: null destination");
    // The regularizer weights are dropped: each of them only ever adds to a
    // gradient this call does not compute.
    _engine_loss(loss.weights, loss.w_ssim, loss.perceptual_loss, loss.num_loss_scales,
                 loss.loss_scale_min_pixels, true, loss.loss_map_mode,
                 loss.robust_edge_aware_quantile, loss.nms_falloff,
                 loss.loss_map_normalize,
                 loss.loss_map_clip_quantile, loss.loss_map_power,
                 loss.loss_map_accum_mode, loss.saturation_threshold,
                 0.0f, 0.0f, 0.0f, loss.segment_and_ignore_mask, out);
    return true;
}
