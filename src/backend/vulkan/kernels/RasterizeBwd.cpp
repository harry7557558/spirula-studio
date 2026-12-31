// Vulkan implementation of the rasterization-backward launch APIs
// (kernels/raster/RasterizationBwd.cuh + RasterizationEval3DBwd.cuh). Mirrors the
// rasterize_to_pixels_*_bwd_tensor host wrappers (v_splat zeros_pool /
// accum-weight / v_viewmats allocation) and dispatches
// shaders/rasterize_bwd.slang: one 32-thread workgroup per 8x8
// sub-tile, grid (I, tile_h*2, tile_w*2). Template axes become
// specialization constants (camera model, dist type, median, accum weight,
// viewmat grad, packed).

#include <kernels/raster/RasterizationBwd.cuh>
#include <kernels/raster/RasterizationEval3DBwd.cuh>

#include "backend/vulkan/kernels/KernelCommon.h"
#include "backend/vulkan/FloatAddSelector.h"

#include <optional>

namespace {

// Mirrors Raster2dBwdParams in shaders/rasterize_bwd.slang.
struct Raster2dBwdParams {
    uint64_t s_screen;
    uint64_t gaussian_ids, tile_offsets, flatten_ids;
    uint64_t render_Ts, last_ids;
    uint64_t out_rgb, out_depth, dist_rgb, dist_depth, awmap;
    uint64_t v_out_rgb, v_out_depth, v_render_Ts, v_median, v_dist_rgb,
        v_dist_depth;
    uint64_t v_s_screen;
    uint64_t o_accum_weight, o_accum_weight_den, o_max_weight;
    uint32_t I, N, n_isects, width, height, tile_width, tile_height, macro_log2;
    float v_dist_rgb_per_depth;
    uint32_t state_flags;
    float max_weight_scale;
    float kernel_cut;
};
static_assert(sizeof(Raster2dBwdParams) == 21 * 8 + 12 * 4,
              "params layout must match the slang struct");

// Mirrors Raster3dgutBwdParams.
struct Raster3dgutBwdParams {
    uint64_t means, quats, scales, s_screen, gaussian_ids;
    uint64_t viewmats, intrins, dist_coeffs, aabb;
    uint64_t tile_offsets, flatten_ids, render_Ts, last_ids;
    uint64_t out_rgb, out_depth, dist_rgb, dist_depth, awmap;
    uint64_t v_out_rgb, v_out_depth, v_render_Ts, v_median, v_dist_rgb,
        v_dist_depth;
    uint64_t out_normal, dist_normal, v_out_normal, v_dist_normal;
    uint64_t v_means, v_quats, v_scales, v_s_screen;
    uint64_t o_accum_weight, o_accum_weight_den, o_max_weight, v_viewmats;
    uint32_t I, N, n_isects, width, height, tile_width, tile_height, macro_log2;
    float v_dist_rgb_per_depth;
    uint32_t state_flags;
    float max_weight_scale;
    uint32_t _pad0;
    uint64_t v_plane;
};
static_assert(sizeof(Raster3dgutBwdParams) == 37 * 8 + 12 * 4,
              "params layout must match the slang struct");

// kDistType: the DistortionType's index. DN / RGB_DN need a rendered normal.
uint32_t dist_spec_bwd(DistortionType dist_type, bool normals) {
    if (dist_has_normal(dist_type) && !normals)
        throw std::runtime_error(
            "rasterize_to_pixels_bwd: this primitive renders no normal "
            "distortion");
    return (uint32_t)dist_type;
}

// rasterize_bwd.slang's kRbDepthBound / kRbDistRgbFromDepth / kRbNormalBound.
uint32_t raster_bwd_state_flags(
    const RenderOutput::TensorTuple& render_outputs,
    const RenderOutput::TensorTuple& v_render_outputs,
    const std::optional<RenderOutput::TensorTuple>& v_distortion_outputs) {
    uint32_t f = 0;
    if (std::get<1>(render_outputs).data_ptr() &&
        std::get<1>(v_render_outputs).data_ptr())
        f |= 1u;
    if (v_distortion_outputs.has_value() &&
        !std::get<0>(v_distortion_outputs.value()).data_ptr())
        f |= 2u;
    if (std::get<2>(v_render_outputs).data_ptr())
        f |= 4u;
    return f;
}

}  // namespace

/* API definition matching kernels/raster/RasterizationBwd.cuh */

