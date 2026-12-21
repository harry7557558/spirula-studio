#include "kernels/projection/ProjectionPackedFwd.cuh"

#include "kernels/projection/CameraVariants.cuh"
#include "primitives/ColorDispatch.cuh"

#include <core/Common.cuh>

#include <cooperative_groups.h>
namespace cg = cooperative_groups;

#include <cub/cub.cuh>

#include <core/Tensor.h>

#include "shaders/packed_mask.h"


template<typename SplatPrimitive, CameraModelType camera_model,
         CameraDistortionType distortion>
void projection_packed_mask_kernel_wrapper(
    cudaStream_t stream,
    const uint32_t C,
    const uint32_t N,
    typename SplatPrimitive::WorldBuffer splats_world,  // [N, ...]
    const float *__restrict__ viewmats, // [C, 4, 4]
    const float4 *__restrict__ intrins,  // [C, 4], fx, fy, cx, cy
    const CameraDistortionCoeffsBuffer dist_coeffs_buffer,
    const uint32_t image_width,
    const uint32_t image_height,
    // outputs
    uint32_t *__restrict__ mask_bits,
    int32_t *__restrict__ block_counts
);

// Mask pass only tests AABB visibility, so all SH degrees share degree 0.
template<typename SplatPrimitive>
struct PackedMaskPrimitive { using Type = SplatPrimitive; };
template<int sh, bool aa>
struct PackedMaskPrimitive<_Base3DGS<sh, aa>> { using Type = _Base3DGS<0, aa>; };
template<int sh, bool surfel, bool normal>
struct PackedMaskPrimitive<Eval3DPrimitive<sh, surfel, normal>> {
    using Type = Eval3DPrimitive<0, surfel, false>;
};
template<int sh>
struct PackedMaskPrimitive<Vanilla2DGS<sh>> { using Type = Vanilla2DGS<0>; };

template<typename SplatPrimitive, CameraModelType camera_model,
         CameraDistortionType distortion>
void projection_packed_fwd_kernel_wrapper(
    cudaStream_t stream,
    const uint32_t C,
    const uint32_t N,
    typename SplatPrimitive::WorldBuffer splats_world,  // [N, ...]
    const float *__restrict__ viewmats, // [C, 4, 4]
    const float4 *__restrict__ intrins,  // [C, 4], fx, fy, cx, cy
    const CameraDistortionCoeffsBuffer dist_coeffs_buffer,
    const uint32_t image_width,
    const uint32_t image_height,
    const uint32_t* __restrict__ mask_bits,
    const int32_t* __restrict__ block_scan,
    // outputs
    int32_t *__restrict__ camera_ids,    // [nnz]
    int32_t *__restrict__ gaussian_ids,  // [nnz]
    uint2 *__restrict__ aabbs,          // [nnz] packed
    float *__restrict__ sorting_depths,         // [nnz]
    float *__restrict__ radii,  // [N]
    typename SplatPrimitive::ScreenBuffer splats_screen,  // [nnz, ...]
    const uint8_t* __restrict__ sh_value_packed,
    const float2* __restrict__ sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
);


template<typename SplatPrimitive>
inline std::tuple<
    DeviceVector<int32_t>,    // camera_ids [nnz]
    DeviceVector<int32_t>,    // gaussian_ids [nnz]
    DeviceVector<uint2>,      // aabb [nnz] packed, core/AabbQuant.cuh
    DeviceVector<float>,      // sorting_depths [nnz]
    std::vector<DeviceTensorFloat2D>  // out splats
