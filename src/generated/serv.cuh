#pragma once

#include "generated/slang.cuh"

inline __device__ float serv_vote1(float g_0, float * g1_0, float * g2_0)
{
    float work_0 = 0.87999999523162842f * (F32_sqrt(((F32_max((*g2_0), (0.0f)))))) + (F32_abs((g_0)));
    *g1_0 = 0.87999999523162842f * *g1_0 + g_0;
    *g2_0 = work_0 * work_0;
    return *g1_0 / (work_0 + 1.00000000362749373e-15f);
}

inline __device__ float clamp_0(float x_0, float minBound_0, float maxBound_0)
{
    return (F32_min(((F32_max((x_0), (minBound_0)))), (maxBound_0)));
}

inline __device__ float serv_clamp_logit(float x_1)
{
    return clamp_0(x_1, -7.0f, 8.0f);
}

inline __device__ float dot_0(float3  x_2, float3  y_0)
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
        float result_1 = result_0 + _slang_vector_get_element(x_2, i_0) * _slang_vector_get_element(y_0, i_0);
        i_0 = i_0 + int(1);
        result_0 = result_1;
    }
    return result_0;
}

inline __device__ float dot_1(float4  x_3, float4  y_1)
{
    int i_1 = int(0);
    float result_2 = 0.0f;
    for(;;)
    {
        if(i_1 < int(4))
        {
        }
        else
        {
            break;
        }
        float result_3 = result_2 + _slang_vector_get_element(x_3, i_1) * _slang_vector_get_element(y_1, i_1);
        i_1 = i_1 + int(1);
        result_2 = result_3;
    }
    return result_2;
}

inline __device__ float3  serv_vote3(float3  g_1, float3  * g1_1, float3  * g2_1)
{
    float work_1 = 0.87999999523162842f * (F32_sqrt(((F32_max(((*g2_1).x), (0.0f)))))) + (F32_sqrt((dot_0(g_1, g_1))));
    *g1_1 = make_float3 (0.87999999523162842f) * *g1_1 + g_1;
    *g2_1 = make_float3 (work_1 * work_1);
    return *g1_1 / make_float3 (work_1 + 1.00000000362749373e-15f);
}

inline __device__ float3  exp_0(float3  x_4)
{
    float3  result_4;
    int i_2 = int(0);
    for(;;)
    {
        if(i_2 < int(3))
        {
        }
        else
        {
            break;
        }
        *_slang_vector_get_element_ptr(&result_4, i_2) = (F32_exp((_slang_vector_get_element(x_4, i_2))));
        i_2 = i_2 + int(1);
    }
    return result_4;
}

inline __device__ float3  serv_mean_step(float4  quat_0, float3  log_scale_0, float3  g_2, float3  * g1_2, float3  * g2_2)
{
    float w_0 = quat_0.x;
    float x_5 = quat_0.y;
    float y_2 = quat_0.z;
    float z_0 = quat_0.w;
    float _S1 = y_2 * y_2;
    float _S2 = z_0 * z_0;
    float _S3 = x_5 * y_2;
    float _S4 = w_0 * z_0;
    float _S5 = x_5 * z_0;
    float _S6 = w_0 * y_2;
    float3  a0_0 = make_float3 (1.0f - 2.0f * (_S1 + _S2), 2.0f * (_S3 + _S4), 2.0f * (_S5 - _S6));
    float _S7 = x_5 * x_5;
    float _S8 = y_2 * z_0;
    float _S9 = w_0 * x_5;
    float3  a1_0 = make_float3 (2.0f * (_S3 - _S4), 1.0f - 2.0f * (_S7 + _S2), 2.0f * (_S8 + _S9));
    float3  a2_0 = make_float3 (2.0f * (_S5 + _S6), 2.0f * (_S8 - _S9), 1.0f - 2.0f * (_S7 + _S1));
    float3  s_0 = exp_0(log_scale_0);
    float3  vote_0 = serv_vote3(s_0 * make_float3 (dot_0(a0_0, g_2), dot_0(a1_0, g_2), dot_0(a2_0, g_2)), g1_2, g2_2);
    float3  vote_1 = vote_0 * s_0;
    return make_float3 (vote_1.x) * a0_0 + make_float3 (vote_1.y) * a1_0 + make_float3 (vote_1.z) * a2_0;
}

inline __device__ float3  cross_0(float3  left_0, float3  right_0)
{
    float _S10 = left_0.y;
    float _S11 = right_0.z;
    float _S12 = left_0.z;
    float _S13 = right_0.y;
    float _S14 = right_0.x;
    float _S15 = left_0.x;
    return make_float3 (_S10 * _S11 - _S12 * _S13, _S12 * _S14 - _S15 * _S11, _S15 * _S13 - _S10 * _S14);
}

inline __device__ float length_0(float4  x_6)
{
    return (F32_sqrt((dot_1(x_6, x_6))));
}

inline __device__ float4  normalize_0(float4  x_7)
{
    return x_7 / make_float4 (length_0(x_7));
}

inline __device__ float4  serv_rotate(float4  quat_1, float4  g_3, float lr_0, float4  * g1_3, float4  * g2_3)
{
    float3  qv_0 = float3 {quat_1.y, quat_1.z, quat_1.w};
    float3  gv_0 = float3 {g_3.y, g_3.z, g_3.w};
    float _S16 = quat_1.x;
    float3  torque_0 = make_float3 (0.5f) * (make_float3 (_S16) * gv_0 - make_float3 (g_3.x) * qv_0 + cross_0(qv_0, gv_0));
    float3  m_0 = float3 {(*g1_3).x, (*g1_3).y, (*g1_3).z};
    float3  s_1 = float3 {(*g2_3).x, (*g2_3).y, (*g2_3).z};
    float _S17 = -0.5f * lr_0;
    float3  _S18 = serv_vote3(torque_0, &m_0, &s_1);
    float3  omega_0 = make_float3 (_S17) * _S18;
    *g1_3 = make_float4 (m_0.x, m_0.y, m_0.z, 0.0f);
    *g2_3 = make_float4 (s_1.x, s_1.y, s_1.z, s_1.x);
    return normalize_0(make_float4 (_S16 - dot_0(omega_0, qv_0), (qv_0 + make_float3 (_S16) * omega_0 + cross_0(omega_0, qv_0)).x, (qv_0 + make_float3 (_S16) * omega_0 + cross_0(omega_0, qv_0)).y, (qv_0 + make_float3 (_S16) * omega_0 + cross_0(omega_0, qv_0)).z));
}

