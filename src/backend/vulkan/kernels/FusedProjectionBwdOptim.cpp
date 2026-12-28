// Vulkan implementation of the fused projection-backward + optimizer launch
// API (kernels/optim/FusedProjectionBwdOptim.cuh). Mirrors FusedProjectionBwdOptim.cu's
// launcher (packed preprocessing shared with the quantgrad launcher via
// vkk::build_packed_camera_ranges, regularizer weights pre-divided by N);
// the device work runs shaders/fpbo.slang with the CUDA template axes
// as spec constants.

#include <kernels/optim/FusedProjectionBwdOptim.cuh>

#include "backend/vulkan/kernels/KernelCommon.h"

namespace {

// Mirrors FpboParams in shaders/fpbo.slang.
struct FpboParams {
    uint64_t means, quats, scales, opacities, features_dc, features_sh;
    uint64_t viewmats, intrins, dist_coeffs;
    uint64_t camera_id_bounds, camera_ids, aabb;
    uint64_t vs_screen;
    uint64_t vw_means, vw_quats, vw_scales, vw_opacities, vw_dc;
    uint64_t g1_means, g1_quats, g1_scales, g1_opacities, g1_dc, g1_sh;
    uint64_t g2_means, g2_quats, g2_scales, g2_opacities, g2_dc, g2_sh;
    uint64_t sh_packed, sh_quant_bounds, sh_value_packed, sh_value_bounds;
    uint64_t nq_means_packed, nq_quats_packed, nq_scales_packed,
        nq_opacities_packed, nq_dc_packed;
    uint64_t nq_means_bounds, nq_quats_bounds, nq_scales_bounds,
        nq_opacities_bounds, nq_dc_bounds;
    uint64_t radii, densify_score, steps, visit_counters;
    uint64_t depth_states, depth_information, depth_centers, depth_cameras, depth_angular_bound;
    float depth_lr, depth_angular_lr;
    uint32_t has_depth, depth_photo, depth_relative, depth_has_bound;
    float lr_means, lr_quats, lr_scales, lr_opacs, lr_features_dc,
        lr_features_sh, lr_features_sb;
    float max_gauss_ratio, scale_regularization_weight;
    float mcmc_opacity_reg_weight, mcmc_scale_reg_weight;
    float erank_reg_weight, erank_reg_weight_s3;
    float quat_norm_reg_weight, dc_reg_weight, sh_reg_weight, sb_reg_weight;
    float max_screen_size, max_screen_size_penalty;
    float eps_tr;
    int32_t scalar_step;
    uint32_t has_steps, has_densify_score;
    uint32_t C, N;
    uint32_t width, height;
    uint32_t wgs_per_row;
    uint32_t num_sh_buffer;
    uint32_t has_visit, skip_unrendered_reg;
    uint32_t sb_base, surfel;
};
static_assert(sizeof(FpboParams) == 53 * 8 + 22 * 4 + 17 * 4 + 4 /*pad*/,
              "params layout must match the slang struct");

using vkk::or_fallback;

void launch_fpbo_vk(
    const bool eval3d, const bool antialiased,
    const int64_t N,
    const ColorBasis color,
    std::vector<DeviceTensorFloat2D>& splats_world,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string& camera_model, const std::string& distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    const DeviceVector<int32_t>& camera_ids,
    const DeviceVector<int32_t>& gaussian_ids,
    DeviceTensor2D<uint2>& aabb,
    const std::vector<DeviceTensorFloat2D>& v_splats_world,
    const std::vector<DeviceTensorFloat2D>& v_splats_screen,
    const std::vector<DeviceTensorFloat2D>& g1_splats_world,
    const std::vector<DeviceTensorFloat2D>& g2_splats_world,
    const std::optional<DeviceVector<uint8_t>>& sh_packed,
    const std::optional<DeviceVector<float4>>& sh_quant_bounds,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    NonShQuantState non_sh,
    SplatVisitState visit, ProjectiveDepthOptim depth,
    DeviceVector<float>& radii,
    DeviceVector<float>& densify_score,
    const float lr_means, const float lr_quats, const float lr_scales,
    const float lr_opacs, const float lr_features_dc,
    const float lr_features_sh, const float lr_features_sb,
    const float max_gauss_ratio,
    const float scale_regularization_weight,
    const float mcmc_opacity_reg_weight, const float mcmc_scale_reg_weight,
    const float erank_reg_weight, const float erank_reg_weight_s3,
    const float quat_norm_reg_weight, const bool surfel,
    const float dc_reg_weight, const float sh_reg_weight,
    const float sb_reg_weight,
    const float max_screen_size, const float max_screen_size_penalty,
    bool use_scale_agnostic_mean, bool color_trust_linear, float eps_tr,
    bool sh_relative_step,
    std::variant<int32_t, DeviceVector<int32_t>> step, int quantization_level,
    bool serv) {
    if (N == 0)
        return;
    if (quantization_level < 0 || quantization_level > 1)
        throw std::runtime_error(
            "fused_projection_bwd_optimizer: quantization_level must be "
            "0 or 1; got " + std::to_string(quantization_level));

    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion);