std::tuple<
    std::vector<DeviceTensorFloat2D>, std::vector<DeviceTensorFloat2D>,
    DeviceVector<float>
> rasterize_to_pixels_3dgs_bwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    const DeviceTensor3D<float> render_Ts,
    const DeviceTensor3D<int32_t> last_ids,
    RenderOutput::TensorTuple render_outputs_tuple,
    std::optional<RenderOutput::TensorTuple> distortion_fwd_outputs,
    DistortionType dist_type,
    DeviceTensor3D<float> accum_weight_map,
    DensifyAccumMode accum_mode,
    DeviceVector<float> max_weight,
    float max_weight_scale,
    float kernel_cut,
    float wrap_x,
    RenderOutput::TensorTuple v_render_outputs,
    const DeviceTensor3D<float> v_render_Ts,
    const DeviceTensor3D<float> v_median,
    std::optional<RenderOutput::TensorTuple> v_distortion_outputs,
    float v_dist_rgb_per_depth,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_w,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_s
) {
    const uint32_t spec_dist = dist_spec_bwd(dist_type, false);
    if (accum_weight_map.data_ptr() == nullptr)
        accum_mode = DensifyAccumMode::None;
    const bool aw = accum_any(accum_mode);
    const bool md = v_median.data_ptr() != nullptr;
    const bool packed = gaussian_ids.data_ptr() != nullptr;
    const bool mw = max_weight.data_ptr() != nullptr;

    // Opens the raster-backward phase: the screen-gradient buffer below shares
    // the tile intersector's arena (POOL_ALIAS_TABLE, core/PoolSlots.h).
    const size_t aw_span = aw
        ? DevicePool::arena_span({(size_t)num_splats * accum_lanes(accum_mode) * sizeof(float)})
        : 0;
    pool_begin_phase(PoolPhase::RasterBwd,
                     (v_splats_s.has_value() ? 0 : pool_arena_span_like(splats_s)) + aw_span);
    if (!v_splats_w.has_value())
        v_splats_w = Vanilla3DGS<0>::WorldBuffer::zeros_pool(
            splats_w, PoolSlot::RasterBwdVWorld);
    if (!v_splats_s.has_value())
        v_splats_s = Vanilla3DGS<0>::ScreenBuffer::zeros_pool(
            splats_s, PoolSlot::RasterBwdVScreen);
    DeviceVector<float> o_accum_weight;
    if (aw) {
        o_accum_weight.resize_reused(PoolSlot::RasterBwdAccumWeight,
                                     num_splats * accum_lanes(accum_mode));
        o_accum_weight.zero();
    }

    const uint32_t I = (uint32_t)render_Ts.size<0>();
    const uint32_t tile_height = (uint32_t)tile_offsets.size<1>();
    const uint32_t tile_width = (uint32_t)tile_offsets.size<2>();
    const uint32_t n_isects = (uint32_t)flatten_ids.size();

    if (n_isects > 0) {
        Vanilla3DGS<0>::ScreenBuffer sb(splats_s);
        Vanilla3DGS<0>::ScreenBuffer vsb(v_splats_s.value());

        Raster2dBwdParams p{};
        p.s_screen = (uint64_t)sb.raw_data();
        p.gaussian_ids = vkk::or_fallback(gaussian_ids.data_ptr());
        p.tile_offsets = (uint64_t)tile_offsets.data_ptr();
        p.flatten_ids = (uint64_t)flatten_ids.data_ptr();
        p.render_Ts = (uint64_t)render_Ts.data_ptr();
        p.last_ids = (uint64_t)last_ids.data_ptr();
        p.out_rgb = (uint64_t)std::get<0>(render_outputs_tuple).data_ptr();
        p.out_depth = vkk::or_fallback(std::get<1>(render_outputs_tuple).data_ptr());
        if (distortion_fwd_outputs.has_value()) {
            p.dist_rgb = vkk::or_fallback(
                std::get<0>(distortion_fwd_outputs.value()).data_ptr());
            p.dist_depth = vkk::or_fallback(
                std::get<1>(distortion_fwd_outputs.value()).data_ptr());
        } else {
            p.dist_rgb = vkk::null_fallback();
            p.dist_depth = vkk::null_fallback();
        }
        p.awmap = vkk::or_fallback(accum_weight_map.data_ptr());
        p.v_out_rgb = (uint64_t)std::get<0>(v_render_outputs).data_ptr();
        p.v_out_depth = vkk::or_fallback(std::get<1>(v_render_outputs).data_ptr());
        p.v_render_Ts = (uint64_t)v_render_Ts.data_ptr();
        p.v_median = vkk::or_fallback(v_median.data_ptr());
        if (v_distortion_outputs.has_value()) {
            p.v_dist_rgb = vkk::or_fallback(
                std::get<0>(v_distortion_outputs.value()).data_ptr());
            p.v_dist_depth = vkk::or_fallback(
                std::get<1>(v_distortion_outputs.value()).data_ptr());
        } else {
            p.v_dist_rgb = vkk::null_fallback();
            p.v_dist_depth = vkk::null_fallback();
        }
        p.v_dist_rgb_per_depth = v_dist_rgb_per_depth;
        p.state_flags = raster_bwd_state_flags(render_outputs_tuple,
                                               v_render_outputs,
                                               v_distortion_outputs);
        p.v_s_screen = (uint64_t)vsb.raw_data();
        p.o_accum_weight = vkk::or_fallback(o_accum_weight.data_ptr());
        p.o_accum_weight_den = vkk::or_fallback(
            accum_mode == DensifyAccumMode::Avg
                ? o_accum_weight.data_ptr() + num_splats : nullptr);
        p.o_max_weight = vkk::or_fallback(max_weight.data_ptr());
        p.max_weight_scale = max_weight_scale;
        p.kernel_cut = kernel_cut;
        p.I = I;
        p.N = packed ? 0u : (uint32_t)num_splats;
        p.n_isects = n_isects;
        p.width = image_width;
        p.height = image_height;
        p.tile_width = tile_width;
        p.tile_height = tile_height;
        p.macro_log2 = (uint32_t)macro_log2;

        // Spec IDs as in the 3dgut entry, with kWrapX at ID 11.
        backend::vk::SpecList spec{0u,           spec_dist,
                                   md ? 1u : 0u, (uint32_t)accum_mode,
                                   0u,           packed ? 1u : 0u,
                                   mw ? 1u : 0u, 0u, 0u, 0u,
                                   0u, vkk::f32_spec(wrap_x > 0.0f ? wrap_x : 0.0f)};
        const backend::vk::FloatAddSizeScope fadd_size(
            backend::vk::float_add_raster_size(I, image_width, image_height));
        vkk::dispatch_ring_budgeted(
            "rasterize_bwd.rasterize_bwd_2d", spec, I,
            tile_height << macro_log2, tile_width << macro_log2, &p,
            sizeof(p),
            vkk::raster_work(n_isects, macro_log2, I, image_width,
                             image_height));
    }

    return std::make_tuple(v_splats_w.value(), v_splats_s.value(),
                           o_accum_weight);
}

