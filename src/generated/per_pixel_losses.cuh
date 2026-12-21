#pragma once

#include "generated/slang.cuh"

struct DiffPair_float_0
{
    float primal_0;
    float differential_0;
};

inline __device__ void _d_min_0(DiffPair_float_0 * dpx_0, DiffPair_float_0 * dpy_0, float dOut_0)
{
    DiffPair_float_0 _S1 = *dpx_0;
    float _S2;
    if(((*dpx_0).primal_0) < ((*dpy_0).primal_0))
    {
        _S2 = dOut_0;
    }
    else
    {
        if(((*dpx_0).primal_0) > ((*dpy_0).primal_0))
        {
            _S2 = 0.0f;
        }
        else
        {
            _S2 = 0.5f * dOut_0;
        }
    }
    dpx_0->primal_0 = _S1.primal_0;
    dpx_0->differential_0 = _S2;
    DiffPair_float_0 _S3 = *dpy_0;
    if(((*dpy_0).primal_0) < (_S1.primal_0))
    {
        _S2 = dOut_0;
    }
    else
    {
        if(((*dpy_0).primal_0) > ((*dpx_0).primal_0))
        {
            _S2 = 0.0f;
        }
        else
        {
            _S2 = 0.5f * dOut_0;
        }
    }
    dpy_0->primal_0 = _S3.primal_0;
    dpy_0->differential_0 = _S2;
    return;
}

inline __device__ void _d_max_0(DiffPair_float_0 * dpx_1, DiffPair_float_0 * dpy_1, float dOut_1)
{
    DiffPair_float_0 _S4 = *dpx_1;
    float _S5;
    if(((*dpx_1).primal_0) > ((*dpy_1).primal_0))
    {
        _S5 = dOut_1;
    }
    else
    {
        if(((*dpx_1).primal_0) < ((*dpy_1).primal_0))
        {
            _S5 = 0.0f;
        }
        else
        {
            _S5 = 0.5f * dOut_1;
        }
    }
    dpx_1->primal_0 = _S4.primal_0;
    dpx_1->differential_0 = _S5;
    DiffPair_float_0 _S6 = *dpy_1;
    if(((*dpy_1).primal_0) > (_S4.primal_0))
    {
        _S5 = dOut_1;
    }
    else
    {
        if(((*dpy_1).primal_0) < ((*dpx_1).primal_0))
        {
            _S5 = 0.0f;
        }
        else
        {
            _S5 = 0.5f * dOut_1;
        }
    }
    dpy_1->primal_0 = _S6.primal_0;
    dpy_1->differential_0 = _S5;
    return;
}

inline __device__ void _d_clamp_0(DiffPair_float_0 * dpx_2, DiffPair_float_0 * dpMin_0, DiffPair_float_0 * dpMax_0, float dOut_2)
{
    DiffPair_float_0 _S7 = *dpx_2;
    bool _S8;
    if(((*dpx_2).primal_0) >= ((*dpMin_0).primal_0))
    {
        _S8 = ((*dpx_2).primal_0) <= ((*dpMax_0).primal_0);
    }
    else
    {
        _S8 = false;
    }
    float _S9;
    if(_S8)
    {
        _S9 = dOut_2;
    }
    else
    {
        _S9 = 0.0f;
    }
    dpx_2->primal_0 = _S7.primal_0;
    dpx_2->differential_0 = _S9;
    DiffPair_float_0 _S10 = *dpMin_0;
    if((_S7.primal_0) < ((*dpMin_0).primal_0))
    {
        _S9 = dOut_2;
    }
    else
    {
        _S9 = 0.0f;
    }
    dpMin_0->primal_0 = _S10.primal_0;
    dpMin_0->differential_0 = _S9;
    DiffPair_float_0 _S11 = *dpMax_0;
    if(((*dpx_2).primal_0) > ((*dpMax_0).primal_0))
    {
        _S9 = dOut_2;
    }
    else
    {
        _S9 = 0.0f;
    }
    dpMax_0->primal_0 = _S11.primal_0;
    dpMax_0->differential_0 = _S9;
    return;
}

inline __device__ float clamp_0(float x_0, float minBound_0, float maxBound_0)
{
    return (F32_min(((F32_max((x_0), (minBound_0)))), (maxBound_0)));
}

inline __device__ void _d_lerp_0(DiffPair_float_0 * dpx_3, DiffPair_float_0 * dpy_2, DiffPair_float_0 * dps_0, float dOut_3)
{
    float _S12 = (1.0f - (*dps_0).primal_0) * dOut_3;
    dpx_3->primal_0 = (*dpx_3).primal_0;
    dpx_3->differential_0 = _S12;
    DiffPair_float_0 _S13 = *dpy_2;
    float _S14 = (*dps_0).primal_0 * dOut_3;
    dpy_2->primal_0 = (*dpy_2).primal_0;
    dpy_2->differential_0 = _S14;
    float _S15 = (_S13.primal_0 - (*dpx_3).primal_0) * dOut_3;
    dps_0->primal_0 = _S13.primal_0;
    dps_0->differential_0 = _S15;
    return;
}

inline __device__ float lerp_0(float x_1, float y_0, float s_0)
{
    return x_1 + (y_0 - x_1) * s_0;
}

struct DiffPair_vectorx3Cfloatx2C3x3E_0
{
    float3  primal_0;
    float3  differential_0;
};

inline __device__ void _d_dot_0(DiffPair_vectorx3Cfloatx2C3x3E_0 * dpx_4, DiffPair_vectorx3Cfloatx2C3x3E_0 * dpy_3, float dOut_4)
{
    float3  x_d_result_0;
    *&((&x_d_result_0)->x) = (*dpy_3).primal_0.x * dOut_4;
    float3  y_d_result_0;
    *&((&y_d_result_0)->x) = (*dpx_4).primal_0.x * dOut_4;
    *&((&x_d_result_0)->y) = (*dpy_3).primal_0.y * dOut_4;
    *&((&y_d_result_0)->y) = (*dpx_4).primal_0.y * dOut_4;
    *&((&x_d_result_0)->z) = (*dpy_3).primal_0.z * dOut_4;
    *&((&y_d_result_0)->z) = (*dpx_4).primal_0.z * dOut_4;
    dpx_4->primal_0 = (*dpx_4).primal_0;
    dpx_4->differential_0 = x_d_result_0;
    dpy_3->primal_0 = (*dpy_3).primal_0;
    dpy_3->differential_0 = y_d_result_0;
    return;
}

inline __device__ float dot_0(float3  x_2, float3  y_1)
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
        float result_1 = result_0 + _slang_vector_get_element(x_2, i_0) * _slang_vector_get_element(y_1, i_0);
        i_0 = i_0 + int(1);
        result_0 = result_1;
    }
    return result_0;
}

inline __device__ void _d_abs_0(DiffPair_float_0 * dpx_5, float dOut_5)
{
    float _S16 = _slang_select(((*dpx_5).primal_0) > 0.0f, 1.0f,_slang_select(((*dpx_5).primal_0) == 0.0f, 0.0f,-1.0f)) * dOut_5;
    dpx_5->primal_0 = (*dpx_5).primal_0;
    dpx_5->differential_0 = _S16;
    return;
}

inline __device__ void _d_abs_vector_0(DiffPair_vectorx3Cfloatx2C3x3E_0 * dpx_6, float3  dOut_6)
{
    float3  _S17 = _slang_select(((*dpx_6).primal_0) > make_float3 (0.0f), make_float3 (1.0f),_slang_select(((*dpx_6).primal_0) == make_float3 (0.0f), make_float3 (0.0f),make_float3 (-1.0f))) * dOut_6;
    dpx_6->primal_0 = (*dpx_6).primal_0;
    dpx_6->differential_0 = _S17;
    return;
}

inline __device__ float3  abs_0(float3  x_3)
{
    float3  result_2;
    int i_1 = int(0);
    for(;;)
    {
        if(i_1 < int(3))
        {
        }
        else
        {
            break;
        }
        *_slang_vector_get_element_ptr(&result_2, i_1) = (F32_abs((_slang_vector_get_element(x_3, i_1))));
        i_1 = i_1 + int(1);
    }
    return result_2;
}

inline __device__ void _d_sqrt_0(DiffPair_float_0 * dpx_7, float dOut_7)
{
    float _S18 = 0.5f / (F32_sqrt(((F32_max((1.00000001168609742e-07f), ((*dpx_7).primal_0)))))) * dOut_7;
    dpx_7->primal_0 = (*dpx_7).primal_0;
    dpx_7->differential_0 = _S18;
    return;
}

inline __device__ void _d_rsqrt_0(DiffPair_float_0 * dpx_8, float dOut_8)
{
    float _S19 = -0.5f / ((*dpx_8).primal_0 * (F32_sqrt(((*dpx_8).primal_0)))) * dOut_8;
    dpx_8->primal_0 = (*dpx_8).primal_0;
    dpx_8->differential_0 = _S19;
    return;
}

inline __device__ void _d_log_0(DiffPair_float_0 * dpx_9, float dOut_9)
{
    float _S20 = 1.0f / (*dpx_9).primal_0 * dOut_9;
    dpx_9->primal_0 = (*dpx_9).primal_0;
    dpx_9->differential_0 = _S20;
    return;
}

