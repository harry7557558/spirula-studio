#pragma once

#include "generated/slang.cuh"

inline __device__ bool all_0(bool2  x_0)
{
    bool result_0 = true;
    int i_0 = int(0);
    for(;;)
    {
        if(i_0 < int(2))
        {
        }
        else
        {
            break;
        }
        if(result_0)
        {
            result_0 = (bool((_slang_vector_get_element(x_0, i_0))));
        }
        else
        {
            result_0 = false;
        }
        i_0 = i_0 + int(1);
    }
    return result_0;
}

inline __device__ bool all_1(bool4  x_1)
{
    bool result_1 = true;
    int i_1 = int(0);
    for(;;)
    {
        if(i_1 < int(4))
        {
        }
        else
        {
            break;
        }
        if(result_1)
        {
            result_1 = (bool((_slang_vector_get_element(x_1, i_1))));
        }
        else
        {
            result_1 = false;
        }
        i_1 = i_1 + int(1);
    }
    return result_1;
}

inline __device__ float dot_0(float3  x_2, float3  y_0)
{
    int i_2 = int(0);
    float result_2 = 0.0f;
    for(;;)
    {
        if(i_2 < int(3))
        {
        }
        else
        {
            break;
        }
        float result_3 = result_2 + _slang_vector_get_element(x_2, i_2) * _slang_vector_get_element(y_0, i_2);
        i_2 = i_2 + int(1);
        result_2 = result_3;
    }
    return result_2;
}

inline __device__ float dot_1(float2  x_3, float2  y_1)
{
    int i_3 = int(0);
    float result_4 = 0.0f;
    for(;;)
    {
        if(i_3 < int(2))
        {
        }
        else
        {
            break;
        }
        float result_5 = result_4 + _slang_vector_get_element(x_3, i_3) * _slang_vector_get_element(y_1, i_3);
        i_3 = i_3 + int(1);
        result_4 = result_5;
    }
    return result_4;
}

inline __device__ float3  planar_rotate(float4  r0_0, float4  r1_0, float4  r2_0, float3  x_4)
{
    return make_float3 (dot_0(float3 {r0_0.x, r0_0.y, r0_0.z}, x_4), dot_0(float3 {r1_0.x, r1_0.y, r1_0.z}, x_4), dot_0(float3 {r2_0.x, r2_0.y, r2_0.z}, x_4));
}

inline __device__ float3  planar_inverse(float4  r0_1, float4  r1_1, float4  r2_1, float3  x_5)
{
    return float3 {r0_1.x, r0_1.y, r0_1.z} * make_float3 (x_5.x) + float3 {r1_1.x, r1_1.y, r1_1.z} * make_float3 (x_5.y) + float3 {r2_1.x, r2_1.y, r2_1.z} * make_float3 (x_5.z);
}

struct PlanarLens_0
{
    int model_0;
    float4  intrinsics_0;
    FixedArray<float, 1>  dist_0;
};

inline __device__ PlanarLens_0 PlanarLens_x24init_0(int model_1, float4  intrinsics_1, FixedArray<float, 1>  * dist_1)
{
    PlanarLens_0 _S1;
    (&_S1)->model_0 = model_1;
    (&_S1)->intrinsics_0 = intrinsics_1;
    (&_S1)->dist_0 = *dist_1;
    return _S1;
}

struct PlanarLens_1
{
    int model_0;
    float4  intrinsics_0;
    FixedArray<float, 4>  dist_0;
};

inline __device__ PlanarLens_1 PlanarLens_x24init_1(int model_2, float4  intrinsics_2, FixedArray<float, 4>  * dist_2)
{
    PlanarLens_1 _S2;
    (&_S2)->model_0 = model_2;
    (&_S2)->intrinsics_0 = intrinsics_2;
    (&_S2)->dist_0 = *dist_2;
    return _S2;
}

struct PlanarLens_2
{
    int model_0;
    float4  intrinsics_0;
    FixedArray<float, 8>  dist_0;
};

inline __device__ PlanarLens_2 PlanarLens_x24init_2(int model_3, float4  intrinsics_3, FixedArray<float, 8>  * dist_3)
{
    PlanarLens_2 _S3;
    (&_S3)->model_0 = model_3;
    (&_S3)->intrinsics_0 = intrinsics_3;
    (&_S3)->dist_0 = *dist_3;
    return _S3;
}

inline __device__ Matrix<float, 2, 2>  transpose_0(Matrix<float, 2, 2>  x_6)
{
    Matrix<float, 2, 2>  result_6;
    int r_0 = int(0);
    for(;;)
    {
        if(r_0 < int(2))
        {
        }
        else
        {
            break;
        }
        int c_0 = int(0);
        for(;;)
        {
            if(c_0 < int(2))
            {
            }
            else
            {
                break;
            }
            *_slang_vector_get_element_ptr(((&result_6)->rows + (r_0)), c_0) = _slang_vector_get_element(x_6.rows[c_0], r_0);
            c_0 = c_0 + int(1);
        }
        r_0 = r_0 + int(1);
    }
    return result_6;
}

inline __device__ float determinant_0(Matrix<float, 2, 2>  m_0)
{
    return m_0.rows[int(0)].x * m_0.rows[int(1)].y - m_0.rows[int(0)].y * m_0.rows[int(1)].x;
}

struct DiffPair_float_0
{
    float primal_0;
    float differential_0;
};

inline __device__ void _d_sqrt_0(DiffPair_float_0 * dpx_0, float dOut_0)
{
    float _S4 = 0.5f / (F32_sqrt(((F32_max((1.00000001168609742e-07f), ((*dpx_0).primal_0)))))) * dOut_0;
    dpx_0->primal_0 = (*dpx_0).primal_0;
    dpx_0->differential_0 = _S4;
    return;
}

inline __device__ float length_0(float2  x_7)
{
    return (F32_sqrt((dot_1(x_7, x_7))));
}

inline __device__ float length_1(float3  x_8)
{
    return (F32_sqrt((dot_0(x_8, x_8))));
}

inline __device__ bool undistort_point_0(float2  uv_0, FixedArray<float, 1>  * dist_coeffs_0, int maxiter_0, float2  * uv_undist_0)
{
    *uv_undist_0 = uv_0;
    return true;
}

inline __device__ float2  DistOpenCV_distort_0(float2  uv_1, FixedArray<float, 4>  * coeffs_0)
{
    float u_0 = uv_1.x;
    float v_0 = uv_1.y;
    float r2_2 = u_0 * u_0 + v_0 * v_0;
    return uv_1 * make_float2 (1.0f + r2_2 * ((*coeffs_0)[int(0)] + r2_2 * (*coeffs_0)[int(1)])) + make_float2 (2.0f * (*coeffs_0)[int(2)] * u_0 * v_0 + (*coeffs_0)[int(3)] * (r2_2 + 2.0f * u_0 * u_0), 2.0f * (*coeffs_0)[int(3)] * u_0 * v_0 + (*coeffs_0)[int(2)] * (r2_2 + 2.0f * v_0 * v_0));
}

struct DiffPair_vectorx3Cfloatx2C2x3E_0
{
    float2  primal_0;
    float2  differential_0;
};

inline __device__ DiffPair_vectorx3Cfloatx2C2x3E_0 s_fwd_DistOpenCV_distort_0(DiffPair_vectorx3Cfloatx2C2x3E_0 * dpuv_0, FixedArray<float, 4>  * coeffs_1)
{
    float u_1 = dpuv_0->primal_0.x;
    float s_diff_u_0 = dpuv_0->differential_0.x;
    float v_1 = dpuv_0->primal_0.y;
    float s_diff_v_0 = dpuv_0->differential_0.y;
    float _S5 = s_diff_u_0 * u_1;
    float _S6 = s_diff_v_0 * v_1;
    float r2_3 = u_1 * u_1 + v_1 * v_1;
    float s_diff_r2_0 = _S5 + _S5 + (_S6 + _S6);
    float _S7 = (*coeffs_1)[int(0)] + r2_3 * (*coeffs_1)[int(1)];
    float radial_0 = 1.0f + r2_3 * _S7;
    float _S8 = 2.0f * (*coeffs_1)[int(2)];
    float _S9 = _S8 * u_1;
    float _S10 = 2.0f * u_1;
    float _S11 = 2.0f * (*coeffs_1)[int(3)];
    float _S12 = _S11 * u_1;
    float _S13 = 2.0f * v_1;
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S14 = { dpuv_0->primal_0 * make_float2 (radial_0) + make_float2 (_S9 * v_1 + (*coeffs_1)[int(3)] * (r2_3 + _S10 * u_1), _S12 * v_1 + (*coeffs_1)[int(2)] * (r2_3 + _S13 * v_1)), dpuv_0->differential_0 * make_float2 (radial_0) + make_float2 (s_diff_r2_0 * _S7 + s_diff_r2_0 * (*coeffs_1)[int(1)] * r2_3) * dpuv_0->primal_0 + make_float2 (s_diff_u_0 * _S8 * v_1 + s_diff_v_0 * _S9 + (s_diff_r2_0 + (s_diff_u_0 * 2.0f * u_1 + s_diff_u_0 * _S10)) * (*coeffs_1)[int(3)], s_diff_u_0 * _S11 * v_1 + s_diff_v_0 * _S12 + (s_diff_r2_0 + (s_diff_v_0 * 2.0f * v_1 + s_diff_v_0 * _S13)) * (*coeffs_1)[int(2)]) };
    return _S14;
}

inline __device__ bool undistort_point_1(float2  uv_2, FixedArray<float, 4>  * dist_coeffs_1, int maxiter_1, float2  * uv_undist_1)
{
    int i_4 = int(0);
    float2  q_0 = uv_2;
    for(;;)
    {
        if(i_4 < maxiter_1)
        {
        }
        else
        {
            break;
        }
        float2  _S15 = DistOpenCV_distort_0(q_0, dist_coeffs_1);
        float2  r_1 = _S15 - uv_2;
        float2  _S16 = make_float2 (1.0f, 0.0f);
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S17;
        (&_S17)->primal_0 = q_0;
        (&_S17)->differential_0 = _S16;
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S18 = s_fwd_DistOpenCV_distort_0(&_S17, dist_coeffs_1);
        float2  _S19 = make_float2 (0.0f, 1.0f);
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S20;
        (&_S20)->primal_0 = q_0;
        (&_S20)->differential_0 = _S19;
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S21 = s_fwd_DistOpenCV_distort_0(&_S20, dist_coeffs_1);
        Matrix<float, 2, 2>  _S22 = transpose_0(makeMatrix<float, 2, 2> (_S18.differential_0, _S21.differential_0));
        float inv_det_0 = 1.0f / (_S22.rows[int(0)].x * _S22.rows[int(1)].y - _S22.rows[int(0)].y * _S22.rows[int(1)].x);
        float _S23 = r_1.x;
        float _S24 = r_1.y;
        float2  q_1 = q_0 - make_float2 ((_S23 * _S22.rows[int(1)].y - _S24 * _S22.rows[int(0)].y) * inv_det_0, (- _S23 * _S22.rows[int(1)].x + _S24 * _S22.rows[int(0)].x) * inv_det_0);
        i_4 = i_4 + int(1);
        q_0 = q_1;
    }
    *uv_undist_1 = q_0;
    float2  _S25 = make_float2 (1.0f, 0.0f);
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S26;
    (&_S26)->primal_0 = q_0;
    (&_S26)->differential_0 = _S25;
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S27 = s_fwd_DistOpenCV_distort_0(&_S26, dist_coeffs_1);
    float2  _S28 = make_float2 (0.0f, 1.0f);
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S29;
    (&_S29)->primal_0 = q_0;
    (&_S29)->differential_0 = _S28;
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S30 = s_fwd_DistOpenCV_distort_0(&_S29, dist_coeffs_1);
    Matrix<float, 2, 2>  _S31 = transpose_0(makeMatrix<float, 2, 2> (_S27.differential_0, _S30.differential_0));
    float _S32 = (F32_min((determinant_0(_S31)), ((F32_min((_S31.rows[int(0)].x), (_S31.rows[int(1)].y))))));
    bool _S33;
    if(_S32 > 0.25f)
    {
        _S33 = _S32 < 4.0f;
    }
    else
    {
        _S33 = false;
    }
    if(_S33)
    {
        float2  _S34 = DistOpenCV_distort_0(q_0, dist_coeffs_1);
        _S33 = (dot_1(q_0, _S34)) >= 0.0f;
    }
    else
    {
        _S33 = false;
    }
    if(_S33)
    {
        float2  _S35 = DistOpenCV_distort_0(*uv_undist_1, dist_coeffs_1);
        _S33 = (length_0(_S35 - uv_2)) < 0.00999999977648258f;
    }
    else
    {
        _S33 = false;
    }
    return _S33;
}

inline __device__ float2  DistThinPrism_distort_0(float2  uv_3, FixedArray<float, 8>  * coeffs_2)
{
    float u_2 = uv_3.x;
    float v_2 = uv_3.y;
    float r2_4 = u_2 * u_2 + v_2 * v_2;
    return uv_3 * make_float2 (1.0f + r2_4 * ((*coeffs_2)[int(0)] + r2_4 * ((*coeffs_2)[int(1)] + r2_4 * ((*coeffs_2)[int(2)] + r2_4 * (*coeffs_2)[int(3)])))) + make_float2 (2.0f * (*coeffs_2)[int(4)] * u_2 * v_2 + (*coeffs_2)[int(5)] * (r2_4 + 2.0f * u_2 * u_2) + (*coeffs_2)[int(6)] * r2_4, 2.0f * (*coeffs_2)[int(5)] * u_2 * v_2 + (*coeffs_2)[int(4)] * (r2_4 + 2.0f * v_2 * v_2) + (*coeffs_2)[int(7)] * r2_4);
}

inline __device__ DiffPair_vectorx3Cfloatx2C2x3E_0 s_fwd_DistThinPrism_distort_0(DiffPair_vectorx3Cfloatx2C2x3E_0 * dpuv_1, FixedArray<float, 8>  * coeffs_3)
{
    float u_3 = dpuv_1->primal_0.x;
    float s_diff_u_1 = dpuv_1->differential_0.x;
    float v_3 = dpuv_1->primal_0.y;
    float s_diff_v_1 = dpuv_1->differential_0.y;
    float _S36 = s_diff_u_1 * u_3;
    float _S37 = s_diff_v_1 * v_3;
    float r2_5 = u_3 * u_3 + v_3 * v_3;
    float s_diff_r2_1 = _S36 + _S36 + (_S37 + _S37);
    float _S38 = (*coeffs_3)[int(2)] + r2_5 * (*coeffs_3)[int(3)];
    float _S39 = (*coeffs_3)[int(1)] + r2_5 * _S38;
    float _S40 = (*coeffs_3)[int(0)] + r2_5 * _S39;
    float radial_1 = 1.0f + r2_5 * _S40;
    float _S41 = 2.0f * (*coeffs_3)[int(4)];
    float _S42 = _S41 * u_3;
    float _S43 = 2.0f * u_3;
    float _S44 = 2.0f * (*coeffs_3)[int(5)];
    float _S45 = _S44 * u_3;
    float _S46 = 2.0f * v_3;
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S47 = { dpuv_1->primal_0 * make_float2 (radial_1) + make_float2 (_S42 * v_3 + (*coeffs_3)[int(5)] * (r2_5 + _S43 * u_3) + (*coeffs_3)[int(6)] * r2_5, _S45 * v_3 + (*coeffs_3)[int(4)] * (r2_5 + _S46 * v_3) + (*coeffs_3)[int(7)] * r2_5), dpuv_1->differential_0 * make_float2 (radial_1) + make_float2 (s_diff_r2_1 * _S40 + (s_diff_r2_1 * _S39 + (s_diff_r2_1 * _S38 + s_diff_r2_1 * (*coeffs_3)[int(3)] * r2_5) * r2_5) * r2_5) * dpuv_1->primal_0 + make_float2 (s_diff_u_1 * _S41 * v_3 + s_diff_v_1 * _S42 + (s_diff_r2_1 + (s_diff_u_1 * 2.0f * u_3 + s_diff_u_1 * _S43)) * (*coeffs_3)[int(5)] + s_diff_r2_1 * (*coeffs_3)[int(6)], s_diff_u_1 * _S44 * v_3 + s_diff_v_1 * _S45 + (s_diff_r2_1 + (s_diff_v_1 * 2.0f * v_3 + s_diff_v_1 * _S46)) * (*coeffs_3)[int(4)] + s_diff_r2_1 * (*coeffs_3)[int(7)]) };
    return _S47;
}

