// Vulkan implementation of the rasterization-forward launch API
// (kernels/raster/RasterizationFwd.cuh + RasterizationEval3DFwd.cuh). Mirrors the
// rasterize_to_pixels_*_fwd_tensor host wrappers; the device work runs
// shaders/rasterize_fwd.slang with distortion type / median output / score
// map / seam period / (eval3d) camera model as specialization constants.
// One workgroup per micro-tile, grid (I, tile_h * MACRO_Y, tile_w * MACRO_X).

#include <kernels/raster/RasterizationFwd.cuh>
#include <kernels/raster/RasterizationEval3DFwd.cuh>

#include "backend/vulkan/kernels/KernelCommon.h"

namespace {

// Mirrors RasterFwd2dParams in shaders/rasterize_fwd.slang.
struct RasterFwd2dParams {
    uint64_t s_screen;
    uint64_t tile_offsets, flatten_ids;
    uint64_t out_rgb, out_depth, out_T, out_last_ids;
    uint64_t dist_rgb, dist_depth, out_median;
    uint64_t score_io;
    uint32_t I, n_isects, width, height, tile_width, tile_height, macro_log2;
    uint32_t out_depth_on;
    float kernel_cut;
};
static_assert(sizeof(RasterFwd2dParams) == 128,
              "params layout must match the slang struct");

// Mirrors RasterFwd3dgutParams in shaders/rasterize_fwd.slang.
struct RasterFwd3dgutParams {
    uint64_t means, quats, scales, gaussian_ids;
    uint64_t s_screen;
    uint64_t viewmats, intrins, dist_coeffs, aabb;
    uint64_t tile_offsets, flatten_ids;
    uint64_t out_rgb, out_depth, out_normal, out_T, out_last_ids;
    uint64_t dist_rgb, dist_depth, dist_normal, out_median;
    uint64_t score_io;
    uint32_t I, N, n_isects, width, height, tile_width, tile_height,
        macro_log2;
    uint32_t out_depth_on, _pad0;
    uint64_t plane;
};
static_assert(sizeof(RasterFwd3dgutParams) == 22 * 8 + 10 * 4,
              "params layout must match the slang struct");

// Mirrors RasterScoreIO in shaders/rasterize_fwd.slang.
struct RasterScoreIO {
    uint64_t score, gaussian_ids, out;
    uint32_t N;
    float exponent, prior;
    uint32_t _pad0;
};
static_assert(sizeof(RasterScoreIO) == 3 * 8 + 4 * 4,
              "params layout must match the slang struct");

// The score map's inputs go through the params ring; 0 when it is off.
uint64_t score_io(const SplatScoreRender& score,
                  const DeviceVector<int32_t>& gaussian_ids,
                  int64_t num_splats) {
    if (!score.enabled()) return 0;
    RasterScoreIO io{};
    io.score = (uint64_t)score.score;
    io.gaussian_ids = vkk::or_fallback(gaussian_ids.data_ptr());
    io.out = (uint64_t)score.out;
    io.N = gaussian_ids.data_ptr() ? 0u : (uint32_t)num_splats;
    io.exponent = score.exponent;
    io.prior = score.prior;
    uint64_t addr = 0;
    void* mapped = nullptr;
    if (!backend::vk::params_alloc(sizeof(io), &addr, &mapped))
        throw std::runtime_error("Vulkan backend: params ring failed");
    std::memcpy(mapped, &io, sizeof(io));
    return addr;
}

struct RasterOutputs {
    RenderOutput::TensorTuple renders, distortions;
    DeviceTensor3D<float> render_Ts, render_median;
    DeviceTensor3D<int32_t> last_ids;
};

// kDistType: the DistortionType's index. DN / RGB_DN need a rendered normal.
uint32_t dist_spec(DistortionType dist_type, bool normals) {
    if (dist_has_normal(dist_type) && !normals)
        throw std::runtime_error(
            "rasterize_to_pixels_fwd: this primitive renders no normal "
            "distortion");
    return (uint32_t)dist_type;
}

RasterOutputs alloc_raster_outputs(int64_t batch, uint32_t image_height,
                                   uint32_t image_width,
                                   DistortionType dist_type,
                                   bool output_median, bool output_depth,
                                   bool normals = false) {
    RasterOutputs o;
    if (normals)
        RenderOutput::resize<RenderOutputType::RGB_DN>(
            o.renders, batch, image_height, image_width, PoolSlot::Renders,
            output_depth);
    else
        RenderOutput::resize<RenderOutputType::RGB_D>(
            o.renders, batch, image_height, image_width, PoolSlot::Renders,
            output_depth);
#define _SS_RESIZE_DIST(DT)                                                \
    if (dist_type == DistortionType::DT)                                   \
        RenderOutput::resizeDistortion<DistortionType::DT>(                \
            o.distortions, batch, image_height, image_width,               \
            PoolSlot::Distortions);
    _SS_RESIZE_DIST(D)
    _SS_RESIZE_DIST(RGB_D)
    _SS_RESIZE_DIST(DN)
    _SS_RESIZE_DIST(RGB_DN)
#undef _SS_RESIZE_DIST
    o.render_Ts.resize(PoolSlot::RenderTs, batch, image_height, image_width);
    o.last_ids.resize(PoolSlot::RenderLastIds, batch, image_height,
                      image_width);
    if (output_median)
        o.render_median.resize(PoolSlot::RenderMedian, batch, image_height,
                               image_width);
    return o;
}

// One workgroup per micro tile: the macro-tile grid scaled up by the
// 1 << macro_log2 micro tiles a macro tile spans on each axis.
void dispatch_raster(const char* entry, const backend::vk::SpecList& spec,
                     uint32_t I, uint32_t tile_width, uint32_t tile_height,
                     int macro_log2, double work, const void* params,
                     uint32_t params_size) {
    vkk::dispatch_ring_budgeted(entry, spec, I, tile_height << macro_log2,
                                tile_width << macro_log2, params, params_size,
                                work);
}

// The ring costs ~17 registers: its params loads are `strong`, so they cannot
// sink to their uses and the whole struct stays live from entry. Push
// constants land in constant memory and cost none.
void dispatch_raster_push(const char* entry,
                          const backend::vk::SpecList& spec, uint32_t I,
                          uint32_t tile_width, uint32_t tile_height,
                          int macro_log2, double work, const void* params,
                          uint32_t params_size) {
    vkk::dispatch_budgeted(entry, spec, I, tile_height << macro_log2,
                           tile_width << macro_log2, params, params_size,
                           work);
}

// Shared implementation of the 2D forward (Vanilla3DGS + MipSplatting: the
// antialiasing difference lives entirely in projection).
std::tuple<RenderOutput::TensorTuple, DeviceTensor3D<float>,
           DeviceTensor3D<int32_t>, RenderOutput::TensorTuple,
           DeviceTensor3D<float>>
launch_raster_2d_fwd(
    int64_t num_splats,
    const DeviceVector<int32_t>& gaussian_ids,
    std::vector<DeviceTensorFloat2D>& splats_s,
    const uint32_t image_width, const uint32_t image_height,
    const DeviceTensor3D<int32_t>& tile_offsets,
    const DeviceVector<int32_t>& flatten_ids,
    int macro_log2,
    DistortionType dist_type, bool output_median, bool output_depth,
    const SplatScoreRender& score, float kernel_cut, float wrap_x) {
    const int64_t batch = tile_offsets.size<0>();
    const uint32_t tile_height = (uint32_t)tile_offsets.size<1>();
    const uint32_t tile_width = (uint32_t)tile_offsets.size<2>();

    RasterOutputs o = alloc_raster_outputs(batch, image_height, image_width,
                                           dist_type, output_median,
                                           output_depth);

    Vanilla3DGS<0>::ScreenBuffer sb(splats_s);

    RasterFwd2dParams p{};
    p.s_screen = (uint64_t)sb.raw_data();
    p.tile_offsets = (uint64_t)tile_offsets.data_ptr();
    p.flatten_ids = (uint64_t)flatten_ids.data_ptr();
    p.out_rgb = (uint64_t)std::get<0>(o.renders).data_ptr();
    p.out_depth = vkk::or_fallback(std::get<1>(o.renders).data_ptr());
    p.out_depth_on = output_depth ? 1u : 0u;
    p.out_T = (uint64_t)o.render_Ts.data_ptr();
    p.out_last_ids = (uint64_t)o.last_ids.data_ptr();
    p.dist_rgb = (uint64_t)std::get<0>(o.distortions).data_ptr();
    p.dist_depth = (uint64_t)std::get<1>(o.distortions).data_ptr();
    p.out_median = (uint64_t)o.render_median.data_ptr();
    p.score_io = score_io(score, gaussian_ids, num_splats);
    p.I = (uint32_t)batch;
    p.n_isects = (uint32_t)flatten_ids.size();
    p.width = image_width;
    p.height = image_height;
    p.tile_width = tile_width;
    p.tile_height = tile_height;
    p.macro_log2 = (uint32_t)macro_log2;
    p.kernel_cut = kernel_cut;

    // Spec IDs as in the 3dgut entry, with kWrapX at ID 9.
    const bool packed = score.enabled() && gaussian_ids.data_ptr();
    backend::vk::SpecList spec{0u, dist_spec(dist_type, false),
                               output_median ? 1u : 0u, packed ? 1u : 0u,
                               score.enabled() ? 1u : 0u, 0u, 0u, 0u,
                               0u, vkk::f32_spec(wrap_x > 0.0f ? wrap_x : 0.0f)};
    dispatch_raster_push("rasterize_fwd.rasterize_fwd_2d", spec,
                         (uint32_t)batch, tile_width, tile_height, macro_log2,
                         vkk::raster_work(p.n_isects, macro_log2, batch,
                                          image_width, image_height),
                         &p, sizeof(p));

    return std::make_tuple(o.renders, o.render_Ts, o.last_ids, o.distortions,
                           o.render_median);
}

}  // namespace