inline __device__ void per_pixel_losses(float3  render_rgb_0, float3  ref_rgb_0, float render_depth_0, float ref_depth_0, float3  render_normal_0, float3  depth_normal_0, float3  ref_normal_0, float render_Ts_0, float3  rgb_dist_0, float depth_dist_0, float3  normal_dist_0, float median_depth_0, float3  median_normal_0, bool ref_alpha_0, bool rgb_mask_0, bool has_mask_0, bool alpha_mask_0, float saturation_threshold_0, float clip_cover_0, FixedArray<float, 19>  weights_0, FixedArray<float, 32>  * _S21)
{
    bool _S22;
    bool _S23;
    bool _S24;
    FixedArray<float, 32>  losses_0;
    bool mask_0;
    if(has_mask_0)
    {
        mask_0 = rgb_mask_0;
    }
    else
    {
        mask_0 = true;
    }
    bool keep_0;
    if(has_mask_0)
    {
        keep_0 = ref_alpha_0;
    }
    else
    {
        keep_0 = true;
    }
    bool _S25 = saturation_threshold_0 > 0.0f;
    float3  _S26;
    if(_S25)
    {
        float ring_0 = lerp_0(1.0f, 0.05000000074505806f, clamp_0((clip_cover_0 - 0.0020000000949949f) / 0.01799999922513962f, 0.0f, 1.0f));
        float3  over_0 = render_rgb_0 - ref_rgb_0;
        float _S27;
        if((over_0.x) <= 0.0f)
        {
            _S27 = 1.0f;
        }
        else
        {
            if((ref_rgb_0.x) >= saturation_threshold_0)
            {
                _S27 = 0.0f;
            }
            else
            {
                _S27 = ring_0;
            }
        }
        float _S28;
        if((over_0.y) <= 0.0f)
        {
            _S28 = 1.0f;
        }
        else
        {
            if((ref_rgb_0.y) >= saturation_threshold_0)
            {
                _S28 = 0.0f;
            }
            else
            {
                _S28 = ring_0;
            }
        }
        float _S29;
        if((over_0.z) <= 0.0f)
        {
            _S29 = 1.0f;
        }
        else
        {
            if((ref_rgb_0.z) >= saturation_threshold_0)
            {
                _S29 = 0.0f;
            }
            else
            {
                _S29 = ring_0;
            }
        }
        float3  _S30 = ref_rgb_0 + over_0 * make_float3 (_S27, _S28, _S29);
        _S26 = _S30;
    }
    else
    {
        _S26 = render_rgb_0;
    }
    bool normal_mask_0;
    if(_S25)
    {
        normal_mask_0 = (F32_min(((F32_min((_S26.x), (_S26.y)))), (_S26.z))) > saturation_threshold_0;
    }
    else
    {
        normal_mask_0 = false;
    }
    if(normal_mask_0)
    {
        normal_mask_0 = (F32_min(((F32_min((ref_rgb_0.x), (ref_rgb_0.y)))), (ref_rgb_0.z))) > saturation_threshold_0;
    }
    else
    {
        normal_mask_0 = false;
    }
    if(normal_mask_0)
    {
        mask_0 = false;
    }
    bool depth_mask_0 = ref_depth_0 != 0.0f;
    if((ref_normal_0.x + ref_normal_0.y + ref_normal_0.z) > -2.36599993705749512f)
    {
        normal_mask_0 = (dot_0(ref_normal_0, ref_normal_0)) > 0.25f;
    }
    else
    {
        normal_mask_0 = false;
    }
    float _S31 = _S26.x;
    float _S32 = _S26.y;
    float _S33 = _S26.z;
    float _S34 = ref_rgb_0.x;
    float _S35 = ref_rgb_0.y;
    float _S36 = ref_rgb_0.z;
    float dY_0 = 0.29899999499320984f * _S31 + 0.58700001239776611f * _S32 + 0.11400000005960464f * _S33 - (0.29899999499320984f * _S34 + 0.58700001239776611f * _S35 + 0.11400000005960464f * _S36);
    float dU_0 = -0.14712999761104584f * _S31 - 0.28885999321937561f * _S32 + 0.43599998950958252f * _S33 - (-0.14712999761104584f * _S34 - 0.28885999321937561f * _S35 + 0.43599998950958252f * _S36);
    float dV_0 = 0.61500000953674316f * _S31 - 0.51498997211456299f * _S32 - 0.10001000016927719f * _S33 - (0.61500000953674316f * _S34 - 0.51498997211456299f * _S35 - 0.10001000016927719f * _S36);
    float _S37 = float(mask_0);
    float3  _S38 = ref_rgb_0 - _S26;
    float3  _S39 = abs_0(_S38);
    float _S40 = dot_0(_S38, _S38) * 0.3333333432674408f;
    losses_0[int(0)] = _S37 * (weights_0[int(0)] * ((_S39.x + _S39.y + _S39.z) * 0.3333333432674408f) + weights_0[int(1)] * _S40 + weights_0[int(2)] * (F32_abs((dY_0))) + weights_0[int(3)] * dY_0 * dY_0 + weights_0[int(4)] * dU_0 * dU_0 + weights_0[int(5)] * dV_0 * dV_0);
    losses_0[int(1)] = _S37 * clamp_0(_S40, 0.0f, 1.0f);
    bool mean_median_mask_0;
    if(mask_0)
    {
        mean_median_mask_0 = keep_0;
    }
    else
    {
        mean_median_mask_0 = false;
    }
    float _S41 = float(depth_mask_0 & mean_median_mask_0);
    float _S42 = _S41 * (F32_max((render_depth_0), (0.00009999999747379f)));
    float _S43 = _S41 * (F32_max((ref_depth_0), (0.00009999999747379f)));
    losses_0[int(2)] = _S42;
    losses_0[int(3)] = _S43;
    losses_0[int(4)] = _S42 * _S42;
    losses_0[int(5)] = _S43 * _S43;
    losses_0[int(6)] = _S42 * _S43;
    if(mask_0)
    {
    }
    else
    {
        keep_0 = false;
    }
    bool _S44 = normal_mask_0 & keep_0;
    for(;;)
    {
        float norm2_0 = dot_0(render_normal_0, render_normal_0);
        bool _S45 = norm2_0 == 0.0f;
        _S22 = _S45;
        if(_S45)
        {
            _S26 = make_float3 (0.0f);
            break;
        }
        _S26 = render_normal_0 * make_float3 ((F32_rsqrt((norm2_0))));
        break;
    }
    float3  _S46;
    bool _S47 = !_S22;
    for(;;)
    {
        float norm2_1 = dot_0(depth_normal_0, depth_normal_0);
        bool _S48 = norm2_1 == 0.0f;
        _S23 = _S48;
        if(_S48)
        {
            _S46 = make_float3 (0.0f);
            break;
        }
        _S46 = depth_normal_0 * make_float3 ((F32_rsqrt((norm2_1))));
        break;
    }
    float3  _S49;
    bool _S50 = !_S23;
    for(;;)
    {
        float norm2_2 = dot_0(ref_normal_0, ref_normal_0);
        if(norm2_2 == 0.0f)
        {
            _S49 = make_float3 (0.0f);
            normal_mask_0 = false;
            break;
        }
        _S49 = ref_normal_0 * make_float3 ((F32_rsqrt((norm2_2))));
        normal_mask_0 = _S44;
        break;
    }
    float3  _S51;
    float _S52 = float(_S47 & normal_mask_0);
    float cos_sim_loss_0 = 0.5f - 0.5f * dot_0(_S26, _S49);
    losses_0[int(7)] = weights_0[int(7)] * _S52 * (cos_sim_loss_0 + (F32_sqrt(((F32_max((cos_sim_loss_0), (9.999999960041972e-13f)))))));
    float _S53 = float(_S50 & normal_mask_0);
    float cos_sim_loss_1 = 0.5f - 0.5f * dot_0(_S46, _S49);
    losses_0[int(8)] = weights_0[int(7)] * _S53 * (cos_sim_loss_1 + (F32_sqrt(((F32_max((cos_sim_loss_1), (9.999999960041972e-13f)))))));
    float _S54 = float((_S47 & _S50) & mask_0);
    float cos_sim_loss_2 = 0.5f - 0.5f * dot_0(_S26, _S46);
    losses_0[int(11)] = weights_0[int(10)] * _S54 * (cos_sim_loss_2 + (F32_sqrt(((F32_max((cos_sim_loss_2), (9.999999960041972e-13f)))))));
    for(;;)
    {
        float norm2_3 = dot_0(median_normal_0, median_normal_0);
        bool _S55 = norm2_3 == 0.0f;
        _S24 = _S55;
        if(_S55)
        {
            _S51 = make_float3 (0.0f);
            break;
        }
        _S51 = median_normal_0 * make_float3 ((F32_rsqrt((norm2_3))));
        break;
    }
    bool _S56 = !_S24;
    if(mask_0)
    {
        keep_0 = render_depth_0 > 1.00000001335143196e-10f;
    }
    else
    {
        keep_0 = false;
    }
    if(keep_0)
    {
        mean_median_mask_0 = median_depth_0 > 1.00000001335143196e-10f;
    }
    else
    {
        mean_median_mask_0 = false;
    }
    float _S57 = float(mean_median_mask_0);
    losses_0[int(16)] = weights_0[int(15)] * _S57 * (F32_abs(((F32_log(((F32_max((render_depth_0), (1.00000001335143196e-10f)))))) - (F32_log(((F32_max((median_depth_0), (1.00000001335143196e-10f)))))))));
    float _S58 = float((_S56 & _S50) & mask_0);
    float cos_sim_loss_3 = 0.5f - 0.5f * dot_0(_S51, _S46);
    losses_0[int(17)] = weights_0[int(16)] * _S58 * (cos_sim_loss_3 + (F32_sqrt(((F32_max((cos_sim_loss_3), (9.999999960041972e-13f)))))));
    float _S59 = float(_S56 & normal_mask_0);
    float cos_sim_loss_4 = 0.5f - 0.5f * dot_0(_S51, _S49);
    losses_0[int(18)] = weights_0[int(17)] * _S59 * (cos_sim_loss_4 + (F32_sqrt(((F32_max((cos_sim_loss_4), (9.999999960041972e-13f)))))));
    float _S60 = float((_S56 & _S47) & mask_0);
    float cos_sim_loss_5 = 0.5f - 0.5f * dot_0(_S51, _S26);
    losses_0[int(19)] = weights_0[int(18)] * _S60 * (cos_sim_loss_5 + (F32_sqrt(((F32_max((cos_sim_loss_5), (9.999999960041972e-13f)))))));
    float render_alpha_0 = clamp_0(1.0f - render_Ts_0, 0.0f, 1.0f);
    float _S61 = float(alpha_mask_0);
    float _S62 = float(ref_alpha_0);
    float _S63 = (F32_max((render_alpha_0), (_S62)));
    losses_0[int(9)] = weights_0[int(8)] * _S61 * - lerp_0((F32_log(((F32_max((1.0f - _S63), (9.99999997475242708e-07f)))))), (F32_log(((F32_max((_S63), (9.99999997475242708e-07f)))))), _S62);
    float _S64 = 1.0f - render_alpha_0;
    float _S65 = 1.0f - _S62;
    float _S66 = (F32_max((_S64), (_S65)));
    losses_0[int(10)] = weights_0[int(9)] * _S61 * - lerp_0((F32_log(((F32_max((1.0f - _S66), (9.99999997475242708e-07f)))))), (F32_log(((F32_max((_S66), (9.99999997475242708e-07f)))))), _S65);
    losses_0[int(12)] = weights_0[int(11)] * _S37 * 4.0f * render_alpha_0 * _S64;
    losses_0[int(13)] = weights_0[int(12)] * _S37 * ((rgb_dist_0.x + rgb_dist_0.y + rgb_dist_0.z) * 0.3333333432674408f);
    losses_0[int(14)] = weights_0[int(13)] * _S37 * depth_dist_0;
    losses_0[int(15)] = weights_0[int(14)] * _S37 * ((normal_dist_0.x + normal_dist_0.y + normal_dist_0.z) * 0.3333333432674408f);
    losses_0[int(20)] = 1.0f;
    losses_0[int(21)] = _S37;
    losses_0[int(22)] = _S41;
    losses_0[int(23)] = _S52;
    losses_0[int(24)] = _S53;
    losses_0[int(25)] = _S54;
    if(alpha_mask_0)
    {
        mask_0 = !ref_alpha_0;
    }
    else
    {
        mask_0 = false;
    }
    losses_0[int(26)] = float(mask_0);
    if(alpha_mask_0)
    {
        mask_0 = ref_alpha_0;
    }
    else
    {
        mask_0 = false;
    }
    losses_0[int(27)] = float(mask_0);
    losses_0[int(28)] = _S57;
    losses_0[int(29)] = _S58;
    losses_0[int(30)] = _S59;
    losses_0[int(31)] = _S60;
    *_S21 = losses_0;
    return;
}

inline __device__ float s_primal_ctx_clamp_0(float _S67, float _S68, float _S69)
{
    return clamp_0(_S67, _S68, _S69);
}

inline __device__ float s_primal_ctx_lerp_0(float _S70, float _S71, float _S72)
{
    return lerp_0(_S70, _S71, _S72);
}

inline __device__ float s_primal_ctx_dot_0(float3  _S73, float3  _S74)
{
    return dot_0(_S73, _S74);
}

inline __device__ float s_primal_ctx_rsqrt_0(float _S75)
{
    return (F32_rsqrt((_S75)));
}

inline __device__ float s_primal_ctx_log_0(float _S76)
{
    return (F32_log((_S76)));
}

inline __device__ void s_bwd_prop_lerp_0(DiffPair_float_0 * _S77, DiffPair_float_0 * _S78, DiffPair_float_0 * _S79, float _S80)
{
    _d_lerp_0(_S77, _S78, _S79, _S80);
    return;
}

inline __device__ void s_bwd_prop_log_0(DiffPair_float_0 * _S81, float _S82)
{
    _d_log_0(_S81, _S82);
    return;
}

inline __device__ void s_bwd_prop_clamp_0(DiffPair_float_0 * _S83, DiffPair_float_0 * _S84, DiffPair_float_0 * _S85, float _S86)
{
    _d_clamp_0(_S83, _S84, _S85, _S86);
    return;
}

inline __device__ void s_bwd_prop_sqrt_0(DiffPair_float_0 * _S87, float _S88)
{
    _d_sqrt_0(_S87, _S88);
    return;
}

inline __device__ void s_bwd_prop_dot_0(DiffPair_vectorx3Cfloatx2C3x3E_0 * _S89, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S90, float _S91)
{
    _d_dot_0(_S89, _S90, _S91);
    return;
}

inline __device__ void s_bwd_prop_abs_0(DiffPair_float_0 * _S92, float _S93)
{
    _d_abs_0(_S92, _S93);
    return;
}

inline __device__ void s_bwd_prop_rsqrt_0(DiffPair_float_0 * _S94, float _S95)
{
    _d_rsqrt_0(_S94, _S95);
    return;
}

inline __device__ void s_bwd_prop_abs_1(DiffPair_vectorx3Cfloatx2C3x3E_0 * _S96, float3  _S97)
{
    _d_abs_vector_0(_S96, _S97);
    return;
}