inline __device__ bool undistort_point_2(float2  uv_4, FixedArray<float, 8>  * dist_coeffs_2, int maxiter_2, float2  * uv_undist_2)
{
    int i_5 = int(0);
    float2  q_2 = uv_4;
    for(;;)
    {
        if(i_5 < maxiter_2)
        {
        }
        else
        {
            break;
        }
        float2  _S48 = DistThinPrism_distort_0(q_2, dist_coeffs_2);
        float2  r_2 = _S48 - uv_4;
        float2  _S49 = make_float2 (1.0f, 0.0f);
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S50;
        (&_S50)->primal_0 = q_2;
        (&_S50)->differential_0 = _S49;
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S51 = s_fwd_DistThinPrism_distort_0(&_S50, dist_coeffs_2);
        float2  _S52 = make_float2 (0.0f, 1.0f);
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S53;
        (&_S53)->primal_0 = q_2;
        (&_S53)->differential_0 = _S52;
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S54 = s_fwd_DistThinPrism_distort_0(&_S53, dist_coeffs_2);
        Matrix<float, 2, 2>  _S55 = transpose_0(makeMatrix<float, 2, 2> (_S51.differential_0, _S54.differential_0));
        float inv_det_1 = 1.0f / (_S55.rows[int(0)].x * _S55.rows[int(1)].y - _S55.rows[int(0)].y * _S55.rows[int(1)].x);
        float _S56 = r_2.x;
        float _S57 = r_2.y;
        float2  q_3 = q_2 - make_float2 ((_S56 * _S55.rows[int(1)].y - _S57 * _S55.rows[int(0)].y) * inv_det_1, (- _S56 * _S55.rows[int(1)].x + _S57 * _S55.rows[int(0)].x) * inv_det_1);
        i_5 = i_5 + int(1);
        q_2 = q_3;
    }
    *uv_undist_2 = q_2;
    float2  _S58 = make_float2 (1.0f, 0.0f);
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S59;
    (&_S59)->primal_0 = q_2;
    (&_S59)->differential_0 = _S58;
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S60 = s_fwd_DistThinPrism_distort_0(&_S59, dist_coeffs_2);
    float2  _S61 = make_float2 (0.0f, 1.0f);
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S62;
    (&_S62)->primal_0 = q_2;
    (&_S62)->differential_0 = _S61;
    DiffPair_vectorx3Cfloatx2C2x3E_0 _S63 = s_fwd_DistThinPrism_distort_0(&_S62, dist_coeffs_2);
    Matrix<float, 2, 2>  _S64 = transpose_0(makeMatrix<float, 2, 2> (_S60.differential_0, _S63.differential_0));
    float _S65 = (F32_min((determinant_0(_S64)), ((F32_min((_S64.rows[int(0)].x), (_S64.rows[int(1)].y))))));
    bool _S66;
    if(_S65 > 0.25f)
    {
        _S66 = _S65 < 4.0f;
    }
    else
    {
        _S66 = false;
    }
    if(_S66)
    {
        float2  _S67 = DistThinPrism_distort_0(q_2, dist_coeffs_2);
        _S66 = (dot_1(q_2, _S67)) >= 0.0f;
    }
    else
    {
        _S66 = false;
    }
    if(_S66)
    {
        float2  _S68 = DistThinPrism_distort_0(*uv_undist_2, dist_coeffs_2);
        _S66 = (length_0(_S68 - uv_4)) < 0.00999999977648258f;
    }
    else
    {
        _S66 = false;
    }
    return _S66;
}

inline __device__ void _d_sin_0(DiffPair_float_0 * dpx_1, float dOut_1)
{
    float _S69 = (F32_cos(((*dpx_1).primal_0))) * dOut_1;
    dpx_1->primal_0 = (*dpx_1).primal_0;
    dpx_1->differential_0 = _S69;
    return;
}

inline __device__ bool planar_encode_0(float2  pixel_0, PlanarLens_0 * lens_0, float2  * code_0)
{
    bool _S70 = undistort_point_0((pixel_0 - float2 {lens_0->intrinsics_0.z, lens_0->intrinsics_0.w}) / float2 {lens_0->intrinsics_0.x, lens_0->intrinsics_0.y}, &lens_0->dist_0, int(8), code_0);
    if(!_S70)
    {
        return false;
    }
    int _S71 = lens_0->model_0;
    if((lens_0->model_0) == int(1))
    {
        float theta_0 = length_0(*code_0);
        float _S72;
        if(theta_0 < 0.00100000004749745f)
        {
            _S72 = 1.0f - theta_0 * theta_0 / 24.0f;
        }
        else
        {
            _S72 = 2.0f * (F32_sin((0.5f * theta_0))) / theta_0;
        }
        *code_0 = *code_0 * make_float2 (_S72);
        return theta_0 < 3.14159274101257324f;
    }
    bool _S73;
    if(_S71 == int(0))
    {
        _S73 = true;
    }
    else
    {
        _S73 = (dot_1(*code_0, *code_0)) < 4.0f;
    }
    return _S73;
}

inline __device__ bool planar_encode_1(float2  pixel_1, PlanarLens_1 * lens_1, float2  * code_1)
{
    bool _S74 = undistort_point_1((pixel_1 - float2 {lens_1->intrinsics_0.z, lens_1->intrinsics_0.w}) / float2 {lens_1->intrinsics_0.x, lens_1->intrinsics_0.y}, &lens_1->dist_0, int(8), code_1);
    if(!_S74)
    {
        return false;
    }
    int _S75 = lens_1->model_0;
    if((lens_1->model_0) == int(1))
    {
        float theta_1 = length_0(*code_1);
        float _S76;
        if(theta_1 < 0.00100000004749745f)
        {
            _S76 = 1.0f - theta_1 * theta_1 / 24.0f;
        }
        else
        {
            _S76 = 2.0f * (F32_sin((0.5f * theta_1))) / theta_1;
        }
        *code_1 = *code_1 * make_float2 (_S76);
        return theta_1 < 3.14159274101257324f;
    }
    bool _S77;
    if(_S75 == int(0))
    {
        _S77 = true;
    }
    else
    {
        _S77 = (dot_1(*code_1, *code_1)) < 4.0f;
    }
    return _S77;
}

inline __device__ bool planar_encode_2(float2  pixel_2, PlanarLens_2 * lens_2, float2  * code_2)
{
    bool _S78 = undistort_point_2((pixel_2 - float2 {lens_2->intrinsics_0.z, lens_2->intrinsics_0.w}) / float2 {lens_2->intrinsics_0.x, lens_2->intrinsics_0.y}, &lens_2->dist_0, int(8), code_2);
    if(!_S78)
    {
        return false;
    }
    int _S79 = lens_2->model_0;
    if((lens_2->model_0) == int(1))
    {
        float theta_2 = length_0(*code_2);
        float _S80;
        if(theta_2 < 0.00100000004749745f)
        {
            _S80 = 1.0f - theta_2 * theta_2 / 24.0f;
        }
        else
        {
            _S80 = 2.0f * (F32_sin((0.5f * theta_2))) / theta_2;
        }
        *code_2 = *code_2 * make_float2 (_S80);
        return theta_2 < 3.14159274101257324f;
    }
    bool _S81;
    if(_S79 == int(0))
    {
        _S81 = true;
    }
    else
    {
        _S81 = (dot_1(*code_2, *code_2)) < 4.0f;
    }
    return _S81;
}

inline __device__ float3  planar_decode_0(float2  code_3, int model_4)
{
    float3  _S82;
    if(model_4 == int(0))
    {
        _S82 = make_float3 (code_3.x, code_3.y, 1.0f);
    }
    else
    {
        float r_3 = length_0(code_3);
        _S82 = make_float3 ((code_3 * make_float2 ((F32_sqrt(((F32_max((0.0f), (1.0f - 0.25f * r_3 * r_3)))))))).x, (code_3 * make_float2 ((F32_sqrt(((F32_max((0.0f), (1.0f - 0.25f * r_3 * r_3)))))))).y, 1.0f - 0.5f * r_3 * r_3);
    }
    return _S82;
}

inline __device__ float planar_depth_0(float4  plane_0, float3  ray_0)
{
    float3  _S83 = float3 {plane_0.x, plane_0.y, plane_0.z};
    float denominator_0 = - dot_0(_S83, ray_0);
    bool _S84;
    if(!(denominator_0 > (0.00100000004749745f * length_1(_S83))))
    {
        _S84 = true;
    }
    else
    {
        _S84 = !(denominator_0 > 0.00000999999974738f);
    }
    if(_S84)
    {
        return 0.0f;
    }
    float depth_0 = plane_0.w / denominator_0;
    if(depth_0 > 0.00000999999974738f)
    {
        _S84 = depth_0 < 1.0e+08f;
    }
    else
    {
        _S84 = false;
    }
    float _S85;
    if(_S84)
    {
        _S85 = depth_0;
    }
    else
    {
        _S85 = 0.0f;
    }
    return _S85;
}

inline __device__ float2  planar_input_0(float4  plane_1, float2  pixel_3, PlanarLens_0 * lens_3, float4  r0_2, float4  r1_2, float4  r2_6, float alpha_0, float gray_0, bool valid_0, float2  * code_4)
{
    bool _S86 = planar_encode_0(pixel_3, lens_3, code_4);
    bool _S87 = !_S86;
    if(_S87)
    {
        *code_4 = make_float2 (0.0f);
    }
    bool _S88;
    if(_S87)
    {
        _S88 = true;
    }
    else
    {
        _S88 = !valid_0;
    }
    if(_S88)
    {
        _S88 = true;
    }
    else
    {
        _S88 = !(alpha_0 >= 0.5f);
    }
    if(_S88)
    {
        _S88 = true;
    }
    else
    {
        _S88 = !(F32_isfinite((gray_0)));
    }
    if(_S88)
    {
        return make_float2 (0.0f);
    }
    return make_float2 (planar_depth_0(plane_1, planar_inverse(r0_2, r1_2, r2_6, planar_decode_0(*code_4, lens_3->model_0))), gray_0);
}

inline __device__ float2  planar_input_1(float4  plane_2, float2  pixel_4, PlanarLens_1 * lens_4, float4  r0_3, float4  r1_3, float4  r2_7, float alpha_1, float gray_1, bool valid_1, float2  * code_5)
{
    bool _S89 = planar_encode_1(pixel_4, lens_4, code_5);
    bool _S90 = !_S89;
    if(_S90)
    {
        *code_5 = make_float2 (0.0f);
    }
    bool _S91;
    if(_S90)
    {
        _S91 = true;
    }
    else
    {
        _S91 = !valid_1;
    }
    if(_S91)
    {
        _S91 = true;
    }
    else
    {
        _S91 = !(alpha_1 >= 0.5f);
    }
    if(_S91)
    {
        _S91 = true;
    }
    else
    {
        _S91 = !(F32_isfinite((gray_1)));
    }
    if(_S91)
    {
        return make_float2 (0.0f);
    }
    return make_float2 (planar_depth_0(plane_2, planar_inverse(r0_3, r1_3, r2_7, planar_decode_0(*code_5, lens_4->model_0))), gray_1);
}

inline __device__ float2  planar_input_2(float4  plane_3, float2  pixel_5, PlanarLens_2 * lens_5, float4  r0_4, float4  r1_4, float4  r2_8, float alpha_2, float gray_2, bool valid_2, float2  * code_6)
{
    bool _S92 = planar_encode_2(pixel_5, lens_5, code_6);
    bool _S93 = !_S92;
    if(_S93)
    {
        *code_6 = make_float2 (0.0f);
    }
    bool _S94;
    if(_S93)
    {
        _S94 = true;
    }
    else
    {
        _S94 = !valid_2;
    }
    if(_S94)
    {
        _S94 = true;
    }
    else
    {
        _S94 = !(alpha_2 >= 0.5f);
    }
    if(_S94)
    {
        _S94 = true;
    }
    else
    {
        _S94 = !(F32_isfinite((gray_2)));
    }
    if(_S94)
    {
        return make_float2 (0.0f);
    }
    return make_float2 (planar_depth_0(plane_3, planar_inverse(r0_4, r1_4, r2_8, planar_decode_0(*code_6, lens_5->model_0))), gray_2);
}

inline __device__ float2  planar_input_none(float4  plane_4, float2  pixel_6, int model_5, float4  intrinsics_4, FixedArray<float, 1>  dist_4, float4  r0_5, float4  r1_5, float4  r2_9, float alpha_3, float gray_3, bool valid_3, float2  * code_7)
{
    FixedArray<float, 1>  _S95 = dist_4;
    PlanarLens_0 _S96 = PlanarLens_x24init_0(model_5, intrinsics_4, &_S95);
    PlanarLens_0 _S97 = _S96;
    float2  _S98 = planar_input_0(plane_4, pixel_6, &_S97, r0_5, r1_5, r2_9, alpha_3, gray_3, valid_3, code_7);
    return _S98;
}

inline __device__ void _d_atan2_0(DiffPair_float_0 * dpy_0, DiffPair_float_0 * dpx_2, float dOut_2)
{
    DiffPair_float_0 _S99 = *dpx_2;
    float _S100 = - (*dpy_0).primal_0 / ((*dpx_2).primal_0 * (*dpx_2).primal_0 + (*dpy_0).primal_0 * (*dpy_0).primal_0) * dOut_2;
    dpx_2->primal_0 = (*dpx_2).primal_0;
    dpx_2->differential_0 = _S100;
    float _S101 = _S99.primal_0 / (_S99.primal_0 * _S99.primal_0 + (*dpy_0).primal_0 * (*dpy_0).primal_0) * dOut_2;
    dpy_0->primal_0 = (*dpy_0).primal_0;
    dpy_0->differential_0 = _S101;
    return;
}

struct DiffPair_vectorx3Cfloatx2C3x3E_0
{
    float3  primal_0;
    float3  differential_0;
};

inline __device__ void s_bwd_prop_DistNone_distort_0(DiffPair_vectorx3Cfloatx2C2x3E_0 * dpuv_2, FixedArray<float, 1>  * coeffs_4, float2  _s_dOut_0)
{
    dpuv_2->primal_0 = (*dpuv_2).primal_0;
    dpuv_2->differential_0 = _s_dOut_0;
    return;
}

inline __device__ float s_primal_ctx_atan2_0(float _S102, float _S103)
{
    return (F32_atan2((_S102), (_S103)));
}

inline __device__ void s_bwd_prop_atan2_0(DiffPair_float_0 * _S104, DiffPair_float_0 * _S105, float _S106)
{
    _d_atan2_0(_S104, _S105, _S106);
    return;
}

inline __device__ void s_bwd_prop_sqrt_0(DiffPair_float_0 * _S107, float _S108)
{
    _d_sqrt_0(_S107, _S108);
    return;
}

inline __device__ void s_bwd_prop_length_impl_0(DiffPair_vectorx3Cfloatx2C2x3E_0 * dpx_3, float _s_dOut_1)
{
    float _S109 = (*dpx_3).primal_0.x;
    float _S110 = (*dpx_3).primal_0.y;
    DiffPair_float_0 _S111;
    (&_S111)->primal_0 = _S109 * _S109 + _S110 * _S110;
    (&_S111)->differential_0 = 0.0f;
    s_bwd_prop_sqrt_0(&_S111, _s_dOut_1);
    float _S112 = (*dpx_3).primal_0.y * _S111.differential_0;
    float _S113 = _S112 + _S112;
    float _S114 = (*dpx_3).primal_0.x * _S111.differential_0;
    float _S115 = _S114 + _S114;
    float2  _S116 = make_float2 (0.0f);
    *&((&_S116)->y) = _S113;
    *&((&_S116)->x) = _S115;
    dpx_3->primal_0 = (*dpx_3).primal_0;
    dpx_3->differential_0 = _S116;
    return;
}

inline __device__ void s_bwd_length_impl_0(DiffPair_vectorx3Cfloatx2C2x3E_0 * _S117, float _S118)
{
    s_bwd_prop_length_impl_0(_S117, _S118);
    return;
}

inline __device__ float s_primal_ctx_sin_0(float _S119)
{
    return (F32_sin((_S119)));
}