/* API definitions matching kernels/raster/RasterizationFwd.cuh */

std::tuple<
    RenderOutput::TensorTuple,  // renders
    DeviceTensor3D<float>,  // transmittances
    DeviceTensor3D<int32_t>,  // last_ids
    RenderOutput::TensorTuple,  // distortions, optional
    DeviceTensor3D<float>  // median depth, optional
> rasterize_to_pixels_3dgs_fwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    SplatScoreRender score,
    float kernel_cut,
    float wrap_x
) {
    // The 2D fragment reads only the screen buffer (as in the CUDA path);
    // num_splats / gaussian_ids reach the kernel for the score map alone.
    (void)splats_w;
    return launch_raster_2d_fwd(num_splats, gaussian_ids, splats_s, image_width,
                                image_height, tile_offsets, flatten_ids,
                                macro_log2, dist_type, output_median,
                                output_depth, score, kernel_cut, wrap_x);
}

std::tuple<
    RenderOutput::TensorTuple,  // renders
    DeviceTensor3D<float>,  // transmittances
    DeviceTensor3D<int32_t>,  // last_ids
    RenderOutput::TensorTuple,  // distortions, optional
    DeviceTensor3D<float>  // median depth, optional
> rasterize_to_pixels_mip_fwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    SplatScoreRender score,
    float kernel_cut,
    float wrap_x
) {
    (void)splats_w;
    return launch_raster_2d_fwd(num_splats, gaussian_ids, splats_s, image_width,
                                image_height, tile_offsets, flatten_ids,
                                macro_log2, dist_type, output_median,
                                output_depth, score, kernel_cut, wrap_x);
}