namespace {

// Vanilla3DGUT, or Vanilla2DGS when surfel; normal renders one (always with surfel).
std::tuple<std::vector<DeviceTensorFloat2D>, std::vector<DeviceTensorFloat2D>,
           DeviceTensor2D<float>, DeviceVector<float>>
launch_raster_eval3d_bwd(
    bool surfel, bool normal,
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    const DeviceTensor3D<float> render_Ts,
    const DeviceTensor3D<int32_t> last_ids,
    RenderOutput::TensorTuple render_outputs,
    std::optional<RenderOutput::TensorTuple> distortion_fwd_outputs,
    DistortionType dist_type,
    DeviceTensor3D<float> loss_map,
    DeviceTensor3D<float> accum_weight_map,
    DensifyAccumMode accum_mode,
    DeviceVector<float> max_weight,
    float max_weight_scale,
    RenderOutput::TensorTuple v_render_outputs,
    const DeviceTensor3D<float> v_render_Ts,
    const DeviceTensor3D<float> v_median,
    std::optional<RenderOutput::TensorTuple> v_distortion_outputs,
    float v_dist_rgb_per_depth,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_w,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_s,
    bool need_viewmat_grad,
    const float4* v_plane
) {
    (void)loss_map;  // declared but unused by the CUDA kernel as well
    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion);
    const uint32_t spec_dist = dist_spec_bwd(dist_type, normal);
    if (accum_weight_map.data_ptr() == nullptr)
        accum_mode = DensifyAccumMode::None;
    const bool aw = accum_any(accum_mode);
    const bool md = v_median.data_ptr() != nullptr;
    const bool packed = gaussian_ids.data_ptr() != nullptr;
    const bool mw = max_weight.data_ptr() != nullptr;