inline __device__ void s_bwd_prop_sin_0(DiffPair_float_0 * _S120, float _S121)
{
    _d_sin_0(_S120, _S121);
    return;
}

inline __device__ float3  planar_project_vjp_0(float3  point_0, PlanarLens_0 * lens_6, float2  gradient_0)
{
    int _S122 = lens_6->model_0;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_0;
    if((lens_6->model_0) == int(0))
    {
        float2  _S123 = float2 {point_0.x, point_0.y};
        float _S124 = point_0.z;
        float2  _S125 = make_float2 (_S124);
        float2  _S126 = make_float2 (_S124 * _S124);
        float2  _S127 = make_float2 (lens_6->intrinsics_0.x * gradient_0.x, lens_6->intrinsics_0.y * gradient_0.y);
        float2  _S128 = make_float2 (0.0f);
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S129;
        (&_S129)->primal_0 = _S123 / make_float2 (_S124);
        (&_S129)->differential_0 = _S128;
        s_bwd_prop_DistNone_distort_0(&_S129, &lens_6->dist_0, _S127);
        float2  _S130 = _S129.differential_0 / _S126;
        float2  _S131 = _S123 * - _S130;
        float2  _S132 = _S125 * _S130;
        float3  _S133 = make_float3 (_S132.x, _S132.y, _S131.x + _S131.y);
        (&dp_0)->primal_0 = point_0;
        (&dp_0)->differential_0 = _S133;
    }
    else
    {
        float k_0;
        float _S134;
        float _S135;
        float _S136;
        if(_S122 == int(1))
        {
            float4  _S137 = lens_6->intrinsics_0;
            float2  _S138 = float2 {point_0.x, point_0.y};
            float _S139 = length_0(_S138);
            float _S140 = point_0.z;
            float _S141 = s_primal_ctx_atan2_0(_S139, _S140);
            bool _S142 = _S141 < 0.00100000004749745f;
            if(_S142)
            {
                float _S143 = 1.0f - _S141 * _S141 / 3.0f;
                float _S144 = _S140 * _S140;
                k_0 = _S143 / _S140;
                _S134 = _S144;
                _S135 = _S143;
                _S136 = 0.0f;
            }
            else
            {
                float _S145 = _S139 * _S139;
                k_0 = _S141 / _S139;
                _S134 = 0.0f;
                _S135 = 0.0f;
                _S136 = _S145;
            }
            float2  _S146 = make_float2 (k_0);
            float2  _S147 = _S138 * make_float2 (k_0);
            float2  _S148 = make_float2 (_S137.x * gradient_0.x, _S137.y * gradient_0.y);
            float2  _S149 = make_float2 (0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S150;
            (&_S150)->primal_0 = _S147;
            (&_S150)->differential_0 = _S149;
            s_bwd_prop_DistNone_distort_0(&_S150, &lens_6->dist_0, _S148);
            float2  _S151 = _S138 * _S150.differential_0;
            float2  _S152 = _S146 * _S150.differential_0;
            float _S153 = _S151.x + _S151.y;
            if(_S142)
            {
                float _S154 = _S153 / _S134;
                float _S155 = _S135 * - _S154;
                float _S156 = _S141 * (0.3333333432674408f * - (_S140 * _S154));
                k_0 = _S156 + _S156;
                _S134 = _S155;
                _S135 = 0.0f;
            }
            else
            {
                float _S157 = _S153 / _S136;
                float _S158 = _S141 * - _S157;
                k_0 = _S139 * _S157;
                _S134 = 0.0f;
                _S135 = _S158;
            }
            DiffPair_float_0 _S159;
            (&_S159)->primal_0 = _S139;
            (&_S159)->differential_0 = 0.0f;
            DiffPair_float_0 _S160;
            (&_S160)->primal_0 = _S140;
            (&_S160)->differential_0 = 0.0f;
            s_bwd_prop_atan2_0(&_S159, &_S160, k_0);
            float _S161 = _S160.differential_0 + _S134;
            float _S162 = _S159.differential_0 + _S135;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S163;
            (&_S163)->primal_0 = _S138;
            (&_S163)->differential_0 = _S149;
            s_bwd_length_impl_0(&_S163, _S162);
            float2  _S164 = _S163.differential_0 + _S152;
            float3  _S165 = make_float3 (_S164.x, _S164.y, _S161);
            (&dp_0)->primal_0 = point_0;
            (&dp_0)->differential_0 = _S165;
        }
        else
        {
            float4  _S166 = lens_6->intrinsics_0;
            float2  _S167 = float2 {point_0.x, point_0.y};
            float _S168 = length_0(_S167);
            float _S169 = point_0.z;
            float _S170 = s_primal_ctx_atan2_0(_S168, _S169);
            bool _S171 = _S168 < 9.99999997475242708e-07f;
            float _S172;
            float _S173;
            if(_S171)
            {
                float _S174 = 1.0f - _S170 * _S170 / 24.0f;
                float _S175 = _S169 * _S169;
                k_0 = _S174 / _S169;
                _S134 = _S175;
                _S135 = _S174;
                _S136 = 0.0f;
                _S172 = 0.0f;
                _S173 = 0.0f;
            }
            else
            {
                float _S176 = 0.5f * _S170;
                float _S177 = 2.0f * s_primal_ctx_sin_0(_S176);
                float _S178 = _S168 * _S168;
                k_0 = _S177 / _S168;
                _S134 = 0.0f;
                _S135 = 0.0f;
                _S136 = _S178;
                _S172 = _S177;
                _S173 = _S176;
            }
            float2  _S179 = make_float2 (k_0);
            float2  _S180 = _S167 * make_float2 (k_0);
            float2  _S181 = make_float2 (_S166.x * gradient_0.x, _S166.y * gradient_0.y);
            float2  _S182 = make_float2 (0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S183;
            (&_S183)->primal_0 = _S180;
            (&_S183)->differential_0 = _S182;
            s_bwd_prop_DistNone_distort_0(&_S183, &lens_6->dist_0, _S181);
            float2  _S184 = _S167 * _S183.differential_0;
            float2  _S185 = _S179 * _S183.differential_0;
            float _S186 = _S184.x + _S184.y;
            if(_S171)
            {
                float _S187 = _S186 / _S134;
                float _S188 = _S135 * - _S187;
                float _S189 = _S170 * (0.0416666679084301f * - (_S169 * _S187));
                k_0 = _S189 + _S189;
                _S134 = _S188;
                _S135 = 0.0f;
            }
            else
            {
                float _S190 = _S186 / _S136;
                float _S191 = _S172 * - _S190;
                float _S192 = 2.0f * (_S168 * _S190);
                DiffPair_float_0 _S193;
                (&_S193)->primal_0 = _S173;
                (&_S193)->differential_0 = 0.0f;
                s_bwd_prop_sin_0(&_S193, _S192);
                k_0 = 0.5f * _S193.differential_0;
                _S134 = 0.0f;
                _S135 = _S191;
            }
            DiffPair_float_0 _S194;
            (&_S194)->primal_0 = _S168;
            (&_S194)->differential_0 = 0.0f;
            DiffPair_float_0 _S195;
            (&_S195)->primal_0 = _S169;
            (&_S195)->differential_0 = 0.0f;
            s_bwd_prop_atan2_0(&_S194, &_S195, k_0);
            float _S196 = _S195.differential_0 + _S134;
            float _S197 = _S194.differential_0 + _S135;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S198;
            (&_S198)->primal_0 = _S167;
            (&_S198)->differential_0 = _S182;
            s_bwd_length_impl_0(&_S198, _S197);
            float2  _S199 = _S198.differential_0 + _S185;
            float3  _S200 = make_float3 (_S199.x, _S199.y, _S196);
            (&dp_0)->primal_0 = point_0;
            (&dp_0)->differential_0 = _S200;
        }
    }
    return dp_0.differential_0;
}

inline __device__ void s_bwd_prop_DistOpenCV_distort_0(DiffPair_vectorx3Cfloatx2C2x3E_0 * dpuv_3, FixedArray<float, 4>  * coeffs_5, float2  _s_dOut_2)
{
    float u_4 = (*dpuv_3).primal_0.x;
    float v_4 = (*dpuv_3).primal_0.y;
    float r2_10 = u_4 * u_4 + v_4 * v_4;
    float _S201 = (*coeffs_5)[int(0)] + r2_10 * (*coeffs_5)[int(1)];
    float _S202 = 2.0f * (*coeffs_5)[int(2)];
    float _S203 = 2.0f * (*coeffs_5)[int(3)];
    float _S204 = (*coeffs_5)[int(2)] * _s_dOut_2.y;
    float _S205 = (*coeffs_5)[int(3)] * _s_dOut_2.x;
    float2  _S206 = (*dpuv_3).primal_0 * _s_dOut_2;
    float _S207 = _S206.x + _S206.y;
    float _S208 = _S204 + _S205 + _S201 * _S207 + (*coeffs_5)[int(1)] * (r2_10 * _S207);
    float _S209 = v_4 * _S208;
    float _S210 = u_4 * _S208;
    float2  _S211 = make_float2 (1.0f + r2_10 * _S201) * _s_dOut_2 + make_float2 (_S203 * (v_4 * _s_dOut_2.y) + 2.0f * u_4 * _S205 + 2.0f * (u_4 * _S205) + _S202 * (v_4 * _s_dOut_2.x) + _S210 + _S210, 2.0f * v_4 * _S204 + 2.0f * (v_4 * _S204) + _S203 * u_4 * _s_dOut_2.y + _S202 * u_4 * _s_dOut_2.x + _S209 + _S209);
    dpuv_3->primal_0 = (*dpuv_3).primal_0;
    dpuv_3->differential_0 = _S211;
    return;
}

inline __device__ float3  planar_project_vjp_1(float3  point_1, PlanarLens_1 * lens_7, float2  gradient_1)
{
    int _S212 = lens_7->model_0;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_1;
    if((lens_7->model_0) == int(0))
    {
        float2  _S213 = float2 {point_1.x, point_1.y};
        float _S214 = point_1.z;
        float2  _S215 = make_float2 (_S214);
        float2  _S216 = make_float2 (_S214 * _S214);
        float2  _S217 = make_float2 (lens_7->intrinsics_0.x * gradient_1.x, lens_7->intrinsics_0.y * gradient_1.y);
        float2  _S218 = make_float2 (0.0f);
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S219;
        (&_S219)->primal_0 = _S213 / make_float2 (_S214);
        (&_S219)->differential_0 = _S218;
        s_bwd_prop_DistOpenCV_distort_0(&_S219, &lens_7->dist_0, _S217);
        float2  _S220 = _S219.differential_0 / _S216;
        float2  _S221 = _S213 * - _S220;
        float2  _S222 = _S215 * _S220;
        float3  _S223 = make_float3 (_S222.x, _S222.y, _S221.x + _S221.y);
        (&dp_1)->primal_0 = point_1;
        (&dp_1)->differential_0 = _S223;
    }
    else
    {
        float k_1;
        float _S224;
        float _S225;
        float _S226;
        if(_S212 == int(1))
        {
            float4  _S227 = lens_7->intrinsics_0;
            float2  _S228 = float2 {point_1.x, point_1.y};
            float _S229 = length_0(_S228);
            float _S230 = point_1.z;
            float _S231 = s_primal_ctx_atan2_0(_S229, _S230);
            bool _S232 = _S231 < 0.00100000004749745f;
            if(_S232)
            {
                float _S233 = 1.0f - _S231 * _S231 / 3.0f;
                float _S234 = _S230 * _S230;
                k_1 = _S233 / _S230;
                _S224 = _S234;
                _S225 = _S233;
                _S226 = 0.0f;
            }
            else
            {
                float _S235 = _S229 * _S229;
                k_1 = _S231 / _S229;
                _S224 = 0.0f;
                _S225 = 0.0f;
                _S226 = _S235;
            }
            float2  _S236 = make_float2 (k_1);
            float2  _S237 = _S228 * make_float2 (k_1);
            float2  _S238 = make_float2 (_S227.x * gradient_1.x, _S227.y * gradient_1.y);
            float2  _S239 = make_float2 (0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S240;
            (&_S240)->primal_0 = _S237;
            (&_S240)->differential_0 = _S239;
            s_bwd_prop_DistOpenCV_distort_0(&_S240, &lens_7->dist_0, _S238);
            float2  _S241 = _S228 * _S240.differential_0;
            float2  _S242 = _S236 * _S240.differential_0;
            float _S243 = _S241.x + _S241.y;
            if(_S232)
            {
                float _S244 = _S243 / _S224;
                float _S245 = _S225 * - _S244;
                float _S246 = _S231 * (0.3333333432674408f * - (_S230 * _S244));
                k_1 = _S246 + _S246;
                _S224 = _S245;
                _S225 = 0.0f;
            }
            else
            {
                float _S247 = _S243 / _S226;
                float _S248 = _S231 * - _S247;
                k_1 = _S229 * _S247;
                _S224 = 0.0f;
                _S225 = _S248;
            }
            DiffPair_float_0 _S249;
            (&_S249)->primal_0 = _S229;
            (&_S249)->differential_0 = 0.0f;
            DiffPair_float_0 _S250;
            (&_S250)->primal_0 = _S230;
            (&_S250)->differential_0 = 0.0f;
            s_bwd_prop_atan2_0(&_S249, &_S250, k_1);
            float _S251 = _S250.differential_0 + _S224;
            float _S252 = _S249.differential_0 + _S225;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S253;
            (&_S253)->primal_0 = _S228;
            (&_S253)->differential_0 = _S239;
            s_bwd_length_impl_0(&_S253, _S252);
            float2  _S254 = _S253.differential_0 + _S242;
            float3  _S255 = make_float3 (_S254.x, _S254.y, _S251);
            (&dp_1)->primal_0 = point_1;
            (&dp_1)->differential_0 = _S255;
        }
        else
        {
            float4  _S256 = lens_7->intrinsics_0;
            float2  _S257 = float2 {point_1.x, point_1.y};
            float _S258 = length_0(_S257);
            float _S259 = point_1.z;
            float _S260 = s_primal_ctx_atan2_0(_S258, _S259);
            bool _S261 = _S258 < 9.99999997475242708e-07f;
            float _S262;
            float _S263;
            if(_S261)
            {
                float _S264 = 1.0f - _S260 * _S260 / 24.0f;
                float _S265 = _S259 * _S259;
                k_1 = _S264 / _S259;
                _S224 = _S265;
                _S225 = _S264;
                _S226 = 0.0f;
                _S262 = 0.0f;
                _S263 = 0.0f;
            }
            else
            {
                float _S266 = 0.5f * _S260;
                float _S267 = 2.0f * s_primal_ctx_sin_0(_S266);
                float _S268 = _S258 * _S258;
                k_1 = _S267 / _S258;
                _S224 = 0.0f;
                _S225 = 0.0f;
                _S226 = _S268;
                _S262 = _S267;
                _S263 = _S266;
            }
            float2  _S269 = make_float2 (k_1);
            float2  _S270 = _S257 * make_float2 (k_1);
            float2  _S271 = make_float2 (_S256.x * gradient_1.x, _S256.y * gradient_1.y);
            float2  _S272 = make_float2 (0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S273;
            (&_S273)->primal_0 = _S270;
            (&_S273)->differential_0 = _S272;
            s_bwd_prop_DistOpenCV_distort_0(&_S273, &lens_7->dist_0, _S271);
            float2  _S274 = _S257 * _S273.differential_0;
            float2  _S275 = _S269 * _S273.differential_0;
            float _S276 = _S274.x + _S274.y;
            if(_S261)
            {
                float _S277 = _S276 / _S224;
                float _S278 = _S225 * - _S277;
                float _S279 = _S260 * (0.0416666679084301f * - (_S259 * _S277));
                k_1 = _S279 + _S279;
                _S224 = _S278;
                _S225 = 0.0f;
            }
            else
            {
                float _S280 = _S276 / _S226;
                float _S281 = _S262 * - _S280;
                float _S282 = 2.0f * (_S258 * _S280);
                DiffPair_float_0 _S283;
                (&_S283)->primal_0 = _S263;
                (&_S283)->differential_0 = 0.0f;
                s_bwd_prop_sin_0(&_S283, _S282);
                k_1 = 0.5f * _S283.differential_0;
                _S224 = 0.0f;
                _S225 = _S281;
            }
            DiffPair_float_0 _S284;
            (&_S284)->primal_0 = _S258;
            (&_S284)->differential_0 = 0.0f;
            DiffPair_float_0 _S285;
            (&_S285)->primal_0 = _S259;
            (&_S285)->differential_0 = 0.0f;
            s_bwd_prop_atan2_0(&_S284, &_S285, k_1);
            float _S286 = _S285.differential_0 + _S224;
            float _S287 = _S284.differential_0 + _S225;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S288;
            (&_S288)->primal_0 = _S257;
            (&_S288)->differential_0 = _S272;
            s_bwd_length_impl_0(&_S288, _S287);
            float2  _S289 = _S288.differential_0 + _S275;
            float3  _S290 = make_float3 (_S289.x, _S289.y, _S286);
            (&dp_1)->primal_0 = point_1;
            (&dp_1)->differential_0 = _S290;
        }
    }
    return dp_1.differential_0;
}

inline __device__ void s_bwd_prop_DistThinPrism_distort_0(DiffPair_vectorx3Cfloatx2C2x3E_0 * dpuv_4, FixedArray<float, 8>  * coeffs_6, float2  _s_dOut_3)
{
    float u_5 = (*dpuv_4).primal_0.x;
    float v_5 = (*dpuv_4).primal_0.y;
    float r2_11 = u_5 * u_5 + v_5 * v_5;
    float _S291 = (*coeffs_6)[int(2)] + r2_11 * (*coeffs_6)[int(3)];
    float _S292 = (*coeffs_6)[int(1)] + r2_11 * _S291;
    float _S293 = (*coeffs_6)[int(0)] + r2_11 * _S292;
    float _S294 = 2.0f * (*coeffs_6)[int(4)];
    float _S295 = 2.0f * (*coeffs_6)[int(5)];
    float _S296 = (*coeffs_6)[int(4)] * _s_dOut_3.y;
    float _S297 = (*coeffs_6)[int(5)] * _s_dOut_3.x;
    float2  _S298 = (*dpuv_4).primal_0 * _s_dOut_3;
    float _S299 = _S298.x + _S298.y;
    float _S300 = r2_11 * _S299;
    float _S301 = r2_11 * _S300;
    float _S302 = (*coeffs_6)[int(7)] * _s_dOut_3.y + _S296 + (*coeffs_6)[int(6)] * _s_dOut_3.x + _S297 + _S293 * _S299 + _S292 * _S300 + _S291 * _S301 + (*coeffs_6)[int(3)] * (r2_11 * _S301);
    float _S303 = v_5 * _S302;
    float _S304 = u_5 * _S302;
    float2  _S305 = make_float2 (1.0f + r2_11 * _S293) * _s_dOut_3 + make_float2 (_S295 * (v_5 * _s_dOut_3.y) + 2.0f * u_5 * _S297 + 2.0f * (u_5 * _S297) + _S294 * (v_5 * _s_dOut_3.x) + _S304 + _S304, 2.0f * v_5 * _S296 + 2.0f * (v_5 * _S296) + _S295 * u_5 * _s_dOut_3.y + _S294 * u_5 * _s_dOut_3.x + _S303 + _S303);
    dpuv_4->primal_0 = (*dpuv_4).primal_0;
    dpuv_4->differential_0 = _S305;
    return;
}

inline __device__ float3  planar_project_vjp_2(float3  point_2, PlanarLens_2 * lens_8, float2  gradient_2)
{
    int _S306 = lens_8->model_0;
    DiffPair_vectorx3Cfloatx2C3x3E_0 dp_2;
    if((lens_8->model_0) == int(0))
    {
        float2  _S307 = float2 {point_2.x, point_2.y};
        float _S308 = point_2.z;
        float2  _S309 = make_float2 (_S308);
        float2  _S310 = make_float2 (_S308 * _S308);
        float2  _S311 = make_float2 (lens_8->intrinsics_0.x * gradient_2.x, lens_8->intrinsics_0.y * gradient_2.y);
        float2  _S312 = make_float2 (0.0f);
        DiffPair_vectorx3Cfloatx2C2x3E_0 _S313;
        (&_S313)->primal_0 = _S307 / make_float2 (_S308);
        (&_S313)->differential_0 = _S312;
        s_bwd_prop_DistThinPrism_distort_0(&_S313, &lens_8->dist_0, _S311);
        float2  _S314 = _S313.differential_0 / _S310;
        float2  _S315 = _S307 * - _S314;
        float2  _S316 = _S309 * _S314;
        float3  _S317 = make_float3 (_S316.x, _S316.y, _S315.x + _S315.y);
        (&dp_2)->primal_0 = point_2;
        (&dp_2)->differential_0 = _S317;
    }
    else
    {
        float k_2;
        float _S318;
        float _S319;
        float _S320;
        if(_S306 == int(1))
        {
            float4  _S321 = lens_8->intrinsics_0;
            float2  _S322 = float2 {point_2.x, point_2.y};
            float _S323 = length_0(_S322);
            float _S324 = point_2.z;
            float _S325 = s_primal_ctx_atan2_0(_S323, _S324);
            bool _S326 = _S325 < 0.00100000004749745f;
            if(_S326)
            {
                float _S327 = 1.0f - _S325 * _S325 / 3.0f;
                float _S328 = _S324 * _S324;
                k_2 = _S327 / _S324;
                _S318 = _S328;
                _S319 = _S327;
                _S320 = 0.0f;
            }
            else
            {
                float _S329 = _S323 * _S323;
                k_2 = _S325 / _S323;
                _S318 = 0.0f;
                _S319 = 0.0f;
                _S320 = _S329;
            }
            float2  _S330 = make_float2 (k_2);
            float2  _S331 = _S322 * make_float2 (k_2);
            float2  _S332 = make_float2 (_S321.x * gradient_2.x, _S321.y * gradient_2.y);
            float2  _S333 = make_float2 (0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S334;
            (&_S334)->primal_0 = _S331;
            (&_S334)->differential_0 = _S333;
            s_bwd_prop_DistThinPrism_distort_0(&_S334, &lens_8->dist_0, _S332);
            float2  _S335 = _S322 * _S334.differential_0;
            float2  _S336 = _S330 * _S334.differential_0;
            float _S337 = _S335.x + _S335.y;
            if(_S326)
            {
                float _S338 = _S337 / _S318;
                float _S339 = _S319 * - _S338;
                float _S340 = _S325 * (0.3333333432674408f * - (_S324 * _S338));
                k_2 = _S340 + _S340;
                _S318 = _S339;
                _S319 = 0.0f;
            }
            else
            {
                float _S341 = _S337 / _S320;
                float _S342 = _S325 * - _S341;
                k_2 = _S323 * _S341;
                _S318 = 0.0f;
                _S319 = _S342;
            }
            DiffPair_float_0 _S343;
            (&_S343)->primal_0 = _S323;
            (&_S343)->differential_0 = 0.0f;
            DiffPair_float_0 _S344;
            (&_S344)->primal_0 = _S324;
            (&_S344)->differential_0 = 0.0f;
            s_bwd_prop_atan2_0(&_S343, &_S344, k_2);
            float _S345 = _S344.differential_0 + _S318;
            float _S346 = _S343.differential_0 + _S319;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S347;
            (&_S347)->primal_0 = _S322;
            (&_S347)->differential_0 = _S333;
            s_bwd_length_impl_0(&_S347, _S346);
            float2  _S348 = _S347.differential_0 + _S336;
            float3  _S349 = make_float3 (_S348.x, _S348.y, _S345);
            (&dp_2)->primal_0 = point_2;
            (&dp_2)->differential_0 = _S349;
        }
        else
        {
            float4  _S350 = lens_8->intrinsics_0;
            float2  _S351 = float2 {point_2.x, point_2.y};
            float _S352 = length_0(_S351);
            float _S353 = point_2.z;
            float _S354 = s_primal_ctx_atan2_0(_S352, _S353);
            bool _S355 = _S352 < 9.99999997475242708e-07f;
            float _S356;
            float _S357;
            if(_S355)
            {
                float _S358 = 1.0f - _S354 * _S354 / 24.0f;
                float _S359 = _S353 * _S353;
                k_2 = _S358 / _S353;
                _S318 = _S359;
                _S319 = _S358;
                _S320 = 0.0f;
                _S356 = 0.0f;
                _S357 = 0.0f;
            }
            else
            {
                float _S360 = 0.5f * _S354;
                float _S361 = 2.0f * s_primal_ctx_sin_0(_S360);
                float _S362 = _S352 * _S352;
                k_2 = _S361 / _S352;
                _S318 = 0.0f;
                _S319 = 0.0f;
                _S320 = _S362;
                _S356 = _S361;
                _S357 = _S360;
            }
            float2  _S363 = make_float2 (k_2);
            float2  _S364 = _S351 * make_float2 (k_2);
            float2  _S365 = make_float2 (_S350.x * gradient_2.x, _S350.y * gradient_2.y);
            float2  _S366 = make_float2 (0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S367;
            (&_S367)->primal_0 = _S364;
            (&_S367)->differential_0 = _S366;
            s_bwd_prop_DistThinPrism_distort_0(&_S367, &lens_8->dist_0, _S365);
            float2  _S368 = _S351 * _S367.differential_0;
            float2  _S369 = _S363 * _S367.differential_0;
            float _S370 = _S368.x + _S368.y;
            if(_S355)
            {
                float _S371 = _S370 / _S318;
                float _S372 = _S319 * - _S371;
                float _S373 = _S354 * (0.0416666679084301f * - (_S353 * _S371));
                k_2 = _S373 + _S373;
                _S318 = _S372;
                _S319 = 0.0f;
            }
            else
            {
                float _S374 = _S370 / _S320;
                float _S375 = _S356 * - _S374;
                float _S376 = 2.0f * (_S352 * _S374);
                DiffPair_float_0 _S377;
                (&_S377)->primal_0 = _S357;
                (&_S377)->differential_0 = 0.0f;
                s_bwd_prop_sin_0(&_S377, _S376);
                k_2 = 0.5f * _S377.differential_0;
                _S318 = 0.0f;
                _S319 = _S375;
            }
            DiffPair_float_0 _S378;
            (&_S378)->primal_0 = _S352;
            (&_S378)->differential_0 = 0.0f;
            DiffPair_float_0 _S379;
            (&_S379)->primal_0 = _S353;
            (&_S379)->differential_0 = 0.0f;
            s_bwd_prop_atan2_0(&_S378, &_S379, k_2);
            float _S380 = _S379.differential_0 + _S318;
            float _S381 = _S378.differential_0 + _S319;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S382;
            (&_S382)->primal_0 = _S351;
            (&_S382)->differential_0 = _S366;
            s_bwd_length_impl_0(&_S382, _S381);
            float2  _S383 = _S382.differential_0 + _S369;
            float3  _S384 = make_float3 (_S383.x, _S383.y, _S380);
            (&dp_2)->primal_0 = point_2;
            (&dp_2)->differential_0 = _S384;
        }
    }
    return dp_2.differential_0;
}

inline __device__ float2  DistNone_distort_0(float2  uv_5, FixedArray<float, 1>  * coeffs_7)
{
    return uv_5;
}

inline __device__ bool planar_project_0(float3  point_3, PlanarLens_0 * lens_9, float2  * pixel_7)
{
    *pixel_7 = make_float2 (0.0f);
    int _S385 = lens_9->model_0;
    if((lens_9->model_0) == int(0))
    {
        float _S386 = point_3.z;
        bool _S387;
        if(_S386 > 0.00000999999974738f)
        {
            float4  _S388 = lens_9->intrinsics_0;
            for(;;)
            {
                float2  _S389 = float2 {point_3.x, point_3.y};
                float2  uv0_0 = _S389 / make_float2 (_S386);
                bool _S390 = _S386 < 0.0f;
                if(_S390)
                {
                    *pixel_7 = uv0_0;
                    _S387 = false;
                    break;
                }
                float2  _S391 = DistNone_distort_0(_S389 / make_float2 (_S386), &lens_9->dist_0);
                *pixel_7 = make_float2 (_S388.x * _S391.x + _S388.z, _S388.y * _S391.y + _S388.w);
                _S387 = true;
                break;
            }
        }
        else
        {
            _S387 = false;
        }
        return _S387;
    }
    if(!((dot_0(point_3, point_3)) > 1.00000001335143196e-10f))
    {
        return false;
    }
    float k_3;
    if(_S385 == int(1))
    {
        float4  _S392 = lens_9->intrinsics_0;
        float2  _S393 = float2 {point_3.x, point_3.y};
        float r_4 = length_0(_S393);
        float _S394 = point_3.z;
        float theta_3 = (F32_atan2((r_4), (_S394)));
        if(theta_3 < 0.00100000004749745f)
        {
            k_3 = (1.0f - theta_3 * theta_3 / 3.0f) / _S394;
        }
        else
        {
            k_3 = theta_3 / r_4;
        }
        float2  _S395 = _S393 * make_float2 (k_3);
        float2  _S396 = DistNone_distort_0(_S395, &lens_9->dist_0);
        *pixel_7 = make_float2 (_S392.x * _S396.x + _S392.z, _S392.y * _S396.y + _S392.w);
    }
    else
    {
        float4  _S397 = lens_9->intrinsics_0;
        float2  _S398 = float2 {point_3.x, point_3.y};
        float r_5 = length_0(_S398);
        float _S399 = point_3.z;
        float theta_4 = (F32_atan2((r_5), (_S399)));
        if(r_5 < 9.99999997475242708e-07f)
        {
            k_3 = (1.0f - theta_4 * theta_4 / 24.0f) / _S399;
        }
        else
        {
            k_3 = 2.0f * (F32_sin((0.5f * theta_4))) / r_5;
        }
        float2  _S400 = _S398 * make_float2 (k_3);
        float2  _S401 = DistNone_distort_0(_S400, &lens_9->dist_0);
        *pixel_7 = make_float2 (_S397.x * _S401.x + _S397.z, _S397.y * _S401.y + _S397.w);
    }
    return true;
}

inline __device__ bool planar_project_1(float3  point_4, PlanarLens_1 * lens_10, float2  * pixel_8)
{
    *pixel_8 = make_float2 (0.0f);
    int _S402 = lens_10->model_0;
    bool _S403;
    if((lens_10->model_0) == int(0))
    {
        float _S404 = point_4.z;
        if(_S404 > 0.00000999999974738f)
        {
            float4  _S405 = lens_10->intrinsics_0;
            for(;;)
            {
                float2  _S406 = float2 {point_4.x, point_4.y};
                float2  uv0_1 = _S406 / make_float2 (_S404);
                if(_S404 < 0.0f)
                {
                    _S403 = true;
                }
                else
                {
                    float2  _S407 = make_float2 (1.0f, 0.0f);
                    DiffPair_vectorx3Cfloatx2C2x3E_0 _S408;
                    (&_S408)->primal_0 = uv0_1;
                    (&_S408)->differential_0 = _S407;
                    DiffPair_vectorx3Cfloatx2C2x3E_0 _S409 = s_fwd_DistOpenCV_distort_0(&_S408, &lens_10->dist_0);
                    float2  _S410 = make_float2 (0.0f, 1.0f);
                    DiffPair_vectorx3Cfloatx2C2x3E_0 _S411;
                    (&_S411)->primal_0 = uv0_1;
                    (&_S411)->differential_0 = _S410;
                    DiffPair_vectorx3Cfloatx2C2x3E_0 _S412 = s_fwd_DistOpenCV_distort_0(&_S411, &lens_10->dist_0);
                    Matrix<float, 2, 2>  _S413 = transpose_0(makeMatrix<float, 2, 2> (_S409.differential_0, _S412.differential_0));
                    float _S414 = (F32_min((determinant_0(_S413)), ((F32_min((_S413.rows[int(0)].x), (_S413.rows[int(1)].y))))));
                    if(_S414 > 0.25f)
                    {
                        _S403 = _S414 < 4.0f;
                    }
                    else
                    {
                        _S403 = false;
                    }
                    if(_S403)
                    {
                        float2  _S415 = DistOpenCV_distort_0(uv0_1, &lens_10->dist_0);
                        _S403 = (dot_1(uv0_1, _S415)) >= 0.0f;
                    }
                    else
                    {
                        _S403 = false;
                    }
                    _S403 = !_S403;
                }
                if(_S403)
                {
                    *pixel_8 = uv0_1;
                    _S403 = false;
                    break;
                }
                float2  _S416 = DistOpenCV_distort_0(_S406 / make_float2 (_S404), &lens_10->dist_0);
                *pixel_8 = make_float2 (_S405.x * _S416.x + _S405.z, _S405.y * _S416.y + _S405.w);
                _S403 = true;
                break;
            }
        }
        else
        {
            _S403 = false;
        }
        return _S403;
    }
    if(!((dot_0(point_4, point_4)) > 1.00000001335143196e-10f))
    {
        return false;
    }
    float k_4;
    if(_S402 == int(1))
    {
        float4  _S417 = lens_10->intrinsics_0;
        for(;;)
        {
            float2  _S418 = float2 {point_4.x, point_4.y};
            float r_6 = length_0(_S418);
            float _S419 = point_4.z;
            float theta_5 = (F32_atan2((r_6), (_S419)));
            bool _S420 = theta_5 < 0.00100000004749745f;
            if(_S420)
            {
                k_4 = (1.0f - theta_5 * theta_5 / 3.0f) / _S419;
            }
            else
            {
                k_4 = theta_5 / r_6;
            }
            float2  _S421 = _S418 * make_float2 (k_4);
            float2  _S422 = make_float2 (1.0f, 0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S423;
            (&_S423)->primal_0 = _S421;
            (&_S423)->differential_0 = _S422;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S424 = s_fwd_DistOpenCV_distort_0(&_S423, &lens_10->dist_0);
            float2  _S425 = make_float2 (0.0f, 1.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S426;
            (&_S426)->primal_0 = _S421;
            (&_S426)->differential_0 = _S425;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S427 = s_fwd_DistOpenCV_distort_0(&_S426, &lens_10->dist_0);
            Matrix<float, 2, 2>  _S428 = transpose_0(makeMatrix<float, 2, 2> (_S424.differential_0, _S427.differential_0));
            float _S429 = (F32_min((determinant_0(_S428)), ((F32_min((_S428.rows[int(0)].x), (_S428.rows[int(1)].y))))));
            if(_S429 > 0.25f)
            {
                _S403 = _S429 < 4.0f;
            }
            else
            {
                _S403 = false;
            }
            if(_S403)
            {
                float2  _S430 = DistOpenCV_distort_0(_S421, &lens_10->dist_0);
                _S403 = (dot_1(_S421, _S430)) >= 0.0f;
            }
            else
            {
                _S403 = false;
            }
            if(!_S403)
            {
                *pixel_8 = _S421;
                _S403 = false;
                break;
            }
            if(_S420)
            {
                k_4 = (1.0f - theta_5 * theta_5 / 3.0f) / _S419;
            }
            else
            {
                k_4 = theta_5 / r_6;
            }
            float2  _S431 = _S418 * make_float2 (k_4);
            float2  _S432 = DistOpenCV_distort_0(_S431, &lens_10->dist_0);
            *pixel_8 = make_float2 (_S417.x * _S432.x + _S417.z, _S417.y * _S432.y + _S417.w);
            _S403 = true;
            break;
        }
    }
    else
    {
        float4  _S433 = lens_10->intrinsics_0;
        for(;;)
        {
            float2  _S434 = float2 {point_4.x, point_4.y};
            float r_7 = length_0(_S434);
            float _S435 = point_4.z;
            float theta_6 = (F32_atan2((r_7), (_S435)));
            bool _S436 = r_7 < 9.99999997475242708e-07f;
            if(_S436)
            {
                k_4 = (1.0f - theta_6 * theta_6 / 24.0f) / _S435;
            }
            else
            {
                k_4 = 2.0f * (F32_sin((0.5f * theta_6))) / r_7;
            }
            float2  _S437 = _S434 * make_float2 (k_4);
            float2  _S438 = make_float2 (1.0f, 0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S439;
            (&_S439)->primal_0 = _S437;
            (&_S439)->differential_0 = _S438;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S440 = s_fwd_DistOpenCV_distort_0(&_S439, &lens_10->dist_0);
            float2  _S441 = make_float2 (0.0f, 1.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S442;
            (&_S442)->primal_0 = _S437;
            (&_S442)->differential_0 = _S441;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S443 = s_fwd_DistOpenCV_distort_0(&_S442, &lens_10->dist_0);
            Matrix<float, 2, 2>  _S444 = transpose_0(makeMatrix<float, 2, 2> (_S440.differential_0, _S443.differential_0));
            float _S445 = (F32_min((determinant_0(_S444)), ((F32_min((_S444.rows[int(0)].x), (_S444.rows[int(1)].y))))));
            if(_S445 > 0.25f)
            {
                _S403 = _S445 < 4.0f;
            }
            else
            {
                _S403 = false;
            }
            if(_S403)
            {
                float2  _S446 = DistOpenCV_distort_0(_S437, &lens_10->dist_0);
                _S403 = (dot_1(_S437, _S446)) >= 0.0f;
            }
            else
            {
                _S403 = false;
            }
            if(!_S403)
            {
                *pixel_8 = _S437;
                _S403 = false;
                break;
            }
            if(_S436)
            {
                k_4 = (1.0f - theta_6 * theta_6 / 24.0f) / _S435;
            }
            else
            {
                k_4 = 2.0f * (F32_sin((0.5f * theta_6))) / r_7;
            }
            float2  _S447 = _S434 * make_float2 (k_4);
            float2  _S448 = DistOpenCV_distort_0(_S447, &lens_10->dist_0);
            *pixel_8 = make_float2 (_S433.x * _S448.x + _S433.z, _S433.y * _S448.y + _S433.w);
            _S403 = true;
            break;
        }
    }
    return _S403;
}

inline __device__ bool planar_project_2(float3  point_5, PlanarLens_2 * lens_11, float2  * pixel_9)
{
    *pixel_9 = make_float2 (0.0f);
    int _S449 = lens_11->model_0;
    bool _S450;
    if((lens_11->model_0) == int(0))
    {
        float _S451 = point_5.z;
        if(_S451 > 0.00000999999974738f)
        {
            float4  _S452 = lens_11->intrinsics_0;
            for(;;)
            {
                float2  _S453 = float2 {point_5.x, point_5.y};
                float2  uv0_2 = _S453 / make_float2 (_S451);
                if(_S451 < 0.0f)
                {
                    _S450 = true;
                }
                else
                {
                    float2  _S454 = make_float2 (1.0f, 0.0f);
                    DiffPair_vectorx3Cfloatx2C2x3E_0 _S455;
                    (&_S455)->primal_0 = uv0_2;
                    (&_S455)->differential_0 = _S454;
                    DiffPair_vectorx3Cfloatx2C2x3E_0 _S456 = s_fwd_DistThinPrism_distort_0(&_S455, &lens_11->dist_0);
                    float2  _S457 = make_float2 (0.0f, 1.0f);
                    DiffPair_vectorx3Cfloatx2C2x3E_0 _S458;
                    (&_S458)->primal_0 = uv0_2;
                    (&_S458)->differential_0 = _S457;
                    DiffPair_vectorx3Cfloatx2C2x3E_0 _S459 = s_fwd_DistThinPrism_distort_0(&_S458, &lens_11->dist_0);
                    Matrix<float, 2, 2>  _S460 = transpose_0(makeMatrix<float, 2, 2> (_S456.differential_0, _S459.differential_0));
                    float _S461 = (F32_min((determinant_0(_S460)), ((F32_min((_S460.rows[int(0)].x), (_S460.rows[int(1)].y))))));
                    if(_S461 > 0.25f)
                    {
                        _S450 = _S461 < 4.0f;
                    }
                    else
                    {
                        _S450 = false;
                    }
                    if(_S450)
                    {
                        float2  _S462 = DistThinPrism_distort_0(uv0_2, &lens_11->dist_0);
                        _S450 = (dot_1(uv0_2, _S462)) >= 0.0f;
                    }
                    else
                    {
                        _S450 = false;
                    }
                    _S450 = !_S450;
                }
                if(_S450)
                {
                    *pixel_9 = uv0_2;
                    _S450 = false;
                    break;
                }
                float2  _S463 = DistThinPrism_distort_0(_S453 / make_float2 (_S451), &lens_11->dist_0);
                *pixel_9 = make_float2 (_S452.x * _S463.x + _S452.z, _S452.y * _S463.y + _S452.w);
                _S450 = true;
                break;
            }
        }
        else
        {
            _S450 = false;
        }
        return _S450;
    }
    if(!((dot_0(point_5, point_5)) > 1.00000001335143196e-10f))
    {
        return false;
    }
    float k_5;
    if(_S449 == int(1))
    {
        float4  _S464 = lens_11->intrinsics_0;
        for(;;)
        {
            float2  _S465 = float2 {point_5.x, point_5.y};
            float r_8 = length_0(_S465);
            float _S466 = point_5.z;
            float theta_7 = (F32_atan2((r_8), (_S466)));
            bool _S467 = theta_7 < 0.00100000004749745f;
            if(_S467)
            {
                k_5 = (1.0f - theta_7 * theta_7 / 3.0f) / _S466;
            }
            else
            {
                k_5 = theta_7 / r_8;
            }
            float2  _S468 = _S465 * make_float2 (k_5);
            float2  _S469 = make_float2 (1.0f, 0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S470;
            (&_S470)->primal_0 = _S468;
            (&_S470)->differential_0 = _S469;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S471 = s_fwd_DistThinPrism_distort_0(&_S470, &lens_11->dist_0);
            float2  _S472 = make_float2 (0.0f, 1.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S473;
            (&_S473)->primal_0 = _S468;
            (&_S473)->differential_0 = _S472;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S474 = s_fwd_DistThinPrism_distort_0(&_S473, &lens_11->dist_0);
            Matrix<float, 2, 2>  _S475 = transpose_0(makeMatrix<float, 2, 2> (_S471.differential_0, _S474.differential_0));
            float _S476 = (F32_min((determinant_0(_S475)), ((F32_min((_S475.rows[int(0)].x), (_S475.rows[int(1)].y))))));
            if(_S476 > 0.25f)
            {
                _S450 = _S476 < 4.0f;
            }
            else
            {
                _S450 = false;
            }
            if(_S450)
            {
                float2  _S477 = DistThinPrism_distort_0(_S468, &lens_11->dist_0);
                _S450 = (dot_1(_S468, _S477)) >= 0.0f;
            }
            else
            {
                _S450 = false;
            }
            if(!_S450)
            {
                *pixel_9 = _S468;
                _S450 = false;
                break;
            }
            if(_S467)
            {
                k_5 = (1.0f - theta_7 * theta_7 / 3.0f) / _S466;
            }
            else
            {
                k_5 = theta_7 / r_8;
            }
            float2  _S478 = _S465 * make_float2 (k_5);
            float2  _S479 = DistThinPrism_distort_0(_S478, &lens_11->dist_0);
            *pixel_9 = make_float2 (_S464.x * _S479.x + _S464.z, _S464.y * _S479.y + _S464.w);
            _S450 = true;
            break;
        }
    }
    else
    {
        float4  _S480 = lens_11->intrinsics_0;
        for(;;)
        {
            float2  _S481 = float2 {point_5.x, point_5.y};
            float r_9 = length_0(_S481);
            float _S482 = point_5.z;
            float theta_8 = (F32_atan2((r_9), (_S482)));
            bool _S483 = r_9 < 9.99999997475242708e-07f;
            if(_S483)
            {
                k_5 = (1.0f - theta_8 * theta_8 / 24.0f) / _S482;
            }
            else
            {
                k_5 = 2.0f * (F32_sin((0.5f * theta_8))) / r_9;
            }
            float2  _S484 = _S481 * make_float2 (k_5);
            float2  _S485 = make_float2 (1.0f, 0.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S486;
            (&_S486)->primal_0 = _S484;
            (&_S486)->differential_0 = _S485;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S487 = s_fwd_DistThinPrism_distort_0(&_S486, &lens_11->dist_0);
            float2  _S488 = make_float2 (0.0f, 1.0f);
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S489;
            (&_S489)->primal_0 = _S484;
            (&_S489)->differential_0 = _S488;
            DiffPair_vectorx3Cfloatx2C2x3E_0 _S490 = s_fwd_DistThinPrism_distort_0(&_S489, &lens_11->dist_0);
            Matrix<float, 2, 2>  _S491 = transpose_0(makeMatrix<float, 2, 2> (_S487.differential_0, _S490.differential_0));
            float _S492 = (F32_min((determinant_0(_S491)), ((F32_min((_S491.rows[int(0)].x), (_S491.rows[int(1)].y))))));
            if(_S492 > 0.25f)
            {
                _S450 = _S492 < 4.0f;
            }
            else
            {
                _S450 = false;
            }
            if(_S450)
            {
                float2  _S493 = DistThinPrism_distort_0(_S484, &lens_11->dist_0);
                _S450 = (dot_1(_S484, _S493)) >= 0.0f;
            }
            else
            {
                _S450 = false;
            }
            if(!_S450)
            {
                *pixel_9 = _S484;
                _S450 = false;
                break;
            }
            if(_S483)
            {
                k_5 = (1.0f - theta_8 * theta_8 / 24.0f) / _S482;
            }
            else
            {
                k_5 = 2.0f * (F32_sin((0.5f * theta_8))) / r_9;
            }
            float2  _S494 = _S481 * make_float2 (k_5);
            float2  _S495 = DistThinPrism_distort_0(_S494, &lens_11->dist_0);
            *pixel_9 = make_float2 (_S480.x * _S495.x + _S480.z, _S480.y * _S495.y + _S480.w);
            _S450 = true;
            break;
        }
    }
    return _S450;
}

inline __device__ float3  planar_ray_0(float2  * rays_0, int x_9, int y_2, int width_0, PlanarLens_0 * lens_12)
{
    float2  code_8;
    bool _S496 = planar_encode_0(make_float2 (float(x_9), float(y_2)) + make_float2 (0.5f), lens_12, &code_8);
    return planar_decode_0(code_8, lens_12->model_0);
}

inline __device__ float3  planar_ray_1(float2  * rays_1, int x_10, int y_3, int width_1, PlanarLens_1 * lens_13)
{
    return planar_decode_0(*(rays_1 + (y_3 * width_1 + x_10)), lens_13->model_0);
}

inline __device__ float3  planar_ray_2(float2  * rays_2, int x_11, int y_4, int width_2, PlanarLens_2 * lens_14)
{
    return planar_decode_0(*(rays_2 + (y_4 * width_2 + x_11)), lens_14->model_0);
}

inline __device__ float2  lerp_0(float2  x_12, float2  y_5, float2  s_0)
{
    return x_12 + (y_5 - x_12) * s_0;
}

inline __device__ bool planar_sample_0(float2  * image_0, int width_3, int height_0, float2  pixel_10, float2  * value_0, float2  * dx_0, float2  * dy_0)
{
    float2  _S497 = make_float2 (0.0f);
    *dy_0 = _S497;
    *dx_0 = _S497;
    *value_0 = _S497;
    float2  xy_0 = pixel_10 - make_float2 (0.5f);
    bool _S498;
    if(!all_0(xy_0 >= make_float2 (0.0f)))
    {
        _S498 = true;
    }
    else
    {
        _S498 = !all_0(xy_0 < make_float2 (float(width_3 - int(1)), float(height_0 - int(1))));
    }
    if(_S498)
    {
        return false;
    }
    int2  _S499 = make_int2 ((int)xy_0.x, (int)xy_0.y);
    int i_6 = _S499.y * width_3 + _S499.x;
    float2  * _S500 = image_0 + i_6;
    float2  a_0 = *_S500;
    float2  * _S501 = image_0 + (i_6 + int(1));
    float2  b_0 = *_S501;
    int _S502 = i_6 + width_3;
    float2  * _S503 = image_0 + _S502;
    float2  c_1 = *_S503;
    float2  * _S504 = image_0 + (_S502 + int(1));
    float2  d_0 = *_S504;
    if((F32_min(((F32_min(((*_S500).x), ((*_S501).x)))), ((F32_min(((*_S503).x), ((*_S504).x)))))) <= 0.0f)
    {
        return false;
    }
    float2  _S505 = make_float2 ((float)_S499.x, (float)_S499.y);
    float2  f_0 = xy_0 - _S505;
    float2  _S506 = make_float2 (f_0.x);
    float2  _S507 = make_float2 (f_0.y);
    *value_0 = lerp_0(lerp_0(a_0, b_0, _S506), lerp_0(c_1, d_0, _S506), _S507);
    *dx_0 = lerp_0(b_0 - a_0, d_0 - c_1, _S507);
    *dy_0 = lerp_0(c_1 - a_0, d_0 - b_0, _S506);
    return true;
}

inline __device__ float planar_ncc_0(float2  * reference_0, float2  * neighbor_0, float2  * rays_3, int index_0, int width_4, int height_1, int nw_0, int nh_0, PlanarLens_0 * lens_15, PlanarLens_0 * other_0, float3  normal_0, float distance_0, float4  r0_6, float4  r1_6, float4  r2_12, float4  * gradient_3)
{
    *gradient_3 = make_float4 (0.0f);
    int x_13 = index_0 % width_4;
    int y_6 = index_0 / width_4;
    bool _S508;
    if(x_13 < int(2))
    {
        _S508 = true;
    }
    else
    {
        _S508 = y_6 < int(2);
    }
    if(_S508)
    {
        _S508 = true;
    }
    else
    {
        _S508 = (x_13 + int(2)) >= width_4;
    }
    if(_S508)
    {
        _S508 = true;
    }
    else
    {
        _S508 = (y_6 + int(2)) >= height_1;
    }
    if(_S508)
    {
        return 0.0f;
    }
    FixedArray<float2 , 25>  samples_0;
    FixedArray<float2 , 25>  derivatives_0;
    float2  _S509 = make_float2 (0.0f);
    float3  _S510 = make_float3 (r0_6.w, r1_6.w, r2_12.w);
    int k_6 = int(0);
    float2  mean_0 = _S509;
    for(;;)
    {
        if(k_6 < int(25))
        {
        }
        else
        {
            break;
        }
        int _S511 = k_6 % int(5) - int(2);
        int _S512 = k_6 / int(5) - int(2);
        float2  * _S513 = reference_0 + (index_0 + _S512 * width_4 + _S511);
        float2  a_1 = *_S513;
        if(((*_S513).x) <= 0.0f)
        {
            return 0.0f;
        }
        float3  _S514 = planar_ray_0(rays_3, x_13 + _S511, y_6 + _S512, width_4, lens_15);
        float depth_1 = planar_depth_0(make_float4 (normal_0.x, normal_0.y, normal_0.z, distance_0), _S514);
        if(depth_1 <= 0.0f)
        {
            return 0.0f;
        }
        float2  b_1;
        float2  dx_1;
        float2  dy_1;
        float2  pixel_11;
        bool _S515 = planar_project_0(planar_rotate(r0_6, r1_6, r2_12, _S514 * make_float3 (depth_1)) + _S510, other_0, &pixel_11);
        if(!_S515)
        {
            _S508 = true;
        }
        else
        {
            bool _S516 = planar_sample_0(neighbor_0, nw_0, nh_0, pixel_11, &b_1, &dx_1, &dy_1);
            _S508 = !_S516;
        }
        if(_S508)
        {
            return 0.0f;
        }
        float2  _S517 = make_float2 (a_1.y, b_1.y);
        samples_0[k_6] = _S517;
        float2  mean_1 = mean_0 + _S517;
        derivatives_0[k_6] = make_float2 (dx_1.y, dy_1.y);
        k_6 = k_6 + int(1);
        mean_0 = mean_1;
    }
    float2  mean_2 = mean_0 / make_float2 (25.0f);
    k_6 = int(0);
    float2  variance_0 = _S509;
    float covariance_0 = 0.0f;
    for(;;)
    {
        if(k_6 < int(25))
        {
        }
        else
        {
            break;
        }
        float2  _S518 = samples_0[k_6] - mean_2;
        samples_0[k_6] = _S518;
        float2  variance_1 = variance_0 + _S518 * _S518;
        float covariance_1 = covariance_0 + _S518.x * _S518.y;
        k_6 = k_6 + int(1);
        variance_0 = variance_1;
        covariance_0 = covariance_1;
    }
    if(!all_0(variance_0 > make_float2 (0.00024999998277053f)))
    {
        return 0.0f;
    }
    float _S519 = variance_0.y;
    float inv_0 = (F32_rsqrt((variance_0.x * _S519)));
    float ncc_0 = covariance_0 * inv_0;
    if(!((F32_abs((ncc_0))) < 1.0f))
    {
        return 0.0f;
    }
    k_6 = int(0);
    for(;;)
    {
        if(k_6 < int(25))
        {
        }
        else
        {
            break;
        }
        float3  _S520 = planar_ray_0(rays_3, x_13 + (k_6 % int(5) - int(2)), y_6 + (k_6 / int(5) - int(2)), width_4, lens_15);
        float denominator_1 = - dot_0(normal_0, _S520);
        float3  _S521 = _S520 * make_float3 (distance_0 / denominator_1);
        float3  _S522 = planar_project_vjp_0(planar_rotate(r0_6, r1_6, r2_12, _S521) + _S510, other_0, derivatives_0[k_6] * make_float2 (ncc_0 * samples_0[k_6].y / _S519 - inv_0 * samples_0[k_6].x));
        *gradient_3 = *gradient_3 + make_float4 (_S521.x, _S521.y, _S521.z, 1.0f) * make_float4 (dot_0(planar_rotate(r0_6, r1_6, r2_12, _S520), _S522) / denominator_1);
        k_6 = k_6 + int(1);
    }
    return 1.0f - ncc_0;
}

inline __device__ float planar_ncc_1(float2  * reference_1, float2  * neighbor_1, float2  * rays_4, int index_1, int width_5, int height_2, int nw_1, int nh_1, PlanarLens_1 * lens_16, PlanarLens_1 * other_1, float3  normal_1, float distance_1, float4  r0_7, float4  r1_7, float4  r2_13, float4  * gradient_4)
{
    *gradient_4 = make_float4 (0.0f);
    int x_14 = index_1 % width_5;
    int y_7 = index_1 / width_5;
    bool _S523;
    if(x_14 < int(2))
    {
        _S523 = true;
    }
    else
    {
        _S523 = y_7 < int(2);
    }
    if(_S523)
    {
        _S523 = true;
    }
    else
    {
        _S523 = (x_14 + int(2)) >= width_5;
    }
    if(_S523)
    {
        _S523 = true;
    }
    else
    {
        _S523 = (y_7 + int(2)) >= height_2;
    }
    if(_S523)
    {
        return 0.0f;
    }
    FixedArray<float2 , 25>  samples_1;
    FixedArray<float2 , 25>  derivatives_1;
    float2  _S524 = make_float2 (0.0f);
    float3  _S525 = make_float3 (r0_7.w, r1_7.w, r2_13.w);
    int k_7 = int(0);
    float2  mean_3 = _S524;
    for(;;)
    {
        if(k_7 < int(25))
        {
        }
        else
        {
            break;
        }
        int _S526 = k_7 % int(5) - int(2);
        int _S527 = k_7 / int(5) - int(2);
        float2  * _S528 = reference_1 + (index_1 + _S527 * width_5 + _S526);
        float2  a_2 = *_S528;
        if(((*_S528).x) <= 0.0f)
        {
            return 0.0f;
        }
        float3  _S529 = planar_ray_1(rays_4, x_14 + _S526, y_7 + _S527, width_5, lens_16);
        float depth_2 = planar_depth_0(make_float4 (normal_1.x, normal_1.y, normal_1.z, distance_1), _S529);
        if(depth_2 <= 0.0f)
        {
            return 0.0f;
        }
        float2  b_2;
        float2  dx_2;
        float2  dy_2;
        float2  pixel_12;
        bool _S530 = planar_project_1(planar_rotate(r0_7, r1_7, r2_13, _S529 * make_float3 (depth_2)) + _S525, other_1, &pixel_12);
        if(!_S530)
        {
            _S523 = true;
        }
        else
        {
            bool _S531 = planar_sample_0(neighbor_1, nw_1, nh_1, pixel_12, &b_2, &dx_2, &dy_2);
            _S523 = !_S531;
        }
        if(_S523)
        {
            return 0.0f;
        }
        float2  _S532 = make_float2 (a_2.y, b_2.y);
        samples_1[k_7] = _S532;
        float2  mean_4 = mean_3 + _S532;
        derivatives_1[k_7] = make_float2 (dx_2.y, dy_2.y);
        k_7 = k_7 + int(1);
        mean_3 = mean_4;
    }
    float2  mean_5 = mean_3 / make_float2 (25.0f);
    k_7 = int(0);
    float2  variance_2 = _S524;
    float covariance_2 = 0.0f;
    for(;;)
    {
        if(k_7 < int(25))
        {
        }
        else
        {
            break;
        }
        float2  _S533 = samples_1[k_7] - mean_5;
        samples_1[k_7] = _S533;
        float2  variance_3 = variance_2 + _S533 * _S533;
        float covariance_3 = covariance_2 + _S533.x * _S533.y;
        k_7 = k_7 + int(1);
        variance_2 = variance_3;
        covariance_2 = covariance_3;
    }
    if(!all_0(variance_2 > make_float2 (0.00024999998277053f)))
    {
        return 0.0f;
    }
    float _S534 = variance_2.y;
    float inv_1 = (F32_rsqrt((variance_2.x * _S534)));
    float ncc_1 = covariance_2 * inv_1;
    if(!((F32_abs((ncc_1))) < 1.0f))
    {
        return 0.0f;
    }
    k_7 = int(0);
    for(;;)
    {
        if(k_7 < int(25))
        {
        }
        else
        {
            break;
        }
        float3  _S535 = planar_ray_1(rays_4, x_14 + (k_7 % int(5) - int(2)), y_7 + (k_7 / int(5) - int(2)), width_5, lens_16);
        float denominator_2 = - dot_0(normal_1, _S535);
        float3  _S536 = _S535 * make_float3 (distance_1 / denominator_2);
        float3  _S537 = planar_project_vjp_1(planar_rotate(r0_7, r1_7, r2_13, _S536) + _S525, other_1, derivatives_1[k_7] * make_float2 (ncc_1 * samples_1[k_7].y / _S534 - inv_1 * samples_1[k_7].x));
        *gradient_4 = *gradient_4 + make_float4 (_S536.x, _S536.y, _S536.z, 1.0f) * make_float4 (dot_0(planar_rotate(r0_7, r1_7, r2_13, _S535), _S537) / denominator_2);
        k_7 = k_7 + int(1);
    }
    return 1.0f - ncc_1;
}

inline __device__ float planar_ncc_2(float2  * reference_2, float2  * neighbor_2, float2  * rays_5, int index_2, int width_6, int height_3, int nw_2, int nh_2, PlanarLens_2 * lens_17, PlanarLens_2 * other_2, float3  normal_2, float distance_2, float4  r0_8, float4  r1_8, float4  r2_14, float4  * gradient_5)
{
    *gradient_5 = make_float4 (0.0f);
    int x_15 = index_2 % width_6;
    int y_8 = index_2 / width_6;
    bool _S538;
    if(x_15 < int(2))
    {
        _S538 = true;
    }
    else
    {
        _S538 = y_8 < int(2);
    }
    if(_S538)
    {
        _S538 = true;
    }
    else
    {
        _S538 = (x_15 + int(2)) >= width_6;
    }
    if(_S538)
    {
        _S538 = true;
    }
    else
    {
        _S538 = (y_8 + int(2)) >= height_3;
    }
    if(_S538)
    {
        return 0.0f;
    }
    FixedArray<float2 , 25>  samples_2;
    FixedArray<float2 , 25>  derivatives_2;
    float2  _S539 = make_float2 (0.0f);
    float3  _S540 = make_float3 (r0_8.w, r1_8.w, r2_14.w);
    int k_8 = int(0);
    float2  mean_6 = _S539;
    for(;;)
    {
        if(k_8 < int(25))
        {
        }
        else
        {
            break;
        }
        int _S541 = k_8 % int(5) - int(2);
        int _S542 = k_8 / int(5) - int(2);
        float2  * _S543 = reference_2 + (index_2 + _S542 * width_6 + _S541);
        float2  a_3 = *_S543;
        if(((*_S543).x) <= 0.0f)
        {
            return 0.0f;
        }
        float3  _S544 = planar_ray_2(rays_5, x_15 + _S541, y_8 + _S542, width_6, lens_17);
        float depth_3 = planar_depth_0(make_float4 (normal_2.x, normal_2.y, normal_2.z, distance_2), _S544);
        if(depth_3 <= 0.0f)
        {
            return 0.0f;
        }
        float2  b_3;
        float2  dx_3;
        float2  dy_3;
        float2  pixel_13;
        bool _S545 = planar_project_2(planar_rotate(r0_8, r1_8, r2_14, _S544 * make_float3 (depth_3)) + _S540, other_2, &pixel_13);
        if(!_S545)
        {
            _S538 = true;
        }
        else
        {
            bool _S546 = planar_sample_0(neighbor_2, nw_2, nh_2, pixel_13, &b_3, &dx_3, &dy_3);
            _S538 = !_S546;
        }
        if(_S538)
        {
            return 0.0f;
        }
        float2  _S547 = make_float2 (a_3.y, b_3.y);
        samples_2[k_8] = _S547;
        float2  mean_7 = mean_6 + _S547;
        derivatives_2[k_8] = make_float2 (dx_3.y, dy_3.y);
        k_8 = k_8 + int(1);
        mean_6 = mean_7;
    }
    float2  mean_8 = mean_6 / make_float2 (25.0f);
    k_8 = int(0);
    float2  variance_4 = _S539;
    float covariance_4 = 0.0f;
    for(;;)
    {
        if(k_8 < int(25))
        {
        }
        else
        {
            break;
        }
        float2  _S548 = samples_2[k_8] - mean_8;
        samples_2[k_8] = _S548;
        float2  variance_5 = variance_4 + _S548 * _S548;
        float covariance_5 = covariance_4 + _S548.x * _S548.y;
        k_8 = k_8 + int(1);
        variance_4 = variance_5;
        covariance_4 = covariance_5;
    }
    if(!all_0(variance_4 > make_float2 (0.00024999998277053f)))
    {
        return 0.0f;
    }
    float _S549 = variance_4.y;
    float inv_2 = (F32_rsqrt((variance_4.x * _S549)));
    float ncc_2 = covariance_4 * inv_2;
    if(!((F32_abs((ncc_2))) < 1.0f))
    {
        return 0.0f;
    }
    k_8 = int(0);
    for(;;)
    {
        if(k_8 < int(25))
        {
        }
        else
        {
            break;
        }
        float3  _S550 = planar_ray_2(rays_5, x_15 + (k_8 % int(5) - int(2)), y_8 + (k_8 / int(5) - int(2)), width_6, lens_17);
        float denominator_3 = - dot_0(normal_2, _S550);
        float3  _S551 = _S550 * make_float3 (distance_2 / denominator_3);
        float3  _S552 = planar_project_vjp_2(planar_rotate(r0_8, r1_8, r2_14, _S551) + _S540, other_2, derivatives_2[k_8] * make_float2 (ncc_2 * samples_2[k_8].y / _S549 - inv_2 * samples_2[k_8].x));
        *gradient_5 = *gradient_5 + make_float4 (_S551.x, _S551.y, _S551.z, 1.0f) * make_float4 (dot_0(planar_rotate(r0_8, r1_8, r2_14, _S550), _S552) / denominator_3);
        k_8 = k_8 + int(1);
    }
    return 1.0f - ncc_2;
}

inline __device__ float planar_edge_0(float2  a_4, float4  plane_5, int x_16, int y_9, int width_7, int height_4, float2  * reference_3, float2  * rays_6, PlanarLens_0 * lens_18, float4  * gradient_6)
{
    *gradient_6 = make_float4 (0.0f);
    float3  _S553 = float3 {plane_5.x, plane_5.y, plane_5.z};
    float _S554 = length_1(_S553);
    int k_9 = int(0);
    float loss_0 = 0.0f;
    for(;;)
    {
        if(k_9 < int(4))
        {
        }
        else
        {
            break;
        }
        int _S555;
        if(k_9 == int(0))
        {
            _S555 = int(-1);
        }
        else
        {
            if(k_9 == int(1))
            {
                _S555 = int(1);
            }
            else
            {
                _S555 = int(0);
            }
        }
        int nx_0 = x_16 + _S555;
        int _S556;
        if(k_9 == int(2))
        {
            _S556 = int(-1);
        }
        else
        {
            if(k_9 == int(3))
            {
                _S556 = int(1);
            }
            else
            {
                _S556 = int(0);
            }
        }
        int ny_0 = y_9 + _S556;
        bool _S557;
        if(nx_0 < int(0))
        {
            _S557 = true;
        }
        else
        {
            _S557 = ny_0 < int(0);
        }
        bool _S558;
        if(_S557)
        {
            _S558 = true;
        }
        else
        {
            _S558 = nx_0 >= width_7;
        }
        bool _S559;
        if(_S558)
        {
            _S559 = true;
        }
        else
        {
            _S559 = ny_0 >= height_4;
        }
        if(_S559)
        {
            k_9 = k_9 + int(1);
            continue;
        }
        float2  * _S560 = reference_3 + (ny_0 * width_7 + nx_0);
        float2  b_4 = *_S560;
        float _S561 = (*_S560).x;
        if(_S561 <= 0.0f)
        {
            k_9 = k_9 + int(1);
            continue;
        }
        float3  _S562 = planar_ray_0(rays_6, nx_0, ny_0, width_7, lens_18);
        float denom_q_0 = - dot_0(_S553, _S562);
        bool _S563;
        if(!(denom_q_0 > (0.00100000004749745f * _S554)))
        {
            _S563 = true;
        }
        else
        {
            _S563 = !(denom_q_0 > 0.00000999999974738f);
        }
        if(_S563)
        {
            k_9 = k_9 + int(1);
            continue;
        }
        float pred_0 = plane_5.w / denom_q_0;
        bool _S564;
        if(pred_0 > 0.00000999999974738f)
        {
            _S564 = pred_0 < 1.0e+08f;
        }
        else
        {
            _S564 = false;
        }
        if(!_S564)
        {
            k_9 = k_9 + int(1);
            continue;
        }
        float diff_0 = pred_0 - _S561;
        float sum_0 = pred_0 + _S561;
        float weight_0 = 0.25f * (F32_exp((-10.0f * (F32_abs((a_4.y - b_4.y))))));
        float _S565 = (F32_abs((diff_0)));
        float loss_1 = loss_0 + weight_0 * (2.0f * _S565 / sum_0);
        if(_S565 > (9.99999997475242708e-07f * sum_0))
        {
            float _S566;
            if(diff_0 > 0.0f)
            {
                _S566 = 4.0f;
            }
            else
            {
                _S566 = -4.0f;
            }
            *gradient_6 = *gradient_6 + make_float4 ((_S562 * make_float3 (pred_0)).x, (_S562 * make_float3 (pred_0)).y, (_S562 * make_float3 (pred_0)).z, 1.0f) * make_float4 (weight_0 * _S566 * _S561 / (sum_0 * sum_0) / denom_q_0);
        }
        loss_0 = loss_1;
        k_9 = k_9 + int(1);
    }
    return loss_0;
}

inline __device__ float planar_edge_1(float2  a_5, float4  plane_6, int x_17, int y_10, int width_8, int height_5, float2  * reference_4, float2  * rays_7, PlanarLens_1 * lens_19, float4  * gradient_7)
{
    *gradient_7 = make_float4 (0.0f);
    float3  _S567 = float3 {plane_6.x, plane_6.y, plane_6.z};
    float _S568 = length_1(_S567);
    int k_10 = int(0);
    float loss_2 = 0.0f;
    for(;;)
    {
        if(k_10 < int(4))
        {
        }
        else
        {
            break;
        }
        int _S569;
        if(k_10 == int(0))
        {
            _S569 = int(-1);
        }
        else
        {
            if(k_10 == int(1))
            {
                _S569 = int(1);
            }
            else
            {
                _S569 = int(0);
            }
        }
        int nx_1 = x_17 + _S569;
        int _S570;
        if(k_10 == int(2))
        {
            _S570 = int(-1);
        }
        else
        {
            if(k_10 == int(3))
            {
                _S570 = int(1);
            }
            else
            {
                _S570 = int(0);
            }
        }
        int ny_1 = y_10 + _S570;
        bool _S571;
        if(nx_1 < int(0))
        {
            _S571 = true;
        }
        else
        {
            _S571 = ny_1 < int(0);
        }
        bool _S572;
        if(_S571)
        {
            _S572 = true;
        }
        else
        {
            _S572 = nx_1 >= width_8;
        }
        bool _S573;
        if(_S572)
        {
            _S573 = true;
        }
        else
        {
            _S573 = ny_1 >= height_5;
        }
        if(_S573)
        {
            k_10 = k_10 + int(1);
            continue;
        }
        float2  * _S574 = reference_4 + (ny_1 * width_8 + nx_1);
        float2  b_5 = *_S574;
        float _S575 = (*_S574).x;
        if(_S575 <= 0.0f)
        {
            k_10 = k_10 + int(1);
            continue;
        }
        float3  _S576 = planar_ray_1(rays_7, nx_1, ny_1, width_8, lens_19);
        float denom_q_1 = - dot_0(_S567, _S576);
        bool _S577;
        if(!(denom_q_1 > (0.00100000004749745f * _S568)))
        {
            _S577 = true;
        }
        else
        {
            _S577 = !(denom_q_1 > 0.00000999999974738f);
        }
        if(_S577)
        {
            k_10 = k_10 + int(1);
            continue;
        }
        float pred_1 = plane_6.w / denom_q_1;
        bool _S578;
        if(pred_1 > 0.00000999999974738f)
        {
            _S578 = pred_1 < 1.0e+08f;
        }
        else
        {
            _S578 = false;
        }
        if(!_S578)
        {
            k_10 = k_10 + int(1);
            continue;
        }
        float diff_1 = pred_1 - _S575;
        float sum_1 = pred_1 + _S575;
        float weight_1 = 0.25f * (F32_exp((-10.0f * (F32_abs((a_5.y - b_5.y))))));
        float _S579 = (F32_abs((diff_1)));
        float loss_3 = loss_2 + weight_1 * (2.0f * _S579 / sum_1);
        if(_S579 > (9.99999997475242708e-07f * sum_1))
        {
            float _S580;
            if(diff_1 > 0.0f)
            {
                _S580 = 4.0f;
            }
            else
            {
                _S580 = -4.0f;
            }
            *gradient_7 = *gradient_7 + make_float4 ((_S576 * make_float3 (pred_1)).x, (_S576 * make_float3 (pred_1)).y, (_S576 * make_float3 (pred_1)).z, 1.0f) * make_float4 (weight_1 * _S580 * _S575 / (sum_1 * sum_1) / denom_q_1);
        }
        loss_2 = loss_3;
        k_10 = k_10 + int(1);
    }
    return loss_2;
}

inline __device__ float planar_edge_2(float2  a_6, float4  plane_7, int x_18, int y_11, int width_9, int height_6, float2  * reference_5, float2  * rays_8, PlanarLens_2 * lens_20, float4  * gradient_8)
{
    *gradient_8 = make_float4 (0.0f);
    float3  _S581 = float3 {plane_7.x, plane_7.y, plane_7.z};
    float _S582 = length_1(_S581);
    int k_11 = int(0);
    float loss_4 = 0.0f;
    for(;;)
    {
        if(k_11 < int(4))
        {
        }
        else
        {
            break;
        }
        int _S583;
        if(k_11 == int(0))
        {
            _S583 = int(-1);
        }
        else
        {
            if(k_11 == int(1))
            {
                _S583 = int(1);
            }
            else
            {
                _S583 = int(0);
            }
        }
        int nx_2 = x_18 + _S583;
        int _S584;
        if(k_11 == int(2))
        {
            _S584 = int(-1);
        }
        else
        {
            if(k_11 == int(3))
            {
                _S584 = int(1);
            }
            else
            {
                _S584 = int(0);
            }
        }
        int ny_2 = y_11 + _S584;
        bool _S585;
        if(nx_2 < int(0))
        {
            _S585 = true;
        }
        else
        {
            _S585 = ny_2 < int(0);
        }
        bool _S586;
        if(_S585)
        {
            _S586 = true;
        }
        else
        {
            _S586 = nx_2 >= width_9;
        }
        bool _S587;
        if(_S586)
        {
            _S587 = true;
        }
        else
        {
            _S587 = ny_2 >= height_6;
        }
        if(_S587)
        {
            k_11 = k_11 + int(1);
            continue;
        }
        float2  * _S588 = reference_5 + (ny_2 * width_9 + nx_2);
        float2  b_6 = *_S588;
        float _S589 = (*_S588).x;
        if(_S589 <= 0.0f)
        {
            k_11 = k_11 + int(1);
            continue;
        }
        float3  _S590 = planar_ray_2(rays_8, nx_2, ny_2, width_9, lens_20);
        float denom_q_2 = - dot_0(_S581, _S590);
        bool _S591;
        if(!(denom_q_2 > (0.00100000004749745f * _S582)))
        {
            _S591 = true;
        }
        else
        {
            _S591 = !(denom_q_2 > 0.00000999999974738f);
        }
        if(_S591)
        {
            k_11 = k_11 + int(1);
            continue;
        }
        float pred_2 = plane_7.w / denom_q_2;
        bool _S592;
        if(pred_2 > 0.00000999999974738f)
        {
            _S592 = pred_2 < 1.0e+08f;
        }
        else
        {
            _S592 = false;
        }
        if(!_S592)
        {
            k_11 = k_11 + int(1);
            continue;
        }
        float diff_2 = pred_2 - _S589;
        float sum_2 = pred_2 + _S589;
        float weight_2 = 0.25f * (F32_exp((-10.0f * (F32_abs((a_6.y - b_6.y))))));
        float _S593 = (F32_abs((diff_2)));
        float loss_5 = loss_4 + weight_2 * (2.0f * _S593 / sum_2);
        if(_S593 > (9.99999997475242708e-07f * sum_2))
        {
            float _S594;
            if(diff_2 > 0.0f)
            {
                _S594 = 4.0f;
            }
            else
            {
                _S594 = -4.0f;
            }
            *gradient_8 = *gradient_8 + make_float4 ((_S590 * make_float3 (pred_2)).x, (_S590 * make_float3 (pred_2)).y, (_S590 * make_float3 (pred_2)).z, 1.0f) * make_float4 (weight_2 * _S594 * _S589 / (sum_2 * sum_2) / denom_q_2);
        }
        loss_4 = loss_5;
        k_11 = k_11 + int(1);
    }
    return loss_4;
}

inline __device__ float3  planar_normalize_0(float3  point_6, int model_6)
{
    float3  _S595;
    if(model_6 == int(0))
    {
        _S595 = make_float3 ((float2 {point_6.x, point_6.y} / make_float2 (point_6.z)).x, (float2 {point_6.x, point_6.y} / make_float2 (point_6.z)).y, 1.0f);
    }
    else
    {
        _S595 = point_6 * make_float3 ((F32_rsqrt((dot_0(point_6, point_6)))));
    }
    return _S595;
}

inline __device__ float3  planar_normalize_vjp_0(float3  point_7, int model_7, float3  gradient_9)
{
    if(model_7 == int(0))
    {
        float _S596 = point_7.z;
        float2  xy_1 = float2 {gradient_9.x, gradient_9.y} / make_float2 (_S596);
        return make_float3 (xy_1.x, xy_1.y, - dot_1(xy_1, float2 {point_7.x, point_7.y}) / _S596);
    }
    float inv_3 = (F32_rsqrt((dot_0(point_7, point_7))));
    float3  ray_1 = point_7 * make_float3 (inv_3);
    return (gradient_9 - ray_1 * make_float3 (dot_0(ray_1, gradient_9))) * make_float3 (inv_3);
}

inline __device__ bool4  isfinite_0(float4  x_19)
{
    bool4  result_7;
    int i_7 = int(0);
    for(;;)
    {
        if(i_7 < int(4))
        {
        }
        else
        {
            break;
        }
        *_slang_vector_get_element_ptr(&result_7, i_7) = (F32_isfinite((_slang_vector_get_element(x_19, i_7))));
        i_7 = i_7 + int(1);
    }
    return result_7;
}

inline __device__ float3  planar_loss_0(float2  * reference_6, float2  * neighbor_3, float2  * rays_9, int index_3, int width_10, int height_7, int nw_3, int nh_3, PlanarLens_0 * lens_21, PlanarLens_0 * other_3, float4  r0_9, float4  r1_9, float4  r2_15, float4  plane_8, float3  weights_0, float tau_0, float4  * gradient_10)
{
    float4  _S597 = make_float4 (0.0f);
    *gradient_10 = _S597;
    float3  losses_0 = make_float3 (0.0f);
    float2  * _S598 = reference_6 + index_3;
    float2  a_7 = *_S598;
    float _S599 = (*_S598).x;
    if(_S599 <= 0.0f)
    {
        return losses_0;
    }
    int x_20 = index_3 % width_10;
    int y_12 = index_3 / width_10;
    float3  _S600 = planar_ray_0(rays_9, x_20, y_12, width_10, lens_21);
    float _S601 = weights_0.x;
    if(_S601 > 0.0f)
    {
        float4  v_plane_local_0;
        float _S602 = planar_edge_0(a_7, plane_8, x_20, y_12, width_10, height_7, reference_6, rays_9, lens_21, &v_plane_local_0);
        *&((&losses_0)->x) = _S602;
        *gradient_10 = *gradient_10 + make_float4 (_S601) * v_plane_local_0;
    }
    bool _S603;
    if(nw_3 > int(0))
    {
        if((weights_0.y) > 0.0f)
        {
            _S603 = true;
        }
        else
        {
            _S603 = (weights_0.z) > 0.0f;
        }
    }
    else
    {
        _S603 = false;
    }
    float v_depth_0;
    if(_S603)
    {
        float3  t_0 = make_float3 (r0_9.w, r1_9.w, r2_15.w);
        float3  direction_0 = planar_rotate(r0_9, r1_9, r2_15, _S600);
        float3  point_8 = direction_0 * make_float3 (_S599) + t_0;
        float2  b_7;
        float2  dx_4;
        float2  dy_4;
        float2  pixel_14;
        bool _S604 = planar_project_0(point_8, other_3, &pixel_14);
        if(_S604)
        {
            bool _S605 = planar_sample_0(neighbor_3, nw_3, nh_3, pixel_14, &b_7, &dx_4, &dy_4);
            _S603 = _S605;
        }
        else
        {
            _S603 = false;
        }
        if(_S603)
        {
            int _S606 = lens_21->model_0;
            float3  neighbor_ray_0 = planar_normalize_0(point_8, lens_21->model_0);
            float3  back_0 = planar_inverse(r0_9, r1_9, r2_15, neighbor_ray_0 * make_float3 (b_7.x) - t_0);
            float2  returned_0;
            bool _S607 = planar_project_0(back_0, lens_21, &returned_0);
            float2  error_0 = returned_0 - (make_float2 (float(x_20), float(y_12)) + make_float2 (0.5f));
            float magnitude_0 = length_0(error_0);
            if(_S607)
            {
                _S603 = magnitude_0 < tau_0;
            }
            else
            {
                _S603 = false;
            }
            if(_S603)
            {
                float _S608 = weights_0.y;
                if(_S608 > 0.0f)
                {
                    _S603 = magnitude_0 > 0.00000999999974738f;
                }
                else
                {
                    _S603 = false;
                }
                if(_S603)
                {
                    *&((&losses_0)->y) = magnitude_0;
                    float3  _S609 = planar_project_vjp_0(back_0, lens_21, error_0 * make_float2 (_S608 / magnitude_0));
                    float3  v_hit_0 = planar_rotate(r0_9, r1_9, r2_15, _S609);
                    float3  _S610 = planar_project_vjp_0(point_8, other_3, make_float2 (dot_0(v_hit_0, neighbor_ray_0)) * make_float2 (dx_4.x, dy_4.x));
                    v_depth_0 = dot_0(direction_0, _S610 + planar_normalize_vjp_0(point_8, _S606, make_float3 (b_7.x) * v_hit_0));
                }
                else
                {
                    v_depth_0 = 0.0f;
                }
                float _S611 = weights_0.z;
                if(_S611 > 0.0f)
                {
                    float4  v_patch_0;
                    float _S612 = planar_ncc_0(reference_6, neighbor_3, rays_9, index_3, width_10, height_7, nw_3, nh_3, lens_21, other_3, float3 {plane_8.x, plane_8.y, plane_8.z}, plane_8.w, r0_9, r1_9, r2_15, &v_patch_0);
                    *&((&losses_0)->z) = _S612;
                    *gradient_10 = *gradient_10 + make_float4 (_S611) * v_patch_0;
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
    float4  _S613 = *gradient_10 + make_float4 ((_S600 * make_float3 (_S599)).x, (_S600 * make_float3 (_S599)).y, (_S600 * make_float3 (_S599)).z, 1.0f) * make_float4 (v_depth_0 / - dot_0(float3 {plane_8.x, plane_8.y, plane_8.z}, _S600));
    *gradient_10 = _S613;
    if(!all_1(isfinite_0(_S613)))
    {
        *gradient_10 = _S597;
    }
    return losses_0 * weights_0;
}

inline __device__ float3  planar_loss_1(float2  * reference_7, float2  * neighbor_4, float2  * rays_10, int index_4, int width_11, int height_8, int nw_4, int nh_4, PlanarLens_1 * lens_22, PlanarLens_1 * other_4, float4  r0_10, float4  r1_10, float4  r2_16, float4  plane_9, float3  weights_1, float tau_1, float4  * gradient_11)
{
    float4  _S614 = make_float4 (0.0f);
    *gradient_11 = _S614;
    float3  losses_1 = make_float3 (0.0f);
    float2  * _S615 = reference_7 + index_4;
    float2  a_8 = *_S615;
    float _S616 = (*_S615).x;
    if(_S616 <= 0.0f)
    {
        return losses_1;
    }
    int x_21 = index_4 % width_11;
    int y_13 = index_4 / width_11;
    float3  _S617 = planar_ray_1(rays_10, x_21, y_13, width_11, lens_22);
    float _S618 = weights_1.x;
    if(_S618 > 0.0f)
    {
        float4  v_plane_local_1;
        float _S619 = planar_edge_1(a_8, plane_9, x_21, y_13, width_11, height_8, reference_7, rays_10, lens_22, &v_plane_local_1);
        *&((&losses_1)->x) = _S619;
        *gradient_11 = *gradient_11 + make_float4 (_S618) * v_plane_local_1;
    }
    bool _S620;
    if(nw_4 > int(0))
    {
        if((weights_1.y) > 0.0f)
        {
            _S620 = true;
        }
        else
        {
            _S620 = (weights_1.z) > 0.0f;
        }
    }
    else
    {
        _S620 = false;
    }
    float v_depth_1;
    if(_S620)
    {
        float3  t_1 = make_float3 (r0_10.w, r1_10.w, r2_16.w);
        float3  direction_1 = planar_rotate(r0_10, r1_10, r2_16, _S617);
        float3  point_9 = direction_1 * make_float3 (_S616) + t_1;
        float2  b_8;
        float2  dx_5;
        float2  dy_5;
        float2  pixel_15;
        bool _S621 = planar_project_1(point_9, other_4, &pixel_15);
        if(_S621)
        {
            bool _S622 = planar_sample_0(neighbor_4, nw_4, nh_4, pixel_15, &b_8, &dx_5, &dy_5);
            _S620 = _S622;
        }
        else
        {
            _S620 = false;
        }
        if(_S620)
        {
            int _S623 = lens_22->model_0;
            float3  neighbor_ray_1 = planar_normalize_0(point_9, lens_22->model_0);
            float3  back_1 = planar_inverse(r0_10, r1_10, r2_16, neighbor_ray_1 * make_float3 (b_8.x) - t_1);
            float2  returned_1;
            bool _S624 = planar_project_1(back_1, lens_22, &returned_1);
            float2  error_1 = returned_1 - (make_float2 (float(x_21), float(y_13)) + make_float2 (0.5f));
            float magnitude_1 = length_0(error_1);
            if(_S624)
            {
                _S620 = magnitude_1 < tau_1;
            }
            else
            {
                _S620 = false;
            }
            if(_S620)
            {
                float _S625 = weights_1.y;
                if(_S625 > 0.0f)
                {
                    _S620 = magnitude_1 > 0.00000999999974738f;
                }
                else
                {
                    _S620 = false;
                }
                if(_S620)
                {
                    *&((&losses_1)->y) = magnitude_1;
                    float3  _S626 = planar_project_vjp_1(back_1, lens_22, error_1 * make_float2 (_S625 / magnitude_1));
                    float3  v_hit_1 = planar_rotate(r0_10, r1_10, r2_16, _S626);
                    float3  _S627 = planar_project_vjp_1(point_9, other_4, make_float2 (dot_0(v_hit_1, neighbor_ray_1)) * make_float2 (dx_5.x, dy_5.x));
                    v_depth_1 = dot_0(direction_1, _S627 + planar_normalize_vjp_0(point_9, _S623, make_float3 (b_8.x) * v_hit_1));
                }
                else
                {
                    v_depth_1 = 0.0f;
                }
                float _S628 = weights_1.z;
                if(_S628 > 0.0f)
                {
                    float4  v_patch_1;
                    float _S629 = planar_ncc_1(reference_7, neighbor_4, rays_10, index_4, width_11, height_8, nw_4, nh_4, lens_22, other_4, float3 {plane_9.x, plane_9.y, plane_9.z}, plane_9.w, r0_10, r1_10, r2_16, &v_patch_1);
                    *&((&losses_1)->z) = _S629;
                    *gradient_11 = *gradient_11 + make_float4 (_S628) * v_patch_1;
                }
            }
            else
            {
                v_depth_1 = 0.0f;
            }
        }
        else
        {
            v_depth_1 = 0.0f;
        }
    }
    else
    {
        v_depth_1 = 0.0f;
    }
    float4  _S630 = *gradient_11 + make_float4 ((_S617 * make_float3 (_S616)).x, (_S617 * make_float3 (_S616)).y, (_S617 * make_float3 (_S616)).z, 1.0f) * make_float4 (v_depth_1 / - dot_0(float3 {plane_9.x, plane_9.y, plane_9.z}, _S617));
    *gradient_11 = _S630;
    if(!all_1(isfinite_0(_S630)))
    {
        *gradient_11 = _S614;
    }
    return losses_1 * weights_1;
}

inline __device__ float3  planar_loss_2(float2  * reference_8, float2  * neighbor_5, float2  * rays_11, int index_5, int width_12, int height_9, int nw_5, int nh_5, PlanarLens_2 * lens_23, PlanarLens_2 * other_5, float4  r0_11, float4  r1_11, float4  r2_17, float4  plane_10, float3  weights_2, float tau_2, float4  * gradient_12)
{
    float4  _S631 = make_float4 (0.0f);
    *gradient_12 = _S631;
    float3  losses_2 = make_float3 (0.0f);
    float2  * _S632 = reference_8 + index_5;
    float2  a_9 = *_S632;
    float _S633 = (*_S632).x;
    if(_S633 <= 0.0f)
    {
        return losses_2;
    }
    int x_22 = index_5 % width_12;
    int y_14 = index_5 / width_12;
    float3  _S634 = planar_ray_2(rays_11, x_22, y_14, width_12, lens_23);
    float _S635 = weights_2.x;
    if(_S635 > 0.0f)
    {
        float4  v_plane_local_2;
        float _S636 = planar_edge_2(a_9, plane_10, x_22, y_14, width_12, height_9, reference_8, rays_11, lens_23, &v_plane_local_2);
        *&((&losses_2)->x) = _S636;
        *gradient_12 = *gradient_12 + make_float4 (_S635) * v_plane_local_2;
    }
    bool _S637;
    if(nw_5 > int(0))
    {
        if((weights_2.y) > 0.0f)
        {
            _S637 = true;
        }
        else
        {
            _S637 = (weights_2.z) > 0.0f;
        }
    }
    else
    {
        _S637 = false;
    }
    float v_depth_2;
    if(_S637)
    {
        float3  t_2 = make_float3 (r0_11.w, r1_11.w, r2_17.w);
        float3  direction_2 = planar_rotate(r0_11, r1_11, r2_17, _S634);
        float3  point_10 = direction_2 * make_float3 (_S633) + t_2;
        float2  b_9;
        float2  dx_6;
        float2  dy_6;
        float2  pixel_16;
        bool _S638 = planar_project_2(point_10, other_5, &pixel_16);
        if(_S638)
        {
            bool _S639 = planar_sample_0(neighbor_5, nw_5, nh_5, pixel_16, &b_9, &dx_6, &dy_6);
            _S637 = _S639;
        }
        else
        {
            _S637 = false;
        }
        if(_S637)
        {
            int _S640 = lens_23->model_0;
            float3  neighbor_ray_2 = planar_normalize_0(point_10, lens_23->model_0);
            float3  back_2 = planar_inverse(r0_11, r1_11, r2_17, neighbor_ray_2 * make_float3 (b_9.x) - t_2);
            float2  returned_2;
            bool _S641 = planar_project_2(back_2, lens_23, &returned_2);
            float2  error_2 = returned_2 - (make_float2 (float(x_22), float(y_14)) + make_float2 (0.5f));
            float magnitude_2 = length_0(error_2);
            if(_S641)
            {
                _S637 = magnitude_2 < tau_2;
            }
            else
            {
                _S637 = false;
            }
            if(_S637)
            {
                float _S642 = weights_2.y;
                if(_S642 > 0.0f)
                {
                    _S637 = magnitude_2 > 0.00000999999974738f;
                }
                else
                {
                    _S637 = false;
                }
                if(_S637)
                {
                    *&((&losses_2)->y) = magnitude_2;
                    float3  _S643 = planar_project_vjp_2(back_2, lens_23, error_2 * make_float2 (_S642 / magnitude_2));
                    float3  v_hit_2 = planar_rotate(r0_11, r1_11, r2_17, _S643);
                    float3  _S644 = planar_project_vjp_2(point_10, other_5, make_float2 (dot_0(v_hit_2, neighbor_ray_2)) * make_float2 (dx_6.x, dy_6.x));
                    v_depth_2 = dot_0(direction_2, _S644 + planar_normalize_vjp_0(point_10, _S640, make_float3 (b_9.x) * v_hit_2));
                }
                else
                {
                    v_depth_2 = 0.0f;
                }
                float _S645 = weights_2.z;
                if(_S645 > 0.0f)
                {
                    float4  v_patch_2;
                    float _S646 = planar_ncc_2(reference_8, neighbor_5, rays_11, index_5, width_12, height_9, nw_5, nh_5, lens_23, other_5, float3 {plane_10.x, plane_10.y, plane_10.z}, plane_10.w, r0_11, r1_11, r2_17, &v_patch_2);
                    *&((&losses_2)->z) = _S646;
                    *gradient_12 = *gradient_12 + make_float4 (_S645) * v_patch_2;
                }
            }
            else
            {
                v_depth_2 = 0.0f;
            }
        }
        else
        {
            v_depth_2 = 0.0f;
        }
    }
    else
    {
        v_depth_2 = 0.0f;
    }
    float4  _S647 = *gradient_12 + make_float4 ((_S634 * make_float3 (_S633)).x, (_S634 * make_float3 (_S633)).y, (_S634 * make_float3 (_S633)).z, 1.0f) * make_float4 (v_depth_2 / - dot_0(float3 {plane_10.x, plane_10.y, plane_10.z}, _S634));
    *gradient_12 = _S647;
    if(!all_1(isfinite_0(_S647)))
    {
        *gradient_12 = _S631;
    }
    return losses_2 * weights_2;
}

inline __device__ float3  planar_loss_none(float2  * reference_9, float2  * neighbor_6, float2  * rays_12, int index_6, int width_13, int height_10, int nw_6, int nh_6, int model_8, float4  intrinsics_5, FixedArray<float, 1>  dist_5, float4  other_intrinsics_0, FixedArray<float, 1>  other_dist_0, float4  r0_12, float4  r1_12, float4  r2_18, float4  plane_11, float3  weights_3, float tau_3, float4  * gradient_13)
{
    FixedArray<float, 1>  _S648 = dist_5;
    PlanarLens_0 _S649 = PlanarLens_x24init_0(model_8, intrinsics_5, &_S648);
    FixedArray<float, 1>  _S650 = other_dist_0;
    PlanarLens_0 _S651 = PlanarLens_x24init_0(model_8, other_intrinsics_0, &_S650);
    PlanarLens_0 _S652 = _S649;
    PlanarLens_0 _S653 = _S651;
    float3  _S654 = planar_loss_0(reference_9, neighbor_6, rays_12, index_6, width_13, height_10, nw_6, nh_6, &_S652, &_S653, r0_12, r1_12, r2_18, plane_11, weights_3, tau_3, gradient_13);
    return _S654;
}

inline __device__ float2  planar_input_opencv(float4  plane_12, float2  pixel_17, int model_9, float4  intrinsics_6, FixedArray<float, 4>  dist_6, float4  r0_13, float4  r1_13, float4  r2_19, float alpha_4, float gray_4, bool valid_4, float2  * code_9)
{
    FixedArray<float, 4>  _S655 = dist_6;
    PlanarLens_1 _S656 = PlanarLens_x24init_1(model_9, intrinsics_6, &_S655);
    PlanarLens_1 _S657 = _S656;
    float2  _S658 = planar_input_1(plane_12, pixel_17, &_S657, r0_13, r1_13, r2_19, alpha_4, gray_4, valid_4, code_9);
    return _S658;
}

inline __device__ float3  planar_loss_opencv(float2  * reference_10, float2  * neighbor_7, float2  * rays_13, int index_7, int width_14, int height_11, int nw_7, int nh_7, int model_10, float4  intrinsics_7, FixedArray<float, 4>  dist_7, float4  other_intrinsics_1, FixedArray<float, 4>  other_dist_1, float4  r0_14, float4  r1_14, float4  r2_20, float4  plane_13, float3  weights_4, float tau_4, float4  * gradient_14)
{
    FixedArray<float, 4>  _S659 = dist_7;
    PlanarLens_1 _S660 = PlanarLens_x24init_1(model_10, intrinsics_7, &_S659);
    FixedArray<float, 4>  _S661 = other_dist_1;
    PlanarLens_1 _S662 = PlanarLens_x24init_1(model_10, other_intrinsics_1, &_S661);
    PlanarLens_1 _S663 = _S660;
    PlanarLens_1 _S664 = _S662;
    float3  _S665 = planar_loss_1(reference_10, neighbor_7, rays_13, index_7, width_14, height_11, nw_7, nh_7, &_S663, &_S664, r0_14, r1_14, r2_20, plane_13, weights_4, tau_4, gradient_14);
    return _S665;
}

inline __device__ float2  planar_input_prism(float4  plane_14, float2  pixel_18, int model_11, float4  intrinsics_8, FixedArray<float, 8>  dist_8, float4  r0_15, float4  r1_15, float4  r2_21, float alpha_5, float gray_5, bool valid_5, float2  * code_10)
{
    FixedArray<float, 8>  _S666 = dist_8;
    PlanarLens_2 _S667 = PlanarLens_x24init_2(model_11, intrinsics_8, &_S666);
    PlanarLens_2 _S668 = _S667;
    float2  _S669 = planar_input_2(plane_14, pixel_18, &_S668, r0_15, r1_15, r2_21, alpha_5, gray_5, valid_5, code_10);
    return _S669;
}

inline __device__ float3  planar_loss_prism(float2  * reference_11, float2  * neighbor_8, float2  * rays_14, int index_8, int width_15, int height_12, int nw_8, int nh_8, int model_12, float4  intrinsics_9, FixedArray<float, 8>  dist_9, float4  other_intrinsics_2, FixedArray<float, 8>  other_dist_2, float4  r0_16, float4  r1_16, float4  r2_22, float4  plane_15, float3  weights_5, float tau_5, float4  * gradient_15)
{
    FixedArray<float, 8>  _S670 = dist_9;
    PlanarLens_2 _S671 = PlanarLens_x24init_2(model_12, intrinsics_9, &_S670);
    FixedArray<float, 8>  _S672 = other_dist_2;
    PlanarLens_2 _S673 = PlanarLens_x24init_2(model_12, other_intrinsics_2, &_S672);
    PlanarLens_2 _S674 = _S671;
    PlanarLens_2 _S675 = _S673;
    float3  _S676 = planar_loss_2(reference_11, neighbor_8, rays_14, index_8, width_15, height_12, nw_8, nh_8, &_S674, &_S675, r0_16, r1_16, r2_22, plane_15, weights_5, tau_5, gradient_15);
    return _S676;
}

