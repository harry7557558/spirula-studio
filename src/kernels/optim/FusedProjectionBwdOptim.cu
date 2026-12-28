#include "kernels/optim/FusedProjectionBwdOptim.cuh"

#include "kernels/projection/CameraVariants.cuh"
#include "primitives/ColorDispatch.cuh"

#include <core/Common.cuh>

#include <cooperative_groups.h>
namespace cg = cooperative_groups;

#include <cub/cub.cuh>


template<
    typename SplatPrimitive,
    CameraModelType camera_model,
    CameraDistortionType distortion,
    const bool use_scale_agnostic_mean,
    const bool color_trust_linear,
    const int  LEVEL
>
void fused_projection_bwd_optimizer_3dgs_kernel_wrapper(
    cudaStream_t stream,
    // fwd inputs
    const uint32_t C,
    const uint32_t N,
    const uint32_t num_sh_buffer,
    typename SplatPrimitive::WorldBuffer splats_world,
    const float *__restrict__ viewmats, // [C, 4, 4]
    const float4 *__restrict__ intrins,  // [C, 4], fx, fy, cx, cy
    const CameraDistortionCoeffsBuffer dist_coeffs_buffer,
    const uint32_t image_width,
    const uint32_t image_height,
    // fwd outputs
    const int32_t *__restrict__ camera_id_bounds,   // [N+1]
    const int32_t *__restrict__ camera_ids,   // [nnz] -- ORIGINAL (unsorted) order
    const uint2 *__restrict__ aabb,    // [C, N] or [nnz], packed
    // grad outputs from rasterization
    typename SplatPrimitive::WorldBuffer v_splats_world,
    typename SplatPrimitive::ScreenBuffer v_splats_screen,
    // optimizer states
    typename SplatPrimitive::WorldBuffer g1_splats_world,
    typename SplatPrimitive::WorldBuffer g2_splats_world,
    const uint8_t* __restrict__ sh_packed,      // AoS (u, sqrt_g2) packed SH state
    float4* __restrict__ sh_quant_bounds,
    const uint8_t* __restrict__ sh_value_packed,
    float2* __restrict__ sh_value_bounds,
    NonShQuantState non_sh,
    SplatVisitState visit, ProjectiveDepthOptim depth,
    // float *__restrict__ v_viewmats // [C, 4, 4] optional
    // optimizer params
    const float* __restrict__ radii,
    float* __restrict__ densify_score,
    const float lr_means,
    const float lr_quats,
    const float lr_scales,
    const float lr_opacs,
    const float lr_features_dc,
    const float lr_features_sh,
    const float lr_features_sb,
    const float max_gauss_ratio,
    const float scale_regularization_weight,
    const float mcmc_opacity_reg_weight,
    const float mcmc_scale_reg_weight,
    const float erank_reg_weight,
    const float erank_reg_weight_s3,
    const float quat_norm_reg_weight,
    const bool surfel,
    const float dc_reg_weight,
    const float sh_reg_weight,
    const float sb_reg_weight,
    const float max_screen_size,
    const float max_screen_size_penalty,
    const float eps_tr,
    const bool sh_relative_step,
    const int32_t scalar_step,
    const int32_t* __restrict__ steps
);



// lower_bound over the sorted list, one thread per OUTPUT slot. Filling the
// gaps from the input side makes one thread walk every id a sub-batch never
// saw: 478 ms/call at N=20M, nnz=0.8M against ~2 ms here.
__global__ void camera_id_bounds_kernel(
    int64_t nnz,
    int64_t N,
    const int32_t* __restrict__ gaussian_ids,  // [nnz]
    int32_t* __restrict__ camera_id_bounds  // [N+1]
) {
    int64_t k = blockIdx.x * blockDim.x + threadIdx.x;
    if (k > N)
        return;

    int32_t lo = 0, hi = (int32_t)nnz;
    while (lo < hi) {
        int32_t mid = lo + ((hi - lo) >> 1);
        if (gaussian_ids[mid] < (int32_t)k) lo = mid + 1;
        else hi = mid;
    }
    camera_id_bounds[k] = lo;
}


template<
    typename SplatPrimitive,
    bool use_scale_agnostic_mean,
    bool color_trust_linear,
    int  LEVEL