    Vanilla3DGS<0>::WorldBuffer wb(splats_world);
    Vanilla3DGS<0>::WorldBuffer vwb(
        const_cast<std::vector<DeviceTensorFloat2D>&>(v_splats_world));
    Vanilla3DGS<0>::WorldBuffer g1b(
        const_cast<std::vector<DeviceTensorFloat2D>&>(g1_splats_world));
    Vanilla3DGS<0>::WorldBuffer g2b(
        const_cast<std::vector<DeviceTensorFloat2D>&>(g2_splats_world));

    // The row holds the model's every band; the kernel's degree is capped at
    // the runtime warmup degree (mirrors the CUDA dispatcher).
    const uint32_t num_sh_buffer = (uint32_t)(wb.raw_stride(5) / 3);
    const ColorSpec cs = color_spec(color, num_sh_buffer);
    const int sh_degree = (int)cs.sh_degree;

    const uint32_t C = (uint32_t)viewmats.size<0>();
    const bool packed = (camera_ids.data_ptr() && gaussian_ids.data_ptr());

    vkk::PackedCameraRanges ranges;
    if (packed)
        ranges = vkk::build_packed_camera_ranges(gaussian_ids, N);

    const int32_t scalar_step =
        std::get_if<int32_t>(&step) ? std::get<int32_t>(step) : -1;
    const uint64_t steps_ptr =
        std::get_if<DeviceVector<int32_t>>(&step)
            ? (uint64_t)std::get<DeviceVector<int32_t>>(step).data_ptr()
            : 0;

    const bool level1 = quantization_level == 1;
    if (level1 && (sh_degree > 0 || cs.sb_lobes > 0) &&
        (!sh_packed.has_value() || !sh_quant_bounds.has_value() ||
         !sh_value_packed.has_value() || !sh_value_bounds.has_value()))
        throw std::runtime_error(
            "fused_projection_bwd_optimizer: quantization_level 1 requires "
            "the packed SH state + value buffers");

    uint32_t vw_mask = 0;
    for (int c = 0; c < 5; c++)
        if (vwb.raw_data(c))
            vw_mask |= 1u << c;

