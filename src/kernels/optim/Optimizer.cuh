#pragma once

#include "core/ProjectiveDepthState.h"
#include <core/Tensor.h>
#include "core/ColorBasis.h"
#include "core/ColorTrustState.h"
#include "core/NonShQuantState.h"
#include "core/SplatVisitState.h"
#include "kernels/projection/ProjectionBwdQuantGrad.cuh"   // GradQuantBuffers


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void set_zero_tensor(DeviceVector<float> x);


void fused_adam(
    DeviceVector<float> param,
    DeviceVector<float> grad,
    DeviceVector<float> exp_avg,
    DeviceVector<float> exp_avg_sq,
    float lr,
    float beta1,
    float beta2,
    float eps,
    int step
);


void offloaded_adam(
    DeviceVector<float> param,      // Device
    DeviceVector<float> grad,       // Device
    float* exp_avg,                 // Host, param.size() floats
    float* exp_avg_sq,              // Host, param.size() floats
    float lr, float beta1, float beta2, float eps, int step
);


void semi_offloaded_adam(
    DeviceVector<float> param,      // Device
    DeviceVector<float> grad,       // Device
    float* exp_avg,                 // Host, param.size() floats
    float* exp_avg_sq,              // Host, param.size() floats
    float lr, float beta1, float beta2, float eps, int step
);


void fused_adam_multi(
    std::vector<DeviceVector<float>> params,
    std::vector<DeviceVector<float>> grads,
    std::vector<DeviceVector<float>> exp_avgs,
    std::vector<DeviceVector<float>> exp_avg_sqs,
    float lr,
    float beta1,
    float beta2,
    float eps,
    int step
);


void fused_adam_riemannian_quat(
    DeviceVector<float4> param,
    DeviceVector<float4> grad,
    DeviceVector<float4> exp_avg,
    DeviceVector<float4> exp_avg_sq,
    float lr,
    float beta1,
    float beta2,
    float eps,
    int step
);


void fused_newton(
    DeviceVector<float> param,
    DeviceVector<float> grad,
    DeviceVector<float> hess_diag,
    DeviceVector<float> exp_avg,
    DeviceVector<float> exp_avg_sq,
    float lr,
    float beta1,
    float beta2,
    float eps,
    int step1,
    int step2
);


void fused_newton_multi(
    std::vector<DeviceVector<float>> params,
    std::vector<DeviceVector<float>> grads,
    std::vector<DeviceVector<float>> hess_diags,
    std::vector<DeviceVector<float>> exp_avgs,
    std::vector<DeviceVector<float>> exp_avg_sqs,
    float lr,
    float beta1,
    float beta2,
    float eps,
    int step1,
    int step2
);


void fused_adam_scale_agnostic_mean(
    DeviceVector<float3> param,
    DeviceVector<float3> grad,
    DeviceVector<float3> exp_avg,
    DeviceVector<float3> exp_avg_sq,
    DeviceVector<float3> scales,
    DeviceVector<float4> quats,
    DeviceVector<float> opacities,
    DeviceVector<float> radii,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    int step
);


void fused_optim_3dgs_geometry(
    int64_t num_splats,
    DeviceVector<float3> means, DeviceVector<float3> v_means, DeviceVector<float3> g1_means, DeviceVector<float3> g2_means,
    DeviceVector<float4> quats, DeviceVector<float4> v_quats, DeviceVector<float4> g1_quats, DeviceVector<float4> g2_quats,
    DeviceVector<float3> scales, DeviceVector<float3> v_scales, DeviceVector<float3> g1_scales, DeviceVector<float3> g2_scales,
    DeviceVector<float> opacities, DeviceVector<float> v_opacities, DeviceVector<float> g1_opacities, DeviceVector<float> g2_opacities,
    // The fp32 DC path uses the separate Adam launch.
    DeviceVector<float3> features_dc, DeviceVector<float3> v_features_dc,
    DeviceVector<float> radii,
    // optional [N] densification world-grad score output; empty disables.
    DeviceVector<float> densify_score,
    const float lr_means, const float lr_quats, const float lr_scales, const float lr_opacs,
    const float lr_features_dc,
    const float max_gauss_ratio, const float scale_regularization_weight,
    const float mcmc_opacity_reg_weight, const float mcmc_scale_reg_weight,
    const float erank_reg_weight, const float erank_reg_weight_s3, const float quat_norm_reg_weight,
    bool surfel,  // 2DGS: the scale regularizers see x and y only
    const float dc_reg_weight, const float sh_reg_weight,
    const float max_screen_size, const float max_screen_size_penalty,
    bool use_scale_agnostic_mean,
    ColorTrustState color_trust,
    NonShQuantState non_sh,
    SplatVisitState visit,
    GradQuantBuffers gq, ProjectiveDepthOptim depth,
    int32_t step, DeviceVector<int32_t> per_splat_steps,
    float grad_scale, bool zero_grad, DeviceVector<float> auxiliary_opacities,
    bool serv  // SERV votes instead of Adam (shaders/serv.slang); needs non_sh
);


void fused_adam_step(
    int64_t num_splats,
    DeviceTensorFloat2D param,
    DeviceTensorFloat2D grad,
    DeviceTensorFloat2D exp_avg,
    DeviceTensorFloat2D exp_avg_sq,
    float lr,
    int32_t step, DeviceVector<int32_t> per_splat_steps,
    float l2_reg,
    float l2_reg_offset,
    SbOptimCells sb,
    float grad_scale, bool zero_grad
);


void fused_adagrad_step(
    DeviceTensorFloat2D param,
    DeviceTensorFloat2D grad,
    DeviceTensorFloat2D accum,
    float lr
);


