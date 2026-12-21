#include "kernels/projection/ProjectionFwd.cuh"

#include "kernels/projection/CameraVariants.cuh"
#include "primitives/ColorDispatch.cuh"

#include <core/Common.cuh>

#include <cooperative_groups.h>
namespace cg = cooperative_groups;


template<typename SplatPrimitive, CameraModelType camera_model,
         CameraDistortionType distortion>
void projection_fused_fwd_kernel_wrapper(
    cudaStream_t stream,
    const uint32_t C,
    const uint32_t N,
    typename SplatPrimitive::WorldBuffer splats_world,
    const float *__restrict__ viewmats, // [C, 4, 4]
    const float4 *__restrict__ intrins,  // [C, 4], fx, fy, cx, cy
    const CameraDistortionCoeffsBuffer dist_coeffs_buffer,
    const uint32_t image_width,
    const uint32_t image_height,
    // outputs
    uint2 *__restrict__ aabbs,          // [C, N] packed
    float *__restrict__ sorting_depths,  // [C, N, 1]
    float *__restrict__ radii,  // [N, 1]
    typename SplatPrimitive::ScreenBuffer splats_screen,
    const uint8_t* __restrict__ sh_value_packed,
    const float2* __restrict__ sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // sh_bounds_stride: cells per value-quant bound. 0 (default) = per-splat
    // block (256 * 3 * num_sh_buffer cells/bound, matching FPBO allocation).
    // 256 = per-cell block (non-FPBO value-quant allocation).
    const int64_t sh_bounds_stride
);



template<typename SplatPrimitive>
inline std::tuple<
    DeviceTensor2D<uint2>,   // aabb [C, N] packed, core/AabbQuant.cuh
    DeviceTensor2D<float>,   // sorting_depths [C, N]
    std::vector<DeviceTensorFloat2D>  // out splats
> launch_projection_fused_fwd_kernel(
    const int64_t N,
    const ColorBasis& color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const float* viewmats_ptr,  // [C, 4, 4]
    const float4* intrins_ptr,  // [C, 4]
    const uint32_t C,
    const uint32_t image_width,
    const uint32_t image_height,
    const CameraModelType camera_model,
    const CameraDistortionType distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    // SH VALUE-quant: packed bytes + per-cell-block bounds. When sh_value_bits
    // == 32 these are nullptr and the kernel takes its existing fp32 path.
    const uint8_t* sh_value_packed,
    const float2* sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    typename SplatPrimitive::WorldBuffer splats_world(in_splats);
    splats_world.set_color(color, num_sh_buffer);

    DeviceTensor2D<uint2> aabb;
    aabb.resize(PoolSlot::ProjAabb, C, N);
    DeviceTensor2D<float> sorting_depths;
    sorting_depths.resize(PoolSlot::ProjDepths, C, N);

    std::vector<DeviceTensorFloat2D> splats_screen = SplatPrimitive::ScreenBuffer::empty_pool(C*splats_world.size(), PoolSlot::ProjScreen);

    #define _LAUNCH_ARGS ( \
            (cudaStream_t)0, C, N, \
            splats_world, viewmats_ptr, intrins_ptr, dist_coeffs, \
            image_width, image_height, \
            aabb.data_ptr(), sorting_depths.data_ptr(), radii.data_ptr(), \
            splats_screen, \
            sh_value_packed, sh_value_bounds, num_sh_buffer, sh_value_bits, \
            sh_bounds_stride \
        )

    #define _DISPATCH(M, D) \
        if (camera_model == CameraModelType::M && distortion == CameraDistortionType::D) \
            projection_fused_fwd_kernel_wrapper<SplatPrimitive, \
                CameraModelType::M, CameraDistortionType::D> _LAUNCH_ARGS; else
    SS_FOR_EACH_FORWARD_CAMERA_VARIANT(_DISPATCH)
        throw std::runtime_error("Unsupported camera model / distortion tier");
    #undef _DISPATCH
    CHECK_DEVICE_ERROR(cudaGetLastError());

    #undef _LAUNCH_ARGS

    return std::make_tuple(aabb, sorting_depths, splats_screen);
}


// The forward for one primitive family; the exports below name each.
template<template<int> class PrimT>
static std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string& camera_model, const std::string& distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    const uint32_t C = (uint32_t)viewmats.size<0>();
    const float* vm = (const float*)viewmats.data_ptr();
    const float4* intr = intrins.data_ptr();
    const uint8_t* vp = sh_value_packed.has_value()
        ? sh_value_packed->data_ptr() : nullptr;
    const float2* vb = sh_value_bounds.has_value()
        ? sh_value_bounds->data_ptr() : nullptr;
    const uint32_t row = typename PrimT<0>::WorldBuffer(in_splats).row_coeffs(num_sh_buffer);
    return dispatch_color<PrimT>(color, row, [&](auto prim) {
        return launch_projection_fused_fwd_kernel<decltype(prim)>(
            num_splats, color, in_splats, vm, intr, C, image_width, image_height,
            cmt(camera_model), cdt(distortion), dist_coeffs, radii,
            vp, vb, num_sh_buffer, sh_value_bits, sh_bounds_stride);
    });
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_3dgs_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string camera_model, const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // SH value-bounds cell stride. 0 = FPBO per-splat-block layout
    // (256 * 3 * num_sh_buffer cells/bound). 256 = non-FPBO per-cell-block
    // layout. Plumbed unchanged from EngineForward.cpp.
    const int64_t sh_bounds_stride
) {
    return projection_forward<Vanilla3DGS>(
        num_splats, color, in_splats, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, radii, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_mip_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string camera_model, const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // SH value-bounds cell stride. 0 = FPBO per-splat-block layout
    // (256 * 3 * num_sh_buffer cells/bound). 256 = non-FPBO per-cell-block
    // layout. Plumbed unchanged from EngineForward.cpp.
    const int64_t sh_bounds_stride
) {
    return projection_forward<MipSplatting>(
        num_splats, color, in_splats, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, radii, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_3dgut_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string camera_model, const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // SH value-bounds cell stride. 0 = FPBO per-splat-block layout
    // (256 * 3 * num_sh_buffer cells/bound). 256 = non-FPBO per-cell-block
    // layout. Plumbed unchanged from EngineForward.cpp.
    const int64_t sh_bounds_stride
) {
    return projection_forward<Vanilla3DGUT>(
        num_splats, color, in_splats, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, radii, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_2dgs_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string camera_model, const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // SH value-bounds cell stride. 0 = FPBO per-splat-block layout
    // (256 * 3 * num_sh_buffer cells/bound). 256 = non-FPBO per-cell-block
    // layout. Plumbed unchanged from EngineForward.cpp.
    const int64_t sh_bounds_stride
) {
    return projection_forward<Vanilla2DGS>(
        num_splats, color, in_splats, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, radii, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}