    FpboParams p{};
    p.means = (uint64_t)wb.raw_data(0);
    p.quats = (uint64_t)wb.raw_data(1);
    p.scales = (uint64_t)wb.raw_data(2);
    p.opacities = (uint64_t)wb.raw_data(3);
    p.features_dc = (uint64_t)wb.raw_data(4);
    p.features_sh = or_fallback((uint64_t)wb.raw_data(5));
    p.viewmats = (uint64_t)viewmats.data_ptr();
    p.intrins = (uint64_t)intrins.data_ptr();
    p.dist_coeffs = or_fallback(dist_coeffs.data_ptr());
    p.camera_id_bounds = or_fallback(
        (uint64_t)(packed ? ranges.camera_id_bounds.data_ptr() : nullptr));
    p.camera_ids = or_fallback((uint64_t)(packed ? camera_ids.data_ptr()
                                                 : nullptr));
    p.aabb = (uint64_t)aabb.data_ptr();
    if (eval3d) {
        Vanilla3DGUT<0>::ScreenBuffer vsb(
            const_cast<std::vector<DeviceTensorFloat2D>&>(v_splats_screen));
        p.vs_screen = (uint64_t)vsb.raw_data();
    } else {
        Vanilla3DGS<0>::ScreenBuffer vsb(
            const_cast<std::vector<DeviceTensorFloat2D>&>(v_splats_screen));
        p.vs_screen = (uint64_t)vsb.raw_data();
    }
    p.vw_means = or_fallback((uint64_t)vwb.raw_data(0));
    p.vw_quats = or_fallback((uint64_t)vwb.raw_data(1));
    p.vw_scales = or_fallback((uint64_t)vwb.raw_data(2));
    p.vw_opacities = or_fallback((uint64_t)vwb.raw_data(3));
    p.vw_dc = or_fallback((uint64_t)vwb.raw_data(4));
    p.g1_means = or_fallback((uint64_t)g1b.raw_data(0));
    p.g1_quats = or_fallback((uint64_t)g1b.raw_data(1));
    p.g1_scales = or_fallback((uint64_t)g1b.raw_data(2));
    p.g1_opacities = or_fallback((uint64_t)g1b.raw_data(3));
    p.g1_dc = or_fallback((uint64_t)g1b.raw_data(4));
    p.g1_sh = or_fallback((uint64_t)g1b.raw_data(5));
    p.g2_means = or_fallback((uint64_t)g2b.raw_data(0));
    p.g2_quats = or_fallback((uint64_t)g2b.raw_data(1));
    p.g2_scales = or_fallback((uint64_t)g2b.raw_data(2));
    p.g2_opacities = or_fallback((uint64_t)g2b.raw_data(3));
    p.g2_dc = or_fallback((uint64_t)g2b.raw_data(4));
    p.g2_sh = or_fallback((uint64_t)g2b.raw_data(5));
    p.sh_packed = or_fallback(
        sh_packed.has_value() ? (uint64_t)sh_packed->data_ptr() : 0);
    p.sh_quant_bounds = or_fallback(
        sh_quant_bounds.has_value() ? (uint64_t)sh_quant_bounds->data_ptr()
                                    : 0);
    p.sh_value_packed = or_fallback(
        sh_value_packed.has_value() ? (uint64_t)sh_value_packed->data_ptr()
                                    : 0);
    p.sh_value_bounds = or_fallback(
        sh_value_bounds.has_value() ? (uint64_t)sh_value_bounds->data_ptr()
                                    : 0);
    p.nq_means_packed = or_fallback(non_sh.means_packed);
    p.nq_quats_packed = or_fallback(non_sh.quats_packed);
    p.nq_scales_packed = or_fallback(non_sh.scales_packed);
    p.nq_opacities_packed = or_fallback(non_sh.opacities_packed);
    p.nq_dc_packed = or_fallback(non_sh.features_dc_packed);
    p.nq_means_bounds = or_fallback(non_sh.means_bounds);
    p.nq_quats_bounds = or_fallback(non_sh.quats_bounds);
    p.nq_scales_bounds = or_fallback(non_sh.scales_bounds);
    p.nq_opacities_bounds = or_fallback(non_sh.opacities_bounds);
    p.nq_dc_bounds = or_fallback(non_sh.features_dc_bounds);
    p.radii = or_fallback(radii.data_ptr());
    p.densify_score = or_fallback(densify_score.data_ptr());
    p.steps = or_fallback(steps_ptr);
    p.visit_counters = or_fallback((uint64_t)visit.counters);
    p.has_visit = visit.counters ? 1u : 0u;
    p.skip_unrendered_reg = visit.skip_unrendered_reg ? 1u : 0u;
    p.depth_states = vkk::or_fallback(depth.states);
    p.depth_information = vkk::or_fallback(depth.information);
    p.depth_centers = vkk::or_fallback(depth.centers);
    p.depth_cameras = vkk::or_fallback(depth.camera_indices);
    p.depth_lr = depth.lr; p.depth_angular_lr = depth.angular_lr;
    p.has_depth = depth.states ? 1u : 0u;
    p.depth_photo = depth.single_photometric;
    p.depth_relative = depth.angular_relative;
    p.depth_angular_bound = vkk::or_fallback(depth.angular_bound);
    p.depth_has_bound = depth.angular_bound ? 1u : 0u;