> launch_projection_packed_fwd_kernel(
    const int64_t N,
    const ColorBasis& color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const float* viewmats_ptr,
    const float4* intrins_ptr,
    const uint32_t C,
    const uint32_t image_width,
    const uint32_t image_height,
    const CameraModelType camera_model,
    const CameraDistortionType distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const uint8_t* sh_value_packed,
    const float2* sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    using MaskPrimitive = typename PackedMaskPrimitive<SplatPrimitive>::Type;
    typename MaskPrimitive::WorldBuffer mask_world(in_splats);
    typename SplatPrimitive::WorldBuffer splats_world(in_splats);
    splats_world.set_color(color, num_sh_buffer);

    // Visibility bitmask: one bit per (camera, gaussian) pair plus one
    // popcount per launch block, so only the block counts get scanned.
    packed_check_pair_count(C, N);
    const int64_t n_blocks = _CEIL_DIV((int64_t)C * N, (int64_t)SS_PMASK_BLOCK);

    DeviceVector<uint32_t> mask_bits;
    mask_bits.resize(PoolSlot::ProjMask, n_blocks * SS_PMASK_WORDS);
    DeviceVector<int32_t> block_counts;
    block_counts.resize(PoolSlot::ProjBlockCount, n_blocks);

    #define _LAUNCH_ARGS ( \
            (cudaStream_t)0, C, N, \
            mask_world, viewmats_ptr, intrins_ptr, dist_coeffs, \
            image_width, image_height, \
            mask_bits.data_ptr(), block_counts.data_ptr() \
        )

    #define _DISPATCH(M, D) \
        if (camera_model == CameraModelType::M && distortion == CameraDistortionType::D) \
            projection_packed_mask_kernel_wrapper<MaskPrimitive, \
                CameraModelType::M, CameraDistortionType::D> _LAUNCH_ARGS; else
    SS_FOR_EACH_FORWARD_CAMERA_VARIANT(_DISPATCH)
        throw std::runtime_error("Unsupported camera model / distortion tier");
    #undef _DISPATCH
    CHECK_DEVICE_ERROR(cudaGetLastError());

    #undef _LAUNCH_ARGS

    // prefix sum
    DeviceVector<int32_t> block_scan;
    block_scan.resize(PoolSlot::ProjScan, n_blocks);
    CUB_WRAPPER(cub::DeviceScan::InclusiveSum,
        block_counts.data_ptr(), block_scan.data_ptr(), (int)n_blocks);
    int32_t nnz = 0;
    if (n_blocks > 0)
        cudaMemcpy(&nnz, block_scan.data_ptr() + (n_blocks - 1), sizeof(int32_t), cudaMemcpyDeviceToHost);

    // projection

    DeviceVector<int32_t> camera_ids; camera_ids.resize(PoolSlot::ProjCameraIds, nnz);
    DeviceVector<int32_t> gaussian_ids; gaussian_ids.resize(PoolSlot::ProjGaussianIds, nnz);
    DeviceVector<uint2> aabb; aabb.resize(PoolSlot::ProjAabb, nnz);
    DeviceVector<float> sorting_depths; sorting_depths.resize(PoolSlot::ProjDepths, nnz);

    std::vector<DeviceTensorFloat2D> splats_screen = SplatPrimitive::ScreenBuffer::empty_pool(nnz, PoolSlot::ProjScreen);

    #define _LAUNCH_ARGS ( \
            (cudaStream_t)0, C, N, \
            splats_world, viewmats_ptr, intrins_ptr, dist_coeffs, \
            image_width, image_height, \
            mask_bits.data_ptr(), block_scan.data_ptr(), \
            camera_ids.data_ptr(), gaussian_ids.data_ptr(), \
            aabb.data_ptr(), sorting_depths.data_ptr(), radii.data_ptr(), \
            splats_screen, \
            sh_value_packed, sh_value_bounds, num_sh_buffer, sh_value_bits, \
            sh_bounds_stride \
        )

    #define _DISPATCH(M, D) \
        if (camera_model == CameraModelType::M && distortion == CameraDistortionType::D) \
            projection_packed_fwd_kernel_wrapper<SplatPrimitive, \
                CameraModelType::M, CameraDistortionType::D> _LAUNCH_ARGS; else
    SS_FOR_EACH_FORWARD_CAMERA_VARIANT(_DISPATCH)
        throw std::runtime_error("Unsupported camera model / distortion tier");
    #undef _DISPATCH
    CHECK_DEVICE_ERROR(cudaGetLastError());

    #undef _LAUNCH_ARGS

    return std::make_tuple(camera_ids, gaussian_ids, aabb, sorting_depths, splats_screen);
}


// The packed forward for one primitive family; the exports below name each.
template<template<int> class PrimT>
static std::tuple<
    DeviceVector<int32_t>, DeviceVector<int32_t>, DeviceVector<uint2>,
    DeviceVector<float>, std::vector<DeviceTensorFloat2D>
> projection_packed_forward(
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string& camera_model,
    const std::string& distortion,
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
        return launch_projection_packed_fwd_kernel<decltype(prim)>(
            num_splats, color, in_splats, vm, intr, C, image_width, image_height,
            cmt(camera_model), cdt(distortion), dist_coeffs, radii,
            vp, vb, num_sh_buffer, sh_value_bits, sh_bounds_stride);
    });
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    DeviceVector<int32_t>, DeviceVector<int32_t>, DeviceVector<uint2>,
    DeviceVector<float>, std::vector<DeviceTensorFloat2D>
> projection_3dgs_packed_forward(
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    return projection_packed_forward<Vanilla3DGS>(
        num_splats, color, in_splats, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, radii, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    DeviceVector<int32_t>, DeviceVector<int32_t>, DeviceVector<uint2>,
    DeviceVector<float>, std::vector<DeviceTensorFloat2D>
> projection_mip_packed_forward(
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    return projection_packed_forward<MipSplatting>(
        num_splats, color, in_splats, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, radii, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    DeviceVector<int32_t>, DeviceVector<int32_t>, DeviceVector<uint2>,
    DeviceVector<float>, std::vector<DeviceTensorFloat2D>
> projection_3dgut_packed_forward(
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    return projection_packed_forward<Vanilla3DGUT>(
        num_splats, color, in_splats, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, radii, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    DeviceVector<int32_t>, DeviceVector<int32_t>, DeviceVector<uint2>,
    DeviceVector<float>, std::vector<DeviceTensorFloat2D>
> projection_2dgs_packed_forward(
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
) {
    return projection_packed_forward<Vanilla2DGS>(
        num_splats, color, in_splats, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, radii, sh_value_packed, sh_value_bounds,
        num_sh_buffer, sh_value_bits, sh_bounds_stride);
}