    // Opens the raster-backward phase: the screen-gradient buffer below shares
    // the tile intersector's arena (POOL_ALIAS_TABLE, core/PoolSlots.h).
    const size_t aw_span = aw
        ? DevicePool::arena_span({(size_t)num_splats * accum_lanes(accum_mode) * sizeof(float)})
        : 0;
    pool_begin_phase(PoolPhase::RasterBwd,
                     (v_splats_s.has_value() ? 0 : pool_arena_span_like(splats_s)) + aw_span);
    if (!v_splats_w.has_value())
        v_splats_w = Vanilla3DGUT<0>::WorldBuffer::zeros_pool(
            splats_w, PoolSlot::RasterBwdVWorld);
    if (!v_splats_s.has_value())
        v_splats_s = Vanilla3DGUT<0>::ScreenBuffer::zeros_pool(
            splats_s, PoolSlot::RasterBwdVScreen);
    DeviceTensor2D<float> v_viewmats_buf;
    if (need_viewmat_grad) {
        const int64_t total = viewmats.numel() * 4;  // floats
        v_viewmats_buf.resize(PoolSlot::RasterBwdVViewmats, total, 1);
        v_viewmats_buf.zero();
    }
    DeviceVector<float> o_accum_weight;
    if (aw) {
        o_accum_weight.resize_reused(PoolSlot::RasterBwdAccumWeight,
                                     num_splats * accum_lanes(accum_mode));
        o_accum_weight.zero();
    }

    const uint32_t I = (uint32_t)render_Ts.size<0>();
    const uint32_t tile_height = (uint32_t)tile_offsets.size<1>();
    const uint32_t tile_width = (uint32_t)tile_offsets.size<2>();
    const uint32_t n_isects = (uint32_t)flatten_ids.size();

