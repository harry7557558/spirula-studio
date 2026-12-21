#include "kernels/projection/ProjectionBwd.cuh"

#include "kernels/projection/CameraVariants.cuh"
#include "primitives/ColorDispatch.cuh"

#include <core/Common.cuh>
#include <optional>

#include <cooperative_groups.h>
namespace cg = cooperative_groups;


template<
    typename SplatPrimitive,
    CameraModelType camera_model,
    CameraDistortionType distortion
>
void projection_fused_bwd_kernel_wrapper(
    cudaStream_t stream,
    // fwd inputs
    const uint32_t C,
    const uint32_t N,
    typename SplatPrimitive::WorldBuffer splats_world,
    const float * viewmats, // [C, 4, 4]
    const float4 * intrins,  // [C, 4], fx, fy, cx, cy
    const CameraDistortionCoeffsBuffer dist_coeffs_buffer,
    const uint32_t image_width,
    const uint32_t image_height,
    // fwd outputs
    const int32_t * camera_ids,          // [nnz, 4]
    const int32_t * gaussian_ids,          // [nnz, 4]
    const uint2 * aabb,          // [C, N, 4]
    // grad outputs
    typename SplatPrimitive::ScreenBuffer v_splats_screen,
    // grad inputs
    typename SplatPrimitive::WorldBuffer v_splats_world,
    float * v_viewmats, // [C, 4, 4] optional
    // SH VALUE-quant (active when sh_value_bits != 32). Mirrors fwd kernel
    // args; the bwd uses them to evaluate v_dir against the codec'd SH.
    const uint8_t* sh_value_packed,
    const float2* sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
);


template<typename SplatPrimitive>
inline void launch_projection_projection_fused_bwd_kernel(
    // fwd inputs
    int64_t N,
    const ColorBasis& color,
    const std::vector<DeviceTensorFloat2D> &splats_world_tuple,
    const DeviceTensor2D<float4>& viewmats,  // [C, 4, 4]
    const DeviceVector<float4>& intrins,   // [C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const CameraModelType camera_model,
    const CameraDistortionType distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,  // [nnz] or null
    const DeviceVector<int32_t> gaussian_ids,  // [nnz] or null
    const DeviceTensor2D<uint2> aabb,  // [C, N]
    // grad outputs
    const std::vector<DeviceTensorFloat2D> v_splats_screen,
    // returns
    std::vector<DeviceTensorFloat2D> v_splats_world,
    DeviceTensor2D<float>* v_viewmats,
    // SH VALUE-quant args, plumbed through to project_vjp's SH read.
    const uint8_t* sh_value_packed,
    const float2* sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    typename SplatPrimitive::WorldBuffer splats_world(splats_world_tuple);
    splats_world.set_color(color, num_sh_buffer);
    uint32_t C = (uint32_t)viewmats.size<0>(); // number of cameras
    const float* viewmats_ptr = (const float*)viewmats.data_ptr();
    const float4* intrins_ptr = intrins.data_ptr();

    const bool is_packed = (camera_ids.data_ptr() && gaussian_ids.data_ptr());
    if (is_packed) {  // packed
        N = camera_ids.size();
        C = 1;
    }

    if (C*N == 0)
        return;

    // Packed forward that produced ZERO intersections (nnz == 0, e.g. a camera
    // whose frustum contains no splats) leaves camera_ids / gaussian_ids empty
    // and the [nnz, 1] aabb null. That is NOT non-packed mode -- without this
    // guard the null camera_ids would be misread as "non-packed", and the
    // kernel would index the null aabb over the (num_splats) C*N grid (illegal
    // memory access at ProjectionBwd_kernel.cuh:57). Non-packed mode always
    // passes a valid [C, N] aabb, so a null aabb here means "nothing to do".
    if (!is_packed && aabb.data_ptr() == nullptr)
        return;

    #define _LAUNCH_ARGS ( \
            (cudaStream_t)0, C, N, \
            splats_world, viewmats_ptr, intrins_ptr, dist_coeffs, \
            image_width, image_height, \
            camera_ids.data_ptr(), \
            gaussian_ids.data_ptr(), \
            aabb.data_ptr(), \
            v_splats_screen, \
            v_splats_world, \
            v_viewmats != nullptr ? v_viewmats->data_ptr() : nullptr, \
            sh_value_packed, sh_value_bounds, num_sh_buffer, sh_value_bits, \
            sh_bounds_stride \
        )

    #define _DISPATCH(M, D) \
        if (camera_model == CameraModelType::M && distortion == CameraDistortionType::D) \
            projection_fused_bwd_kernel_wrapper<SplatPrimitive, \
                CameraModelType::M, CameraDistortionType::D> _LAUNCH_ARGS; else
    SS_FOR_EACH_CAMERA_VARIANT(_DISPATCH)
        throw std::runtime_error("Unsupported camera model / distortion tier");
    #undef _DISPATCH
    CHECK_DEVICE_ERROR(cudaGetLastError());

    #undef _LAUNCH_ARGS

}