namespace {

// Vanilla3DGUT, or Vanilla2DGS when surfel: rgb + depth, + normal when
// normal (always with surfel).
std::tuple<RenderOutput::TensorTuple, DeviceTensor3D<float>,
           DeviceTensor3D<int32_t>, RenderOutput::TensorTuple,
           DeviceTensor3D<float>>
launch_raster_eval3d_fwd(
    bool surfel, bool normal,
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,  // [..., C, 4, 4]
    const DeviceVector<float4>& intrins,  // [..., C, 4], fx, fy, cx, cy
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    SplatScoreRender score,
    float4* plane
) {
    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion, true);

    const int64_t batch = tile_offsets.size<0>();
    const uint32_t tile_height = (uint32_t)tile_offsets.size<1>();
    const uint32_t tile_width = (uint32_t)tile_offsets.size<2>();

    RasterOutputs o = alloc_raster_outputs(batch, image_height, image_width,
                                           dist_type, output_median,
                                           output_depth, normal);

    Vanilla3DGUT<0>::WorldBuffer wb(splats_w);
    Vanilla3DGUT<0>::ScreenBuffer sb(splats_s);

    RasterFwd3dgutParams p{};
    p.means = (uint64_t)wb.raw_data(0);
    p.quats = (uint64_t)wb.raw_data(1);
    p.scales = (uint64_t)wb.raw_data(2);
    p.gaussian_ids = (uint64_t)gaussian_ids.data_ptr();
    p.s_screen = (uint64_t)sb.raw_data();
    p.viewmats = (uint64_t)viewmats.data_ptr();
    p.intrins = (uint64_t)intrins.data_ptr();
    p.dist_coeffs = vkk::or_fallback(dist_coeffs.data_ptr());
    p.aabb = (uint64_t)aabb.data_ptr();
    p.tile_offsets = (uint64_t)tile_offsets.data_ptr();
    p.flatten_ids = (uint64_t)flatten_ids.data_ptr();
    p.out_rgb = (uint64_t)std::get<0>(o.renders).data_ptr();
    p.out_depth = vkk::or_fallback(std::get<1>(o.renders).data_ptr());
    p.out_depth_on = output_depth ? 1u : 0u;
    p.plane = vkk::or_fallback(plane);
    p.out_normal = vkk::or_fallback(std::get<2>(o.renders).data_ptr());
    p.out_T = (uint64_t)o.render_Ts.data_ptr();
    p.out_last_ids = (uint64_t)o.last_ids.data_ptr();
    p.dist_rgb = (uint64_t)std::get<0>(o.distortions).data_ptr();
    p.dist_depth = (uint64_t)std::get<1>(o.distortions).data_ptr();
    p.dist_normal = (uint64_t)std::get<2>(o.distortions).data_ptr();
    p.out_median = (uint64_t)o.render_median.data_ptr();
    p.score_io = score_io(score, gaussian_ids, num_splats);
    p.I = (uint32_t)batch;
    // packed mode passes gaussian_ids and N stays 0 (never read); the
    // non-packed projection layout uses cur_num_splats per camera stride
    p.N = gaussian_ids.data_ptr() ? 0u : (uint32_t)num_splats;
    p.n_isects = (uint32_t)flatten_ids.size();
    p.width = image_width;
    p.height = image_height;
    p.tile_width = tile_width;
    p.tile_height = tile_height;
    p.macro_log2 = (uint32_t)macro_log2;

