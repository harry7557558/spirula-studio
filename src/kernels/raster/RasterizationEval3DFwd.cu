#include "kernels/raster/RasterizationEval3DFwd.cuh"

#include "kernels/projection/CameraVariants.cuh"

#include <core/Common.cuh>


#include <core/Tensor.h>


template<
    typename SplatPrimitive,
    CameraModelType camera_model,
    CameraDistortionType distortion,
    DistortionType dist_type,
    bool output_median,
    bool output_score
>
void rasterize_to_pixels_eval3d_fwd_kernel_wrapper(
    cudaStream_t stream,
    const uint32_t I,
    const uint32_t N,
    const uint32_t n_isects,
    const uint32_t *__restrict__ gaussian_ids,  // [nnz] optional, for packed mode
    const typename SplatPrimitive::WorldBuffer splat_wbuffer,
    const typename SplatPrimitive::ScreenBuffer splat_sbuffer,
    const float *__restrict__ viewmats, // [B, C, 4, 4]
    const float4 *__restrict__ intrins,  // [B, C, 4], fx, fy, cx, cy
    const CameraDistortionCoeffsBuffer dist_coeffs_buffer,
    const uint2 *__restrict__ aabb,   // [..., N] packed AABB
    const uint32_t image_width,
    const uint32_t image_height,
    const uint32_t tile_width,
    const uint32_t tile_height,
    const int macro_log2,
    const int32_t *__restrict__ tile_offsets, // [I, tile_height, tile_width]
    const int32_t *__restrict__ flatten_ids,  // [n_isects]
    RenderOutput::Buffer render_colors, // [I, image_height, image_width, ...]
    float *__restrict__ render_Ts, // [I, image_height, image_width, 1]
    int32_t *__restrict__ last_ids, // [I, image_height, image_width]
    RenderOutput::Buffer render_distortions, // [I, image_height, image_width, ...]
    float *__restrict__ render_median, // [I, image_height, image_width, 1], optional
    const SplatScoreRender score,
    const float kernel_cut,
    float4* plane
);


template <typename SplatPrimitive, DistortionType dist_type, bool output_median,
          bool output_score>
inline void launch_rasterize_to_pixels_eval3d_fwd_kernel(
    // Gaussian parameters
    int64_t num_splats,  // = cur_num_splats; non-packed projection layout stride
    typename SplatPrimitive::WorldBuffer splats_w,
    typename SplatPrimitive::ScreenBuffer splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,  // [..., C, 4, 4]
    const DeviceVector<float4>& intrins,  // [..., C, 4], fx, fy, cx, cy
    const CameraModelType camera_model,
    const CameraDistortionType distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB, for sub-tile culling
    // image size
    const uint32_t image_width,
    const uint32_t image_height,
    // intersections
    const DeviceTensor3D<int32_t> tile_offsets, // [I, tile_height, tile_width]
    const DeviceVector<int32_t> flatten_ids,    // [n_isects]
    int macro_log2,               // binning granularity
    // outputs
    RenderOutput::Tensor renders,
    DeviceTensor3D<float> transmittances,
    DeviceTensor3D<int32_t> last_ids,
    RenderOutput::Tensor distortions,
    DeviceTensor3D<float> render_median,
    const SplatScoreRender& score,
    float4* plane
) {
    // splats_w.size() returns max_num_splats (pre-allocated); the projection
    // layout uses cur_num_splats per camera stride. See RasterizationBwd.cu.
    uint32_t N = gaussian_ids.data_ptr() ? 0 : (uint32_t)num_splats;
    uint32_t I = transmittances.size<0>();  // number of images
    uint32_t tile_height = tile_offsets.size<1>();
    uint32_t tile_width = tile_offsets.size<2>();
    uint32_t n_isects = flatten_ids.size();

    const float* viewmats_ptr = (const float*)viewmats.data_ptr();
    const float4* intrins_ptr = intrins.data_ptr();
    const uint2* aabb_ptr = aabb.data_ptr();

    #define _LAUNCH_ARGS ( \
            (cudaStream_t)0, I, N, n_isects, \
            (uint32_t*)gaussian_ids.data_ptr(), \
            splats_w, splats_s, \
            viewmats_ptr, intrins_ptr, dist_coeffs, aabb_ptr, \
            image_width, image_height, tile_width, tile_height, macro_log2, \
            tile_offsets.data_ptr(), flatten_ids.data_ptr(), \
            renders, transmittances.data_ptr(), last_ids.data_ptr(), \
            dist_any(dist_type) ? distortions.buffer() : RenderOutput::Buffer(), \
            output_median ? render_median.data_ptr() : nullptr, \
            score, 0.0f, plane \
        )

    #define _DISPATCH(M, D) \
        if (camera_model == CameraModelType::M && distortion == CameraDistortionType::D) \
            rasterize_to_pixels_eval3d_fwd_kernel_wrapper<SplatPrimitive, \
                CameraModelType::M, CameraDistortionType::D, \
                dist_type, output_median, output_score> _LAUNCH_ARGS; else
    SS_FOR_EACH_FORWARD_CAMERA_VARIANT(_DISPATCH)
        throw std::runtime_error("Unsupported camera model / distortion tier");
    #undef _DISPATCH
    CHECK_DEVICE_ERROR(cudaGetLastError());

    #undef _LAUNCH_ARGS
}


