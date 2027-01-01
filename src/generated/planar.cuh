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

inline __device__ float dot_1(float2  x_1, float2  y_1)
{
    int i_1 = int(0);
    float result_2 = 0.0f;
    for(;;)
    {
        if(i_1 < int(2))
        {
        }
        else
        {
            break;
        }
        float result_3 = result_2 + _slang_vector_get_element(x_1, i_1) * _slang_vector_get_element(y_1, i_1);
        i_1 = i_1 + int(1);
        result_2 = result_3;
    }
    return result_2;
}

inline __device__ int planar_axis_0(Matrix<float, 3, 3>  shape_0, bool surfel_0)
{
    if(surfel_0)
    {
        return int(2);
    }
    float3  _S1 = shape_0.rows[int(0)];
    float x_2 = dot_0(_S1, _S1);
    float3  _S2 = shape_0.rows[int(1)];
    float y_2 = dot_0(_S2, _S2);
    float3  _S3 = shape_0.rows[int(2)];
    float z_0 = dot_0(_S3, _S3);
    bool _S4;
    if(x_2 >= y_2)
    {
        _S4 = x_2 >= z_0;
    }
    else
    {
        _S4 = false;
    }
    int _S5;
    if(_S4)
    {
        _S5 = int(0);
    }
    else
    {
        if(y_2 >= z_0)
        {
            _S5 = int(1);
        }
        else
        {
            _S5 = int(2);
        }
    }
    return _S5;
}

inline __device__ float4  planar_fragment(float3  mean_0, Matrix<float, 3, 3>  shape_1, float3  origin_0, bool surfel_1)
{
    int _S6 = planar_axis_0(shape_1, surfel_1);
    float3  axis_0 = shape_1.rows[_S6];
    float3  n_0 = shape_1.rows[_S6] * make_float3 ((F32_rsqrt(((F32_max((dot_0(axis_0, axis_0)), (1.00000000317107685e-30f)))))));
    float distance_0 = dot_0(n_0, origin_0 - mean_0);
    float4  _S7;
    if(distance_0 < 0.0f)
    {
        _S7 = make_float4 ((- n_0).x, (- n_0).y, (- n_0).z, - distance_0);
    }
    else
    {
        _S7 = make_float4 (n_0.x, n_0.y, n_0.z, distance_0);
    }
    return _S7;
}

inline __device__ void planar_fragment_vjp(float3  mean_1, Matrix<float, 3, 3>  shape_2, float3  origin_1, bool surfel_2, float4  gradient_0, float3  * v_mean_0, Matrix<float, 3, 3>  * v_shape_0)
{
    int index_0 = planar_axis_0(shape_2, surfel_2);
    float3  axis_1 = shape_2.rows[index_0];
    float inv_0 = (F32_rsqrt(((F32_max((dot_0(axis_1, axis_1)), (1.00000000317107685e-30f))))));
    float3  n_1 = shape_2.rows[index_0] * make_float3 (inv_0);
    float3  _S8 = origin_1 - mean_1;
    float sign_0;
    if((dot_0(n_1, _S8)) < 0.0f)
    {
        sign_0 = -1.0f;
    }
    else
    {
        sign_0 = 1.0f;
    }
    float _S9 = gradient_0.w;
    float3  v_n_0 = make_float3 (sign_0) * (float3 {gradient_0.x, gradient_0.y, gradient_0.z} + make_float3 (_S9) * _S8);
    *v_mean_0 = make_float3 (- sign_0 * _S9) * n_1;
    *v_shape_0 = makeMatrix<float, 3, 3> (0.0f);
    (*v_shape_0)[index_0] = (v_n_0 - n_1 * make_float3 (dot_0(v_n_0, n_1))) * make_float3 (inv_0);
    return;
}

inline __device__ float3  planar_ray(float2  pixel_0, float4  intrinsics_0)
{
    return make_float3 (((pixel_0 - float2 {intrinsics_0.z, intrinsics_0.w}) / float2 {intrinsics_0.x, intrinsics_0.y}).x, ((pixel_0 - float2 {intrinsics_0.z, intrinsics_0.w}) / float2 {intrinsics_0.x, intrinsics_0.y}).y, 1.0f);
}