    p.lr_means = lr_means;
    p.lr_quats = lr_quats;
    p.lr_scales = lr_scales;
    p.lr_opacs = lr_opacs;
    p.lr_features_dc = lr_features_dc;
    p.lr_features_sh = lr_features_sh;
    p.lr_features_sb = lr_features_sb;
    p.max_gauss_ratio = max_gauss_ratio;
    // Per-splat weights are averaged over N (mirrors the CUDA wrapper).
    p.scale_regularization_weight = scale_regularization_weight / (float)N;
    p.mcmc_opacity_reg_weight = mcmc_opacity_reg_weight / (float)N;
    p.mcmc_scale_reg_weight = mcmc_scale_reg_weight / (float)N;
    p.erank_reg_weight = erank_reg_weight / (float)N;
    p.erank_reg_weight_s3 = erank_reg_weight_s3 / (float)N;
    p.quat_norm_reg_weight = quat_norm_reg_weight / (float)N;
    p.dc_reg_weight = 2.0f * dc_reg_weight / 3.0f;
    p.sh_reg_weight = 2.0f * sh_reg_weight / (float)(3 * N);
    p.sb_reg_weight = 2.0f * sb_reg_weight / (float)(3 * N);
    p.max_screen_size = max_screen_size;
    p.max_screen_size_penalty =
        radii.data_ptr() ? max_screen_size_penalty : 0.0f;
    p.eps_tr = eps_tr;
    p.scalar_step = scalar_step;
    p.has_steps = steps_ptr ? 1u : 0u;
    p.has_densify_score = densify_score.data_ptr() ? 1u : 0u;
    p.num_sh_buffer = num_sh_buffer;
    p.sb_base = cs.sb_base;
    p.surfel = surfel ? 1u : 0u;
    p.C = C;
    p.N = (uint32_t)N;
    p.width = image_width;
    p.height = image_height;

    vkk::Fold f = vkk::fold_1d(N, 256);
    p.wgs_per_row = f.per_row;
    backend::vk::SpecList spec{
        cd.cam,
        (uint32_t)sh_degree,
        antialiased ? 1u : 0u,
        level1 ? 16u : 0u,  // kShValueBits: level 1 reads SH via the codec
        packed ? 1u : 0u,
        cs.sb_lobes,
        eval3d ? 1u : 0u,
        use_scale_agnostic_mean ? 1u : 0u,
        color_trust_linear ? (sh_relative_step ? 2u : 1u) : 0u,
        level1 ? 1u : 0u,
        (level1 && non_sh.enabled) ? 1u : 0u,
        vw_mask,
        serv ? 1u : 0u,
        cd.dist};
    vkk::dispatch_ring("fpbo.fpbo", spec, f.per_row, f.rows, 1, &p,
                       sizeof(p));
}

}  // namespace

/* API definitions matching kernels/optim/FusedProjectionBwdOptim.cuh */

#define _FPBO_ARGS                                                          \
    num_splats, color, splats_world, viewmats, intrins,                     \
        image_width, image_height, camera_model, distortion, dist_coeffs,   \
        camera_ids,                                                         \
        gaussian_ids, aabb, v_splats_world, v_splats_screen,                \
        g1_splats_world, g2_splats_world, sh_packed, sh_quant_bounds,       \
        sh_value_packed, sh_value_bounds, non_sh, visit, depth, radii,             \
        densify_score,                                                      \
        lr_means, lr_quats, lr_scales, lr_opacs, lr_features_dc,            \
        lr_features_sh, lr_features_sb, max_gauss_ratio,                    \
        scale_regularization_weight,                                        \
        mcmc_opacity_reg_weight, mcmc_scale_reg_weight, erank_reg_weight,   \
        erank_reg_weight_s3, quat_norm_reg_weight, surfel, dc_reg_weight,   \
        sh_reg_weight, sb_reg_weight,                                       \
        max_screen_size, max_screen_size_penalty,                           \
        use_scale_agnostic_mean, color_trust_linear,                        \
        eps_tr, sh_relative_step, step, quantization_level, serv

