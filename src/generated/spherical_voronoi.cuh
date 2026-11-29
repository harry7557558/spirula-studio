#pragma once

#include "generated/slang.cuh"

inline __device__ float dot_0(float3  x_0, float3  y_0)
{
    int i_0 = int(0);
    float result_0 = 0.0f;
    for(;;)
    {
        if(i_0 < int(3))
        {
        }
        else
        {
            break;
        }
        float result_1 = result_0 + _slang_vector_get_element(x_0, i_0) * _slang_vector_get_element(y_0, i_0);
        i_0 = i_0 + int(1);
        result_0 = result_1;
    }
    return result_0;
}

inline __device__ float4  sv_prepare_site(float3  raw_0, float log_tau_0, float * inv_norm_0)
{
    float _S1 = (F32_rsqrt(((F32_max((dot_0(raw_0, raw_0)), (1.00000000317107685e-30f))))));
    *inv_norm_0 = _S1;
    float tau_0 = (F32_exp(((F32_min((log_tau_0), (12.0f))))));
    return make_float4 ((raw_0 * make_float3 (tau_0 * _S1)).x, (raw_0 * make_float3 (tau_0 * _S1)).y, (raw_0 * make_float3 (tau_0 * _S1)).z, tau_0);
}

inline __device__ float clamp_0(float x_1, float minBound_0, float maxBound_0)
{
    return (F32_min(((F32_max((x_1), (minBound_0)))), (maxBound_0)));
}

inline __device__ float2  sv_logit_bounds(float4  site_0, float shift_0, float3  axis_0, float cos_a_0, float sin_a_0)
{
    float tau_1 = site_0.w;
    float cos_b_0;
    if(tau_1 > 0.0f)
    {
        cos_b_0 = clamp_0(dot_0(float3 {site_0.x, site_0.y, site_0.z}, axis_0) / tau_1, -1.0f, 1.0f);
    }
    else
    {
        cos_b_0 = 1.0f;
    }
    float sin_b_0 = (F32_sqrt(((F32_max((1.0f - cos_b_0 * cos_b_0), (0.0f))))));
    float hi_0;
    if(cos_b_0 >= cos_a_0)
    {
        hi_0 = 1.0f;
    }
    else
    {
        hi_0 = cos_b_0 * cos_a_0 + sin_b_0 * sin_a_0;
    }
    float lo_0;
    if(cos_b_0 <= (- cos_a_0))
    {
        lo_0 = -1.0f;
    }
    else
    {
        lo_0 = cos_b_0 * cos_a_0 - sin_b_0 * sin_a_0;
    }
    return make_float2 (lo_0, hi_0) * make_float2 (tau_1) - make_float2 (shift_0 * tau_1);
}

inline __device__ float sv_cull_threshold(float floor_logit_0)
{
    return floor_logit_0 - 14.0f;
}

inline __device__ bool sv_fixed_reference(float floor_logit_1, float ceiling_0)
{
    return (ceiling_0 - floor_logit_1) <= 64.0f;
}

inline __device__ void sv_accumulate(float logit_0, float3  color_0, float * m_0, float * z_0, float3  * acc_0)
{
    if(logit_0 > (*m_0))
    {
        float s_0 = (F32_exp((*m_0 - logit_0)));
        *z_0 = *z_0 * s_0 + 1.0f;
        *acc_0 = *acc_0 * make_float3 (s_0) + color_0;
        *m_0 = logit_0;
    }
    else
    {
        float e_0 = (F32_exp((logit_0 - *m_0)));
        *z_0 = *z_0 + e_0;
        *acc_0 = *acc_0 + make_float3 (e_0) * color_0;
    }
    return;
}

inline __device__ void sv_site_grad(float4  site_1, float shift_1, float inv_norm_1, float log_tau_1, float3  sum_wg_0, float sum_vl_0, float3  sum_vl_d_0, float3  * v_raw_0, float * v_log_tau_0, float3  * v_color_0)
{
    float tau_2 = site_1.w;
    float3  s_hat_0;
    if(tau_2 > 0.0f)
    {
        s_hat_0 = float3 {site_1.x, site_1.y, site_1.z} / make_float3 (tau_2);
    }
    else
    {
        s_hat_0 = make_float3 (0.0f);
    }
    *v_color_0 = sum_wg_0;
    float _S2;
    if(log_tau_1 < 12.0f)
    {
        _S2 = dot_0(float3 {site_1.x, site_1.y, site_1.z}, sum_vl_d_0) - shift_1 * tau_2 * sum_vl_0;
    }
    else
    {
        _S2 = 0.0f;
    }
    *v_log_tau_0 = _S2;
    *v_raw_0 = make_float3 (tau_2 * inv_norm_1) * (sum_vl_d_0 - s_hat_0 * make_float3 (dot_0(s_hat_0, sum_vl_d_0)));
    return;
}