inline __device__ float3  planar_rotate(float4  r0_0, float4  r1_0, float4  r2_0, float3  x_3)
{
    return make_float3 (dot_0(float3 {r0_0.x, r0_0.y, r0_0.z}, x_3), dot_0(float3 {r1_0.x, r1_0.y, r1_0.z}, x_3), dot_0(float3 {r2_0.x, r2_0.y, r2_0.z}, x_3));
}

inline __device__ float3  planar_inverse(float4  r0_1, float4  r1_1, float4  r2_1, float3  x_4)
{
    return float3 {r0_1.x, r0_1.y, r0_1.z} * make_float3 (x_4.x) + float3 {r1_1.x, r1_1.y, r1_1.z} * make_float3 (x_4.y) + float3 {r2_1.x, r2_1.y, r2_1.z} * make_float3 (x_4.z);
}

inline __device__ float length_0(float3  x_5)
{
    return (F32_sqrt((dot_0(x_5, x_5))));
}

inline __device__ float length_1(float2  x_6)
{
    return (F32_sqrt((dot_1(x_6, x_6))));
}

inline __device__ float planar_depth_0(float4  plane_0, float3  ray_0)
{
    float3  _S10 = float3 {plane_0.x, plane_0.y, plane_0.z};
    float denominator_0 = - dot_0(_S10, ray_0);
    bool _S11;
    if(!(denominator_0 > (0.00100000004749745f * length_0(_S10))))
    {
        _S11 = true;
    }
    else
    {
        _S11 = !(denominator_0 > 0.00000999999974738f);
    }
    if(_S11)
    {
        return 0.0f;
    }
    float depth_0 = plane_0.w / denominator_0;
    if(depth_0 > 0.00000999999974738f)
    {
        _S11 = depth_0 < 1.0e+08f;
    }
    else
    {
        _S11 = false;
    }
    float _S12;
    if(_S11)
    {
        _S12 = depth_0;
    }
    else
    {
        _S12 = 0.0f;
    }
    return _S12;
}

inline __device__ float2  planar_input(float4  plane_1, float3  ray_1, float alpha_0, float gray_0, bool valid_0)
{
    bool _S13;
    if(!valid_0)
    {
        _S13 = true;
    }
    else
    {
        _S13 = !(alpha_0 >= 0.5f);
    }
    if(_S13)
    {
        _S13 = true;
    }
    else
    {
        _S13 = !(F32_isfinite((gray_0)));
    }
    if(_S13)
    {
        return make_float2 (0.0f);
    }
    return make_float2 (planar_depth_0(plane_1, ray_1), gray_0);
}