#define _FPBO_PARAMS                                                        \
    const int64_t num_splats, const ColorBasis color,                       \
        std::vector<DeviceTensorFloat2D> splats_world,                      \
        const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,                  \
        const uint32_t image_width, const uint32_t image_height,            \
        const std::string camera_model, const std::string distortion,       \
        const DeviceTensor2D<float>& dist_coeffs,                                  \
        const DeviceVector<int32_t> camera_ids,                             \
        const DeviceVector<int32_t> gaussian_ids, DeviceTensor2D<uint2> aabb, \
        const std::vector<DeviceTensorFloat2D> v_splats_world,              \
        const std::vector<DeviceTensorFloat2D> v_splats_screen,             \
        const std::vector<DeviceTensorFloat2D> g1_splats_world,             \
        const std::vector<DeviceTensorFloat2D> g2_splats_world,             \
        const std::optional<DeviceVector<uint8_t>>& sh_packed,                     \
        const std::optional<DeviceVector<float4>>& sh_quant_bounds,               \
        const std::optional<DeviceVector<uint8_t>>& sh_value_packed,               \
        const std::optional<DeviceVector<float2>>& sh_value_bounds,               \
        NonShQuantState non_sh, SplatVisitState visit, ProjectiveDepthOptim depth,                      \
        DeviceVector<float> radii,                                          \
        DeviceVector<float> densify_score, const float lr_means,            \
        const float lr_quats, const float lr_scales, const float lr_opacs,  \
        const float lr_features_dc, const float lr_features_sh,             \
        const float lr_features_sb,                                         \
        const float max_gauss_ratio,                                        \
        const float scale_regularization_weight,                            \
        const float mcmc_opacity_reg_weight,                                \
        const float mcmc_scale_reg_weight, const float erank_reg_weight,    \
        const float erank_reg_weight_s3, const float quat_norm_reg_weight,  \
        const bool surfel,                                                  \
        const float dc_reg_weight, const float sh_reg_weight,               \
        const float sb_reg_weight,                                          \
        const float max_screen_size, const float max_screen_size_penalty,   \
        bool use_scale_agnostic_mean, bool color_trust_linear,              \
        float eps_tr, bool sh_relative_step,                                \
        std::variant<int32_t, DeviceVector<int32_t>> step, int quantization_level, \
        bool serv

static void _fpbo_call(bool eval3d, bool antialiased, _FPBO_PARAMS) {
    launch_fpbo_vk(eval3d, antialiased, num_splats, color,
                   splats_world, viewmats, intrins, image_width, image_height,
                   camera_model, distortion, dist_coeffs, camera_ids,
                   gaussian_ids, aabb,
                   v_splats_world, v_splats_screen, g1_splats_world,
                   g2_splats_world, sh_packed, sh_quant_bounds,
                   sh_value_packed, sh_value_bounds, non_sh, visit, depth, radii,
                   densify_score, lr_means, lr_quats, lr_scales, lr_opacs,
                   lr_features_dc, lr_features_sh, lr_features_sb,
                   max_gauss_ratio,
                   scale_regularization_weight, mcmc_opacity_reg_weight,
                   mcmc_scale_reg_weight, erank_reg_weight,
                   erank_reg_weight_s3, quat_norm_reg_weight, surfel,
                   dc_reg_weight, sh_reg_weight, sb_reg_weight, max_screen_size,
                   max_screen_size_penalty,
                   use_scale_agnostic_mean, color_trust_linear, eps_tr,
                   sh_relative_step, step, quantization_level, serv);
}

void fused_projection_bwd_optimizer_3dgs(_FPBO_PARAMS) {
    _fpbo_call(/*eval3d=*/false, /*antialiased=*/false, _FPBO_ARGS);
}

void fused_projection_bwd_optimizer_mip(_FPBO_PARAMS) {
    _fpbo_call(/*eval3d=*/false, /*antialiased=*/true, _FPBO_ARGS);
}

void fused_projection_bwd_optimizer_3dgut(_FPBO_PARAMS) {
    _fpbo_call(/*eval3d=*/true, /*antialiased=*/false, _FPBO_ARGS);
}