    // Spec IDs: 0 = camera model, 1 = dist type, 2 = median,
    // 3 = kRasterPacked (gaussian_ids present), 4 = score map, 5 = kSurfel,
    // 6 = kNormal, 7 = plane, 8 = distortion tier.
    backend::vk::SpecList spec{cd.cam, dist_spec(dist_type, normal),
                               output_median ? 1u : 0u,
                               gaussian_ids.data_ptr() ? 1u : 0u,
                               score.enabled() ? 1u : 0u, surfel ? 1u : 0u,
                               normal ? 1u : 0u, plane ? 1u : 0u, cd.dist};
    dispatch_raster("rasterize_fwd.rasterize_fwd_3dgut", spec,
                    (uint32_t)batch, tile_width, tile_height, macro_log2,
                    vkk::raster_work(p.n_isects, macro_log2, batch,
                                     image_width, image_height),
                    &p, sizeof(p));

    return std::make_tuple(o.renders, o.render_Ts, o.last_ids, o.distortions,
                           o.render_median);
}

}  // namespace

/* API definitions matching kernels/raster/RasterizationEval3DFwd.cuh */

std::tuple<
    RenderOutput::TensorTuple,  // renders
    DeviceTensor3D<float>,  // transmittances
    DeviceTensor3D<int32_t>,  // last_ids
    RenderOutput::TensorTuple,  // distortions, optional
    DeviceTensor3D<float>  // median depth, optional
> rasterize_to_pixels_3dgut_fwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,  // [..., C, 4, 4]
    const DeviceVector<float4>& intrins,  // [..., C, 4], fx, fy, cx, cy
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    SplatScoreRender score,
    float4* plane
) {
    return launch_raster_eval3d_fwd(
        false, false, num_splats, splats_w, splats_s, gaussian_ids, viewmats, intrins, camera_model, distortion, dist_coeffs, aabb, image_width, image_height, tile_offsets, flatten_ids, macro_log2, dist_type, output_median, output_depth, score, plane);
}

std::tuple<
    RenderOutput::TensorTuple,  // renders
    DeviceTensor3D<float>,  // transmittances
    DeviceTensor3D<int32_t>,  // last_ids
    RenderOutput::TensorTuple,  // distortions, optional
    DeviceTensor3D<float>  // median depth, optional
> rasterize_to_pixels_3dgut_normal_fwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,  // [..., C, 4, 4]
    const DeviceVector<float4>& intrins,  // [..., C, 4], fx, fy, cx, cy
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    SplatScoreRender score,
    float4* plane
) {
    return launch_raster_eval3d_fwd(
        false, true, num_splats, splats_w, splats_s, gaussian_ids, viewmats, intrins, camera_model, distortion, dist_coeffs, aabb, image_width, image_height, tile_offsets, flatten_ids, macro_log2, dist_type, output_median, output_depth, score, plane);
}

std::tuple<
    RenderOutput::TensorTuple,  // renders
    DeviceTensor3D<float>,  // transmittances
    DeviceTensor3D<int32_t>,  // last_ids
    RenderOutput::TensorTuple,  // distortions, optional
    DeviceTensor3D<float>  // median depth, optional
> rasterize_to_pixels_2dgs_fwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,  // [..., C, 4, 4]
    const DeviceVector<float4>& intrins,  // [..., C, 4], fx, fy, cx, cy
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    SplatScoreRender score,
    float4* plane
) {
    return launch_raster_eval3d_fwd(
        true, true, num_splats, splats_w, splats_s, gaussian_ids, viewmats, intrins, camera_model, distortion, dist_coeffs, aabb, image_width, image_height, tile_offsets, flatten_ids, macro_log2, dist_type, output_median, output_depth, score, plane);
}