>
inline void launch_fused_projection_bwd_optimizer_3dgs_kernel(
    // fwd inputs
    const int64_t N,
    const ColorBasis& color,
    const uint32_t num_sh_buffer,
    std::vector<DeviceTensorFloat2D> splats_world,
    const DeviceTensor2D<float4>& viewmats,  // [..., C, 4, 4]
    const DeviceVector<float4>& intrins,  // [..., C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const CameraModelType camera_model,
    const CameraDistortionType distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    DeviceVector<int32_t> camera_ids,
    DeviceVector<int32_t> gaussian_ids,
    DeviceTensor2D<uint2> aabb,
    // grad outputs
    const std::vector<DeviceTensorFloat2D> v_splats_world,
    const std::vector<DeviceTensorFloat2D> v_splats_screen,
    // optimizer states
    const std::vector<DeviceTensorFloat2D> g1_splats_world,
    const std::vector<DeviceTensorFloat2D> g2_splats_world,
    const std::optional<DeviceVector<uint8_t>>& sh_packed,         // AoS packed SH state
    const std::optional<DeviceVector<float4>>& sh_quant_bounds,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    NonShQuantState non_sh,
    SplatVisitState visit, ProjectiveDepthOptim depth,
    // optimizer params
    DeviceVector<float> radii,
    DeviceVector<float> densify_score,
    const float lr_means,
    const float lr_quats,
    const float lr_scales,
    const float lr_opacs,
    const float lr_features_dc,
    const float lr_features_sh,
    const float lr_features_sb,
    const float max_gauss_ratio,
    const float scale_regularization_weight,
    const float mcmc_opacity_reg_weight,
    const float mcmc_scale_reg_weight,
    const float erank_reg_weight,
    const float erank_reg_weight_s3,
    const float quat_norm_reg_weight,
    const bool surfel,
    const float dc_reg_weight,
    const float sh_reg_weight,
    const float sb_reg_weight,
    const float max_screen_size,
    const float max_screen_size_penalty,
    const float eps_tr,
    const bool sh_relative_step,
    const int32_t scalar_step,
    const std::optional<DeviceVector<int32_t>>& steps
) {
    uint32_t C = (uint32_t)viewmats.size<0>(); // number of cameras (first dim)
    // Note: viewmats shape is [C, 4, 4], so index 0 = C

    if (N == 0)
        return;

    bool packed = camera_ids.data_ptr() && gaussian_ids.data_ptr();

    DeviceVector<int32_t> camera_id_bounds;

    if (packed) {
        if (DevicePool::global().phase() != PoolPhase::RasterBwd)
            pool_begin_phase(PoolPhase::RasterBwd);
        long nnz = camera_ids.size();
        // The forward emits the list in (gaussian, camera) order, so
        // gaussian_ids is already non-decreasing and cid_t is the out_idx --
        // no sort, no permutation to carry.
        camera_id_bounds.resize_reused(PoolSlot::FusedProjBwdCamBounds, (int64_t)(N+1));
        camera_id_bounds_kernel<<<_LAUNCH_ARGS_1D(N+1, 256)>>>(
            nnz, N, gaussian_ids.data_ptr(), camera_id_bounds.data_ptr()
        );
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }

    const float* viewmats_ptr = (const float*)viewmats.data_ptr();
    const float4* intrins_ptr = intrins.data_ptr();
    const int32_t* steps_ptr = steps.has_value() ? steps->data_ptr() : nullptr;
    typename SplatPrimitive::WorldBuffer world(splats_world);
    world.set_color(color, num_sh_buffer);

    #define _LAUNCH_ARGS ( \
            (cudaStream_t)0, C, N, num_sh_buffer, \
            world, viewmats_ptr, intrins_ptr, dist_coeffs, \
            image_width, image_height, \
            packed ? camera_id_bounds.data_ptr() : nullptr, \
            packed ? camera_ids.data_ptr() : nullptr, \
            aabb.data_ptr(), \
            v_splats_world, \
            v_splats_screen, \
            g1_splats_world, g2_splats_world, \
            sh_packed.has_value() ? sh_packed->data_ptr() : nullptr, \
            sh_quant_bounds.has_value() ? sh_quant_bounds->data_ptr() : nullptr, \
            sh_value_packed.has_value() ? sh_value_packed->data_ptr() : nullptr, \
            sh_value_bounds.has_value() ? sh_value_bounds->data_ptr() : nullptr, \
            non_sh, visit, depth, \
            /*v_viewmats.has_value() ? v_viewmats.value().data_ptr<float>() : nullptr */ \
            radii.data_ptr(), \
            densify_score.data_ptr(), \
            lr_means, lr_quats, lr_scales, lr_opacs, lr_features_dc, lr_features_sh, \
            lr_features_sb, max_gauss_ratio, scale_regularization_weight, \
            mcmc_opacity_reg_weight, mcmc_scale_reg_weight, erank_reg_weight, erank_reg_weight_s3, quat_norm_reg_weight, surfel, dc_reg_weight, sh_reg_weight, sb_reg_weight, \
            max_screen_size, max_screen_size_penalty, \
            eps_tr, sh_relative_step, \
            scalar_step, steps_ptr \
        )

    #define _DISPATCH(M, D) \
        if (camera_model == CameraModelType::M && distortion == CameraDistortionType::D) \
            fused_projection_bwd_optimizer_3dgs_kernel_wrapper<SplatPrimitive, \
                CameraModelType::M, CameraDistortionType::D, \
                use_scale_agnostic_mean, color_trust_linear, LEVEL> _LAUNCH_ARGS; else
    SS_FOR_EACH_CAMERA_VARIANT(_DISPATCH)
        throw std::runtime_error("Unsupported camera model / distortion tier");
    #undef _DISPATCH
    CHECK_DEVICE_ERROR(cudaGetLastError());

    #undef _LAUNCH_ARGS

}