inline __device__ void s_bwd_prop_per_pixel_losses_0(DiffPair_vectorx3Cfloatx2C3x3E_0 * dprender_rgb_0, DiffPair_vectorx3Cfloatx2C3x3E_0 * dpref_rgb_0, DiffPair_float_0 * dprender_depth_0, DiffPair_float_0 * dpref_depth_0, DiffPair_vectorx3Cfloatx2C3x3E_0 * dprender_normal_0, DiffPair_vectorx3Cfloatx2C3x3E_0 * dpdepth_normal_0, DiffPair_vectorx3Cfloatx2C3x3E_0 * dpref_normal_0, DiffPair_float_0 * dprender_Ts_0, DiffPair_vectorx3Cfloatx2C3x3E_0 * dprgb_dist_0, DiffPair_float_0 * dpdepth_dist_0, DiffPair_vectorx3Cfloatx2C3x3E_0 * dpnormal_dist_0, DiffPair_float_0 * dpmedian_depth_0, DiffPair_vectorx3Cfloatx2C3x3E_0 * dpmedian_normal_0, bool ref_alpha_1, bool rgb_mask_1, bool has_mask_1, bool alpha_mask_1, float saturation_threshold_1, float clip_cover_1, FixedArray<float, 19>  * weights_1, FixedArray<float, 32>  * _s_dOut_0)
{
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S98 = *dprender_rgb_0;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S99 = *dpref_rgb_0;
    DiffPair_float_0 _S100 = *dprender_depth_0;
    DiffPair_float_0 _S101 = *dpref_depth_0;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S102 = *dprender_normal_0;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S103 = *dpdepth_normal_0;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S104 = *dpref_normal_0;
    DiffPair_float_0 _S105 = *dprender_Ts_0;
    DiffPair_float_0 _S106 = *dpmedian_depth_0;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S107 = *dpmedian_normal_0;
    float3  _S108 = make_float3 (0.0f);
    bool mask_1;
    if(has_mask_1)
    {
        mask_1 = rgb_mask_1;
    }
    else
    {
        mask_1 = true;
    }
    bool keep_1;
    if(has_mask_1)
    {
        keep_1 = ref_alpha_1;
    }
    else
    {
        keep_1 = true;
    }
    bool _S109 = saturation_threshold_1 > 0.0f;
    float _S110;
    float _S111;
    float _S112;
    float3  _S113;
    float3  _S114;
    if(_S109)
    {
        float _S115 = s_primal_ctx_lerp_0(1.0f, 0.05000000074505806f, s_primal_ctx_clamp_0((clip_cover_1 - 0.0020000000949949f) / 0.01799999922513962f, 0.0f, 1.0f));
        float3  over_1 = _S98.primal_0 - _S99.primal_0;
        if((over_1.x) <= 0.0f)
        {
            _S110 = 1.0f;
        }
        else
        {
            if((_S99.primal_0.x) >= saturation_threshold_1)
            {
                _S110 = 0.0f;
            }
            else
            {
                _S110 = _S115;
            }
        }
        if((over_1.y) <= 0.0f)
        {
            _S111 = 1.0f;
        }
        else
        {
            if((_S99.primal_0.y) >= saturation_threshold_1)
            {
                _S111 = 0.0f;
            }
            else
            {
                _S111 = _S115;
            }
        }
        if((over_1.z) <= 0.0f)
        {
            _S112 = 1.0f;
        }
        else
        {
            if((_S99.primal_0.z) >= saturation_threshold_1)
            {
                _S112 = 0.0f;
            }
            else
            {
                _S112 = _S115;
            }
        }
        float3  keep_2 = make_float3 (_S110, _S111, _S112);
        float3  _S116 = _S99.primal_0 + over_1 * keep_2;
        _S113 = _S116;
        _S114 = keep_2;
    }
    else
    {
        _S113 = _S98.primal_0;
        _S114 = _S108;
    }
    bool _S117;
    float _S118;
    if(_S109)
    {
        float _S119 = _S113.x;
        float _S120 = _S113.y;
        float _S121 = (F32_min((_S119), (_S120)));
        float _S122 = _S113.z;
        _S117 = (F32_min((_S121), (_S122))) > saturation_threshold_1;
        _S110 = _S121;
        _S111 = _S122;
        _S112 = _S119;
        _S118 = _S120;
    }
    else
    {
        _S117 = false;
        _S110 = 0.0f;
        _S111 = 0.0f;
        _S112 = 0.0f;
        _S118 = 0.0f;
    }
    bool normal_mask_1;
    float _S123;
    float _S124;
    float _S125;
    float _S126;
    if(_S117)
    {
        float _S127 = _S99.primal_0.x;
        float _S128 = _S99.primal_0.y;
        float _S129 = (F32_min((_S127), (_S128)));
        float _S130 = _S99.primal_0.z;
        normal_mask_1 = (F32_min((_S129), (_S130))) > saturation_threshold_1;
        _S123 = _S129;
        _S124 = _S130;
        _S125 = _S127;
        _S126 = _S128;
    }
    else
    {
        normal_mask_1 = false;
        _S123 = 0.0f;
        _S124 = 0.0f;
        _S125 = 0.0f;
        _S126 = 0.0f;
    }
    if(normal_mask_1)
    {
        mask_1 = false;
    }
    bool depth_mask_1 = (_S101.primal_0) != 0.0f;
    bool _S131 = (_S104.primal_0.x + _S104.primal_0.y + _S104.primal_0.z) > -2.36599993705749512f;
    if(_S131)
    {
        normal_mask_1 = (s_primal_ctx_dot_0(_S104.primal_0, _S104.primal_0)) > 0.25f;
    }
    else
    {
        normal_mask_1 = false;
    }
    float _S132 = _S113.x;
    float _S133 = _S113.y;
    float _S134 = _S113.z;
    float _S135 = _S99.primal_0.x;
    float _S136 = _S99.primal_0.y;
    float _S137 = _S99.primal_0.z;
    float dY_1 = 0.29899999499320984f * _S132 + 0.58700001239776611f * _S133 + 0.11400000005960464f * _S134 - (0.29899999499320984f * _S135 + 0.58700001239776611f * _S136 + 0.11400000005960464f * _S137);
    float dU_1 = -0.14712999761104584f * _S132 - 0.28885999321937561f * _S133 + 0.43599998950958252f * _S134 - (-0.14712999761104584f * _S135 - 0.28885999321937561f * _S136 + 0.43599998950958252f * _S137);
    float dV_1 = 0.61500000953674316f * _S132 - 0.51498997211456299f * _S133 - 0.10001000016927719f * _S134 - (0.61500000953674316f * _S135 - 0.51498997211456299f * _S136 - 0.10001000016927719f * _S137);
    float _S138 = float(mask_1);
    float _S139 = (*weights_1)[int(0)];
    float3  _S140 = _S99.primal_0 - _S113;
    float _S141 = (*weights_1)[int(1)];
    float _S142 = s_primal_ctx_dot_0(_S140, _S140) * 0.3333333432674408f;
    float _S143 = (*weights_1)[int(2)];
    float _S144 = (*weights_1)[int(3)];
    float _S145 = (*weights_1)[int(3)] * dY_1;
    float _S146 = (*weights_1)[int(4)];
    float _S147 = (*weights_1)[int(4)] * dU_1;
    float _S148 = (*weights_1)[int(5)];
    float _S149 = (*weights_1)[int(5)] * dV_1;
    bool mean_median_mask_1;
    if(mask_1)
    {
        mean_median_mask_1 = keep_1;
    }
    else
    {
        mean_median_mask_1 = false;
    }
    float _S150 = float(depth_mask_1 & mean_median_mask_1);
    float _S151 = _S150 * (F32_max((_S100.primal_0), (0.00009999999747379f)));
    float _S152 = _S150 * (F32_max((_S101.primal_0), (0.00009999999747379f)));
    if(mask_1)
    {
    }
    else
    {
        keep_1 = false;
    }
    bool _S153 = normal_mask_1 & keep_1;
    float _S154 = s_primal_ctx_dot_0(_S102.primal_0, _S102.primal_0);
    bool _S155 = _S154 == 0.0f;
    if(_S155)
    {
        _S113 = make_float3 (0.0f);
    }
    bool _S156 = !_S155;
    float3  _S157;
    if(_S156)
    {
        float _S158 = s_primal_ctx_rsqrt_0(_S154);
        float3  _S159 = make_float3 (_S158);
        _S113 = _S102.primal_0 * make_float3 (_S158);
        _S157 = _S159;
    }
    else
    {
        _S157 = _S108;
    }
    float _S160 = s_primal_ctx_dot_0(_S103.primal_0, _S103.primal_0);
    bool _S161 = _S160 == 0.0f;
    float3  _S162;
    if(_S161)
    {
        _S162 = make_float3 (0.0f);
    }
    bool _S163 = !_S161;
    float3  _S164;
    if(_S163)
    {
        float _S165 = s_primal_ctx_rsqrt_0(_S160);
        float3  _S166 = make_float3 (_S165);
        _S162 = _S103.primal_0 * make_float3 (_S165);
        _S164 = _S166;
    }
    else
    {
        _S164 = _S108;
    }
    float _S167 = s_primal_ctx_dot_0(_S104.primal_0, _S104.primal_0);
    bool _S168 = _S167 == 0.0f;
    float3  _S169;
    if(_S168)
    {
        float3  _S170 = make_float3 (0.0f);
        normal_mask_1 = false;
        _S169 = _S170;
    }
    else
    {
        normal_mask_1 = _S153;
    }
    bool _S171 = !_S168;
    float3  _S172;
    if(_S171)
    {
        float _S173 = s_primal_ctx_rsqrt_0(_S167);
        float3  _S174 = make_float3 (_S173);
        _S169 = _S104.primal_0 * make_float3 (_S173);
        _S172 = _S174;
    }
    else
    {
        _S172 = _S108;
    }
    float _S175 = (*weights_1)[int(7)] * float(_S156 & normal_mask_1);
    float cos_sim_loss_6 = 0.5f - 0.5f * s_primal_ctx_dot_0(_S113, _S169);
    float _S176 = (F32_max((cos_sim_loss_6), (9.999999960041972e-13f)));
    float _S177 = (*weights_1)[int(7)] * float(_S163 & normal_mask_1);
    float cos_sim_loss_7 = 0.5f - 0.5f * s_primal_ctx_dot_0(_S162, _S169);
    float _S178 = (F32_max((cos_sim_loss_7), (9.999999960041972e-13f)));
    float _S179 = (*weights_1)[int(10)] * float((_S156 & _S163) & mask_1);
    float cos_sim_loss_8 = 0.5f - 0.5f * s_primal_ctx_dot_0(_S113, _S162);
    float _S180 = (F32_max((cos_sim_loss_8), (9.999999960041972e-13f)));
    float _S181 = s_primal_ctx_dot_0(_S107.primal_0, _S107.primal_0);
    bool _S182 = _S181 == 0.0f;
    float3  _S183;
    if(_S182)
    {
        _S183 = make_float3 (0.0f);
    }
    bool _S184 = !_S182;
    float3  _S185;
    if(_S184)
    {
        float _S186 = s_primal_ctx_rsqrt_0(_S181);
        float3  _S187 = make_float3 (_S186);
        _S183 = _S107.primal_0 * make_float3 (_S186);
        _S185 = _S187;
    }
    else
    {
        _S185 = _S108;
    }
    if(mask_1)
    {
        keep_1 = (_S100.primal_0) > 1.00000001335143196e-10f;
    }
    else
    {
        keep_1 = false;
    }
    if(keep_1)
    {
        mean_median_mask_1 = (_S106.primal_0) > 1.00000001335143196e-10f;
    }
    else
    {
        mean_median_mask_1 = false;
    }
    float _S188 = (*weights_1)[int(15)] * float(mean_median_mask_1);
    float _S189 = (F32_max((_S100.primal_0), (1.00000001335143196e-10f)));
    float _S190 = (F32_max((_S106.primal_0), (1.00000001335143196e-10f)));
    float _S191 = s_primal_ctx_log_0(_S189) - s_primal_ctx_log_0(_S190);
    float _S192 = (*weights_1)[int(16)] * float((_S184 & _S163) & mask_1);
    float cos_sim_loss_9 = 0.5f - 0.5f * s_primal_ctx_dot_0(_S183, _S162);
    float _S193 = (F32_max((cos_sim_loss_9), (9.999999960041972e-13f)));
    float _S194 = (*weights_1)[int(17)] * float(_S184 & normal_mask_1);
    float cos_sim_loss_10 = 0.5f - 0.5f * s_primal_ctx_dot_0(_S183, _S169);
    float _S195 = (F32_max((cos_sim_loss_10), (9.999999960041972e-13f)));
    float _S196 = (*weights_1)[int(18)] * float((_S184 & _S156) & mask_1);
    float cos_sim_loss_11 = 0.5f - 0.5f * s_primal_ctx_dot_0(_S183, _S113);
    float _S197 = (F32_max((cos_sim_loss_11), (9.999999960041972e-13f)));
    float _S198 = 1.0f - _S105.primal_0;
    float _S199 = s_primal_ctx_clamp_0(_S198, 0.0f, 1.0f);
    float _S200 = float(alpha_mask_1);
    float _S201 = (*weights_1)[int(8)] * _S200;
    float _S202 = float(ref_alpha_1);
    float _S203 = (F32_max((_S199), (_S202)));
    float _S204 = 1.0f - _S203;
    float _S205 = (F32_max((_S204), (9.99999997475242708e-07f)));
    float _S206 = s_primal_ctx_log_0(_S205);
    float _S207 = (F32_max((_S203), (9.99999997475242708e-07f)));
    float _S208 = s_primal_ctx_log_0(_S207);
    float _S209 = (*weights_1)[int(9)] * _S200;
    float _S210 = 1.0f - _S199;
    float _S211 = 1.0f - _S202;
    float _S212 = (F32_max((_S210), (_S211)));
    float _S213 = 1.0f - _S212;
    float _S214 = (F32_max((_S213), (9.99999997475242708e-07f)));
    float _S215 = s_primal_ctx_log_0(_S214);
    float _S216 = (F32_max((_S212), (9.99999997475242708e-07f)));
    float _S217 = s_primal_ctx_log_0(_S216);
    float _S218 = (*weights_1)[int(11)] * _S138 * 4.0f;
    float _S219 = _S218 * _S199;
    float _S220 = (*weights_1)[int(12)] * _S138;
    float _S221 = (*weights_1)[int(13)] * _S138;
    float _S222 = (*weights_1)[int(14)] * _S138;
    float _S223 = (*_s_dOut_0)[int(0)];
    float _S224 = (*_s_dOut_0)[int(1)];
    float _S225 = (*_s_dOut_0)[int(2)];
    float _S226 = (*_s_dOut_0)[int(3)];
    float _S227 = (*_s_dOut_0)[int(4)];
    float _S228 = (*_s_dOut_0)[int(5)];
    float _S229 = (*_s_dOut_0)[int(6)];
    float _S230 = (*_s_dOut_0)[int(7)];
    float _S231 = (*_s_dOut_0)[int(8)];
    float _S232 = (*_s_dOut_0)[int(11)];
    float _S233 = 0.3333333432674408f * (_S222 * (*_s_dOut_0)[int(15)]);
    float _S234 = _S221 * (*_s_dOut_0)[int(14)];
    float _S235 = 0.3333333432674408f * (_S220 * (*_s_dOut_0)[int(13)]);
    float _S236 = _S219 * (*_s_dOut_0)[int(12)];
    float _S237 = _S218 * (_S210 * (*_s_dOut_0)[int(12)]);
    float _S238 = - (_S209 * (*_s_dOut_0)[int(10)]);
    DiffPair_float_0 _S239;
    (&_S239)->primal_0 = _S215;
    (&_S239)->differential_0 = 0.0f;
    DiffPair_float_0 _S240;
    (&_S240)->primal_0 = _S217;
    (&_S240)->differential_0 = 0.0f;
    DiffPair_float_0 _S241;
    (&_S241)->primal_0 = _S211;
    (&_S241)->differential_0 = 0.0f;
    s_bwd_prop_lerp_0(&_S239, &_S240, &_S241, _S238);
    DiffPair_float_0 _S242;
    (&_S242)->primal_0 = _S216;
    (&_S242)->differential_0 = 0.0f;
    s_bwd_prop_log_0(&_S242, _S240.differential_0);
    DiffPair_float_0 _S243;
    (&_S243)->primal_0 = _S212;
    (&_S243)->differential_0 = 0.0f;
    DiffPair_float_0 _S244;
    (&_S244)->primal_0 = 9.99999997475242708e-07f;
    (&_S244)->differential_0 = 0.0f;
    _d_max_0(&_S243, &_S244, _S242.differential_0);
    DiffPair_float_0 _S245;
    (&_S245)->primal_0 = _S214;
    (&_S245)->differential_0 = 0.0f;
    s_bwd_prop_log_0(&_S245, _S239.differential_0);
    DiffPair_float_0 _S246;
    (&_S246)->primal_0 = _S213;
    (&_S246)->differential_0 = 0.0f;
    DiffPair_float_0 _S247;
    (&_S247)->primal_0 = 9.99999997475242708e-07f;
    (&_S247)->differential_0 = 0.0f;
    _d_max_0(&_S246, &_S247, _S245.differential_0);
    float _S248 = _S243.differential_0 + - _S246.differential_0;
    DiffPair_float_0 _S249;
    (&_S249)->primal_0 = _S210;
    (&_S249)->differential_0 = 0.0f;
    DiffPair_float_0 _S250;
    (&_S250)->primal_0 = _S211;
    (&_S250)->differential_0 = 0.0f;
    _d_max_0(&_S249, &_S250, _S248);
    float _S251 = - (_S236 + _S249.differential_0);
    float _S252 = - (_S201 * (*_s_dOut_0)[int(9)]);
    DiffPair_float_0 _S253;
    (&_S253)->primal_0 = _S206;
    (&_S253)->differential_0 = 0.0f;
    DiffPair_float_0 _S254;
    (&_S254)->primal_0 = _S208;
    (&_S254)->differential_0 = 0.0f;
    DiffPair_float_0 _S255;
    (&_S255)->primal_0 = _S202;
    (&_S255)->differential_0 = 0.0f;
    s_bwd_prop_lerp_0(&_S253, &_S254, &_S255, _S252);
    DiffPair_float_0 _S256;
    (&_S256)->primal_0 = _S207;
    (&_S256)->differential_0 = 0.0f;
    s_bwd_prop_log_0(&_S256, _S254.differential_0);
    DiffPair_float_0 _S257;
    (&_S257)->primal_0 = _S203;
    (&_S257)->differential_0 = 0.0f;
    DiffPair_float_0 _S258;
    (&_S258)->primal_0 = 9.99999997475242708e-07f;
    (&_S258)->differential_0 = 0.0f;
    _d_max_0(&_S257, &_S258, _S256.differential_0);
    DiffPair_float_0 _S259;
    (&_S259)->primal_0 = _S205;
    (&_S259)->differential_0 = 0.0f;
    s_bwd_prop_log_0(&_S259, _S253.differential_0);
    DiffPair_float_0 _S260;
    (&_S260)->primal_0 = _S204;
    (&_S260)->differential_0 = 0.0f;
    DiffPair_float_0 _S261;
    (&_S261)->primal_0 = 9.99999997475242708e-07f;
    (&_S261)->differential_0 = 0.0f;
    _d_max_0(&_S260, &_S261, _S259.differential_0);
    float _S262 = _S257.differential_0 + - _S260.differential_0;
    DiffPair_float_0 _S263;
    (&_S263)->primal_0 = _S199;
    (&_S263)->differential_0 = 0.0f;
    DiffPair_float_0 _S264;
    (&_S264)->primal_0 = _S202;
    (&_S264)->differential_0 = 0.0f;
    _d_max_0(&_S263, &_S264, _S262);
    float _S265 = _S237 + _S251 + _S263.differential_0;
    DiffPair_float_0 _S266;
    (&_S266)->primal_0 = _S198;
    (&_S266)->differential_0 = 0.0f;
    DiffPair_float_0 _S267;
    (&_S267)->primal_0 = 0.0f;
    (&_S267)->differential_0 = 0.0f;
    DiffPair_float_0 _S268;
    (&_S268)->primal_0 = 1.0f;
    (&_S268)->differential_0 = 0.0f;
    s_bwd_prop_clamp_0(&_S266, &_S267, &_S268, _S265);
    float _S269 = - _S266.differential_0;
    float _S270 = _S196 * (*_s_dOut_0)[int(19)];
    DiffPair_float_0 _S271;
    (&_S271)->primal_0 = _S197;
    (&_S271)->differential_0 = 0.0f;
    s_bwd_prop_sqrt_0(&_S271, _S270);
    DiffPair_float_0 _S272;
    (&_S272)->primal_0 = cos_sim_loss_11;
    (&_S272)->differential_0 = 0.0f;
    DiffPair_float_0 _S273;
    (&_S273)->primal_0 = 9.999999960041972e-13f;
    (&_S273)->differential_0 = 0.0f;
    _d_max_0(&_S272, &_S273, _S271.differential_0);
    float _S274 = 0.5f * - (_S270 + _S272.differential_0);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S275;
    (&_S275)->primal_0 = _S183;
    (&_S275)->differential_0 = _S108;
    float3  _S276 = _S113;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S277;
    (&_S277)->primal_0 = _S113;
    (&_S277)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S275, &_S277, _S274);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S278 = _S277;
    float _S279 = _S194 * (*_s_dOut_0)[int(18)];
    DiffPair_float_0 _S280;
    (&_S280)->primal_0 = _S195;
    (&_S280)->differential_0 = 0.0f;
    s_bwd_prop_sqrt_0(&_S280, _S279);
    DiffPair_float_0 _S281;
    (&_S281)->primal_0 = cos_sim_loss_10;
    (&_S281)->differential_0 = 0.0f;
    DiffPair_float_0 _S282;
    (&_S282)->primal_0 = 9.999999960041972e-13f;
    (&_S282)->differential_0 = 0.0f;
    _d_max_0(&_S281, &_S282, _S280.differential_0);
    float _S283 = 0.5f * - (_S279 + _S281.differential_0);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S284;
    (&_S284)->primal_0 = _S183;
    (&_S284)->differential_0 = _S108;
    float3  _S285 = _S169;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S286;
    (&_S286)->primal_0 = _S169;
    (&_S286)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S284, &_S286, _S283);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S287 = _S286;
    float _S288 = _S192 * (*_s_dOut_0)[int(17)];
    DiffPair_float_0 _S289;
    (&_S289)->primal_0 = _S193;
    (&_S289)->differential_0 = 0.0f;
    s_bwd_prop_sqrt_0(&_S289, _S288);
    DiffPair_float_0 _S290;
    (&_S290)->primal_0 = cos_sim_loss_9;
    (&_S290)->differential_0 = 0.0f;
    DiffPair_float_0 _S291;
    (&_S291)->primal_0 = 9.999999960041972e-13f;
    (&_S291)->differential_0 = 0.0f;
    _d_max_0(&_S290, &_S291, _S289.differential_0);
    float _S292 = 0.5f * - (_S288 + _S290.differential_0);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S293;
    (&_S293)->primal_0 = _S183;
    (&_S293)->differential_0 = _S108;
    float3  _S294 = _S162;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S295;
    (&_S295)->primal_0 = _S162;
    (&_S295)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S293, &_S295, _S292);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S296 = _S295;
    float _S297 = _S188 * (*_s_dOut_0)[int(16)];
    DiffPair_float_0 _S298;
    (&_S298)->primal_0 = _S191;
    (&_S298)->differential_0 = 0.0f;
    s_bwd_prop_abs_0(&_S298, _S297);
    float _S299 = - _S298.differential_0;
    DiffPair_float_0 _S300;
    (&_S300)->primal_0 = _S190;
    (&_S300)->differential_0 = 0.0f;
    s_bwd_prop_log_0(&_S300, _S299);
    DiffPair_float_0 _S301;
    (&_S301)->primal_0 = _S106.primal_0;
    (&_S301)->differential_0 = 0.0f;
    DiffPair_float_0 _S302;
    (&_S302)->primal_0 = 1.00000001335143196e-10f;
    (&_S302)->differential_0 = 0.0f;
    _d_max_0(&_S301, &_S302, _S300.differential_0);
    DiffPair_float_0 _S303 = _S301;
    DiffPair_float_0 _S304;
    (&_S304)->primal_0 = _S189;
    (&_S304)->differential_0 = 0.0f;
    s_bwd_prop_log_0(&_S304, _S298.differential_0);
    DiffPair_float_0 _S305;
    (&_S305)->primal_0 = _S100.primal_0;
    (&_S305)->differential_0 = 0.0f;
    DiffPair_float_0 _S306;
    (&_S306)->primal_0 = 1.00000001335143196e-10f;
    (&_S306)->differential_0 = 0.0f;
    _d_max_0(&_S305, &_S306, _S304.differential_0);
    DiffPair_float_0 _S307 = _S305;
    float3  _S308 = make_float3 (_S233, _S233, _S233);
    float3  _S309 = make_float3 (_S235, _S235, _S235);
    float3  _S310 = _S275.differential_0 + _S284.differential_0 + _S293.differential_0;
    float _S311;
    if(_S184)
    {
        float3  _S312 = _S107.primal_0 * _S310;
        float3  _S313 = _S185 * _S310;
        float _S314 = _S312.x + _S312.y + _S312.z;
        DiffPair_float_0 _S315;
        (&_S315)->primal_0 = _S181;
        (&_S315)->differential_0 = 0.0f;
        s_bwd_prop_rsqrt_0(&_S315, _S314);
        _S311 = _S315.differential_0;
        _S113 = _S313;
    }
    else
    {
        _S311 = 0.0f;
        _S113 = _S108;
    }
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S316;
    (&_S316)->primal_0 = _S107.primal_0;
    (&_S316)->differential_0 = _S108;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S317;
    (&_S317)->primal_0 = _S107.primal_0;
    (&_S317)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S316, &_S317, _S311);
    float _S318 = _S179 * _S232;
    DiffPair_float_0 _S319;
    (&_S319)->primal_0 = _S180;
    (&_S319)->differential_0 = 0.0f;
    s_bwd_prop_sqrt_0(&_S319, _S318);
    DiffPair_float_0 _S320;
    (&_S320)->primal_0 = cos_sim_loss_8;
    (&_S320)->differential_0 = 0.0f;
    DiffPair_float_0 _S321;
    (&_S321)->primal_0 = 9.999999960041972e-13f;
    (&_S321)->differential_0 = 0.0f;
    _d_max_0(&_S320, &_S321, _S319.differential_0);
    float _S322 = 0.5f * - (_S318 + _S320.differential_0);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S323;
    (&_S323)->primal_0 = _S276;
    (&_S323)->differential_0 = _S108;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S324;
    (&_S324)->primal_0 = _S294;
    (&_S324)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S323, &_S324, _S322);
    float _S325 = _S177 * _S231;
    DiffPair_float_0 _S326;
    (&_S326)->primal_0 = _S178;
    (&_S326)->differential_0 = 0.0f;
    s_bwd_prop_sqrt_0(&_S326, _S325);
    DiffPair_float_0 _S327;
    (&_S327)->primal_0 = cos_sim_loss_7;
    (&_S327)->differential_0 = 0.0f;
    DiffPair_float_0 _S328;
    (&_S328)->primal_0 = 9.999999960041972e-13f;
    (&_S328)->differential_0 = 0.0f;
    _d_max_0(&_S327, &_S328, _S326.differential_0);
    float _S329 = 0.5f * - (_S325 + _S327.differential_0);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S330;
    (&_S330)->primal_0 = _S294;
    (&_S330)->differential_0 = _S108;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S331;
    (&_S331)->primal_0 = _S285;
    (&_S331)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S330, &_S331, _S329);
    float _S332 = _S175 * _S230;
    DiffPair_float_0 _S333;
    (&_S333)->primal_0 = _S176;
    (&_S333)->differential_0 = 0.0f;
    s_bwd_prop_sqrt_0(&_S333, _S332);
    DiffPair_float_0 _S334;
    (&_S334)->primal_0 = cos_sim_loss_6;
    (&_S334)->differential_0 = 0.0f;
    DiffPair_float_0 _S335;
    (&_S335)->primal_0 = 9.999999960041972e-13f;
    (&_S335)->differential_0 = 0.0f;
    _d_max_0(&_S334, &_S335, _S333.differential_0);
    float _S336 = 0.5f * - (_S332 + _S334.differential_0);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S337;
    (&_S337)->primal_0 = _S276;
    (&_S337)->differential_0 = _S108;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S338;
    (&_S338)->primal_0 = _S285;
    (&_S338)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S337, &_S338, _S336);
    float3  _S339 = _S317.differential_0 + _S316.differential_0 + _S113;
    float3  _S340 = _S324.differential_0 + _S330.differential_0 + _S296.differential_0;
    float3  _S341 = _S323.differential_0 + _S337.differential_0 + _S278.differential_0;
    float3  _S342 = _S331.differential_0 + _S338.differential_0 + _S287.differential_0;
    if(_S171)
    {
        float3  _S343 = _S104.primal_0 * _S342;
        float3  _S344 = _S172 * _S342;
        float _S345 = _S343.x + _S343.y + _S343.z;
        DiffPair_float_0 _S346;
        (&_S346)->primal_0 = _S167;
        (&_S346)->differential_0 = 0.0f;
        s_bwd_prop_rsqrt_0(&_S346, _S345);
        _S311 = _S346.differential_0;
        _S113 = _S344;
    }
    else
    {
        _S311 = 0.0f;
        _S113 = _S108;
    }
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S347;
    (&_S347)->primal_0 = _S104.primal_0;
    (&_S347)->differential_0 = _S108;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S348;
    (&_S348)->primal_0 = _S104.primal_0;
    (&_S348)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S347, &_S348, _S311);
    float3  _S349 = _S348.differential_0 + _S347.differential_0 + _S113;
    if(_S163)
    {
        float3  _S350 = _S103.primal_0 * _S340;
        float3  _S351 = _S164 * _S340;
        float _S352 = _S350.x + _S350.y + _S350.z;
        DiffPair_float_0 _S353;
        (&_S353)->primal_0 = _S160;
        (&_S353)->differential_0 = 0.0f;
        s_bwd_prop_rsqrt_0(&_S353, _S352);
        _S311 = _S353.differential_0;
        _S113 = _S351;
    }
    else
    {
        _S311 = 0.0f;
        _S113 = _S108;
    }
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S354;
    (&_S354)->primal_0 = _S103.primal_0;
    (&_S354)->differential_0 = _S108;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S355;
    (&_S355)->primal_0 = _S103.primal_0;
    (&_S355)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S354, &_S355, _S311);
    float3  _S356 = _S355.differential_0 + _S354.differential_0 + _S113;
    if(_S156)
    {
        float3  _S357 = _S102.primal_0 * _S341;
        float3  _S358 = _S157 * _S341;
        float _S359 = _S357.x + _S357.y + _S357.z;
        DiffPair_float_0 _S360;
        (&_S360)->primal_0 = _S154;
        (&_S360)->differential_0 = 0.0f;
        s_bwd_prop_rsqrt_0(&_S360, _S359);
        _S311 = _S360.differential_0;
        _S113 = _S358;
    }
    else
    {
        _S311 = 0.0f;
        _S113 = _S108;
    }
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S361;
    (&_S361)->primal_0 = _S102.primal_0;
    (&_S361)->differential_0 = _S108;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S362;
    (&_S362)->primal_0 = _S102.primal_0;
    (&_S362)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S361, &_S362, _S311);
    float3  _S363 = _S362.differential_0 + _S361.differential_0 + _S113;
    float _S364 = _S152 * _S229;
    float _S365 = _S152 * _S228;
    float _S366 = _S151 * _S227;
    float _S367 = _S150 * (_S151 * _S229 + _S365 + _S365 + _S226);
    DiffPair_float_0 _S368;
    (&_S368)->primal_0 = _S101.primal_0;
    (&_S368)->differential_0 = 0.0f;
    DiffPair_float_0 _S369;
    (&_S369)->primal_0 = 0.00009999999747379f;
    (&_S369)->differential_0 = 0.0f;
    _d_max_0(&_S368, &_S369, _S367);
    DiffPair_float_0 _S370 = _S368;
    float _S371 = _S150 * (_S364 + _S366 + _S366 + _S225);
    DiffPair_float_0 _S372;
    (&_S372)->primal_0 = _S100.primal_0;
    (&_S372)->differential_0 = 0.0f;
    DiffPair_float_0 _S373;
    (&_S373)->primal_0 = 0.00009999999747379f;
    (&_S373)->differential_0 = 0.0f;
    _d_max_0(&_S372, &_S373, _S371);
    float _S374 = _S372.differential_0 + _S307.differential_0;
    float _S375 = _S138 * _S224;
    DiffPair_float_0 _S376;
    (&_S376)->primal_0 = _S142;
    (&_S376)->differential_0 = 0.0f;
    DiffPair_float_0 _S377;
    (&_S377)->primal_0 = 0.0f;
    (&_S377)->differential_0 = 0.0f;
    DiffPair_float_0 _S378;
    (&_S378)->primal_0 = 1.0f;
    (&_S378)->differential_0 = 0.0f;
    s_bwd_prop_clamp_0(&_S376, &_S377, &_S378, _S375);
    float _S379 = _S138 * _S223;
    float _S380 = _S149 * _S379;
    float _S381 = _S148 * (dV_1 * _S379);
    float _S382 = _S147 * _S379;
    float _S383 = _S146 * (dU_1 * _S379);
    float _S384 = _S145 * _S379;
    float _S385 = _S144 * (dY_1 * _S379);
    float _S386 = _S143 * _S379;
    DiffPair_float_0 _S387;
    (&_S387)->primal_0 = dY_1;
    (&_S387)->differential_0 = 0.0f;
    s_bwd_prop_abs_0(&_S387, _S386);
    float _S388 = 0.3333333432674408f * (_S376.differential_0 + _S141 * _S379);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S389;
    (&_S389)->primal_0 = _S140;
    (&_S389)->differential_0 = _S108;
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S390;
    (&_S390)->primal_0 = _S140;
    (&_S390)->differential_0 = _S108;
    s_bwd_prop_dot_0(&_S389, &_S390, _S388);
    float _S391 = 0.3333333432674408f * (_S139 * _S379);
    float3  _S392 = make_float3 (_S391, _S391, _S391);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S393;
    (&_S393)->primal_0 = _S140;
    (&_S393)->differential_0 = _S108;
    s_bwd_prop_abs_1(&_S393, _S392);
    float3  _S394 = _S390.differential_0 + _S389.differential_0 + _S393.differential_0;
    float _S395 = _S380 + _S381;
    float s_diff_V_T_0 = - _S395;
    float _S396 = _S382 + _S383;
    float s_diff_U_T_0 = - _S396;
    float _S397 = _S384 + _S385 + _S387.differential_0;
    float s_diff_Y_T_0 = - _S397;
    float _S398 = - s_diff_V_T_0;
    float3  _S399 = _S394 + make_float3 (0.61500000953674316f * s_diff_V_T_0 + -0.14712999761104584f * s_diff_U_T_0 + 0.29899999499320984f * s_diff_Y_T_0, 0.51498997211456299f * _S398 + 0.28885999321937561f * - s_diff_U_T_0 + 0.58700001239776611f * s_diff_Y_T_0, 0.10001000016927719f * _S398 + 0.43599998950958252f * s_diff_U_T_0 + 0.11400000005960464f * s_diff_Y_T_0);
    float3  _S400 = - _S394 + make_float3 (0.61500000953674316f * _S395 + -0.14712999761104584f * _S396 + 0.29899999499320984f * _S397, 0.51498997211456299f * s_diff_V_T_0 + 0.28885999321937561f * s_diff_U_T_0 + 0.58700001239776611f * _S397, 0.10001000016927719f * s_diff_V_T_0 + 0.43599998950958252f * _S396 + 0.11400000005960464f * _S397);
    if(_S131)
    {
        DiffPair_vectorx3Cfloatx2C3x3E_0 _S401;
        (&_S401)->primal_0 = _S104.primal_0;
        (&_S401)->differential_0 = _S108;
        DiffPair_vectorx3Cfloatx2C3x3E_0 _S402;
        (&_S402)->primal_0 = _S104.primal_0;
        (&_S402)->differential_0 = _S108;
        s_bwd_prop_dot_0(&_S401, &_S402, 0.0f);
        _S113 = _S402.differential_0 + _S401.differential_0 + _S349;
    }
    else
    {
        _S113 = _S349;
    }
    if(_S117)
    {
        DiffPair_float_0 _S403;
        (&_S403)->primal_0 = _S123;
        (&_S403)->differential_0 = 0.0f;
        DiffPair_float_0 _S404;
        (&_S404)->primal_0 = _S124;
        (&_S404)->differential_0 = 0.0f;
        _d_min_0(&_S403, &_S404, 0.0f);
        DiffPair_float_0 _S405;
        (&_S405)->primal_0 = _S125;
        (&_S405)->differential_0 = 0.0f;
        DiffPair_float_0 _S406;
        (&_S406)->primal_0 = _S126;
        (&_S406)->differential_0 = 0.0f;
        _d_min_0(&_S405, &_S406, _S403.differential_0);
        _S157 = _S399 + make_float3 (_S405.differential_0, _S406.differential_0, _S404.differential_0);
    }
    else
    {
        _S157 = _S399;
    }
    if(_S109)
    {
        DiffPair_float_0 _S407;
        (&_S407)->primal_0 = _S110;
        (&_S407)->differential_0 = 0.0f;
        DiffPair_float_0 _S408;
        (&_S408)->primal_0 = _S111;
        (&_S408)->differential_0 = 0.0f;
        _d_min_0(&_S407, &_S408, 0.0f);
        DiffPair_float_0 _S409;
        (&_S409)->primal_0 = _S112;
        (&_S409)->differential_0 = 0.0f;
        DiffPair_float_0 _S410;
        (&_S410)->primal_0 = _S118;
        (&_S410)->differential_0 = 0.0f;
        _d_min_0(&_S409, &_S410, _S407.differential_0);
        _S162 = _S400 + make_float3 (_S409.differential_0, _S410.differential_0, _S408.differential_0);
    }
    else
    {
        _S162 = _S400;
    }
    if(_S109)
    {
        float3  _S411 = _S114 * _S162;
        _S114 = - _S411 + (_S162 + _S157);
        _S157 = _S411;
    }
    else
    {
        _S114 = _S157;
        _S157 = _S162;
    }
    dpmedian_normal_0->primal_0 = (*dpmedian_normal_0).primal_0;
    dpmedian_normal_0->differential_0 = _S339;
    dpmedian_depth_0->primal_0 = (*dpmedian_depth_0).primal_0;
    dpmedian_depth_0->differential_0 = _S303.differential_0;
    dpnormal_dist_0->primal_0 = (*dpnormal_dist_0).primal_0;
    dpnormal_dist_0->differential_0 = _S308;
    dpdepth_dist_0->primal_0 = (*dpdepth_dist_0).primal_0;
    dpdepth_dist_0->differential_0 = _S234;
    dprgb_dist_0->primal_0 = (*dprgb_dist_0).primal_0;
    dprgb_dist_0->differential_0 = _S309;
    dprender_Ts_0->primal_0 = (*dprender_Ts_0).primal_0;
    dprender_Ts_0->differential_0 = _S269;
    dpref_normal_0->primal_0 = (*dpref_normal_0).primal_0;
    dpref_normal_0->differential_0 = _S113;
    dpdepth_normal_0->primal_0 = (*dpdepth_normal_0).primal_0;
    dpdepth_normal_0->differential_0 = _S356;
    dprender_normal_0->primal_0 = (*dprender_normal_0).primal_0;
    dprender_normal_0->differential_0 = _S363;
    dpref_depth_0->primal_0 = (*dpref_depth_0).primal_0;
    dpref_depth_0->differential_0 = _S370.differential_0;
    dprender_depth_0->primal_0 = (*dprender_depth_0).primal_0;
    dprender_depth_0->differential_0 = _S374;
    dpref_rgb_0->primal_0 = (*dpref_rgb_0).primal_0;
    dpref_rgb_0->differential_0 = _S114;
    dprender_rgb_0->primal_0 = (*dprender_rgb_0).primal_0;
    dprender_rgb_0->differential_0 = _S157;
    return;
}

