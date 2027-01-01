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

inline __device__ int planar_axis_0(Matrix<float, 3, 3>  shape_0, bool surfel_0)
{
    if(surfel_0)
    {
        return int(2);
    }
    float3  _S1 = shape_0.rows[int(0)];
    float x_1 = dot_0(_S1, _S1);
    float3  _S2 = shape_0.rows[int(1)];
    float y_1 = dot_0(_S2, _S2);
    float3  _S3 = shape_0.rows[int(2)];
    float z_0 = dot_0(_S3, _S3);
    bool _S4;
    if(x_1 >= y_1)
    {
        _S4 = x_1 >= z_0;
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
        if(y_1 >= z_0)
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