inline __device__ float planar_edge_0(float2  a_0, float4  plane_2, int x_7, int y_3, int width_0, int height_0, float2  * reference_0, float4  intr_0, float4  * gradient_1)
{
    *gradient_1 = make_float4 (0.0f);
    float3  _S14 = float3 {plane_2.x, plane_2.y, plane_2.z};
    float _S15 = length_0(_S14);
    int k_0 = int(0);
    float loss_0 = 0.0f;
    for(;;)
    {
        if(k_0 < int(4))
        {
        }
        else
        {
            break;
        }
        int _S16;
        if(k_0 == int(0))
        {
            _S16 = int(-1);
        }
        else
        {
            if(k_0 == int(1))
            {
                _S16 = int(1);
            }
            else
            {
                _S16 = int(0);
            }
        }
        int nx_0 = x_7 + _S16;
        int _S17;
        if(k_0 == int(2))
        {
            _S17 = int(-1);
        }
        else
        {
            if(k_0 == int(3))
            {
                _S17 = int(1);
            }
            else
            {
                _S17 = int(0);
            }
        }
        int ny_0 = y_3 + _S17;
        bool _S18;
        if(nx_0 < int(0))
        {
            _S18 = true;
        }
        else
        {
            _S18 = ny_0 < int(0);
        }
        bool _S19;
        if(_S18)
        {
            _S19 = true;
        }
        else
        {
            _S19 = nx_0 >= width_0;
        }
        bool _S20;
        if(_S19)
        {
            _S20 = true;
        }
        else
        {
            _S20 = ny_0 >= height_0;
        }
        if(_S20)
        {
            k_0 = k_0 + int(1);
            continue;
        }
        float2  * _S21 = reference_0 + (ny_0 * width_0 + nx_0);
        float2  b_0 = *_S21;
        float _S22 = (*_S21).x;
        if(_S22 <= 0.0f)
        {
            k_0 = k_0 + int(1);
            continue;
        }
        float3  ray_q_0 = planar_ray(make_float2 (float(nx_0), float(ny_0)) + make_float2 (0.5f), intr_0);
        float denom_q_0 = - dot_0(_S14, ray_q_0);
        bool _S23;
        if(!(denom_q_0 > (0.00100000004749745f * _S15)))
        {
            _S23 = true;
        }
        else
        {
            _S23 = !(denom_q_0 > 0.00000999999974738f);
        }
        if(_S23)
        {
            k_0 = k_0 + int(1);
            continue;
        }
        float pred_0 = plane_2.w / denom_q_0;
        bool _S24;
        if(pred_0 > 0.00000999999974738f)
        {
            _S24 = pred_0 < 1.0e+08f;
        }
        else
        {
            _S24 = false;
        }
        if(!_S24)
        {
            k_0 = k_0 + int(1);
            continue;
        }
        float diff_0 = pred_0 - _S22;
        float sum_0 = pred_0 + _S22;
        float weight_0 = 0.25f * (F32_exp((-10.0f * (F32_abs((a_0.y - b_0.y))))));
        float _S25 = (F32_abs((diff_0)));
        float loss_1 = loss_0 + weight_0 * (2.0f * _S25 / sum_0);
        if(_S25 > (9.99999997475242708e-07f * sum_0))
        {
            float _S26;
            if(diff_0 > 0.0f)
            {
                _S26 = 4.0f;
            }
            else
            {
                _S26 = -4.0f;
            }
            *gradient_1 = *gradient_1 + make_float4 ((ray_q_0 * make_float3 (pred_0)).x, (ray_q_0 * make_float3 (pred_0)).y, (ray_q_0 * make_float3 (pred_0)).z, 1.0f) * make_float4 (weight_0 * _S26 * _S22 / (sum_0 * sum_0) / denom_q_0);
        }
        loss_0 = loss_1;
        k_0 = k_0 + int(1);
    }
    return loss_0;
}

inline __device__ float2  planar_project_0(float3  point_0, float4  intrinsics_1)
{
    return float2 {intrinsics_1.x, intrinsics_1.y} * (float2 {point_0.x, point_0.y} / make_float2 (point_0.z)) + float2 {intrinsics_1.z, intrinsics_1.w};
}

inline __device__ bool all_0(bool2  x_8)
{
    bool result_4 = true;
    int i_2 = int(0);
    for(;;)
    {
        if(i_2 < int(2))
        {
        }
        else
        {
            break;
        }
        if(result_4)
        {
            result_4 = (bool((_slang_vector_get_element(x_8, i_2))));
        }
        else
        {
            result_4 = false;
        }
        i_2 = i_2 + int(1);
    }
    return result_4;
}

inline __device__ bool all_1(bool4  x_9)
{
    bool result_5 = true;
    int i_3 = int(0);
    for(;;)
    {
        if(i_3 < int(4))
        {
        }
        else
        {
            break;
        }
        if(result_5)
        {
            result_5 = (bool((_slang_vector_get_element(x_9, i_3))));
        }
        else
        {
            result_5 = false;
        }
        i_3 = i_3 + int(1);
    }
    return result_5;
}

inline __device__ float2  lerp_0(float2  x_10, float2  y_4, float2  s_0)
{
    return x_10 + (y_4 - x_10) * s_0;
}