// ================
// Per-primitive host wrappers
// ================
//
// All three primitives (3DGS, MipSplatting, 3DGUT) share the same kernel and
// host-launcher body — they only differ in which `PrimT<sh_degree>` template
// alias is plugged into the templated `launch_*` call. Factor the dispatch
// into one helper templated on the primitive class template, then expose a
// thin wrapper per primitive.

template<template<int> class PrimT>
static inline void _fused_projection_bwd_optimizer_dispatch(
    // fwd inputs
    const int64_t num_splats,
    const ColorBasis& color,
    std::vector<DeviceTensorFloat2D> splats_world,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,
    const DeviceVector<int32_t> gaussian_ids,
    DeviceTensor2D<uint2> aabb,
    // grad outputs
    const std::vector<DeviceTensorFloat2D> v_splats_world,
    const std::vector<DeviceTensorFloat2D> v_splats_screen,
    // optimizer states
    const std::vector<DeviceTensorFloat2D> g1_splats_world,
    const std::vector<DeviceTensorFloat2D> g2_splats_world,
    const std::optional<DeviceVector<uint8_t>>& sh_packed,
    const std::optional<DeviceVector<float4>>& sh_quant_bounds,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    NonShQuantState non_sh,
    SplatVisitState visit, ProjectiveDepthOptim depth,
    // optimizer params
    DeviceVector<float> radii,
    DeviceVector<float> densify_score,
    const float lr_means,
    const float lr_quats,
    const float lr_scales,
    const float lr_opacs,
    const float lr_features_dc,
    const float lr_features_sh,
    const float lr_features_sb,
    const float max_gauss_ratio,
    const float scale_regularization_weight,
    const float mcmc_opacity_reg_weight,
    const float mcmc_scale_reg_weight,
    const float erank_reg_weight,
    const float erank_reg_weight_s3,
    const float quat_norm_reg_weight,
    const bool surfel,
    const float dc_reg_weight,
    const float sh_reg_weight,
    const float sb_reg_weight,
    const float max_screen_size,
    const float max_screen_size_penalty,
    bool use_scale_agnostic_mean,
    bool color_trust_linear,
    float eps_tr,
    bool sh_relative_step,
    std::variant<int32_t, DeviceVector<int32_t>> step,
    int quantization_level,
    bool serv
) {
    int32_t scalar_step = std::get_if<int32_t>(&step) ? std::get<int32_t>(step) : -1;
    std::optional<DeviceVector<int32_t>> steps_view = std::get_if<DeviceVector<int32_t>>(&step) ?
        std::optional<DeviceVector<int32_t>>(std::get<DeviceVector<int32_t>>(step)) : std::nullopt;

    // The packed SH-Adam buffer is sized for the whole row (engine().num_sh,
    // lobes included) and is indexed with that stride whatever the warmup.
    const uint32_t num_sh_buffer =
        (uint32_t)typename PrimT<0>::WorldBuffer(splats_world).row_coeffs();
    #define _ARGS ( \
        num_splats, color, num_sh_buffer, \
        splats_world, \
        viewmats, \
        intrins, \
        image_width, \
        image_height, \
        cmt(camera_model), \
        cdt(distortion), \
        dist_coeffs, \
        camera_ids, \
        gaussian_ids, \
        aabb, \
        v_splats_world, \
        v_splats_screen, \
        g1_splats_world, \
        g2_splats_world, \
        sh_packed, \
        sh_quant_bounds, \
        sh_value_packed, \
        sh_value_bounds, \
        non_sh, visit, depth, \
        radii, \
        densify_score, \
        lr_means, \
        lr_quats, \
        lr_scales, \
        lr_opacs, \
        lr_features_dc, \
        lr_features_sh, \
        lr_features_sb, \
        max_gauss_ratio, \
        scale_regularization_weight, \
        mcmc_opacity_reg_weight, \
        mcmc_scale_reg_weight, \
        erank_reg_weight, \
        erank_reg_weight_s3, \
        quat_norm_reg_weight, surfel, \
        dc_reg_weight, \
        sh_reg_weight, sb_reg_weight, \
        max_screen_size, \
        max_screen_size_penalty, \
        eps_tr, sh_relative_step, \
        scalar_step, \
        steps_view \
    )
    // (use_scale_agnostic_mean, color_trust_linear) as a 2-bit key. LEVEL is
    // a template argument too: 0 = fp32 value and optim state, 1 = 16-bit
    // value and 8-bit packed optim state.
    const int dispatch_key =
        (int)use_scale_agnostic_mean
        | ((int)color_trust_linear << 1);
    if (serv)
        throw std::runtime_error(
            "fused_projection_bwd_optimizer: optimizer serv runs on the split "
            "path here");
    if (quantization_level < 0 || quantization_level > 1)
        throw std::runtime_error(
            "fused_projection_bwd_optimizer: quantization_level must be "
            "0 or 1; got " + std::to_string(quantization_level));
    // The evaluated bands are capped at the warmup degree, as the forward's
    // (unused bands would put a spurious gradient into v_mean).
    dispatch_color<PrimT>(color, num_sh_buffer, [&](auto prim) {
        using P = decltype(prim);
        #define LAUNCH_LEVEL(sam, ctl, level) \
            if (dispatch_key == ((int)(sam) | ((int)(ctl) << 1)) \
                && quantization_level == (level)) \
                return launch_fused_projection_bwd_optimizer_3dgs_kernel< \
                    P, sam, ctl, level> _ARGS;
        #define LAUNCH_LEVELS(sam, ctl) \
            LAUNCH_LEVEL(sam, ctl, 0) \
            LAUNCH_LEVEL(sam, ctl, 1)
        LAUNCH_LEVELS(false, false)
        LAUNCH_LEVELS(true,  false)
        LAUNCH_LEVELS(false, true)
        LAUNCH_LEVELS(true,  true)
        #undef LAUNCH_LEVELS
        #undef LAUNCH_LEVEL
    });
    #undef _ARGS
}