    if (n_isects > 0) {
        Vanilla3DGUT<0>::WorldBuffer wb(splats_w);
        Vanilla3DGUT<0>::ScreenBuffer sb(splats_s);
        Vanilla3DGUT<0>::WorldBuffer vwb(v_splats_w.value());
        Vanilla3DGUT<0>::ScreenBuffer vsb(v_splats_s.value());

        Raster3dgutBwdParams p{};
        p.means = (uint64_t)wb.raw_data(0);
        p.quats = (uint64_t)wb.raw_data(1);
        p.scales = (uint64_t)wb.raw_data(2);
        p.s_screen = (uint64_t)sb.raw_data();
        p.gaussian_ids = vkk::or_fallback(gaussian_ids.data_ptr());
        p.viewmats = (uint64_t)viewmats.data_ptr();
        p.intrins = (uint64_t)intrins.data_ptr();
        p.dist_coeffs = vkk::or_fallback(dist_coeffs.data_ptr());
        p.aabb = (uint64_t)aabb.data_ptr();
        p.tile_offsets = (uint64_t)tile_offsets.data_ptr();
        p.flatten_ids = (uint64_t)flatten_ids.data_ptr();
        p.render_Ts = (uint64_t)render_Ts.data_ptr();
        p.last_ids = (uint64_t)last_ids.data_ptr();
        p.out_rgb = (uint64_t)std::get<0>(render_outputs).data_ptr();
        p.out_depth = vkk::or_fallback(std::get<1>(render_outputs).data_ptr());
        p.out_normal = vkk::or_fallback(std::get<2>(render_outputs).data_ptr());
        p.v_plane = vkk::or_fallback(v_plane);
        p.v_out_normal = vkk::or_fallback(std::get<2>(v_render_outputs).data_ptr());
        if (distortion_fwd_outputs.has_value()) {
            p.dist_rgb = vkk::or_fallback(
                std::get<0>(distortion_fwd_outputs.value()).data_ptr());
            p.dist_depth = vkk::or_fallback(
                std::get<1>(distortion_fwd_outputs.value()).data_ptr());
            p.dist_normal = vkk::or_fallback(
                std::get<2>(distortion_fwd_outputs.value()).data_ptr());
        } else {
            p.dist_rgb = vkk::null_fallback();
            p.dist_depth = vkk::null_fallback();
            p.dist_normal = vkk::null_fallback();
        }
        p.awmap = vkk::or_fallback(accum_weight_map.data_ptr());
        p.v_out_rgb = (uint64_t)std::get<0>(v_render_outputs).data_ptr();
        p.v_out_depth = vkk::or_fallback(std::get<1>(v_render_outputs).data_ptr());
        p.v_render_Ts = (uint64_t)v_render_Ts.data_ptr();
        p.v_median = vkk::or_fallback(v_median.data_ptr());
        if (v_distortion_outputs.has_value()) {
            p.v_dist_rgb = vkk::or_fallback(
                std::get<0>(v_distortion_outputs.value()).data_ptr());
            p.v_dist_depth = vkk::or_fallback(
                std::get<1>(v_distortion_outputs.value()).data_ptr());
            p.v_dist_normal = vkk::or_fallback(
                std::get<2>(v_distortion_outputs.value()).data_ptr());
        } else {
            p.v_dist_rgb = vkk::null_fallback();
            p.v_dist_depth = vkk::null_fallback();
            p.v_dist_normal = vkk::null_fallback();
        }
        p.v_dist_rgb_per_depth = v_dist_rgb_per_depth;
        p.state_flags = raster_bwd_state_flags(render_outputs,
                                               v_render_outputs,
                                               v_distortion_outputs);
        p.v_means = (uint64_t)vwb.raw_data(0);
        p.v_quats = (uint64_t)vwb.raw_data(1);
        p.v_scales = (uint64_t)vwb.raw_data(2);
        p.v_s_screen = (uint64_t)vsb.raw_data();
        p.o_accum_weight = vkk::or_fallback(o_accum_weight.data_ptr());
        p.o_accum_weight_den = vkk::or_fallback(
            accum_mode == DensifyAccumMode::Avg
                ? o_accum_weight.data_ptr() + num_splats : nullptr);
        p.o_max_weight = vkk::or_fallback(max_weight.data_ptr());
        p.max_weight_scale = max_weight_scale;
        p.v_viewmats = vkk::or_fallback(v_viewmats_buf.data_ptr());
        p.I = I;
        p.N = packed ? 0u : (uint32_t)num_splats;
        p.n_isects = n_isects;
        p.width = image_width;
        p.height = image_height;
        p.tile_width = tile_width;
        p.tile_height = tile_height;
        p.macro_log2 = (uint32_t)macro_log2;

        // Spec IDs: cam(0), dist(1), median(2), accum(3), viewmat(4),
        // packed(5), max weight(6), surfel(7), normal(8), plane(9), distortion tier(10).
        backend::vk::SpecList spec{
            cd.cam,         spec_dist,
            md ? 1u : 0u,   (uint32_t)accum_mode,
            need_viewmat_grad ? 1u : 0u, packed ? 1u : 0u,
            mw ? 1u : 0u,   surfel ? 1u : 0u, normal ? 1u : 0u, v_plane ? 1u : 0u, cd.dist};
        // The nodepth body skips the colour VJP, which carries the normal.
        const char* entry =
            !v_plane && !normal && spec_dist == 0 && !md && (p.state_flags & 1u) == 0
            ? "rasterize_bwd_nodepth.rasterize_bwd_3dgut_nodepth"
            : "rasterize_bwd.rasterize_bwd_3dgut";
        vkk::dispatch_ring_budgeted(
            entry, spec, I,
            tile_height << macro_log2, tile_width << macro_log2, &p,
            sizeof(p),
            vkk::raster_work(n_isects, macro_log2, I, image_width,
                             image_height));
    }

    return std::make_tuple(v_splats_w.value(), v_splats_s.value(),
                           v_viewmats_buf, o_accum_weight);
}

}  // namespace

/* API definitions matching kernels/raster/RasterizationEval3DBwd.cuh */

std::tuple<
    std::vector<DeviceTensorFloat2D>, std::vector<DeviceTensorFloat2D>,
    DeviceTensor2D<float>,
    DeviceVector<float>