template <typename SplatPrimitive, DistortionType dist_type, bool output_median,
          bool output_score>
inline std::tuple<
    RenderOutput::TensorTuple,  // renders
    DeviceTensor3D<float>,  // transmittances
    DeviceTensor3D<int32_t>,  // last_ids
    RenderOutput::TensorTuple,  // distortions, optional
    DeviceTensor3D<float>  // median depth, optional
> rasterize_to_pixels_eval3d_fwd_tensor(
    // Gaussian parameters
    int64_t num_splats,  // = cur_num_splats
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,  // [..., C, 4, 4]
    const DeviceVector<float4>& intrins,  // [..., C, 4], fx, fy, cx, cy
    const CameraModelType camera_model,
    const CameraDistortionType distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB, for sub-tile culling
    // image size
    const uint32_t image_width,
    const uint32_t image_height,
    // intersections
    const DeviceTensor3D<int32_t> tile_offsets, // [I, tile_height, tile_width]
    const DeviceVector<int32_t> flatten_ids,    // [n_isects]
    int macro_log2,                             // binning granularity
    bool output_depth,
    const SplatScoreRender& score,
    float4* plane
) {
    int64_t batch = tile_offsets.size<0>();

    RenderOutput::TensorTuple renders, distortions;
    RenderOutput::resize<SplatPrimitive::pixelType>(
        renders, batch, image_height, image_width, PoolSlot::Renders,
        output_depth);
    // Allocate only the distortion channels in dist_type (no-op when None).
    RenderOutput::resizeDistortion<dist_type>(
        distortions, batch, image_height, image_width, PoolSlot::Distortions);

    DeviceTensor3D<float> render_Ts;
    DeviceTensor3D<int32_t> render_last_ids;
    render_Ts.resize(PoolSlot::RenderTs, batch, image_height, image_width);
    render_last_ids.resize(PoolSlot::RenderLastIds, batch, image_height, image_width);

    DeviceTensor3D<float> render_median;
    if (output_median)
        render_median.resize(PoolSlot::RenderMedian, batch, image_height, image_width);

    launch_rasterize_to_pixels_eval3d_fwd_kernel<SplatPrimitive, dist_type, output_median,
                                                 output_score>(
        num_splats,
        splats_w, splats_s, gaussian_ids,
        viewmats, intrins, camera_model, distortion, dist_coeffs, aabb,
        image_width, image_height, tile_offsets, flatten_ids,
        macro_log2,
        renders, render_Ts, render_last_ids, distortions, render_median, score, plane
    );

    return std::make_tuple(
        renders, render_Ts, render_last_ids,
        distortions, render_median
    );
}



// ================
// Vanilla3DGUT
// ================

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    RenderOutput::TensorTuple,  // renders
    DeviceTensor3D<float>,  // transmittances
    DeviceTensor3D<int32_t>,  // last_ids
    RenderOutput::TensorTuple,  // distortions, optional
    DeviceTensor3D<float>  // median depth, optional
> rasterize_to_pixels_3dgut_fwd(
    // Gaussian parameters
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,  // [..., C, 4, 4]
    const DeviceVector<float4>& intrins,  // [..., C, 4], fx, fy, cx, cy
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB, for sub-tile culling
    // image size
    const uint32_t image_width,
    const uint32_t image_height,
    // intersections
    const DeviceTensor3D<int32_t> tile_offsets, // [I, tile_height, tile_width]
    const DeviceVector<int32_t> flatten_ids,    // [n_isects]
    int macro_log2,               // binning granularity
    DistortionType dist_type,
    bool output_median,
    bool output_depth,            // false: nothing reads the depth, leave it out
    SplatScoreRender score,
    float4* plane
) {
    // An RGB_D primitive: no DN / RGB_DN.
#define _F(DT, M, S) rasterize_to_pixels_eval3d_fwd_tensor<Vanilla3DGUT<0>, DT, M, S>
#define _DISPATCH_FWD(DT) (output_median \
        ? (score.enabled() ? _F(DT, true, true) : _F(DT, true, false)) \
        : (score.enabled() ? _F(DT, false, true) : _F(DT, false, false)))
    auto dispatch =
        dist_type == DistortionType::None  ? _DISPATCH_FWD(DistortionType::None) :
        dist_type == DistortionType::D     ? _DISPATCH_FWD(DistortionType::D) :
        dist_type == DistortionType::RGB_D ? _DISPATCH_FWD(DistortionType::RGB_D) :
        throw std::runtime_error("rasterize_to_pixels_3dgut_fwd: 3DGUT renders no normal distortion");