// Per-primitive thin wrappers. Identical signatures — the auto-header
// generator extracts each declaration via regex (no preprocessor), so the
// argument list is spelled out verbatim rather than macro-folded.

/*[AutoHeaderGeneratorExport]*/
void fused_projection_bwd_optimizer_3dgs(
    const int64_t num_splats,
    const ColorBasis color,
    std::vector<DeviceTensorFloat2D> splats_world,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    const DeviceVector<int32_t> camera_ids,
    const DeviceVector<int32_t> gaussian_ids,
    DeviceTensor2D<uint2> aabb,
    const std::vector<DeviceTensorFloat2D> v_splats_world,
    const std::vector<DeviceTensorFloat2D> v_splats_screen,
    const std::vector<DeviceTensorFloat2D> g1_splats_world,
    const std::vector<DeviceTensorFloat2D> g2_splats_world,
    const std::optional<DeviceVector<uint8_t>>& sh_packed,
    const std::optional<DeviceVector<float4>>& sh_quant_bounds,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    NonShQuantState non_sh,
    SplatVisitState visit, ProjectiveDepthOptim depth,
    DeviceVector<float> radii,
    DeviceVector<float> densify_score,
    const float lr_means,
    const float lr_quats,
    const float lr_scales,
    const float lr_opacs,
    const float lr_features_dc,
    const float lr_features_sh,
    const float lr_features_sb,
    const float max_gauss_ratio,
    const float scale_regularization_weight,
    const float mcmc_opacity_reg_weight,
    const float mcmc_scale_reg_weight,
    const float erank_reg_weight,
    const float erank_reg_weight_s3,
    const float quat_norm_reg_weight,
    const bool surfel,
    const float dc_reg_weight,
    const float sh_reg_weight,
    const float sb_reg_weight,
    const float max_screen_size,
    const float max_screen_size_penalty,
    bool use_scale_agnostic_mean,
    bool color_trust_linear,
    float eps_tr,
    bool sh_relative_step,
    std::variant<int32_t, DeviceVector<int32_t>> step,
    int quantization_level,
    bool serv
) {
    _fused_projection_bwd_optimizer_dispatch<Vanilla3DGS>(
        num_splats, color, splats_world, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, camera_ids, gaussian_ids, aabb,
        v_splats_world, v_splats_screen,
        g1_splats_world, g2_splats_world, sh_packed, sh_quant_bounds,
        sh_value_packed, sh_value_bounds,
        non_sh, visit, depth,
        radii, densify_score, lr_means, lr_quats, lr_scales, lr_opacs, lr_features_dc,
        lr_features_sh, lr_features_sb, max_gauss_ratio, scale_regularization_weight,
        mcmc_opacity_reg_weight, mcmc_scale_reg_weight,
        erank_reg_weight, erank_reg_weight_s3, quat_norm_reg_weight, surfel,
        dc_reg_weight, sh_reg_weight, sb_reg_weight,
        max_screen_size, max_screen_size_penalty, use_scale_agnostic_mean,
        color_trust_linear, eps_tr, sh_relative_step, step,
        quantization_level, serv);
}