inline __device__ bool planar_sample_0(float2  * image_0, int width_1, int height_1, float2  pixel_1, float2  * value_0, float2  * dx_0, float2  * dy_0)
{
    float2  _S27 = make_float2 (0.0f);
    *dy_0 = _S27;
    *dx_0 = _S27;
    *value_0 = _S27;
    float2  xy_0 = pixel_1 - make_float2 (0.5f);
    bool _S28;
    if(!all_0(xy_0 >= make_float2 (0.0f)))
    {
        _S28 = true;
    }
    else
    {
        _S28 = !all_0(xy_0 < make_float2 (float(width_1 - int(1)), float(height_1 - int(1))));
    }
    if(_S28)
    {
        return false;
    }
    int2  _S29 = make_int2 ((int)xy_0.x, (int)xy_0.y);
    int i_4 = _S29.y * width_1 + _S29.x;
    float2  * _S30 = image_0 + i_4;
    float2  a_1 = *_S30;
    float2  * _S31 = image_0 + (i_4 + int(1));
    float2  b_1 = *_S31;
    int _S32 = i_4 + width_1;
    float2  * _S33 = image_0 + _S32;
    float2  c_0 = *_S33;
    float2  * _S34 = image_0 + (_S32 + int(1));
    float2  d_0 = *_S34;
    if((F32_min(((F32_min(((*_S30).x), ((*_S31).x)))), ((F32_min(((*_S33).x), ((*_S34).x)))))) <= 0.0f)
    {
        return false;
    }
    float2  _S35 = make_float2 ((float)_S29.x, (float)_S29.y);
    float2  f_0 = xy_0 - _S35;
    float2  _S36 = make_float2 (f_0.x);
    float2  _S37 = make_float2 (f_0.y);
    *value_0 = lerp_0(lerp_0(a_1, b_1, _S36), lerp_0(c_0, d_0, _S36), _S37);
    *dx_0 = lerp_0(b_1 - a_1, d_0 - c_0, _S37);
    *dy_0 = lerp_0(c_0 - a_1, d_0 - b_1, _S36);
    return true;
}

inline __device__ float3  planar_project_vjp_0(float3  point_1, float4  intrinsics_2, float2  gradient_2)
{
    float _S38 = point_1.z;
    float2  xy_1 = gradient_2 * float2 {intrinsics_2.x, intrinsics_2.y} / make_float2 (_S38);
    return make_float3 (xy_1.x, xy_1.y, - dot_1(xy_1, float2 {point_1.x, point_1.y}) / _S38);
}