inline __device__ void s_bwd_per_pixel_losses_0(DiffPair_vectorx3Cfloatx2C3x3E_0 * _S412, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S413, DiffPair_float_0 * _S414, DiffPair_float_0 * _S415, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S416, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S417, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S418, DiffPair_float_0 * _S419, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S420, DiffPair_float_0 * _S421, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S422, DiffPair_float_0 * _S423, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S424, bool _S425, bool _S426, bool _S427, bool _S428, float _S429, float _S430, FixedArray<float, 19>  * _S431, FixedArray<float, 32>  * _S432)
{
    s_bwd_prop_per_pixel_losses_0(_S412, _S413, _S414, _S415, _S416, _S417, _S418, _S419, _S420, _S421, _S422, _S423, _S424, _S425, _S426, _S427, _S428, _S429, _S430, _S431, _S432);
    return;
}

inline __device__ void per_pixel_losses_bwd(float3  render_rgb_1, float3  ref_rgb_1, float render_depth_1, float ref_depth_1, float3  render_normal_1, float3  depth_normal_1, float3  ref_normal_1, float render_Ts_1, float3  rgb_dist_1, float depth_dist_1, float3  normal_dist_1, float median_depth_1, float3  median_normal_1, bool ref_alpha_2, bool rgb_mask_2, bool has_mask_2, bool alpha_mask_2, float saturation_threshold_2, float clip_cover_2, FixedArray<float, 19>  weights_2, FixedArray<float, 32>  v_losses_0, float3  * v_render_rgb_0, float3  * v_ref_rgb_0, float * v_render_depth_0, float * v_ref_depth_0, float3  * v_render_normal_0, float3  * v_depth_normal_0, float3  * v_ref_normal_0, float * v_render_Ts_0, float3  * v_rgb_dist_0, float * v_depth_dist_0, float3  * v_normal_dist_0, float * v_median_depth_0, float3  * v_median_normal_0)
{
    float3  _S433 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_render_rgb_0;
    (&dp_render_rgb_0)->primal_0 = render_rgb_1;
    (&dp_render_rgb_0)->differential_0 = _S433;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_ref_rgb_0;
    (&dp_ref_rgb_0)->primal_0 = ref_rgb_1;
    (&dp_ref_rgb_0)->differential_0 = _S433;
    DiffPair_float_0 dp_render_depth_0;
    (&dp_render_depth_0)->primal_0 = render_depth_1;
    (&dp_render_depth_0)->differential_0 = 0.0f;
    DiffPair_float_0 dp_ref_depth_0;
    (&dp_ref_depth_0)->primal_0 = ref_depth_1;
    (&dp_ref_depth_0)->differential_0 = 0.0f;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_render_normal_0;
    (&dp_render_normal_0)->primal_0 = render_normal_1;
    (&dp_render_normal_0)->differential_0 = _S433;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_depth_normal_0;
    (&dp_depth_normal_0)->primal_0 = depth_normal_1;
    (&dp_depth_normal_0)->differential_0 = _S433;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_ref_normal_0;
    (&dp_ref_normal_0)->primal_0 = ref_normal_1;
    (&dp_ref_normal_0)->differential_0 = _S433;
    DiffPair_float_0 dp_render_Ts_0;
    (&dp_render_Ts_0)->primal_0 = render_Ts_1;
    (&dp_render_Ts_0)->differential_0 = 0.0f;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_rgb_dist_0;
    (&dp_rgb_dist_0)->primal_0 = rgb_dist_1;
    (&dp_rgb_dist_0)->differential_0 = _S433;
    DiffPair_float_0 dp_depth_dist_0;
    (&dp_depth_dist_0)->primal_0 = depth_dist_1;
    (&dp_depth_dist_0)->differential_0 = 0.0f;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_normal_dist_0;
    (&dp_normal_dist_0)->primal_0 = normal_dist_1;
    (&dp_normal_dist_0)->differential_0 = _S433;
    DiffPair_float_0 dp_median_depth_0;
    (&dp_median_depth_0)->primal_0 = median_depth_1;
    (&dp_median_depth_0)->differential_0 = 0.0f;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_median_normal_0;
    (&dp_median_normal_0)->primal_0 = median_normal_1;
    (&dp_median_normal_0)->differential_0 = _S433;
    FixedArray<float, 19>  _S434 = weights_2;
    FixedArray<float, 32>  _S435 = v_losses_0;
    s_bwd_per_pixel_losses_0(&dp_render_rgb_0, &dp_ref_rgb_0, &dp_render_depth_0, &dp_ref_depth_0, &dp_render_normal_0, &dp_depth_normal_0, &dp_ref_normal_0, &dp_render_Ts_0, &dp_rgb_dist_0, &dp_depth_dist_0, &dp_normal_dist_0, &dp_median_depth_0, &dp_median_normal_0, ref_alpha_2, rgb_mask_2, has_mask_2, alpha_mask_2, saturation_threshold_2, clip_cover_2, &_S434, &_S435);
    *v_render_rgb_0 = dp_render_rgb_0.differential_0;
    *v_ref_rgb_0 = dp_ref_rgb_0.differential_0;
    *v_render_depth_0 = dp_render_depth_0.differential_0;
    *v_ref_depth_0 = dp_ref_depth_0.differential_0;
    *v_render_normal_0 = dp_render_normal_0.differential_0;
    *v_depth_normal_0 = dp_depth_normal_0.differential_0;
    *v_ref_normal_0 = dp_ref_normal_0.differential_0;
    *v_render_Ts_0 = dp_render_Ts_0.differential_0;
    *v_rgb_dist_0 = dp_rgb_dist_0.differential_0;
    *v_depth_dist_0 = dp_depth_dist_0.differential_0;
    *v_normal_dist_0 = dp_normal_dist_0.differential_0;
    *v_median_depth_0 = dp_median_depth_0.differential_0;
    *v_median_normal_0 = dp_median_normal_0.differential_0;
    return;
}