/*[AutoHeaderGeneratorExport]*/
void fused_projection_bwd_optimizer_mip(
    const int64_t num_splats,
    const ColorBasis color,
    std::vector<DeviceTensorFloat2D> splats_world,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    const DeviceVector<int32_t> camera_ids,
    const DeviceVector<int32_t> gaussian_ids,
    DeviceTensor2D<uint2> aabb,
    const std::vector<DeviceTensorFloat2D> v_splats_world,
    const std::vector<DeviceTensorFloat2D> v_splats_screen,
    const std::vector<DeviceTensorFloat2D> g1_splats_world,
    const std::vector<DeviceTensorFloat2D> g2_splats_world,
    const std::optional<DeviceVector<uint8_t>>& sh_packed,
    const std::optional<DeviceVector<float4>>& sh_quant_bounds,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    NonShQuantState non_sh,
    SplatVisitState visit, ProjectiveDepthOptim depth,
    DeviceVector<float> radii,
    DeviceVector<float> densify_score,
    const float lr_means,
    const float lr_quats,
    const float lr_scales,
    const float lr_opacs,
    const float lr_features_dc,
    const float lr_features_sh,
    const float lr_features_sb,
    const float max_gauss_ratio,
    const float scale_regularization_weight,
    const float mcmc_opacity_reg_weight,
    const float mcmc_scale_reg_weight,
    const float erank_reg_weight,
    const float erank_reg_weight_s3,
    const float quat_norm_reg_weight,
    const bool surfel,
    const float dc_reg_weight,
    const float sh_reg_weight,
    const float sb_reg_weight,
    const float max_screen_size,
    const float max_screen_size_penalty,
    bool use_scale_agnostic_mean,
    bool color_trust_linear,
    float eps_tr,
    bool sh_relative_step,
    std::variant<int32_t, DeviceVector<int32_t>> step,
    int quantization_level,
    bool serv
) {
    _fused_projection_bwd_optimizer_dispatch<MipSplatting>(
        num_splats, color, splats_world, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, camera_ids, gaussian_ids, aabb,
        v_splats_world, v_splats_screen,
        g1_splats_world, g2_splats_world, sh_packed, sh_quant_bounds,
        sh_value_packed, sh_value_bounds,
        non_sh, visit, depth,
        radii, densify_score, lr_means, lr_quats, lr_scales, lr_opacs, lr_features_dc,
        lr_features_sh, lr_features_sb, max_gauss_ratio, scale_regularization_weight,
        mcmc_opacity_reg_weight, mcmc_scale_reg_weight,
        erank_reg_weight, erank_reg_weight_s3, quat_norm_reg_weight, surfel,
        dc_reg_weight, sh_reg_weight, sb_reg_weight,
        max_screen_size, max_screen_size_penalty, use_scale_agnostic_mean,
        color_trust_linear, eps_tr, sh_relative_step, step,
        quantization_level, serv);
}