inline __device__ float planar_ncc_0(float2  * reference_1, float2  * neighbor_0, int index_1, int width_2, int height_2, int nw_0, int nh_0, float4  intr_1, float4  ni_0, float3  normal_0, float distance_1, float4  r0_2, float4  r1_2, float4  r2_2, float4  * gradient_3)
{
    *gradient_3 = make_float4 (0.0f);
    int x_11 = index_1 % width_2;
    int y_5 = index_1 / width_2;
    bool _S39;
    if(x_11 < int(2))
    {
        _S39 = true;
    }
    else
    {
        _S39 = y_5 < int(2);
    }
    if(_S39)
    {
        _S39 = true;
    }
    else
    {
        _S39 = (x_11 + int(2)) >= width_2;
    }
    if(_S39)
    {
        _S39 = true;
    }
    else
    {
        _S39 = (y_5 + int(2)) >= height_2;
    }
    if(_S39)
    {
        return 0.0f;
    }
    FixedArray<float2 , 25>  samples_0;
    FixedArray<float2 , 25>  derivatives_0;
    float2  _S40 = make_float2 (0.0f);
    float3  _S41 = make_float3 (r0_2.w, r1_2.w, r2_2.w);
    int k_1 = int(0);
    float2  mean_2 = _S40;
    for(;;)
    {
        if(k_1 < int(25))
        {
        }
        else
        {
            break;
        }
        int _S42 = k_1 % int(5) - int(2);
        int _S43 = k_1 / int(5) - int(2);
        float2  * _S44 = reference_1 + (index_1 + _S43 * width_2 + _S42);
        float2  a_2 = *_S44;
        int2  _S45 = make_int2 (x_11, y_5) + make_int2 (_S42, _S43);
        float2  _S46 = make_float2 ((float)_S45.x, (float)_S45.y);
        float3  ray_2 = planar_ray(_S46 + make_float2 (0.5f), intr_1);
        float depth_1 = planar_depth_0(make_float4 (normal_0.x, normal_0.y, normal_0.z, distance_1), ray_2);
        if(((*_S44).x) <= 0.0f)
        {
            _S39 = true;
        }
        else
        {
            _S39 = depth_1 <= 0.0f;
        }
        if(_S39)
        {
            return 0.0f;
        }
        float3  point_2 = planar_rotate(r0_2, r1_2, r2_2, ray_2 * make_float3 (depth_1)) + _S41;
        float2  b_2;
        float2  dx_1;
        float2  dy_1;
        bool _S47;
        if(!((point_2.z) > 0.00000999999974738f))
        {
            _S47 = true;
        }
        else
        {
            bool _S48 = planar_sample_0(neighbor_0, nw_0, nh_0, planar_project_0(point_2, ni_0), &b_2, &dx_1, &dy_1);
            _S47 = !_S48;
        }
        if(_S47)
        {
            return 0.0f;
        }
        float2  _S49 = make_float2 (a_2.y, b_2.y);
        samples_0[k_1] = _S49;
        float2  mean_3 = mean_2 + _S49;
        derivatives_0[k_1] = make_float2 (dx_1.y, dy_1.y);
        k_1 = k_1 + int(1);
        mean_2 = mean_3;
    }
    float2  mean_4 = mean_2 / make_float2 (25.0f);
    k_1 = int(0);
    float2  variance_0 = _S40;
    float covariance_0 = 0.0f;
    for(;;)
    {
        if(k_1 < int(25))
        {
        }
        else
        {
            break;
        }
        float2  _S50 = samples_0[k_1] - mean_4;
        samples_0[k_1] = _S50;
        float2  variance_1 = variance_0 + _S50 * _S50;
        float covariance_1 = covariance_0 + _S50.x * _S50.y;
        k_1 = k_1 + int(1);
        variance_0 = variance_1;
        covariance_0 = covariance_1;
    }
    if(!all_0(variance_0 > make_float2 (0.00024999998277053f)))
    {
        return 0.0f;
    }
    float _S51 = variance_0.y;
    float inv_1 = (F32_rsqrt((variance_0.x * _S51)));
    float ncc_0 = covariance_0 * inv_1;
    if(!((F32_abs((ncc_0))) < 1.0f))
    {
        return 0.0f;
    }
    k_1 = int(0);
    for(;;)
    {
        if(k_1 < int(25))
        {
        }
        else
        {
            break;
        }
        int2  _S52 = make_int2 (x_11, y_5) + make_int2 (k_1 % int(5) - int(2), k_1 / int(5) - int(2));
        float2  _S53 = make_float2 ((float)_S52.x, (float)_S52.y);
        float3  ray_3 = planar_ray(_S53 + make_float2 (0.5f), intr_1);
        float denominator_1 = - dot_0(normal_0, ray_3);
        float3  _S54 = ray_3 * make_float3 (distance_1 / denominator_1);
        *gradient_3 = *gradient_3 + make_float4 (_S54.x, _S54.y, _S54.z, 1.0f) * make_float4 (dot_0(planar_rotate(r0_2, r1_2, r2_2, ray_3), planar_project_vjp_0(planar_rotate(r0_2, r1_2, r2_2, _S54) + _S41, ni_0, derivatives_0[k_1] * make_float2 (ncc_0 * samples_0[k_1].y / _S51 - inv_1 * samples_0[k_1].x))) / denominator_1);
        k_1 = k_1 + int(1);
    }
    return 1.0f - ncc_0;
}

inline __device__ bool4  isfinite_0(float4  x_12)
{
    bool4  result_6;
    int i_5 = int(0);
    for(;;)
    {
        if(i_5 < int(4))
        {
        }
        else
        {
            break;
        }
        *_slang_vector_get_element_ptr(&result_6, i_5) = (F32_isfinite((_slang_vector_get_element(x_12, i_5))));
        i_5 = i_5 + int(1);
    }
    return result_6;
}