#undef _DISPATCH_FWD
#undef _F
    return dispatch(
        num_splats,
        splats_w, splats_s, gaussian_ids,
        viewmats, intrins, cmt(camera_model), cdt(distortion), dist_coeffs, aabb,
        image_width, image_height,
        tile_offsets, flatten_ids, macro_log2, output_depth, score, plane
    );
}





// ================
// Vanilla3DGUTNormal, Vanilla2DGS
// ================

// The primitives that render a normal, so every distortion channel set.
template <typename SplatPrimitive>
std::tuple<
    RenderOutput::TensorTuple,
    DeviceTensor3D<float>,
    DeviceTensor3D<int32_t>,
    RenderOutput::TensorTuple,
    DeviceTensor3D<float>
> rasterize_to_pixels_eval3d_normal_fwd(
    int64_t num_splats,
    std::vector<DeviceTensorFloat2D> splats_w,
    std::vector<DeviceTensorFloat2D> splats_s,
    DeviceVector<int32_t> gaussian_ids,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const std::string& camera_model,
    const std::string& distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceTensor2D<uint2> aabb,
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets,
    const DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    const SplatScoreRender& score,
    float4* plane
) {
#define _F(DT, M, S) rasterize_to_pixels_eval3d_fwd_tensor<SplatPrimitive, DT, M, S>
#define _DISPATCH_FWD(DT) (output_median \
        ? (score.enabled() ? _F(DT, true, true) : _F(DT, true, false)) \
        : (score.enabled() ? _F(DT, false, true) : _F(DT, false, false)))
    auto dispatch =
        dist_type == DistortionType::None   ? _DISPATCH_FWD(DistortionType::None) :
        dist_type == DistortionType::D      ? _DISPATCH_FWD(DistortionType::D) :
        dist_type == DistortionType::RGB_D  ? _DISPATCH_FWD(DistortionType::RGB_D) :
        dist_type == DistortionType::DN     ? _DISPATCH_FWD(DistortionType::DN) :
                                              _DISPATCH_FWD(DistortionType::RGB_DN);
#undef _DISPATCH_FWD
#undef _F
    return dispatch(
        num_splats,
        splats_w, splats_s, gaussian_ids,
        viewmats, intrins, cmt(camera_model), cdt(distortion), dist_coeffs, aabb,
        image_width, image_height,
        tile_offsets, flatten_ids, macro_log2, output_depth, score, plane
    );
}

// 3DGUT rendering its normal too.
/*[AutoHeaderGeneratorExport]*/
std::tuple<
    RenderOutput::TensorTuple,  // renders (rgb, depth, normal)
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
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB, for sub-tile culling
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets, // [I, tile_height, tile_width]
    const DeviceVector<int32_t> flatten_ids,    // [n_isects]
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    SplatScoreRender score,
    float4* plane
) {
    return rasterize_to_pixels_eval3d_normal_fwd<Vanilla3DGUTNormal<0>>(
        num_splats, splats_w, splats_s, gaussian_ids, viewmats, intrins,
        camera_model, distortion, dist_coeffs, aabb, image_width, image_height,
        tile_offsets, flatten_ids, macro_log2, dist_type, output_median,
        output_depth, score, plane);
}

/*[AutoHeaderGeneratorExport]*/
std::tuple<
    RenderOutput::TensorTuple,  // renders (rgb, depth, normal)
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
    DeviceTensor2D<uint2> aabb,  // [..., N] projected 2D AABB, for sub-tile culling
    const uint32_t image_width,
    const uint32_t image_height,
    const DeviceTensor3D<int32_t> tile_offsets, // [I, tile_height, tile_width]
    const DeviceVector<int32_t> flatten_ids,    // [n_isects]
    int macro_log2,
    DistortionType dist_type,
    bool output_median,
    bool output_depth,
    SplatScoreRender score,
    float4* plane
) {
    return rasterize_to_pixels_eval3d_normal_fwd<Vanilla2DGS<0>>(
        num_splats, splats_w, splats_s, gaussian_ids, viewmats, intrins,
        camera_model, distortion, dist_coeffs, aabb, image_width, image_height,
        tile_offsets, flatten_ids, macro_log2, dist_type, output_median,
        output_depth, score, plane);
}