inline __device__ void _d_log10_0(DiffPair_float_0 * dpx_10, float dOut_10)
{
    float _S436 = 1.0f / ((*dpx_10).primal_0 * 2.30258512496948242f) * dOut_10;
    dpx_10->primal_0 = (*dpx_10).primal_0;
    dpx_10->differential_0 = _S436;
    return;
}

inline __device__ void per_pixel_losses_reduce(FixedArray<float, 32>  raw_losses_0, FixedArray<float, 19>  weights_3, FixedArray<float, 14>  * _S437)
{
    FixedArray<float, 14>  losses_1;
    float _S438 = (F32_max((raw_losses_0[int(21)]), (1.0f)));
    losses_1[int(0)] = raw_losses_0[int(0)] / _S438;
    float _S439;
    if((raw_losses_0[int(21)]) > 0.0f)
    {
        _S439 = -10.0f * (F32_log10(((F32_max((raw_losses_0[int(1)] / _S438), (1.00000001335143196e-10f))))));
    }
    else
    {
        _S439 = 0.0f;
    }
    losses_1[int(1)] = _S439;
    bool _S440;
    if((raw_losses_0[int(22)]) > 0.0f)
    {
        _S440 = (raw_losses_0[int(3)]) != 0.0f;
    }
    else
    {
        _S440 = false;
    }
    if(_S440)
    {
        _S439 = weights_3[int(6)] * clamp_0(1.0f - (raw_losses_0[int(6)] - raw_losses_0[int(2)] * raw_losses_0[int(3)] / raw_losses_0[int(22)]) / (F32_sqrt(((F32_max((9.999999960041972e-13f), ((raw_losses_0[int(4)] - raw_losses_0[int(2)] * raw_losses_0[int(2)] / raw_losses_0[int(22)]) * (raw_losses_0[int(5)] - raw_losses_0[int(3)] * raw_losses_0[int(3)] / raw_losses_0[int(22)]) + 1.0f)))))), 0.0f, 2.0f);
    }
    else
    {
        _S439 = 0.0f;
    }
    losses_1[int(2)] = _S439;
    losses_1[int(3)] = (raw_losses_0[int(7)] / (F32_max((raw_losses_0[int(23)]), (1.0f))) + raw_losses_0[int(8)] / (F32_max((raw_losses_0[int(24)]), (1.0f)))) / float((I32_max((int((raw_losses_0[int(23)]) > 0.5f) + int((raw_losses_0[int(24)]) > 0.5f)), (int(1)))));
    losses_1[int(4)] = raw_losses_0[int(9)] / (F32_max((raw_losses_0[int(26)]), (1.0f))) + raw_losses_0[int(10)] / (F32_max((raw_losses_0[int(27)]), (1.0f)));
    losses_1[int(5)] = raw_losses_0[int(11)] / (F32_max((raw_losses_0[int(25)]), (1.0f)));
    losses_1[int(6)] = raw_losses_0[int(12)] / _S438;
    losses_1[int(7)] = raw_losses_0[int(13)] / _S438;
    losses_1[int(8)] = raw_losses_0[int(14)] / _S438;
    losses_1[int(9)] = raw_losses_0[int(15)] / _S438;
    losses_1[int(10)] = raw_losses_0[int(16)] / (F32_max((raw_losses_0[int(28)]), (1.0f)));
    losses_1[int(11)] = raw_losses_0[int(17)] / (F32_max((raw_losses_0[int(29)]), (1.0f)));
    losses_1[int(12)] = raw_losses_0[int(18)] / (F32_max((raw_losses_0[int(30)]), (1.0f)));
    losses_1[int(13)] = raw_losses_0[int(19)] / (F32_max((raw_losses_0[int(31)]), (1.0f)));
    *_S437 = losses_1;
    return;
}