inline __device__ float3  planar_loss(float2  * reference_2, float2  * neighbor_1, int index_2, int width_3, int height_3, int nw_1, int nh_1, float4  intr_2, float4  ni_1, float4  r0_3, float4  r1_3, float4  r2_3, float4  plane_3, float3  weights_0, float tau_0, float4  * gradient_4)
{
    float4  _S55 = make_float4 (0.0f);
    *gradient_4 = _S55;
    float3  losses_0 = make_float3 (0.0f);
    float2  * _S56 = reference_2 + index_2;
    float2  a_3 = *_S56;
    float _S57 = (*_S56).x;
    if(_S57 <= 0.0f)
    {
        return losses_0;
    }
    int x_13 = index_2 % width_3;
    int y_6 = index_2 / width_3;
    float2  pixel_2 = make_float2 (float(x_13), float(y_6)) + make_float2 (0.5f);
    float3  ray_4 = planar_ray(pixel_2, intr_2);
    float _S58 = weights_0.x;
    if(_S58 > 0.0f)
    {
        float4  v_plane_local_0;
        float _S59 = planar_edge_0(a_3, plane_3, x_13, y_6, width_3, height_3, reference_2, intr_2, &v_plane_local_0);
        *&((&losses_0)->x) = _S59;
        *gradient_4 = *gradient_4 + make_float4 (_S58) * v_plane_local_0;
    }
    bool _S60;
    if(nw_1 > int(0))
    {
        if((weights_0.y) > 0.0f)
        {
            _S60 = true;
        }
        else
        {
            _S60 = (weights_0.z) > 0.0f;
        }
    }
    else
    {
        _S60 = false;
    }
    float v_depth_0;
    if(_S60)
    {
        float3  t_0 = make_float3 (r0_3.w, r1_3.w, r2_3.w);
        float3  direction_0 = planar_rotate(r0_3, r1_3, r2_3, ray_4);
        float3  point_3 = direction_0 * make_float3 (_S57) + t_0;
        float2  b_3;
        float2  dx_2;
        float2  dy_2;
        float _S61 = point_3.z;
        if(_S61 > 0.00000999999974738f)
        {
            bool _S62 = planar_sample_0(neighbor_1, nw_1, nh_1, planar_project_0(point_3, ni_1), &b_3, &dx_2, &dy_2);
            _S60 = _S62;
        }
        else
        {
            _S60 = false;
        }
        if(_S60)
        {
            float3  neighbor_ray_0 = point_3 / make_float3 (_S61);
            float3  back_0 = planar_inverse(r0_3, r1_3, r2_3, neighbor_ray_0 * make_float3 (b_3.x) - t_0);
            float2  error_0 = planar_project_0(back_0, intr_2) - pixel_2;
            float magnitude_0 = length_1(error_0);
            if((back_0.z) > 0.00000999999974738f)
            {
                _S60 = magnitude_0 < tau_0;
            }
            else
            {
                _S60 = false;
            }
            if(_S60)
            {
                float _S63 = weights_0.y;
                if(_S63 > 0.0f)
                {
                    _S60 = magnitude_0 > 0.00000999999974738f;
                }
                else
                {
                    _S60 = false;
                }
                if(_S60)
                {
                    *&((&losses_0)->y) = magnitude_0;
                    float3  v_hit_0 = planar_rotate(r0_3, r1_3, r2_3, planar_project_vjp_0(back_0, intr_2, error_0 * make_float2 (_S63 / magnitude_0)));
                    v_depth_0 = dot_0(direction_0, planar_project_vjp_0(point_3, ni_1, make_float2 (dot_0(v_hit_0, neighbor_ray_0)) * make_float2 (dx_2.x, dy_2.x) + make_float2 (b_3.x) * float2 {v_hit_0.x, v_hit_0.y} / float2 {ni_1.x, ni_1.y}));
                }
                else
                {
                    v_depth_0 = 0.0f;
                }
                float _S64 = weights_0.z;
                if(_S64 > 0.0f)
                {
                    float4  v_patch_0;
                    float _S65 = planar_ncc_0(reference_2, neighbor_1, index_2, width_3, height_3, nw_1, nh_1, intr_2, ni_1, float3 {plane_3.x, plane_3.y, plane_3.z}, plane_3.w, r0_3, r1_3, r2_3, &v_patch_0);
                    *&((&losses_0)->z) = _S65;
                    *gradient_4 = *gradient_4 + make_float4 (_S64) * v_patch_0;
                }
            }
            else
            {
                v_depth_0 = 0.0f;
            }
        }
        else
        {
            v_depth_0 = 0.0f;
        }
    }
    else
    {
        v_depth_0 = 0.0f;
    }
    float4  _S66 = *gradient_4 + make_float4 ((ray_4 * make_float3 (_S57)).x, (ray_4 * make_float3 (_S57)).y, (ray_4 * make_float3 (_S57)).z, 1.0f) * make_float4 (v_depth_0 / - dot_0(float3 {plane_3.x, plane_3.y, plane_3.z}, ray_4));
    *gradient_4 = _S66;
    if(!all_1(isfinite_0(_S66)))
    {
        *gradient_4 = _S55;
    }
    return losses_0 * weights_0;
}