void fused_adam_step_quantized(
    int64_t num_splats,
    DeviceTensorFloat2D param,
    DeviceTensorFloat2D grad,
    uint8_t* packed,                    // AoS (u, sqrt_g2) packed
    float4* quant_bounds,
    float lr,
    int32_t step, DeviceVector<int32_t> per_splat_steps,
    float l2_reg,
    float l2_reg_offset,
    int bits,                           // 4 or 8 -- selects QuantizedAdamState<BITS, 256>
    ColorTrustState color_trust,
    SbOptimCells sb,
    float grad_scale, bool zero_grad
);


void fused_adam_step_quantized_value(
    int64_t num_splats,
    int64_t param_numel,                // = num_splats * stride (e.g. 3 * num_sh)
    DeviceTensorFloat2D grad,           // fp32 dense [num_splats, stride]; null under grad-quant
    // Block-wise quantized SH grad (non-FPBO grad-quant path); null keeps the
    // fp32 `grad` read.
    const uint8_t* grad_q_packed,
    const float2*  grad_q_bounds,
    uint8_t* optim_packed,
    float4*  optim_bounds,
    uint8_t* value_packed,
    float2*  value_bounds,
    float lr,
    int32_t step, DeviceVector<int32_t> per_splat_steps,
    float l2_reg,
    float l2_reg_offset,
    int optim_bits,                     // 4 or 8
    int value_bits,                     // 8 or 16
    ColorTrustState color_trust,
    SbOptimCells sb,
    float grad_scale, bool zero_grad,
    bool serv                           // SERV votes; optim 8, value 16 bits only
);


void fused_3dgs2tr_mean_optim(
    DeviceVector<float3> means,
    DeviceVector<float3> vr_means,
    DeviceVector<float3> h_means,
    DeviceVector<float3> scales,
    DeviceVector<float4> quats,
    DeviceVector<float> opacities,
    DeviceVector<float3> exp_avg_means,
    DeviceVector<float3> exp_avg_sq_means,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    int step1,
    int step2
);


void fused_3dgs2tr_scale_optim(
    DeviceVector<float3> scales,
    DeviceVector<float3> vr_scales,
    DeviceVector<float3> h_scales,
    DeviceVector<float> opacities,
    DeviceVector<float3> exp_avg_scales,
    DeviceVector<float3> exp_avg_sq_scales,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    int step1,
    int step2
);


void fused_3dgs2tr_color_optim(
    DeviceVector<float3> colors,
    DeviceVector<float3> vr_colors,
    DeviceVector<float3> h_colors,
    DeviceVector<float> opacities,
    DeviceVector<float3> exp_avg_colors,
    DeviceVector<float3> exp_avg_sq_colors,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    int step1,
    int step2
);


void fused_3dgs2tr_opacity_optim(
    DeviceVector<float> opacities,
    DeviceVector<float> vr_opacities,
    DeviceVector<float> h_opacities,
    DeviceVector<float> exp_avg_opacities,
    DeviceVector<float> exp_avg_sq_opacities,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    int step1,
    int step2
);


void fused_3dgs2tr_quat_optim(
    DeviceVector<float4> quats,
    DeviceVector<float4> vr_quats,
    DeviceVector<float4> h_quats,
    DeviceVector<float3> scales,
    DeviceVector<float> opacities,
    DeviceVector<float4> exp_avg_quats,
    DeviceVector<float4> exp_avg_sq_quats,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    int step1,
    int step2
);


void fused_adam_linear_rgb_optim(
    DeviceVector<float> param,
    DeviceVector<float> grad,
    DeviceVector<float> exp_avg,
    DeviceVector<float> exp_avg_sq,
    float lr,
    float beta1,
    float beta2,
    float eps,
    int step
);


void fused_adamtr_linear_rgb_optim(
    DeviceVector<float3> param,
    DeviceVector<float3> grad,
    DeviceVector<float3> exp_avg,
    DeviceVector<float3> exp_avg_sq,
    DeviceVector<float> opacities,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    float dc_reg_weight,
    float sh_reg_weight,
    int step,
    float grad_scale, bool zero_grad
);


void fused_adamtr_rgb_optim(
    DeviceVector<float3> param,
    DeviceVector<float3> grad,
    DeviceVector<float3> exp_avg,
    DeviceVector<float3> exp_avg_sq,
    DeviceVector<float> opacities,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    float dc_reg_weight,
    float sh_reg_weight,
    int step,
    float grad_scale, bool zero_grad
);


void fused_adamtr_linear_rgb_sh_optim(
    DeviceTensor2D<float3> param,
    DeviceTensor2D<float3> grad,
    DeviceTensor2D<float3> exp_avg,
    DeviceTensor2D<float3> exp_avg_sq,
    DeviceVector<float3> colors,
    DeviceVector<float> opacities,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    bool sh_relative_step,
    float sh_reg_weight,
    int step,
    SbOptimCells sb,
    float grad_scale, bool zero_grad
);


void fused_adamtr_rgb_sh_optim(
    DeviceTensor2D<float3> param,
    DeviceTensor2D<float3> grad,
    DeviceTensor2D<float3> exp_avg,
    DeviceTensor2D<float3> exp_avg_sq,
    DeviceVector<float3> colors,
    DeviceVector<float> opacities,
    float lr,
    float beta1,
    float beta2,
    float eps,
    float eps_tr,
    bool sh_relative_step,
    float sh_reg_weight,
    int step,
    SbOptimCells sb,
    float grad_scale, bool zero_grad
);


void increment_int32_inplace(DeviceVector<int32_t> data, int64_t n);


void float_add_into(DeviceVector<float> dst, DeviceVector<float> src, int64_t n);


void float_max_into(DeviceVector<float> dst, DeviceVector<float> src, int64_t n);