> rasterize_to_pixels_3dgut_bwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    const DeviceTensor3D<float> render_Ts,
    const DeviceTensor3D<int32_t> last_ids,
    RenderOutput::TensorTuple render_outputs,
    std::optional<RenderOutput::TensorTuple> distortion_fwd_outputs,
    DistortionType dist_type,
    DeviceTensor3D<float> loss_map,
    DeviceTensor3D<float> accum_weight_map,
    DensifyAccumMode accum_mode,
    DeviceVector<float> max_weight,
    float max_weight_scale,
    RenderOutput::TensorTuple v_render_outputs,
    const DeviceTensor3D<float> v_render_Ts,
    const DeviceTensor3D<float> v_median,
    std::optional<RenderOutput::TensorTuple> v_distortion_outputs,
    float v_dist_rgb_per_depth,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_w,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_s,
    bool need_viewmat_grad,
    const float4* v_plane
) {
    return launch_raster_eval3d_bwd(
        false, false, num_splats, splats_w, splats_s, gaussian_ids, viewmats, intrins, camera_model, distortion, dist_coeffs, aabb, image_width, image_height, tile_offsets, flatten_ids, macro_log2, render_Ts, last_ids, render_outputs, distortion_fwd_outputs, dist_type, loss_map, accum_weight_map, accum_mode, max_weight, max_weight_scale, v_render_outputs, v_render_Ts, v_median, v_distortion_outputs, v_dist_rgb_per_depth, v_splats_w, v_splats_s, need_viewmat_grad, v_plane);
}

std::tuple<
    std::vector<DeviceTensorFloat2D>, std::vector<DeviceTensorFloat2D>,
    DeviceTensor2D<float>,
    DeviceVector<float>
> rasterize_to_pixels_3dgut_normal_bwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    const DeviceTensor3D<float> render_Ts,
    const DeviceTensor3D<int32_t> last_ids,
    RenderOutput::TensorTuple render_outputs,
    std::optional<RenderOutput::TensorTuple> distortion_fwd_outputs,
    DistortionType dist_type,
    DeviceTensor3D<float> loss_map,
    DeviceTensor3D<float> accum_weight_map,
    DensifyAccumMode accum_mode,
    DeviceVector<float> max_weight,
    float max_weight_scale,
    RenderOutput::TensorTuple v_render_outputs,
    const DeviceTensor3D<float> v_render_Ts,
    const DeviceTensor3D<float> v_median,
    std::optional<RenderOutput::TensorTuple> v_distortion_outputs,
    float v_dist_rgb_per_depth,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_w,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_s,
    bool need_viewmat_grad,
    const float4* v_plane
) {
    return launch_raster_eval3d_bwd(
        false, true, num_splats, splats_w, splats_s, gaussian_ids, viewmats, intrins, camera_model, distortion, dist_coeffs, aabb, image_width, image_height, tile_offsets, flatten_ids, macro_log2, render_Ts, last_ids, render_outputs, distortion_fwd_outputs, dist_type, loss_map, accum_weight_map, accum_mode, max_weight, max_weight_scale, v_render_outputs, v_render_Ts, v_median, v_distortion_outputs, v_dist_rgb_per_depth, v_splats_w, v_splats_s, need_viewmat_grad, v_plane);
}

std::tuple<
    std::vector<DeviceTensorFloat2D>, std::vector<DeviceTensorFloat2D>,
    DeviceTensor2D<float>,
    DeviceVector<float>
> rasterize_to_pixels_2dgs_bwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    const DeviceTensor3D<float> render_Ts,
    const DeviceTensor3D<int32_t> last_ids,
    RenderOutput::TensorTuple render_outputs,
    std::optional<RenderOutput::TensorTuple> distortion_fwd_outputs,
    DistortionType dist_type,
    DeviceTensor3D<float> loss_map,
    DeviceTensor3D<float> accum_weight_map,
    DensifyAccumMode accum_mode,
    DeviceVector<float> max_weight,
    float max_weight_scale,
    RenderOutput::TensorTuple v_render_outputs,
    const DeviceTensor3D<float> v_render_Ts,
    const DeviceTensor3D<float> v_median,
    std::optional<RenderOutput::TensorTuple> v_distortion_outputs,
    float v_dist_rgb_per_depth,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_w,
    std::optional<std::vector<DeviceTensorFloat2D>> v_splats_s,
    bool need_viewmat_grad,
    const float4* v_plane
) {
    return launch_raster_eval3d_bwd(
        true, true, num_splats, splats_w, splats_s, gaussian_ids, viewmats, intrins, camera_model, distortion, dist_coeffs, aabb, image_width, image_height, tile_offsets, flatten_ids, macro_log2, render_Ts, last_ids, render_outputs, distortion_fwd_outputs, dist_type, loss_map, accum_weight_map, accum_mode, max_weight, max_weight_scale, v_render_outputs, v_render_Ts, v_median, v_distortion_outputs, v_dist_rgb_per_depth, v_splats_w, v_splats_s, need_viewmat_grad, v_plane);
}