struct DiffPair_arrayx3Cfloatx2C32x3E_0
{
    FixedArray<float, 32>  primal_0;
    FixedArray<float, 32>  differential_0;
};

inline __device__ float s_primal_ctx_sqrt_0(float _S441)
{
    return (F32_sqrt((_S441)));
}

inline __device__ void s_bwd_prop_log10_0(DiffPair_float_0 * _S442, float _S443)
{
    _d_log10_0(_S442, _S443);
    return;
}

inline __device__ void s_bwd_prop_per_pixel_losses_reduce_0(DiffPair_arrayx3Cfloatx2C32x3E_0 * dpraw_losses_0, FixedArray<float, 19>  * weights_4, FixedArray<float, 14>  * _s_dOut_1)
{
    FixedArray<float, 32>  _S444 = dpraw_losses_0->primal_0;
    float _S445 = (F32_max((dpraw_losses_0->primal_0[int(21)]), (1.0f)));
    float _S446 = _S445 * _S445;
    bool _S447 = (dpraw_losses_0->primal_0[int(21)]) > 0.0f;
    float _S448;
    float _S449;
    float _S450;
    float _S451;
    if(_S447)
    {
        float _S452 = _S444[int(1)] / _S445;
        _S448 = (F32_max((_S452), (1.00000001335143196e-10f)));
        _S449 = _S452;
        _S450 = _S446;
        _S451 = _S444[int(1)];
    }
    else
    {
        _S448 = 0.0f;
        _S449 = 0.0f;
        _S450 = 0.0f;
        _S451 = 0.0f;
    }
    bool _S453 = (_S444[int(22)]) > 0.0f;
    bool _S454;
    if(_S453)
    {
        _S454 = (_S444[int(3)]) != 0.0f;
    }
    else
    {
        _S454 = false;
    }
    float _S455;
    float _S456;
    float _S457;
    float _S458;
    float _S459;
    float _S460;
    float _S461;
    float _S462;
    float _S463;
    float _S464;
    float _S465;
    float _S466;
    float _S467;
    float _S468;
    float _S469;
    if(_S454)
    {
        float _S470 = _S444[int(2)] * _S444[int(3)];
        float _S471 = _S444[int(22)] * _S444[int(22)];
        float _S472 = _S444[int(6)] - _S470 / _S444[int(22)];
        float _S473 = _S444[int(2)] * _S444[int(2)];
        float _S474 = _S444[int(4)] - _S473 / _S444[int(22)];
        float _S475 = _S444[int(3)] * _S444[int(3)];
        float _S476 = _S444[int(5)] - _S475 / _S444[int(22)];
        float _S477 = _S474 * _S476 + 1.0f;
        float _S478 = (F32_max((9.999999960041972e-13f), (_S477)));
        float _S479 = s_primal_ctx_sqrt_0(_S478);
        float _S480 = _S479 * _S479;
        float _S481 = 1.0f - _S472 / _S479;
        _S455 = (*weights_4)[int(6)];
        _S456 = _S481;
        _S457 = _S480;
        _S458 = _S472;
        _S459 = _S479;
        _S460 = _S478;
        _S461 = _S477;
        _S462 = _S474;
        _S463 = _S476;
        _S464 = _S471;
        _S465 = _S475;
        _S466 = _S444[int(3)];
        _S467 = _S473;
        _S468 = _S444[int(2)];
        _S469 = _S470;
    }
    else
    {
        _S455 = 0.0f;
        _S456 = 0.0f;
        _S457 = 0.0f;
        _S458 = 0.0f;
        _S459 = 0.0f;
        _S460 = 0.0f;
        _S461 = 0.0f;
        _S462 = 0.0f;
        _S463 = 0.0f;
        _S464 = 0.0f;
        _S465 = 0.0f;
        _S466 = 0.0f;
        _S467 = 0.0f;
        _S468 = 0.0f;
        _S469 = 0.0f;
    }
    float _S482 = (F32_max((_S444[int(23)]), (1.0f)));
    float _S483 = _S482 * _S482;
    float _S484 = (F32_max((_S444[int(24)]), (1.0f)));
    float _S485 = _S484 * _S484;
    float _S486 = float((I32_max((int((_S444[int(23)]) > 0.5f) + int((_S444[int(24)]) > 0.5f)), (int(1)))));
    float _S487 = (F32_max((_S444[int(26)]), (1.0f)));
    float _S488 = _S487 * _S487;
    float _S489 = (F32_max((_S444[int(27)]), (1.0f)));
    float _S490 = _S489 * _S489;
    float _S491 = (F32_max((_S444[int(25)]), (1.0f)));
    float _S492 = _S491 * _S491;
    float _S493 = (F32_max((_S444[int(28)]), (1.0f)));
    float _S494 = _S493 * _S493;
    float _S495 = (F32_max((_S444[int(29)]), (1.0f)));
    float _S496 = _S495 * _S495;
    float _S497 = (F32_max((_S444[int(30)]), (1.0f)));
    float _S498 = _S497 * _S497;
    float _S499 = (F32_max((_S444[int(31)]), (1.0f)));
    float _S500 = _S499 * _S499;
    float _S501 = (*_s_dOut_1)[int(0)];
    float _S502 = (*_s_dOut_1)[int(1)];
    float _S503 = (*_s_dOut_1)[int(2)];
    float _S504 = (*_s_dOut_1)[int(13)] / _S500;
    float _S505 = _S444[int(19)] * - _S504;
    float _S506 = _S499 * _S504;
    DiffPair_float_0 _S507;
    (&_S507)->primal_0 = _S444[int(31)];
    (&_S507)->differential_0 = 0.0f;
    DiffPair_float_0 _S508;
    (&_S508)->primal_0 = 1.0f;
    (&_S508)->differential_0 = 0.0f;
    _d_max_0(&_S507, &_S508, _S505);
    float _S509 = (*_s_dOut_1)[int(12)] / _S498;
    float _S510 = _S444[int(18)] * - _S509;
    float _S511 = _S497 * _S509;
    DiffPair_float_0 _S512;
    (&_S512)->primal_0 = _S444[int(30)];
    (&_S512)->differential_0 = 0.0f;
    DiffPair_float_0 _S513;
    (&_S513)->primal_0 = 1.0f;
    (&_S513)->differential_0 = 0.0f;
    _d_max_0(&_S512, &_S513, _S510);
    float _S514 = (*_s_dOut_1)[int(11)] / _S496;
    float _S515 = _S444[int(17)] * - _S514;
    float _S516 = _S495 * _S514;
    DiffPair_float_0 _S517;
    (&_S517)->primal_0 = _S444[int(29)];
    (&_S517)->differential_0 = 0.0f;
    DiffPair_float_0 _S518;
    (&_S518)->primal_0 = 1.0f;
    (&_S518)->differential_0 = 0.0f;
    _d_max_0(&_S517, &_S518, _S515);
    float _S519 = (*_s_dOut_1)[int(10)] / _S494;
    float _S520 = _S444[int(16)] * - _S519;
    float _S521 = _S493 * _S519;
    DiffPair_float_0 _S522;
    (&_S522)->primal_0 = _S444[int(28)];
    (&_S522)->differential_0 = 0.0f;
    DiffPair_float_0 _S523;
    (&_S523)->primal_0 = 1.0f;
    (&_S523)->differential_0 = 0.0f;
    _d_max_0(&_S522, &_S523, _S520);
    float _S524 = (*_s_dOut_1)[int(9)] / _S446;
    float _S525 = _S444[int(15)] * - _S524;
    float _S526 = _S445 * _S524;
    float _S527 = (*_s_dOut_1)[int(8)] / _S446;
    float _S528 = _S444[int(14)] * - _S527;
    float _S529 = _S445 * _S527;
    float _S530 = (*_s_dOut_1)[int(7)] / _S446;
    float _S531 = _S444[int(13)] * - _S530;
    float _S532 = _S445 * _S530;
    float _S533 = (*_s_dOut_1)[int(6)] / _S446;
    float _S534 = _S444[int(12)] * - _S533;
    float _S535 = _S445 * _S533;
    float _S536 = (*_s_dOut_1)[int(5)] / _S492;
    float _S537 = _S444[int(11)] * - _S536;
    float _S538 = _S491 * _S536;
    DiffPair_float_0 _S539;
    (&_S539)->primal_0 = _S444[int(25)];
    (&_S539)->differential_0 = 0.0f;
    DiffPair_float_0 _S540;
    (&_S540)->primal_0 = 1.0f;
    (&_S540)->differential_0 = 0.0f;
    _d_max_0(&_S539, &_S540, _S537);
    float _S541 = (*_s_dOut_1)[int(4)] / _S490;
    float _S542 = _S444[int(10)] * - _S541;
    float _S543 = _S489 * _S541;
    DiffPair_float_0 _S544;
    (&_S544)->primal_0 = _S444[int(27)];
    (&_S544)->differential_0 = 0.0f;
    DiffPair_float_0 _S545;
    (&_S545)->primal_0 = 1.0f;
    (&_S545)->differential_0 = 0.0f;
    _d_max_0(&_S544, &_S545, _S542);
    float _S546 = (*_s_dOut_1)[int(4)] / _S488;
    float _S547 = _S444[int(9)] * - _S546;
    float _S548 = _S487 * _S546;
    DiffPair_float_0 _S549;
    (&_S549)->primal_0 = _S444[int(26)];
    (&_S549)->differential_0 = 0.0f;
    DiffPair_float_0 _S550;
    (&_S550)->primal_0 = 1.0f;
    (&_S550)->differential_0 = 0.0f;
    _d_max_0(&_S549, &_S550, _S547);
    float _S551 = (*_s_dOut_1)[int(3)] / _S486;
    float _S552 = _S551 / _S485;
    float _S553 = _S444[int(8)] * - _S552;
    float _S554 = _S484 * _S552;
    DiffPair_float_0 _S555;
    (&_S555)->primal_0 = _S444[int(24)];
    (&_S555)->differential_0 = 0.0f;
    DiffPair_float_0 _S556;
    (&_S556)->primal_0 = 1.0f;
    (&_S556)->differential_0 = 0.0f;
    _d_max_0(&_S555, &_S556, _S553);
    float _S557 = _S551 / _S483;
    float _S558 = _S444[int(7)] * - _S557;
    float _S559 = _S482 * _S557;
    DiffPair_float_0 _S560;
    (&_S560)->primal_0 = _S444[int(23)];
    (&_S560)->differential_0 = 0.0f;
    DiffPair_float_0 _S561;
    (&_S561)->primal_0 = 1.0f;
    (&_S561)->differential_0 = 0.0f;
    _d_max_0(&_S560, &_S561, _S558);
    float _S562 = _S525 + _S528 + _S531 + _S534;
    FixedArray<float, 32>  _S563;
    _S563[int(0)] = 0.0f;
    _S563[int(1)] = 0.0f;
    _S563[int(2)] = 0.0f;
    _S563[int(3)] = 0.0f;
    _S563[int(4)] = 0.0f;
    _S563[int(5)] = 0.0f;
    _S563[int(6)] = 0.0f;
    _S563[int(7)] = 0.0f;
    _S563[int(8)] = 0.0f;
    _S563[int(9)] = 0.0f;
    _S563[int(10)] = 0.0f;
    _S563[int(11)] = 0.0f;
    _S563[int(12)] = 0.0f;
    _S563[int(13)] = 0.0f;
    _S563[int(14)] = 0.0f;
    _S563[int(15)] = 0.0f;
    _S563[int(16)] = 0.0f;
    _S563[int(17)] = 0.0f;
    _S563[int(18)] = 0.0f;
    _S563[int(19)] = 0.0f;
    _S563[int(20)] = 0.0f;
    _S563[int(21)] = 0.0f;
    _S563[int(22)] = 0.0f;
    _S563[int(23)] = 0.0f;
    _S563[int(24)] = 0.0f;
    _S563[int(25)] = 0.0f;
    _S563[int(26)] = 0.0f;
    _S563[int(27)] = 0.0f;
    _S563[int(28)] = 0.0f;
    _S563[int(29)] = 0.0f;
    _S563[int(30)] = 0.0f;
    _S563[int(31)] = 0.0f;
    _S563[int(12)] = _S535;
    _S563[int(7)] = _S559;
    _S563[int(23)] = _S560.differential_0;
    _S563[int(8)] = _S554;
    _S563[int(24)] = _S555.differential_0;
    _S563[int(9)] = _S548;
    _S563[int(26)] = _S549.differential_0;
    _S563[int(10)] = _S543;
    _S563[int(27)] = _S544.differential_0;
    _S563[int(11)] = _S538;
    _S563[int(25)] = _S539.differential_0;
    _S563[int(31)] = _S507.differential_0;
    _S563[int(13)] = _S532;
    _S563[int(14)] = _S529;
    _S563[int(15)] = _S526;
    _S563[int(16)] = _S521;
    _S563[int(28)] = _S522.differential_0;
    _S563[int(17)] = _S516;
    _S563[int(29)] = _S517.differential_0;
    _S563[int(18)] = _S511;
    _S563[int(30)] = _S512.differential_0;
    _S563[int(19)] = _S506;
    float _S564 = _S563[int(0)];
    float _S565 = _S563[int(1)];
    float _S566 = _S563[int(2)];
    float _S567 = _S563[int(3)];
    float _S568 = _S563[int(4)];
    float _S569 = _S563[int(5)];
    float _S570 = _S563[int(6)];
    float _S571 = _S563[int(7)];
    float _S572 = _S563[int(8)];
    float _S573 = _S563[int(9)];
    float _S574 = _S563[int(10)];
    float _S575 = _S563[int(11)];
    float _S576 = _S563[int(12)];
    float _S577 = _S563[int(13)];
    float _S578 = _S563[int(14)];
    float _S579 = _S563[int(15)];
    float _S580 = _S563[int(16)];
    float _S581 = _S563[int(17)];
    float _S582 = _S563[int(18)];
    float _S583 = _S563[int(19)];
    float _S584 = _S563[int(20)];
    float _S585 = _S563[int(21)];
    float _S586 = _S563[int(22)];
    float _S587 = _S563[int(23)];
    float _S588 = _S563[int(24)];
    float _S589 = _S563[int(25)];
    float _S590 = _S563[int(26)];
    float _S591 = _S563[int(27)];
    float _S592 = _S563[int(28)];
    float _S593 = _S563[int(29)];
    float _S594 = _S563[int(30)];
    float _S595 = _S563[int(31)];
    FixedArray<float, 32>  _S596;
    if(_S454)
    {
        float _S597 = _S455 * _S503;
        DiffPair_float_0 _S598;
        (&_S598)->primal_0 = _S456;
        (&_S598)->differential_0 = 0.0f;
        DiffPair_float_0 _S599;
        (&_S599)->primal_0 = 0.0f;
        (&_S599)->differential_0 = 0.0f;
        DiffPair_float_0 _S600;
        (&_S600)->primal_0 = 2.0f;
        (&_S600)->differential_0 = 0.0f;
        s_bwd_prop_clamp_0(&_S598, &_S599, &_S600, _S597);
        float _S601 = - _S598.differential_0 / _S457;
        float _S602 = _S458 * - _S601;
        float _S603 = _S459 * _S601;
        DiffPair_float_0 _S604;
        (&_S604)->primal_0 = _S460;
        (&_S604)->differential_0 = 0.0f;
        s_bwd_prop_sqrt_0(&_S604, _S602);
        DiffPair_float_0 _S605;
        (&_S605)->primal_0 = 9.999999960041972e-13f;
        (&_S605)->differential_0 = 0.0f;
        DiffPair_float_0 _S606;
        (&_S606)->primal_0 = _S461;
        (&_S606)->differential_0 = 0.0f;
        _d_max_0(&_S605, &_S606, _S604.differential_0);
        float _S607 = _S462 * _S606.differential_0;
        float _S608 = _S463 * _S606.differential_0;
        float _S609 = - _S607 / _S464;
        float _S610 = _S466 * (_S444[int(22)] * _S609);
        float _S611 = - _S608 / _S464;
        float _S612 = _S468 * (_S444[int(22)] * _S611);
        float _S613 = - _S603 / _S464;
        float _S614 = _S444[int(22)] * _S613;
        float _S615 = _S610 + _S610 + _S468 * _S614;
        float _S616 = _S612 + _S612 + _S466 * _S614;
        float _S617 = _S465 * - _S609 + _S467 * - _S611 + _S469 * - _S613;
        FixedArray<float, 32>  _S618;
        _S618[int(0)] = 0.0f;
        _S618[int(1)] = 0.0f;
        _S618[int(2)] = 0.0f;
        _S618[int(3)] = 0.0f;
        _S618[int(4)] = 0.0f;
        _S618[int(5)] = 0.0f;
        _S618[int(6)] = 0.0f;
        _S618[int(7)] = 0.0f;
        _S618[int(8)] = 0.0f;
        _S618[int(9)] = 0.0f;
        _S618[int(10)] = 0.0f;
        _S618[int(11)] = 0.0f;
        _S618[int(12)] = 0.0f;
        _S618[int(13)] = 0.0f;
        _S618[int(14)] = 0.0f;
        _S618[int(15)] = 0.0f;
        _S618[int(16)] = 0.0f;
        _S618[int(17)] = 0.0f;
        _S618[int(18)] = 0.0f;
        _S618[int(19)] = 0.0f;
        _S618[int(20)] = 0.0f;
        _S618[int(21)] = 0.0f;
        _S618[int(22)] = 0.0f;
        _S618[int(23)] = 0.0f;
        _S618[int(24)] = 0.0f;
        _S618[int(25)] = 0.0f;
        _S618[int(26)] = 0.0f;
        _S618[int(27)] = 0.0f;
        _S618[int(28)] = 0.0f;
        _S618[int(29)] = 0.0f;
        _S618[int(30)] = 0.0f;
        _S618[int(31)] = 0.0f;
        _S618[int(5)] = _S607;
        _S618[int(4)] = _S608;
        _S618[int(3)] = _S615;
        _S618[int(2)] = _S616;
        _S618[int(6)] = _S603;
        float _S619 = _S565 + _S618[int(1)];
        float _S620 = _S566 + _S618[int(2)];
        float _S621 = _S567 + _S618[int(3)];
        float _S622 = _S568 + _S618[int(4)];
        float _S623 = _S569 + _S618[int(5)];
        float _S624 = _S570 + _S618[int(6)];
        float _S625 = _S571 + _S618[int(7)];
        float _S626 = _S572 + _S618[int(8)];
        float _S627 = _S573 + _S618[int(9)];
        float _S628 = _S574 + _S618[int(10)];
        float _S629 = _S575 + _S618[int(11)];
        float _S630 = _S576 + _S618[int(12)];
        float _S631 = _S577 + _S618[int(13)];
        float _S632 = _S578 + _S618[int(14)];
        float _S633 = _S579 + _S618[int(15)];
        float _S634 = _S580 + _S618[int(16)];
        float _S635 = _S581 + _S618[int(17)];
        float _S636 = _S582 + _S618[int(18)];
        float _S637 = _S583 + _S618[int(19)];
        float _S638 = _S584 + _S618[int(20)];
        float _S639 = _S585 + _S618[int(21)];
        float _S640 = _S586 + _S618[int(22)];
        float _S641 = _S587 + _S618[int(23)];
        float _S642 = _S588 + _S618[int(24)];
        float _S643 = _S589 + _S618[int(25)];
        float _S644 = _S590 + _S618[int(26)];
        float _S645 = _S591 + _S618[int(27)];
        float _S646 = _S592 + _S618[int(28)];
        float _S647 = _S593 + _S618[int(29)];
        float _S648 = _S594 + _S618[int(30)];
        float _S649 = _S595 + _S618[int(31)];
        _S596[int(0)] = _S564 + _S618[int(0)];
        _S596[int(1)] = _S619;
        _S596[int(2)] = _S620;
        _S596[int(3)] = _S621;
        _S596[int(4)] = _S622;
        _S596[int(5)] = _S623;
        _S596[int(6)] = _S624;
        _S596[int(7)] = _S625;
        _S596[int(8)] = _S626;
        _S596[int(9)] = _S627;
        _S596[int(10)] = _S628;
        _S596[int(11)] = _S629;
        _S596[int(12)] = _S630;
        _S596[int(13)] = _S631;
        _S596[int(14)] = _S632;
        _S596[int(15)] = _S633;
        _S596[int(16)] = _S634;
        _S596[int(17)] = _S635;
        _S596[int(18)] = _S636;
        _S596[int(19)] = _S637;
        _S596[int(20)] = _S638;
        _S596[int(21)] = _S639;
        _S596[int(22)] = _S640;
        _S596[int(23)] = _S641;
        _S596[int(24)] = _S642;
        _S596[int(25)] = _S643;
        _S596[int(26)] = _S644;
        _S596[int(27)] = _S645;
        _S596[int(28)] = _S646;
        _S596[int(29)] = _S647;
        _S596[int(30)] = _S648;
        _S596[int(31)] = _S649;
        _S455 = _S617;
    }
    else
    {
        _S596[int(0)] = _S564;
        _S596[int(1)] = _S565;
        _S596[int(2)] = _S566;
        _S596[int(3)] = _S567;
        _S596[int(4)] = _S568;
        _S596[int(5)] = _S569;
        _S596[int(6)] = _S570;
        _S596[int(7)] = _S571;
        _S596[int(8)] = _S572;
        _S596[int(9)] = _S573;
        _S596[int(10)] = _S574;
        _S596[int(11)] = _S575;
        _S596[int(12)] = _S576;
        _S596[int(13)] = _S577;
        _S596[int(14)] = _S578;
        _S596[int(15)] = _S579;
        _S596[int(16)] = _S580;
        _S596[int(17)] = _S581;
        _S596[int(18)] = _S582;
        _S596[int(19)] = _S583;
        _S596[int(20)] = _S584;
        _S596[int(21)] = _S585;
        _S596[int(22)] = _S586;
        _S596[int(23)] = _S587;
        _S596[int(24)] = _S588;
        _S596[int(25)] = _S589;
        _S596[int(26)] = _S590;
        _S596[int(27)] = _S591;
        _S596[int(28)] = _S592;
        _S596[int(29)] = _S593;
        _S596[int(30)] = _S594;
        _S596[int(31)] = _S595;
        _S455 = 0.0f;
    }
    if(_S453)
    {
        FixedArray<float, 32>  _S650;
        _S650[int(0)] = 0.0f;
        _S650[int(1)] = 0.0f;
        _S650[int(2)] = 0.0f;
        _S650[int(3)] = 0.0f;
        _S650[int(4)] = 0.0f;
        _S650[int(5)] = 0.0f;
        _S650[int(6)] = 0.0f;
        _S650[int(7)] = 0.0f;
        _S650[int(8)] = 0.0f;
        _S650[int(9)] = 0.0f;
        _S650[int(10)] = 0.0f;
        _S650[int(11)] = 0.0f;
        _S650[int(12)] = 0.0f;
        _S650[int(13)] = 0.0f;
        _S650[int(14)] = 0.0f;
        _S650[int(15)] = 0.0f;
        _S650[int(16)] = 0.0f;
        _S650[int(17)] = 0.0f;
        _S650[int(18)] = 0.0f;
        _S650[int(19)] = 0.0f;
        _S650[int(20)] = 0.0f;
        _S650[int(21)] = 0.0f;
        _S650[int(22)] = 0.0f;
        _S650[int(23)] = 0.0f;
        _S650[int(24)] = 0.0f;
        _S650[int(25)] = 0.0f;
        _S650[int(26)] = 0.0f;
        _S650[int(27)] = 0.0f;
        _S650[int(28)] = 0.0f;
        _S650[int(29)] = 0.0f;
        _S650[int(30)] = 0.0f;
        _S650[int(31)] = 0.0f;
        _S650[int(3)] = 0.0f;
        float _S651 = _S596[int(1)] + _S650[int(1)];
        float _S652 = _S596[int(2)] + _S650[int(2)];
        float _S653 = _S596[int(3)] + _S650[int(3)];
        float _S654 = _S596[int(4)] + _S650[int(4)];
        float _S655 = _S596[int(5)] + _S650[int(5)];
        float _S656 = _S596[int(6)] + _S650[int(6)];
        float _S657 = _S596[int(7)] + _S650[int(7)];
        float _S658 = _S596[int(8)] + _S650[int(8)];
        float _S659 = _S596[int(9)] + _S650[int(9)];
        float _S660 = _S596[int(10)] + _S650[int(10)];
        float _S661 = _S596[int(11)] + _S650[int(11)];
        float _S662 = _S596[int(12)] + _S650[int(12)];
        float _S663 = _S596[int(13)] + _S650[int(13)];
        float _S664 = _S596[int(14)] + _S650[int(14)];
        float _S665 = _S596[int(15)] + _S650[int(15)];
        float _S666 = _S596[int(16)] + _S650[int(16)];
        float _S667 = _S596[int(17)] + _S650[int(17)];
        float _S668 = _S596[int(18)] + _S650[int(18)];
        float _S669 = _S596[int(19)] + _S650[int(19)];
        float _S670 = _S596[int(20)] + _S650[int(20)];
        float _S671 = _S596[int(21)] + _S650[int(21)];
        float _S672 = _S596[int(22)] + _S650[int(22)];
        float _S673 = _S596[int(23)] + _S650[int(23)];
        float _S674 = _S596[int(24)] + _S650[int(24)];
        float _S675 = _S596[int(25)] + _S650[int(25)];
        float _S676 = _S596[int(26)] + _S650[int(26)];
        float _S677 = _S596[int(27)] + _S650[int(27)];
        float _S678 = _S596[int(28)] + _S650[int(28)];
        float _S679 = _S596[int(29)] + _S650[int(29)];
        float _S680 = _S596[int(30)] + _S650[int(30)];
        float _S681 = _S596[int(31)] + _S650[int(31)];
        _S596[int(0)] = _S596[int(0)] + _S650[int(0)];
        _S596[int(1)] = _S651;
        _S596[int(2)] = _S652;
        _S596[int(3)] = _S653;
        _S596[int(4)] = _S654;
        _S596[int(5)] = _S655;
        _S596[int(6)] = _S656;
        _S596[int(7)] = _S657;
        _S596[int(8)] = _S658;
        _S596[int(9)] = _S659;
        _S596[int(10)] = _S660;
        _S596[int(11)] = _S661;
        _S596[int(12)] = _S662;
        _S596[int(13)] = _S663;
        _S596[int(14)] = _S664;
        _S596[int(15)] = _S665;
        _S596[int(16)] = _S666;
        _S596[int(17)] = _S667;
        _S596[int(18)] = _S668;
        _S596[int(19)] = _S669;
        _S596[int(20)] = _S670;
        _S596[int(21)] = _S671;
        _S596[int(22)] = _S672;
        _S596[int(23)] = _S673;
        _S596[int(24)] = _S674;
        _S596[int(25)] = _S675;
        _S596[int(26)] = _S676;
        _S596[int(27)] = _S677;
        _S596[int(28)] = _S678;
        _S596[int(29)] = _S679;
        _S596[int(30)] = _S680;
        _S596[int(31)] = _S681;
    }
    FixedArray<float, 32>  _S682;
    _S682[int(0)] = 0.0f;
    _S682[int(1)] = 0.0f;
    _S682[int(2)] = 0.0f;
    _S682[int(3)] = 0.0f;
    _S682[int(4)] = 0.0f;
    _S682[int(5)] = 0.0f;
    _S682[int(6)] = 0.0f;
    _S682[int(7)] = 0.0f;
    _S682[int(8)] = 0.0f;
    _S682[int(9)] = 0.0f;
    _S682[int(10)] = 0.0f;
    _S682[int(11)] = 0.0f;
    _S682[int(12)] = 0.0f;
    _S682[int(13)] = 0.0f;
    _S682[int(14)] = 0.0f;
    _S682[int(15)] = 0.0f;
    _S682[int(16)] = 0.0f;
    _S682[int(17)] = 0.0f;
    _S682[int(18)] = 0.0f;
    _S682[int(19)] = 0.0f;
    _S682[int(20)] = 0.0f;
    _S682[int(21)] = 0.0f;
    _S682[int(22)] = 0.0f;
    _S682[int(23)] = 0.0f;
    _S682[int(24)] = 0.0f;
    _S682[int(25)] = 0.0f;
    _S682[int(26)] = 0.0f;
    _S682[int(27)] = 0.0f;
    _S682[int(28)] = 0.0f;
    _S682[int(29)] = 0.0f;
    _S682[int(30)] = 0.0f;
    _S682[int(31)] = 0.0f;
    _S682[int(22)] = _S455;
    float _S683 = _S596[int(0)] + _S682[int(0)];
    float _S684 = _S596[int(1)] + _S682[int(1)];
    float _S685 = _S596[int(2)] + _S682[int(2)];
    float _S686 = _S596[int(3)] + _S682[int(3)];
    float _S687 = _S596[int(4)] + _S682[int(4)];
    float _S688 = _S596[int(5)] + _S682[int(5)];
    float _S689 = _S596[int(6)] + _S682[int(6)];
    float _S690 = _S596[int(7)] + _S682[int(7)];
    float _S691 = _S596[int(8)] + _S682[int(8)];
    float _S692 = _S596[int(9)] + _S682[int(9)];
    float _S693 = _S596[int(10)] + _S682[int(10)];
    float _S694 = _S596[int(11)] + _S682[int(11)];
    float _S695 = _S596[int(12)] + _S682[int(12)];
    float _S696 = _S596[int(13)] + _S682[int(13)];
    float _S697 = _S596[int(14)] + _S682[int(14)];
    float _S698 = _S596[int(15)] + _S682[int(15)];
    float _S699 = _S596[int(16)] + _S682[int(16)];
    float _S700 = _S596[int(17)] + _S682[int(17)];
    float _S701 = _S596[int(18)] + _S682[int(18)];
    float _S702 = _S596[int(19)] + _S682[int(19)];
    float _S703 = _S596[int(20)] + _S682[int(20)];
    float _S704 = _S596[int(21)] + _S682[int(21)];
    float _S705 = _S596[int(22)] + _S682[int(22)];
    float _S706 = _S596[int(23)] + _S682[int(23)];
    float _S707 = _S596[int(24)] + _S682[int(24)];
    float _S708 = _S596[int(25)] + _S682[int(25)];
    float _S709 = _S596[int(26)] + _S682[int(26)];
    float _S710 = _S596[int(27)] + _S682[int(27)];
    float _S711 = _S596[int(28)] + _S682[int(28)];
    float _S712 = _S596[int(29)] + _S682[int(29)];
    float _S713 = _S596[int(30)] + _S682[int(30)];
    float _S714 = _S596[int(31)] + _S682[int(31)];
    if(_S447)
    {
        float _S715 = -10.0f * _S502;
        DiffPair_float_0 _S716;
        (&_S716)->primal_0 = _S448;
        (&_S716)->differential_0 = 0.0f;
        s_bwd_prop_log10_0(&_S716, _S715);
        DiffPair_float_0 _S717;
        (&_S717)->primal_0 = _S449;
        (&_S717)->differential_0 = 0.0f;
        DiffPair_float_0 _S718;
        (&_S718)->primal_0 = 1.00000001335143196e-10f;
        (&_S718)->differential_0 = 0.0f;
        _d_max_0(&_S717, &_S718, _S716.differential_0);
        float _S719 = _S717.differential_0 / _S450;
        float _S720 = _S445 * _S719;
        float _S721 = _S451 * - _S719 + _S562;
        FixedArray<float, 32>  _S722;
        _S722[int(0)] = 0.0f;
        _S722[int(1)] = 0.0f;
        _S722[int(2)] = 0.0f;
        _S722[int(3)] = 0.0f;
        _S722[int(4)] = 0.0f;
        _S722[int(5)] = 0.0f;
        _S722[int(6)] = 0.0f;
        _S722[int(7)] = 0.0f;
        _S722[int(8)] = 0.0f;
        _S722[int(9)] = 0.0f;
        _S722[int(10)] = 0.0f;
        _S722[int(11)] = 0.0f;
        _S722[int(12)] = 0.0f;
        _S722[int(13)] = 0.0f;
        _S722[int(14)] = 0.0f;
        _S722[int(15)] = 0.0f;
        _S722[int(16)] = 0.0f;
        _S722[int(17)] = 0.0f;
        _S722[int(18)] = 0.0f;
        _S722[int(19)] = 0.0f;
        _S722[int(20)] = 0.0f;
        _S722[int(21)] = 0.0f;
        _S722[int(22)] = 0.0f;
        _S722[int(23)] = 0.0f;
        _S722[int(24)] = 0.0f;
        _S722[int(25)] = 0.0f;
        _S722[int(26)] = 0.0f;
        _S722[int(27)] = 0.0f;
        _S722[int(28)] = 0.0f;
        _S722[int(29)] = 0.0f;
        _S722[int(30)] = 0.0f;
        _S722[int(31)] = 0.0f;
        _S722[int(1)] = _S720;
        float _S723 = _S683 + _S722[int(0)];
        float _S724 = _S684 + _S722[int(1)];
        float _S725 = _S685 + _S722[int(2)];
        float _S726 = _S686 + _S722[int(3)];
        float _S727 = _S687 + _S722[int(4)];
        float _S728 = _S688 + _S722[int(5)];
        float _S729 = _S689 + _S722[int(6)];
        float _S730 = _S690 + _S722[int(7)];
        float _S731 = _S691 + _S722[int(8)];
        float _S732 = _S692 + _S722[int(9)];
        float _S733 = _S693 + _S722[int(10)];
        float _S734 = _S694 + _S722[int(11)];
        float _S735 = _S695 + _S722[int(12)];
        float _S736 = _S696 + _S722[int(13)];
        float _S737 = _S697 + _S722[int(14)];
        float _S738 = _S698 + _S722[int(15)];
        float _S739 = _S699 + _S722[int(16)];
        float _S740 = _S700 + _S722[int(17)];
        float _S741 = _S701 + _S722[int(18)];
        float _S742 = _S702 + _S722[int(19)];
        float _S743 = _S703 + _S722[int(20)];
        float _S744 = _S704 + _S722[int(21)];
        float _S745 = _S705 + _S722[int(22)];
        float _S746 = _S706 + _S722[int(23)];
        float _S747 = _S707 + _S722[int(24)];
        float _S748 = _S708 + _S722[int(25)];
        float _S749 = _S709 + _S722[int(26)];
        float _S750 = _S710 + _S722[int(27)];
        float _S751 = _S711 + _S722[int(28)];
        float _S752 = _S712 + _S722[int(29)];
        float _S753 = _S713 + _S722[int(30)];
        float _S754 = _S714 + _S722[int(31)];
        _S448 = _S721;
        _S596[int(0)] = _S723;
        _S596[int(1)] = _S724;
        _S596[int(2)] = _S725;
        _S596[int(3)] = _S726;
        _S596[int(4)] = _S727;
        _S596[int(5)] = _S728;
        _S596[int(6)] = _S729;
        _S596[int(7)] = _S730;
        _S596[int(8)] = _S731;
        _S596[int(9)] = _S732;
        _S596[int(10)] = _S733;
        _S596[int(11)] = _S734;
        _S596[int(12)] = _S735;
        _S596[int(13)] = _S736;
        _S596[int(14)] = _S737;
        _S596[int(15)] = _S738;
        _S596[int(16)] = _S739;
        _S596[int(17)] = _S740;
        _S596[int(18)] = _S741;
        _S596[int(19)] = _S742;
        _S596[int(20)] = _S743;
        _S596[int(21)] = _S744;
        _S596[int(22)] = _S745;
        _S596[int(23)] = _S746;
        _S596[int(24)] = _S747;
        _S596[int(25)] = _S748;
        _S596[int(26)] = _S749;
        _S596[int(27)] = _S750;
        _S596[int(28)] = _S751;
        _S596[int(29)] = _S752;
        _S596[int(30)] = _S753;
        _S596[int(31)] = _S754;
    }
    else
    {
        _S448 = _S562;
        _S596[int(0)] = _S683;
        _S596[int(1)] = _S684;
        _S596[int(2)] = _S685;
        _S596[int(3)] = _S686;
        _S596[int(4)] = _S687;
        _S596[int(5)] = _S688;
        _S596[int(6)] = _S689;
        _S596[int(7)] = _S690;
        _S596[int(8)] = _S691;
        _S596[int(9)] = _S692;
        _S596[int(10)] = _S693;
        _S596[int(11)] = _S694;
        _S596[int(12)] = _S695;
        _S596[int(13)] = _S696;
        _S596[int(14)] = _S697;
        _S596[int(15)] = _S698;
        _S596[int(16)] = _S699;
        _S596[int(17)] = _S700;
        _S596[int(18)] = _S701;
        _S596[int(19)] = _S702;
        _S596[int(20)] = _S703;
        _S596[int(21)] = _S704;
        _S596[int(22)] = _S705;
        _S596[int(23)] = _S706;
        _S596[int(24)] = _S707;
        _S596[int(25)] = _S708;
        _S596[int(26)] = _S709;
        _S596[int(27)] = _S710;
        _S596[int(28)] = _S711;
        _S596[int(29)] = _S712;
        _S596[int(30)] = _S713;
        _S596[int(31)] = _S714;
    }
    float _S755 = _S501 / _S446;
    float _S756 = _S445 * _S755;
    float _S757 = _S444[int(0)] * - _S755 + _S448;
    DiffPair_float_0 _S758;
    (&_S758)->primal_0 = _S444[int(21)];
    (&_S758)->differential_0 = 0.0f;
    DiffPair_float_0 _S759;
    (&_S759)->primal_0 = 1.0f;
    (&_S759)->differential_0 = 0.0f;
    _d_max_0(&_S758, &_S759, _S757);
    FixedArray<float, 32>  _S760;
    _S760[int(0)] = 0.0f;
    _S760[int(1)] = 0.0f;
    _S760[int(2)] = 0.0f;
    _S760[int(3)] = 0.0f;
    _S760[int(4)] = 0.0f;
    _S760[int(5)] = 0.0f;
    _S760[int(6)] = 0.0f;
    _S760[int(7)] = 0.0f;
    _S760[int(8)] = 0.0f;
    _S760[int(9)] = 0.0f;
    _S760[int(10)] = 0.0f;
    _S760[int(11)] = 0.0f;
    _S760[int(12)] = 0.0f;
    _S760[int(13)] = 0.0f;
    _S760[int(14)] = 0.0f;
    _S760[int(15)] = 0.0f;
    _S760[int(16)] = 0.0f;
    _S760[int(17)] = 0.0f;
    _S760[int(18)] = 0.0f;
    _S760[int(19)] = 0.0f;
    _S760[int(20)] = 0.0f;
    _S760[int(21)] = 0.0f;
    _S760[int(22)] = 0.0f;
    _S760[int(23)] = 0.0f;
    _S760[int(24)] = 0.0f;
    _S760[int(25)] = 0.0f;
    _S760[int(26)] = 0.0f;
    _S760[int(27)] = 0.0f;
    _S760[int(28)] = 0.0f;
    _S760[int(29)] = 0.0f;
    _S760[int(30)] = 0.0f;
    _S760[int(31)] = 0.0f;
    _S760[int(21)] = _S758.differential_0;
    _S760[int(0)] = _S756;
    FixedArray<float, 32>  _S761 = {
        _S596[int(0)] + _S760[int(0)], _S596[int(1)] + _S760[int(1)], _S596[int(2)] + _S760[int(2)], _S596[int(3)] + _S760[int(3)], _S596[int(4)] + _S760[int(4)], _S596[int(5)] + _S760[int(5)], _S596[int(6)] + _S760[int(6)], _S596[int(7)] + _S760[int(7)], _S596[int(8)] + _S760[int(8)], _S596[int(9)] + _S760[int(9)], _S596[int(10)] + _S760[int(10)], _S596[int(11)] + _S760[int(11)], _S596[int(12)] + _S760[int(12)], _S596[int(13)] + _S760[int(13)], _S596[int(14)] + _S760[int(14)], _S596[int(15)] + _S760[int(15)], _S596[int(16)] + _S760[int(16)], _S596[int(17)] + _S760[int(17)], _S596[int(18)] + _S760[int(18)], _S596[int(19)] + _S760[int(19)], _S596[int(20)] + _S760[int(20)], _S596[int(21)] + _S760[int(21)], _S596[int(22)] + _S760[int(22)], _S596[int(23)] + _S760[int(23)], _S596[int(24)] + _S760[int(24)], _S596[int(25)] + _S760[int(25)], _S596[int(26)] + _S760[int(26)], _S596[int(27)] + _S760[int(27)], _S596[int(28)] + _S760[int(28)], _S596[int(29)] + _S760[int(29)], _S596[int(30)] + _S760[int(30)], _S596[int(31)] + _S760[int(31)]
    };
    dpraw_losses_0->primal_0 = dpraw_losses_0->primal_0;
    dpraw_losses_0->differential_0 = _S761;
    return;
}

inline __device__ void s_bwd_per_pixel_losses_reduce_0(DiffPair_arrayx3Cfloatx2C32x3E_0 * _S762, FixedArray<float, 19>  * _S763, FixedArray<float, 14>  * _S764)
{
    s_bwd_prop_per_pixel_losses_reduce_0(_S762, _S763, _S764);
    return;
}

inline __device__ void per_pixel_losses_reduce_bwd(FixedArray<float, 32>  raw_losses_1, FixedArray<float, 19>  weights_5, FixedArray<float, 14>  v_losses_1, FixedArray<float, 32>  * _S765)
{
    FixedArray<float, 32>  _S766 = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    DiffPair_arrayx3Cfloatx2C32x3E_0 dp_raw_losses_0;
    (&dp_raw_losses_0)->primal_0 = raw_losses_1;
    (&dp_raw_losses_0)->differential_0 = _S766;
    FixedArray<float, 19>  _S767 = weights_5;
    FixedArray<float, 14>  _S768 = v_losses_1;
    s_bwd_per_pixel_losses_reduce_0(&dp_raw_losses_0, &_S767, &_S768);
    *_S765 = (&dp_raw_losses_0)->differential_0;
    return;
}