/*[AutoHeaderGeneratorExport]*/
void fused_projection_bwd_optimizer_3dgut(
    const int64_t num_splats,
    const ColorBasis color,
    std::vector<DeviceTensorFloat2D> splats_world,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    const DeviceVector<int32_t> camera_ids,
    const DeviceVector<int32_t> gaussian_ids,
    DeviceTensor2D<uint2> aabb,
    const std::vector<DeviceTensorFloat2D> v_splats_world,
    const std::vector<DeviceTensorFloat2D> v_splats_screen,
    const std::vector<DeviceTensorFloat2D> g1_splats_world,
    const std::vector<DeviceTensorFloat2D> g2_splats_world,
    const std::optional<DeviceVector<uint8_t>>& sh_packed,
    const std::optional<DeviceVector<float4>>& sh_quant_bounds,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    NonShQuantState non_sh,
    SplatVisitState visit, ProjectiveDepthOptim depth,
    DeviceVector<float> radii,
    DeviceVector<float> densify_score,
    const float lr_means,
    const float lr_quats,
    const float lr_scales,
    const float lr_opacs,
    const float lr_features_dc,
    const float lr_features_sh,
    const float lr_features_sb,
    const float max_gauss_ratio,
    const float scale_regularization_weight,
    const float mcmc_opacity_reg_weight,
    const float mcmc_scale_reg_weight,
    const float erank_reg_weight,
    const float erank_reg_weight_s3,
    const float quat_norm_reg_weight,
    const bool surfel,
    const float dc_reg_weight,
    const float sh_reg_weight,
    const float sb_reg_weight,
    const float max_screen_size,
    const float max_screen_size_penalty,
    bool use_scale_agnostic_mean,
    bool color_trust_linear,
    float eps_tr,
    bool sh_relative_step,
    std::variant<int32_t, DeviceVector<int32_t>> step,
    int quantization_level,
    bool serv
) {
    _fused_projection_bwd_optimizer_dispatch<Vanilla3DGUT>(
        num_splats, color, splats_world, viewmats, intrins, image_width, image_height,
        camera_model, distortion, dist_coeffs, camera_ids, gaussian_ids, aabb,
        v_splats_world, v_splats_screen,
        g1_splats_world, g2_splats_world, sh_packed, sh_quant_bounds,
        sh_value_packed, sh_value_bounds,
        non_sh, visit, depth,
        radii, densify_score, lr_means, lr_quats, lr_scales, lr_opacs, lr_features_dc,
        lr_features_sh, lr_features_sb, max_gauss_ratio, scale_regularization_weight,
        mcmc_opacity_reg_weight, mcmc_scale_reg_weight,
        erank_reg_weight, erank_reg_weight_s3, quat_norm_reg_weight, surfel,
        dc_reg_weight, sh_reg_weight, sb_reg_weight,
        max_screen_size, max_screen_size_penalty, use_scale_agnostic_mean,
        color_trust_linear, eps_tr, sh_relative_step, step,
        quantization_level, serv);
}