// The backward for one primitive family; the exports below name each.
template<template<int> class PrimT>
static void projection_backward(
    // fwd inputs
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &splats_world,
    const DeviceTensor2D<float4>& viewmats,  // [C, 4, 4]
    const DeviceVector<float4>& intrins,   // [C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string& camera_model,
    const std::string& distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,  // [nnz] or null
    const DeviceVector<int32_t> gaussian_ids,  // [nnz] or null
    const DeviceTensor2D<uint2> aabb,  // [C, N]
    // grad outputs
    const std::vector<DeviceTensorFloat2D> &v_splats_screen,
    // returns
    const std::vector<DeviceTensorFloat2D> &v_splats_world,
    DeviceTensor2D<float>* v_viewmats,
    // SH VALUE-quant. Nulls + sh_value_bits=32 leaves the bwd on the fp32
    // SH path (callers without value-quant active pass std::nullopt + 32).
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    const uint8_t* vp = sh_value_packed.has_value()
        ? sh_value_packed->data_ptr() : nullptr;
    const float2* vb = sh_value_bounds.has_value()
        ? sh_value_bounds->data_ptr() : nullptr;
    const uint32_t row = typename PrimT<0>::WorldBuffer(splats_world).row_coeffs(num_sh_buffer);
    dispatch_color<PrimT>(color, row, [&](auto prim) {
        launch_projection_projection_fused_bwd_kernel<decltype(prim)>(
            num_splats, color, splats_world, viewmats, intrins, image_width, image_height,
            cmt(camera_model), cdt(distortion), dist_coeffs,
            camera_ids, gaussian_ids, aabb, v_splats_screen, v_splats_world, v_viewmats,
            vp, vb, num_sh_buffer, sh_value_bits, sh_bounds_stride);
    });
}

/*[AutoHeaderGeneratorExport]*/
void projection_3dgs_backward(
    // fwd inputs
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &splats_world,
    const DeviceTensor2D<float4>& viewmats,  // [C, 4, 4]
    const DeviceVector<float4>& intrins,   // [C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,  // [nnz] or null
    const DeviceVector<int32_t> gaussian_ids,  // [nnz] or null
    const DeviceTensor2D<uint2> aabb,  // [C, N]
    // grad outputs
    const std::vector<DeviceTensorFloat2D> &v_splats_screen,
    // returns
    const std::vector<DeviceTensorFloat2D> &v_splats_world,
    DeviceTensor2D<float>* v_viewmats,
    // SH VALUE-quant. Nulls + sh_value_bits=32 leaves the bwd on the fp32
    // SH path (callers without value-quant active pass std::nullopt + 32).
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    projection_backward<Vanilla3DGS>(
        num_splats, color, splats_world, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, camera_ids, gaussian_ids, aabb,
        v_splats_screen, v_splats_world, v_viewmats, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}

/*[AutoHeaderGeneratorExport]*/
void projection_mip_backward(
    // fwd inputs
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &splats_world,
    const DeviceTensor2D<float4>& viewmats,  // [C, 4, 4]
    const DeviceVector<float4>& intrins,   // [C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,  // [nnz] or null
    const DeviceVector<int32_t> gaussian_ids,  // [nnz] or null
    const DeviceTensor2D<uint2> aabb,  // [C, N]
    // grad outputs
    const std::vector<DeviceTensorFloat2D> &v_splats_screen,
    // returns
    const std::vector<DeviceTensorFloat2D> &v_splats_world,
    DeviceTensor2D<float>* v_viewmats,
    // SH VALUE-quant. Nulls + sh_value_bits=32 leaves the bwd on the fp32
    // SH path (callers without value-quant active pass std::nullopt + 32).
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    projection_backward<MipSplatting>(
        num_splats, color, splats_world, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, camera_ids, gaussian_ids, aabb,
        v_splats_screen, v_splats_world, v_viewmats, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}

/*[AutoHeaderGeneratorExport]*/
void projection_3dgut_backward(
    // fwd inputs
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &splats_world,
    const DeviceTensor2D<float4>& viewmats,  // [C, 4, 4]
    const DeviceVector<float4>& intrins,   // [C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,  // [nnz] or null
    const DeviceVector<int32_t> gaussian_ids,  // [nnz] or null
    const DeviceTensor2D<uint2> aabb,  // [C, N]
    // grad outputs
    const std::vector<DeviceTensorFloat2D> &v_splats_screen,
    // returns
    const std::vector<DeviceTensorFloat2D> &v_splats_world,
    DeviceTensor2D<float>* v_viewmats,
    // SH VALUE-quant. Nulls + sh_value_bits=32 leaves the bwd on the fp32
    // SH path (callers without value-quant active pass std::nullopt + 32).
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    projection_backward<Vanilla3DGUT>(
        num_splats, color, splats_world, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, camera_ids, gaussian_ids, aabb,
        v_splats_screen, v_splats_world, v_viewmats, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}
