#pragma once

#include "generated/slang.cuh"

inline __device__ Matrix<float, 3, 3>  transpose_0(Matrix<float, 3, 3>  x_0)
{
    Matrix<float, 3, 3>  result_0;
    int r_0 = int(0);
    for(;;)
    {
        if(r_0 < int(3))
        {
        }
        else
        {
            break;
        }
        int c_0 = int(0);
        for(;;)
        {
            if(c_0 < int(3))
            {
            }
            else
            {
                break;
            }
            *_slang_vector_get_element_ptr(((&result_0)->rows + (r_0)), c_0) = _slang_vector_get_element(x_0.rows[c_0], r_0);
            c_0 = c_0 + int(1);
        }
        r_0 = r_0 + int(1);
    }
    return result_0;
}

struct DiffPair_matrixx3Cfloatx2C3x2C3x3E_0
{
    Matrix<float, 3, 3>  primal_0;
    Matrix<float, 3, 3>  differential_0;
};

struct DiffPair_vectorx3Cfloatx2C3x3E_0
{
    float3  primal_0;
    float3  differential_0;
};

inline __device__ void _d_mul_0(DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 * left_0, DiffPair_vectorx3Cfloatx2C3x3E_0 * right_0, float3  dOut_0)
{
    float _S1 = (*left_0).primal_0.rows[int(0)].x * dOut_0.x;
    Matrix<float, 3, 3>  left_d_result_0;
    *&(((&left_d_result_0)->rows + (int(0)))->x) = (*right_0).primal_0.x * dOut_0.x;
    float sum_0 = _S1 + (*left_0).primal_0.rows[int(1)].x * dOut_0.y;
    *&(((&left_d_result_0)->rows + (int(1)))->x) = (*right_0).primal_0.x * dOut_0.y;
    float sum_1 = sum_0 + (*left_0).primal_0.rows[int(2)].x * dOut_0.z;
    *&(((&left_d_result_0)->rows + (int(2)))->x) = (*right_0).primal_0.x * dOut_0.z;
    float3  right_d_result_0;
    *&((&right_d_result_0)->x) = sum_1;
    float _S2 = (*left_0).primal_0.rows[int(0)].y * dOut_0.x;
    *&(((&left_d_result_0)->rows + (int(0)))->y) = (*right_0).primal_0.y * dOut_0.x;
    float sum_2 = _S2 + (*left_0).primal_0.rows[int(1)].y * dOut_0.y;
    *&(((&left_d_result_0)->rows + (int(1)))->y) = (*right_0).primal_0.y * dOut_0.y;
    float sum_3 = sum_2 + (*left_0).primal_0.rows[int(2)].y * dOut_0.z;
    *&(((&left_d_result_0)->rows + (int(2)))->y) = (*right_0).primal_0.y * dOut_0.z;
    *&((&right_d_result_0)->y) = sum_3;
    float _S3 = (*left_0).primal_0.rows[int(0)].z * dOut_0.x;
    *&(((&left_d_result_0)->rows + (int(0)))->z) = (*right_0).primal_0.z * dOut_0.x;
    float sum_4 = _S3 + (*left_0).primal_0.rows[int(1)].z * dOut_0.y;
    *&(((&left_d_result_0)->rows + (int(1)))->z) = (*right_0).primal_0.z * dOut_0.y;
    float sum_5 = sum_4 + (*left_0).primal_0.rows[int(2)].z * dOut_0.z;
    *&(((&left_d_result_0)->rows + (int(2)))->z) = (*right_0).primal_0.z * dOut_0.z;
    *&((&right_d_result_0)->z) = sum_5;
    left_0->primal_0 = (*left_0).primal_0;
    left_0->differential_0 = left_d_result_0;
    right_0->primal_0 = (*right_0).primal_0;
    right_0->differential_0 = right_d_result_0;
    return;
}

inline __device__ float3  mul_0(Matrix<float, 3, 3>  left_1, float3  right_1)
{
    float3  result_1;
    int i_0 = int(0);
    for(;;)
    {
        if(i_0 < int(3))
        {
        }
        else
        {
            break;
        }
        int j_0 = int(0);
        float sum_6 = 0.0f;
        for(;;)
        {
            if(j_0 < int(3))
            {
            }
            else
            {
                break;
            }
            float sum_7 = sum_6 + _slang_vector_get_element(left_1.rows[i_0], j_0) * _slang_vector_get_element(right_1, j_0);
            j_0 = j_0 + int(1);
            sum_6 = sum_7;
        }
        *_slang_vector_get_element_ptr(&result_1, i_0) = sum_6;
        i_0 = i_0 + int(1);
    }
    return result_1;
}

inline __device__ float3  max_0(float3  x_1, float3  y_0)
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
        *_slang_vector_get_element_ptr(&result_2, i_1) = (F32_max((_slang_vector_get_element(x_1, i_1)), (_slang_vector_get_element(y_0, i_1))));
        i_1 = i_1 + int(1);
    }
    return result_2;
}

inline __device__ float3  sh0_to_color(float3  mean_0, Matrix<float, 3, 3>  R_0, float3  t_0, float3  coeff_dc_0, float3  * coeffs_0)
{
    return max_0(make_float3 (0.282094806432724f) * coeff_dc_0 + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ float dot_0(float3  x_2, float3  y_1)
{
    int i_2 = int(0);
    float result_3 = 0.0f;
    for(;;)
    {
        if(i_2 < int(3))
        {
        }
        else
        {
            break;
        }
        float result_4 = result_3 + _slang_vector_get_element(x_2, i_2) * _slang_vector_get_element(y_1, i_2);
        i_2 = i_2 + int(1);
        result_3 = result_4;
    }
    return result_3;
}

inline __device__ void s_bwd_prop_mul_0(DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 * _S4, DiffPair_vectorx3Cfloatx2C3x3E_0 * _S5, float3  _S6)
{
    _d_mul_0(_S4, _S5, _S6);
    return;
}

inline __device__ void sh0_to_color_vjp_inplace(float3  mean_1, Matrix<float, 3, 3>  R_1, float3  t_1, float3  coeff_dc_1, float3  * coeffs_1, float3  v_colors_0, float3  * v_coeff_dc_0, float3  * v_coeffs_0, float3  * v_mean_0, Matrix<float, 3, 3>  * v_R_0, float3  * v_t_0)
{
    float3  colors_0 = make_float3 (0.282094806432724f) * coeff_dc_1;
    *v_coeff_dc_0 = *v_coeff_dc_0 + make_float3 (0.282094806432724f) * (v_colors_0 * make_float3 (float((colors_0.x) >= -0.5f), float((colors_0.y) >= -0.5f), float((colors_0.z) >= -0.5f)));
    float3  v_viewdir_0 = {};
    Matrix<float, 3, 3>  _S7 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S8;
    (&_S8)->primal_0 = transpose_0(R_1);
    (&_S8)->differential_0 = _S7;
    float3  _S9 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S10;
    (&_S10)->primal_0 = t_1;
    (&_S10)->differential_0 = _S9;
    s_bwd_prop_mul_0(&_S8, &_S10, v_viewdir_0);
    Matrix<float, 3, 3>  _S11 = transpose_0(_S8.differential_0);
    *v_mean_0 = *v_mean_0 + v_viewdir_0;
    *v_R_0 = *v_R_0 + _S11;
    *v_t_0 = *v_t_0 + _S10.differential_0;
    return;
}

inline __device__ void sh0_to_color_vjp_atomic(float3  mean_2, Matrix<float, 3, 3>  R_2, float3  t_2, float3  coeff_dc_2, float3  * coeffs_2, float3  v_colors_1, float3  * v_coeff_dc_1, float3  * v_coeffs_1, float3  * v_mean_1, Matrix<float, 3, 3>  * v_R_1, float3  * v_t_1)
{
    float3  colors_1 = make_float3 (0.282094806432724f) * coeff_dc_2;
    *v_coeff_dc_1 = *v_coeff_dc_1 + make_float3 (0.282094806432724f) * (v_colors_1 * make_float3 (float((colors_1.x) >= -0.5f), float((colors_1.y) >= -0.5f), float((colors_1.z) >= -0.5f)));
    float3  v_viewdir_1 = {};
    Matrix<float, 3, 3>  _S12 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S13;
    (&_S13)->primal_0 = transpose_0(R_2);
    (&_S13)->differential_0 = _S12;
    float3  _S14 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S15;
    (&_S15)->primal_0 = t_2;
    (&_S15)->differential_0 = _S14;
    s_bwd_prop_mul_0(&_S13, &_S15, v_viewdir_1);
    Matrix<float, 3, 3>  _S16 = transpose_0(_S13.differential_0);
    *v_mean_1 = *v_mean_1 + v_viewdir_1;
    *v_R_1 = *v_R_1 + _S16;
    *v_t_1 = *v_t_1 + _S15.differential_0;
    return;
}

inline __device__ float3  sh1_to_color(float3  mean_3, Matrix<float, 3, 3>  R_3, float3  t_3, float3  coeff_dc_3, float3  * coeffs_3)
{
    float3  _S17 = mean_3 + mul_0(transpose_0(R_3), t_3);
    float _S18 = _S17.x;
    float _S19 = _S17.y;
    float _S20 = _S17.z;
    float inv_norm_0 = (F32_rsqrt((_S18 * _S18 + _S19 * _S19 + _S20 * _S20)));
    return max_0(make_float3 (0.282094806432724f) * coeff_dc_3 + make_float3 (0.48860251903533936f) * (make_float3 (- (_S19 * inv_norm_0)) * *(coeffs_3 + int(0)) + make_float3 (_S20 * inv_norm_0) * *(coeffs_3 + int(1)) - make_float3 (_S18 * inv_norm_0) * *(coeffs_3 + int(2))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh1_to_color_vjp_inplace(float3  mean_4, Matrix<float, 3, 3>  R_4, float3  t_4, float3  coeff_dc_4, float3  * coeffs_4, float3  v_colors_2, float3  * v_coeff_dc_2, float3  * v_coeffs_2, float3  * v_mean_2, Matrix<float, 3, 3>  * v_R_2, float3  * v_t_2)
{
    Matrix<float, 3, 3>  _S21 = transpose_0(R_4);
    float3  _S22 = mean_4 + mul_0(_S21, t_4);
    float _S23 = _S22.x;
    float _S24 = _S22.y;
    float _S25 = _S22.z;
    float inv_norm_1 = (F32_rsqrt((_S23 * _S23 + _S24 * _S24 + _S25 * _S25)));
    float x_3 = _S23 * inv_norm_1;
    float y_2 = _S24 * inv_norm_1;
    float z_0 = _S25 * inv_norm_1;
    float3  * _S26 = coeffs_4 + int(0);
    float3  * _S27 = coeffs_4 + int(1);
    float3  * _S28 = coeffs_4 + int(2);
    float3  colors_2 = make_float3 (0.282094806432724f) * coeff_dc_4 + make_float3 (0.48860251903533936f) * (make_float3 (- y_2) * *_S26 + make_float3 (z_0) * *_S27 - make_float3 (x_3) * *_S28);
    float3  _S29 = v_colors_2 * make_float3 (float((colors_2.x) >= -0.5f), float((colors_2.y) >= -0.5f), float((colors_2.z) >= -0.5f));
    float3  v_viewdir_2 = {};
    *v_coeff_dc_2 = *v_coeff_dc_2 + make_float3 (0.282094806432724f) * _S29;
    float3  * _S30 = v_coeffs_2 + int(0);
    *_S30 = *_S30 + make_float3 (-0.48860251903533936f * y_2) * _S29;
    float3  * _S31 = v_coeffs_2 + int(1);
    *_S31 = *_S31 + make_float3 (0.48860251903533936f * z_0) * _S29;
    float3  * _S32 = v_coeffs_2 + int(2);
    *_S32 = *_S32 + make_float3 (-0.48860251903533936f * x_3) * _S29;
    float3  dir_n_0 = make_float3 (x_3, y_2, z_0);
    float3  v_dir_n_0 = make_float3 (-0.48860251903533936f * dot_0(*_S28, _S29), -0.48860251903533936f * dot_0(*_S26, _S29), 0.48860251903533936f * dot_0(*_S27, _S29));
    float3  v_viewdir_3 = v_viewdir_2 + (v_dir_n_0 - make_float3 (dot_0(v_dir_n_0, dir_n_0)) * dir_n_0) * make_float3 (inv_norm_1);
    Matrix<float, 3, 3>  _S33 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S34;
    (&_S34)->primal_0 = _S21;
    (&_S34)->differential_0 = _S33;
    float3  _S35 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S36;
    (&_S36)->primal_0 = t_4;
    (&_S36)->differential_0 = _S35;
    s_bwd_prop_mul_0(&_S34, &_S36, v_viewdir_3);
    Matrix<float, 3, 3>  _S37 = transpose_0(_S34.differential_0);
    *v_mean_2 = *v_mean_2 + v_viewdir_3;
    *v_R_2 = *v_R_2 + _S37;
    *v_t_2 = *v_t_2 + _S36.differential_0;
    return;
}

inline __device__ void sh1_to_color_vjp_atomic(float3  mean_5, Matrix<float, 3, 3>  R_5, float3  t_5, float3  coeff_dc_5, float3  * coeffs_5, float3  v_colors_3, float3  * v_coeff_dc_3, float3  * v_coeffs_3, float3  * v_mean_3, Matrix<float, 3, 3>  * v_R_3, float3  * v_t_3)
{
    Matrix<float, 3, 3>  _S38 = transpose_0(R_5);
    float3  _S39 = mean_5 + mul_0(_S38, t_5);
    float _S40 = _S39.x;
    float _S41 = _S39.y;
    float _S42 = _S39.z;
    float inv_norm_2 = (F32_rsqrt((_S40 * _S40 + _S41 * _S41 + _S42 * _S42)));
    float x_4 = _S40 * inv_norm_2;
    float y_3 = _S41 * inv_norm_2;
    float z_1 = _S42 * inv_norm_2;
    float3  * _S43 = coeffs_5 + int(0);
    float3  * _S44 = coeffs_5 + int(1);
    float3  * _S45 = coeffs_5 + int(2);
    float3  colors_3 = make_float3 (0.282094806432724f) * coeff_dc_5 + make_float3 (0.48860251903533936f) * (make_float3 (- y_3) * *_S43 + make_float3 (z_1) * *_S44 - make_float3 (x_4) * *_S45);
    float3  _S46 = v_colors_3 * make_float3 (float((colors_3.x) >= -0.5f), float((colors_3.y) >= -0.5f), float((colors_3.z) >= -0.5f));
    float3  v_viewdir_4 = {};
    *v_coeff_dc_3 = *v_coeff_dc_3 + make_float3 (0.282094806432724f) * _S46;
    float3  temp_0 = make_float3 (-0.48860251903533936f * y_3) * _S46;
    float _S47 = dot_0(temp_0, temp_0);
    bool _S48;
    if((F32_isfinite((_S47))))
    {
        _S48 = _S47 != 0.0f;
    }
    else
    {
        _S48 = false;
    }
    if(_S48)
    {
        float3  * _S49 = v_coeffs_3 + int(0);
        float _S50 = atomicAdd(&(_S49->x), temp_0.x);
        float _S51 = atomicAdd(&(_S49->y), temp_0.y);
        float _S52 = atomicAdd(&(_S49->z), temp_0.z);
    }
    float3  temp_1 = make_float3 (0.48860251903533936f * z_1) * _S46;
    float _S53 = dot_0(temp_1, temp_1);
    if((F32_isfinite((_S53))))
    {
        _S48 = _S53 != 0.0f;
    }
    else
    {
        _S48 = false;
    }
    if(_S48)
    {
        float3  * _S54 = v_coeffs_3 + int(1);
        float _S55 = atomicAdd(&(_S54->x), temp_1.x);
        float _S56 = atomicAdd(&(_S54->y), temp_1.y);
        float _S57 = atomicAdd(&(_S54->z), temp_1.z);
    }
    float3  temp_2 = make_float3 (-0.48860251903533936f * x_4) * _S46;
    float _S58 = dot_0(temp_2, temp_2);
    if((F32_isfinite((_S58))))
    {
        _S48 = _S58 != 0.0f;
    }
    else
    {
        _S48 = false;
    }
    if(_S48)
    {
        float3  * _S59 = v_coeffs_3 + int(2);
        float _S60 = atomicAdd(&(_S59->x), temp_2.x);
        float _S61 = atomicAdd(&(_S59->y), temp_2.y);
        float _S62 = atomicAdd(&(_S59->z), temp_2.z);
    }
    float3  dir_n_1 = make_float3 (x_4, y_3, z_1);
    float3  v_dir_n_1 = make_float3 (-0.48860251903533936f * dot_0(*_S45, _S46), -0.48860251903533936f * dot_0(*_S43, _S46), 0.48860251903533936f * dot_0(*_S44, _S46));
    float3  v_viewdir_5 = v_viewdir_4 + (v_dir_n_1 - make_float3 (dot_0(v_dir_n_1, dir_n_1)) * dir_n_1) * make_float3 (inv_norm_2);
    Matrix<float, 3, 3>  _S63 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S64;
    (&_S64)->primal_0 = _S38;
    (&_S64)->differential_0 = _S63;
    float3  _S65 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S66;
    (&_S66)->primal_0 = t_5;
    (&_S66)->differential_0 = _S65;
    s_bwd_prop_mul_0(&_S64, &_S66, v_viewdir_5);
    Matrix<float, 3, 3>  _S67 = transpose_0(_S64.differential_0);
    *v_mean_3 = *v_mean_3 + v_viewdir_5;
    *v_R_3 = *v_R_3 + _S67;
    *v_t_3 = *v_t_3 + _S66.differential_0;
    return;
}

inline __device__ float3  sh2_to_color(float3  mean_6, Matrix<float, 3, 3>  R_6, float3  t_6, float3  coeff_dc_6, float3  * coeffs_6)
{
    float3  _S68 = mean_6 + mul_0(transpose_0(R_6), t_6);
    float _S69 = _S68.x;
    float _S70 = _S68.y;
    float _S71 = _S68.z;
    float inv_norm_3 = (F32_rsqrt((_S69 * _S69 + _S70 * _S70 + _S71 * _S71)));
    float x_5 = _S69 * inv_norm_3;
    float y_4 = _S70 * inv_norm_3;
    float z_2 = _S71 * inv_norm_3;
    float fTmp0B_0 = -1.09254848957061768f * z_2;
    return max_0(make_float3 (0.282094806432724f) * coeff_dc_6 + make_float3 (0.48860251903533936f) * (make_float3 (- y_4) * *(coeffs_6 + int(0)) + make_float3 (z_2) * *(coeffs_6 + int(1)) - make_float3 (x_5) * *(coeffs_6 + int(2))) + (make_float3 (0.54627424478530884f * (2.0f * x_5 * y_4)) * *(coeffs_6 + int(3)) + make_float3 (fTmp0B_0 * y_4) * *(coeffs_6 + int(4)) + make_float3 (0.94617468118667603f * (z_2 * z_2) - 0.31539157032966614f) * *(coeffs_6 + int(5)) + make_float3 (fTmp0B_0 * x_5) * *(coeffs_6 + int(6)) + make_float3 (0.54627424478530884f * (x_5 * x_5 - y_4 * y_4)) * *(coeffs_6 + int(7))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh2_to_color_vjp_inplace(float3  mean_7, Matrix<float, 3, 3>  R_7, float3  t_7, float3  coeff_dc_7, float3  * coeffs_7, float3  v_colors_4, float3  * v_coeff_dc_4, float3  * v_coeffs_4, float3  * v_mean_4, Matrix<float, 3, 3>  * v_R_4, float3  * v_t_4)
{
    Matrix<float, 3, 3>  _S72 = transpose_0(R_7);
    float3  _S73 = mean_7 + mul_0(_S72, t_7);
    float _S74 = _S73.x;
    float _S75 = _S73.y;
    float _S76 = _S73.z;
    float inv_norm_4 = (F32_rsqrt((_S74 * _S74 + _S75 * _S75 + _S76 * _S76)));
    float x_6 = _S74 * inv_norm_4;
    float y_5 = _S75 * inv_norm_4;
    float z_3 = _S76 * inv_norm_4;
    float3  * _S77 = coeffs_7 + int(0);
    float3  * _S78 = coeffs_7 + int(1);
    float3  * _S79 = coeffs_7 + int(2);
    float fTmp0B_1 = -1.09254848957061768f * z_3;
    float _S80 = 2.0f * x_6;
    float pSH6_0 = 0.94617468118667603f * (z_3 * z_3) - 0.31539157032966614f;
    float pSH7_0 = fTmp0B_1 * x_6;
    float pSH5_0 = fTmp0B_1 * y_5;
    float pSH8_0 = 0.54627424478530884f * (x_6 * x_6 - y_5 * y_5);
    float pSH4_0 = 0.54627424478530884f * (_S80 * y_5);
    float3  * _S81 = coeffs_7 + int(3);
    float3  * _S82 = coeffs_7 + int(4);
    float3  * _S83 = coeffs_7 + int(5);
    float3  * _S84 = coeffs_7 + int(6);
    float3  * _S85 = coeffs_7 + int(7);
    float3  colors_4 = make_float3 (0.282094806432724f) * coeff_dc_7 + make_float3 (0.48860251903533936f) * (make_float3 (- y_5) * *_S77 + make_float3 (z_3) * *_S78 - make_float3 (x_6) * *_S79) + (make_float3 (pSH4_0) * *_S81 + make_float3 (pSH5_0) * *_S82 + make_float3 (pSH6_0) * *_S83 + make_float3 (pSH7_0) * *_S84 + make_float3 (pSH8_0) * *_S85);
    float3  _S86 = v_colors_4 * make_float3 (float((colors_4.x) >= -0.5f), float((colors_4.y) >= -0.5f), float((colors_4.z) >= -0.5f));
    *v_coeff_dc_4 = *v_coeff_dc_4 + make_float3 (0.282094806432724f) * _S86;
    float3  v_viewdir_6 = {};
    float3  * _S87 = v_coeffs_4 + int(0);
    *_S87 = *_S87 + make_float3 (-0.48860251903533936f * y_5) * _S86;
    float3  * _S88 = v_coeffs_4 + int(1);
    *_S88 = *_S88 + make_float3 (0.48860251903533936f * z_3) * _S86;
    float3  * _S89 = v_coeffs_4 + int(2);
    *_S89 = *_S89 + make_float3 (-0.48860251903533936f * x_6) * _S86;
    float _S90 = -0.48860251903533936f * dot_0(*_S79, _S86);
    float _S91 = -0.48860251903533936f * dot_0(*_S77, _S86);
    float _S92 = 0.48860251903533936f * dot_0(*_S78, _S86);
    float3  * _S93 = v_coeffs_4 + int(3);
    *_S93 = *_S93 + make_float3 (pSH4_0) * _S86;
    float3  * _S94 = v_coeffs_4 + int(4);
    *_S94 = *_S94 + make_float3 (pSH5_0) * _S86;
    float3  * _S95 = v_coeffs_4 + int(5);
    *_S95 = *_S95 + make_float3 (pSH6_0) * _S86;
    float3  * _S96 = v_coeffs_4 + int(6);
    *_S96 = *_S96 + make_float3 (pSH7_0) * _S86;
    float3  * _S97 = v_coeffs_4 + int(7);
    *_S97 = *_S97 + make_float3 (pSH8_0) * _S86;
    float pSH8_x_0 = 0.54627424478530884f * _S80;
    float3  dir_n_2 = make_float3 (x_6, y_5, z_3);
    float3  v_dir_n_2 = make_float3 (_S90 + dot_0(_S86, make_float3 (0.54627424478530884f * (2.0f * y_5)) * *_S81 + make_float3 (pSH8_x_0) * *_S85 + make_float3 (fTmp0B_1) * *_S84), _S91 + dot_0(_S86, make_float3 (pSH8_x_0) * *_S81 + make_float3 (0.54627424478530884f * (-2.0f * y_5)) * *_S85 + make_float3 (fTmp0B_1) * *_S82), _S92 + dot_0(_S86, make_float3 (1.89234936237335205f * z_3) * *_S83 + make_float3 (-1.09254848957061768f * x_6) * *_S84 + make_float3 (-1.09254848957061768f * y_5) * *_S82));
    float3  v_viewdir_7 = v_viewdir_6 + (v_dir_n_2 - make_float3 (dot_0(v_dir_n_2, dir_n_2)) * dir_n_2) * make_float3 (inv_norm_4);
    Matrix<float, 3, 3>  _S98 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S99;
    (&_S99)->primal_0 = _S72;
    (&_S99)->differential_0 = _S98;
    float3  _S100 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S101;
    (&_S101)->primal_0 = t_7;
    (&_S101)->differential_0 = _S100;
    s_bwd_prop_mul_0(&_S99, &_S101, v_viewdir_7);
    Matrix<float, 3, 3>  _S102 = transpose_0(_S99.differential_0);
    *v_mean_4 = *v_mean_4 + v_viewdir_7;
    *v_R_4 = *v_R_4 + _S102;
    *v_t_4 = *v_t_4 + _S101.differential_0;
    return;
}

inline __device__ void sh2_to_color_vjp_atomic(float3  mean_8, Matrix<float, 3, 3>  R_8, float3  t_8, float3  coeff_dc_8, float3  * coeffs_8, float3  v_colors_5, float3  * v_coeff_dc_5, float3  * v_coeffs_5, float3  * v_mean_5, Matrix<float, 3, 3>  * v_R_5, float3  * v_t_5)
{
    Matrix<float, 3, 3>  _S103 = transpose_0(R_8);
    float3  _S104 = mean_8 + mul_0(_S103, t_8);
    float _S105 = _S104.x;
    float _S106 = _S104.y;
    float _S107 = _S104.z;
    float inv_norm_5 = (F32_rsqrt((_S105 * _S105 + _S106 * _S106 + _S107 * _S107)));
    float x_7 = _S105 * inv_norm_5;
    float y_6 = _S106 * inv_norm_5;
    float z_4 = _S107 * inv_norm_5;
    float3  * _S108 = coeffs_8 + int(0);
    float3  * _S109 = coeffs_8 + int(1);
    float3  * _S110 = coeffs_8 + int(2);
    float fTmp0B_2 = -1.09254848957061768f * z_4;
    float _S111 = 2.0f * x_7;
    float pSH6_1 = 0.94617468118667603f * (z_4 * z_4) - 0.31539157032966614f;
    float pSH7_1 = fTmp0B_2 * x_7;
    float pSH5_1 = fTmp0B_2 * y_6;
    float pSH8_1 = 0.54627424478530884f * (x_7 * x_7 - y_6 * y_6);
    float pSH4_1 = 0.54627424478530884f * (_S111 * y_6);
    float3  * _S112 = coeffs_8 + int(3);
    float3  * _S113 = coeffs_8 + int(4);
    float3  * _S114 = coeffs_8 + int(5);
    float3  * _S115 = coeffs_8 + int(6);
    float3  * _S116 = coeffs_8 + int(7);
    float3  colors_5 = make_float3 (0.282094806432724f) * coeff_dc_8 + make_float3 (0.48860251903533936f) * (make_float3 (- y_6) * *_S108 + make_float3 (z_4) * *_S109 - make_float3 (x_7) * *_S110) + (make_float3 (pSH4_1) * *_S112 + make_float3 (pSH5_1) * *_S113 + make_float3 (pSH6_1) * *_S114 + make_float3 (pSH7_1) * *_S115 + make_float3 (pSH8_1) * *_S116);
    float3  _S117 = v_colors_5 * make_float3 (float((colors_5.x) >= -0.5f), float((colors_5.y) >= -0.5f), float((colors_5.z) >= -0.5f));
    *v_coeff_dc_5 = *v_coeff_dc_5 + make_float3 (0.282094806432724f) * _S117;
    float3  v_viewdir_8 = {};
    float3  temp_3 = make_float3 (-0.48860251903533936f * y_6) * _S117;
    float _S118 = dot_0(temp_3, temp_3);
    bool _S119;
    if((F32_isfinite((_S118))))
    {
        _S119 = _S118 != 0.0f;
    }
    else
    {
        _S119 = false;
    }
    if(_S119)
    {
        float3  * _S120 = v_coeffs_5 + int(0);
        float _S121 = atomicAdd(&(_S120->x), temp_3.x);
        float _S122 = atomicAdd(&(_S120->y), temp_3.y);
        float _S123 = atomicAdd(&(_S120->z), temp_3.z);
    }
    float3  temp_4 = make_float3 (0.48860251903533936f * z_4) * _S117;
    float _S124 = dot_0(temp_4, temp_4);
    if((F32_isfinite((_S124))))
    {
        _S119 = _S124 != 0.0f;
    }
    else
    {
        _S119 = false;
    }
    if(_S119)
    {
        float3  * _S125 = v_coeffs_5 + int(1);
        float _S126 = atomicAdd(&(_S125->x), temp_4.x);
        float _S127 = atomicAdd(&(_S125->y), temp_4.y);
        float _S128 = atomicAdd(&(_S125->z), temp_4.z);
    }
    float3  temp_5 = make_float3 (-0.48860251903533936f * x_7) * _S117;
    float _S129 = dot_0(temp_5, temp_5);
    if((F32_isfinite((_S129))))
    {
        _S119 = _S129 != 0.0f;
    }
    else
    {
        _S119 = false;
    }
    if(_S119)
    {
        float3  * _S130 = v_coeffs_5 + int(2);
        float _S131 = atomicAdd(&(_S130->x), temp_5.x);
        float _S132 = atomicAdd(&(_S130->y), temp_5.y);
        float _S133 = atomicAdd(&(_S130->z), temp_5.z);
    }
    float _S134 = -0.48860251903533936f * dot_0(*_S110, _S117);
    float _S135 = -0.48860251903533936f * dot_0(*_S108, _S117);
    float _S136 = 0.48860251903533936f * dot_0(*_S109, _S117);
    float3  temp_6 = make_float3 (pSH4_1) * _S117;
    float _S137 = dot_0(temp_6, temp_6);
    if((F32_isfinite((_S137))))
    {
        _S119 = _S137 != 0.0f;
    }
    else
    {
        _S119 = false;
    }
    if(_S119)
    {
        float3  * _S138 = v_coeffs_5 + int(3);
        float _S139 = atomicAdd(&(_S138->x), temp_6.x);
        float _S140 = atomicAdd(&(_S138->y), temp_6.y);
        float _S141 = atomicAdd(&(_S138->z), temp_6.z);
    }
    float3  temp_7 = make_float3 (pSH5_1) * _S117;
    float _S142 = dot_0(temp_7, temp_7);
    if((F32_isfinite((_S142))))
    {
        _S119 = _S142 != 0.0f;
    }
    else
    {
        _S119 = false;
    }
    if(_S119)
    {
        float3  * _S143 = v_coeffs_5 + int(4);
        float _S144 = atomicAdd(&(_S143->x), temp_7.x);
        float _S145 = atomicAdd(&(_S143->y), temp_7.y);
        float _S146 = atomicAdd(&(_S143->z), temp_7.z);
    }
    float3  temp_8 = make_float3 (pSH6_1) * _S117;
    float _S147 = dot_0(temp_8, temp_8);
    if((F32_isfinite((_S147))))
    {
        _S119 = _S147 != 0.0f;
    }
    else
    {
        _S119 = false;
    }
    if(_S119)
    {
        float3  * _S148 = v_coeffs_5 + int(5);
        float _S149 = atomicAdd(&(_S148->x), temp_8.x);
        float _S150 = atomicAdd(&(_S148->y), temp_8.y);
        float _S151 = atomicAdd(&(_S148->z), temp_8.z);
    }
    float3  temp_9 = make_float3 (pSH7_1) * _S117;
    float _S152 = dot_0(temp_9, temp_9);
    if((F32_isfinite((_S152))))
    {
        _S119 = _S152 != 0.0f;
    }
    else
    {
        _S119 = false;
    }
    if(_S119)
    {
        float3  * _S153 = v_coeffs_5 + int(6);
        float _S154 = atomicAdd(&(_S153->x), temp_9.x);
        float _S155 = atomicAdd(&(_S153->y), temp_9.y);
        float _S156 = atomicAdd(&(_S153->z), temp_9.z);
    }
    float3  temp_10 = make_float3 (pSH8_1) * _S117;
    float _S157 = dot_0(temp_10, temp_10);
    if((F32_isfinite((_S157))))
    {
        _S119 = _S157 != 0.0f;
    }
    else
    {
        _S119 = false;
    }
    if(_S119)
    {
        float3  * _S158 = v_coeffs_5 + int(7);
        float _S159 = atomicAdd(&(_S158->x), temp_10.x);
        float _S160 = atomicAdd(&(_S158->y), temp_10.y);
        float _S161 = atomicAdd(&(_S158->z), temp_10.z);
    }
    float pSH8_x_1 = 0.54627424478530884f * _S111;
    float3  dir_n_3 = make_float3 (x_7, y_6, z_4);
    float3  v_dir_n_3 = make_float3 (_S134 + dot_0(_S117, make_float3 (0.54627424478530884f * (2.0f * y_6)) * *_S112 + make_float3 (pSH8_x_1) * *_S116 + make_float3 (fTmp0B_2) * *_S115), _S135 + dot_0(_S117, make_float3 (pSH8_x_1) * *_S112 + make_float3 (0.54627424478530884f * (-2.0f * y_6)) * *_S116 + make_float3 (fTmp0B_2) * *_S113), _S136 + dot_0(_S117, make_float3 (1.89234936237335205f * z_4) * *_S114 + make_float3 (-1.09254848957061768f * x_7) * *_S115 + make_float3 (-1.09254848957061768f * y_6) * *_S113));
    float3  v_viewdir_9 = v_viewdir_8 + (v_dir_n_3 - make_float3 (dot_0(v_dir_n_3, dir_n_3)) * dir_n_3) * make_float3 (inv_norm_5);
    Matrix<float, 3, 3>  _S162 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S163;
    (&_S163)->primal_0 = _S103;
    (&_S163)->differential_0 = _S162;
    float3  _S164 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S165;
    (&_S165)->primal_0 = t_8;
    (&_S165)->differential_0 = _S164;
    s_bwd_prop_mul_0(&_S163, &_S165, v_viewdir_9);
    Matrix<float, 3, 3>  _S166 = transpose_0(_S163.differential_0);
    *v_mean_5 = *v_mean_5 + v_viewdir_9;
    *v_R_5 = *v_R_5 + _S166;
    *v_t_5 = *v_t_5 + _S165.differential_0;
    return;
}

inline __device__ float3  sh3_to_color(float3  mean_9, Matrix<float, 3, 3>  R_9, float3  t_9, float3  coeff_dc_9, float3  * coeffs_9)
{
    float3  _S167 = mean_9 + mul_0(transpose_0(R_9), t_9);
    float _S168 = _S167.x;
    float _S169 = _S167.y;
    float _S170 = _S167.z;
    float inv_norm_6 = (F32_rsqrt((_S168 * _S168 + _S169 * _S169 + _S170 * _S170)));
    float x_8 = _S168 * inv_norm_6;
    float y_7 = _S169 * inv_norm_6;
    float z_5 = _S170 * inv_norm_6;
    float z2_0 = z_5 * z_5;
    float fTmp0B_3 = -1.09254848957061768f * z_5;
    float fC1_0 = x_8 * x_8 - y_7 * y_7;
    float fS1_0 = 2.0f * x_8 * y_7;
    float fTmp0C_0 = -2.28522896766662598f * z2_0 + 0.4570457935333252f;
    float fTmp1B_0 = 1.44530570507049561f * z_5;
    return max_0(make_float3 (0.282094806432724f) * coeff_dc_9 + make_float3 (0.48860251903533936f) * (make_float3 (- y_7) * *(coeffs_9 + int(0)) + make_float3 (z_5) * *(coeffs_9 + int(1)) - make_float3 (x_8) * *(coeffs_9 + int(2))) + (make_float3 (0.54627424478530884f * fS1_0) * *(coeffs_9 + int(3)) + make_float3 (fTmp0B_3 * y_7) * *(coeffs_9 + int(4)) + make_float3 (0.94617468118667603f * z2_0 - 0.31539157032966614f) * *(coeffs_9 + int(5)) + make_float3 (fTmp0B_3 * x_8) * *(coeffs_9 + int(6)) + make_float3 (0.54627424478530884f * fC1_0) * *(coeffs_9 + int(7))) + (make_float3 (-0.59004360437393188f * (x_8 * fS1_0 + y_7 * fC1_0)) * *(coeffs_9 + int(8)) + make_float3 (fTmp1B_0 * fS1_0) * *(coeffs_9 + int(9)) + make_float3 (fTmp0C_0 * y_7) * *(coeffs_9 + int(10)) + make_float3 (z_5 * (1.86588168144226074f * z2_0 - 1.11952900886535645f)) * *(coeffs_9 + int(11)) + make_float3 (fTmp0C_0 * x_8) * *(coeffs_9 + int(12)) + make_float3 (fTmp1B_0 * fC1_0) * *(coeffs_9 + int(13)) + make_float3 (-0.59004360437393188f * (x_8 * fC1_0 - y_7 * fS1_0)) * *(coeffs_9 + int(14))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh3_to_color_vjp_inplace(float3  mean_10, Matrix<float, 3, 3>  R_10, float3  t_10, float3  coeff_dc_10, float3  * coeffs_10, float3  v_colors_6, float3  * v_coeff_dc_6, float3  * v_coeffs_6, float3  * v_mean_6, Matrix<float, 3, 3>  * v_R_6, float3  * v_t_6)
{
    Matrix<float, 3, 3>  _S171 = transpose_0(R_10);
    float3  _S172 = mean_10 + mul_0(_S171, t_10);
    float _S173 = _S172.x;
    float _S174 = _S172.y;
    float _S175 = _S172.z;
    float inv_norm_7 = (F32_rsqrt((_S173 * _S173 + _S174 * _S174 + _S175 * _S175)));
    float x_9 = _S173 * inv_norm_7;
    float y_8 = _S174 * inv_norm_7;
    float z_6 = _S175 * inv_norm_7;
    float3  * _S176 = coeffs_10 + int(0);
    float3  * _S177 = coeffs_10 + int(1);
    float3  * _S178 = coeffs_10 + int(2);
    float z2_1 = z_6 * z_6;
    float fTmp0B_4 = -1.09254848957061768f * z_6;
    float fC1_1 = x_9 * x_9 - y_8 * y_8;
    float _S179 = 2.0f * x_9;
    float fS1_1 = _S179 * y_8;
    float pSH6_2 = 0.94617468118667603f * z2_1 - 0.31539157032966614f;
    float pSH7_2 = fTmp0B_4 * x_9;
    float pSH5_2 = fTmp0B_4 * y_8;
    float pSH8_2 = 0.54627424478530884f * fC1_1;
    float pSH4_2 = 0.54627424478530884f * fS1_1;
    float3  * _S180 = coeffs_10 + int(3);
    float3  * _S181 = coeffs_10 + int(4);
    float3  * _S182 = coeffs_10 + int(5);
    float3  * _S183 = coeffs_10 + int(6);
    float3  * _S184 = coeffs_10 + int(7);
    float fTmp0C_1 = -2.28522896766662598f * z2_1 + 0.4570457935333252f;
    float fTmp1B_1 = 1.44530570507049561f * z_6;
    float pSH12_0 = z_6 * (1.86588168144226074f * z2_1 - 1.11952900886535645f);
    float pSH13_0 = fTmp0C_1 * x_9;
    float pSH11_0 = fTmp0C_1 * y_8;
    float pSH14_0 = fTmp1B_1 * fC1_1;
    float pSH10_0 = fTmp1B_1 * fS1_1;
    float pSH15_0 = -0.59004360437393188f * (x_9 * fC1_1 - y_8 * fS1_1);
    float pSH9_0 = -0.59004360437393188f * (x_9 * fS1_1 + y_8 * fC1_1);
    float3  * _S185 = coeffs_10 + int(8);
    float3  * _S186 = coeffs_10 + int(9);
    float3  * _S187 = coeffs_10 + int(10);
    float3  * _S188 = coeffs_10 + int(11);
    float3  * _S189 = coeffs_10 + int(12);
    float3  * _S190 = coeffs_10 + int(13);
    float3  * _S191 = coeffs_10 + int(14);
    float3  colors_6 = make_float3 (0.282094806432724f) * coeff_dc_10 + make_float3 (0.48860251903533936f) * (make_float3 (- y_8) * *_S176 + make_float3 (z_6) * *_S177 - make_float3 (x_9) * *_S178) + (make_float3 (pSH4_2) * *_S180 + make_float3 (pSH5_2) * *_S181 + make_float3 (pSH6_2) * *_S182 + make_float3 (pSH7_2) * *_S183 + make_float3 (pSH8_2) * *_S184) + (make_float3 (pSH9_0) * *_S185 + make_float3 (pSH10_0) * *_S186 + make_float3 (pSH11_0) * *_S187 + make_float3 (pSH12_0) * *_S188 + make_float3 (pSH13_0) * *_S189 + make_float3 (pSH14_0) * *_S190 + make_float3 (pSH15_0) * *_S191);
    float3  _S192 = v_colors_6 * make_float3 (float((colors_6.x) >= -0.5f), float((colors_6.y) >= -0.5f), float((colors_6.z) >= -0.5f));
    float3  v_viewdir_10 = {};
    *v_coeff_dc_6 = *v_coeff_dc_6 + make_float3 (0.282094806432724f) * _S192;
    float3  * _S193 = v_coeffs_6 + int(0);
    *_S193 = *_S193 + make_float3 (-0.48860251903533936f * y_8) * _S192;
    float3  * _S194 = v_coeffs_6 + int(1);
    *_S194 = *_S194 + make_float3 (0.48860251903533936f * z_6) * _S192;
    float3  * _S195 = v_coeffs_6 + int(2);
    *_S195 = *_S195 + make_float3 (-0.48860251903533936f * x_9) * _S192;
    float _S196 = -0.48860251903533936f * dot_0(*_S178, _S192);
    float _S197 = -0.48860251903533936f * dot_0(*_S176, _S192);
    float _S198 = 0.48860251903533936f * dot_0(*_S177, _S192);
    float3  * _S199 = v_coeffs_6 + int(3);
    *_S199 = *_S199 + make_float3 (pSH4_2) * _S192;
    float3  * _S200 = v_coeffs_6 + int(4);
    *_S200 = *_S200 + make_float3 (pSH5_2) * _S192;
    float3  * _S201 = v_coeffs_6 + int(5);
    *_S201 = *_S201 + make_float3 (pSH6_2) * _S192;
    float3  * _S202 = v_coeffs_6 + int(6);
    *_S202 = *_S202 + make_float3 (pSH7_2) * _S192;
    float3  * _S203 = v_coeffs_6 + int(7);
    *_S203 = *_S203 + make_float3 (pSH8_2) * _S192;
    float fC1_y_0 = -2.0f * y_8;
    float fS1_x_0 = 2.0f * y_8;
    float pSH8_x_2 = 0.54627424478530884f * _S179;
    float v_x_0 = _S196 + dot_0(_S192, make_float3 (0.54627424478530884f * fS1_x_0) * *_S180 + make_float3 (pSH8_x_2) * *_S184 + make_float3 (fTmp0B_4) * *_S183);
    float v_y_0 = _S197 + dot_0(_S192, make_float3 (pSH8_x_2) * *_S180 + make_float3 (0.54627424478530884f * fC1_y_0) * *_S184 + make_float3 (fTmp0B_4) * *_S181);
    float v_z_0 = _S198 + dot_0(_S192, make_float3 (1.89234936237335205f * z_6) * *_S182 + make_float3 (-1.09254848957061768f * x_9) * *_S183 + make_float3 (-1.09254848957061768f * y_8) * *_S181);
    float3  * _S204 = v_coeffs_6 + int(8);
    *_S204 = *_S204 + make_float3 (pSH9_0) * _S192;
    float3  * _S205 = v_coeffs_6 + int(9);
    *_S205 = *_S205 + make_float3 (pSH10_0) * _S192;
    float3  * _S206 = v_coeffs_6 + int(10);
    *_S206 = *_S206 + make_float3 (pSH11_0) * _S192;
    float3  * _S207 = v_coeffs_6 + int(11);
    *_S207 = *_S207 + make_float3 (pSH12_0) * _S192;
    float3  * _S208 = v_coeffs_6 + int(12);
    *_S208 = *_S208 + make_float3 (pSH13_0) * _S192;
    float3  * _S209 = v_coeffs_6 + int(13);
    *_S209 = *_S209 + make_float3 (pSH14_0) * _S192;
    float3  * _S210 = v_coeffs_6 + int(14);
    *_S210 = *_S210 + make_float3 (pSH15_0) * _S192;
    float fTmp0C_z_0 = -4.57045793533325195f * z_6;
    float _S211 = x_9 * _S179;
    float _S212 = y_8 * _S179;
    float pSH14_x_0 = fTmp1B_1 * _S179;
    float3  dir_n_4 = make_float3 (x_9, y_8, z_6);
    float3  v_dir_n_4 = make_float3 (v_x_0 + dot_0(_S192, make_float3 (-0.59004360437393188f * (fS1_1 + x_9 * fS1_x_0 + _S212)) * *_S185 + make_float3 (-0.59004360437393188f * (fC1_1 + _S211 - y_8 * fS1_x_0)) * *_S191 + make_float3 (fTmp1B_1 * fS1_x_0) * *_S186 + make_float3 (pSH14_x_0) * *_S190 + make_float3 (fTmp0C_1) * *_S189), v_y_0 + dot_0(_S192, make_float3 (-0.59004360437393188f * (_S211 + fC1_1 + y_8 * fC1_y_0)) * *_S185 + make_float3 (-0.59004360437393188f * (x_9 * fC1_y_0 - fS1_1 - _S212)) * *_S191 + make_float3 (pSH14_x_0) * *_S186 + make_float3 (fTmp1B_1 * fC1_y_0) * *_S190 + make_float3 (fTmp0C_1) * *_S187), v_z_0 + dot_0(_S192, make_float3 (5.59764480590820312f * z2_1 - 1.11952900886535645f) * *_S188 + make_float3 (fTmp0C_z_0 * x_9) * *_S189 + make_float3 (fTmp0C_z_0 * y_8) * *_S187 + make_float3 (1.44530570507049561f * fC1_1) * *_S190 + make_float3 (1.44530570507049561f * fS1_1) * *_S186));
    float3  v_viewdir_11 = v_viewdir_10 + (v_dir_n_4 - make_float3 (dot_0(v_dir_n_4, dir_n_4)) * dir_n_4) * make_float3 (inv_norm_7);
    Matrix<float, 3, 3>  _S213 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S214;
    (&_S214)->primal_0 = _S171;
    (&_S214)->differential_0 = _S213;
    float3  _S215 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S216;
    (&_S216)->primal_0 = t_10;
    (&_S216)->differential_0 = _S215;
    s_bwd_prop_mul_0(&_S214, &_S216, v_viewdir_11);
    Matrix<float, 3, 3>  _S217 = transpose_0(_S214.differential_0);
    *v_mean_6 = *v_mean_6 + v_viewdir_11;
    *v_R_6 = *v_R_6 + _S217;
    *v_t_6 = *v_t_6 + _S216.differential_0;
    return;
}

inline __device__ void sh3_to_color_vjp_atomic(float3  mean_11, Matrix<float, 3, 3>  R_11, float3  t_11, float3  coeff_dc_11, float3  * coeffs_11, float3  v_colors_7, float3  * v_coeff_dc_7, float3  * v_coeffs_7, float3  * v_mean_7, Matrix<float, 3, 3>  * v_R_7, float3  * v_t_7)
{
    Matrix<float, 3, 3>  _S218 = transpose_0(R_11);
    float3  _S219 = mean_11 + mul_0(_S218, t_11);
    float _S220 = _S219.x;
    float _S221 = _S219.y;
    float _S222 = _S219.z;
    float inv_norm_8 = (F32_rsqrt((_S220 * _S220 + _S221 * _S221 + _S222 * _S222)));
    float x_10 = _S220 * inv_norm_8;
    float y_9 = _S221 * inv_norm_8;
    float z_7 = _S222 * inv_norm_8;
    float3  * _S223 = coeffs_11 + int(0);
    float3  * _S224 = coeffs_11 + int(1);
    float3  * _S225 = coeffs_11 + int(2);
    float z2_2 = z_7 * z_7;
    float fTmp0B_5 = -1.09254848957061768f * z_7;
    float fC1_2 = x_10 * x_10 - y_9 * y_9;
    float _S226 = 2.0f * x_10;
    float fS1_2 = _S226 * y_9;
    float pSH6_3 = 0.94617468118667603f * z2_2 - 0.31539157032966614f;
    float pSH7_3 = fTmp0B_5 * x_10;
    float pSH5_3 = fTmp0B_5 * y_9;
    float pSH8_3 = 0.54627424478530884f * fC1_2;
    float pSH4_3 = 0.54627424478530884f * fS1_2;
    float3  * _S227 = coeffs_11 + int(3);
    float3  * _S228 = coeffs_11 + int(4);
    float3  * _S229 = coeffs_11 + int(5);
    float3  * _S230 = coeffs_11 + int(6);
    float3  * _S231 = coeffs_11 + int(7);
    float fTmp0C_2 = -2.28522896766662598f * z2_2 + 0.4570457935333252f;
    float fTmp1B_2 = 1.44530570507049561f * z_7;
    float pSH12_1 = z_7 * (1.86588168144226074f * z2_2 - 1.11952900886535645f);
    float pSH13_1 = fTmp0C_2 * x_10;
    float pSH11_1 = fTmp0C_2 * y_9;
    float pSH14_1 = fTmp1B_2 * fC1_2;
    float pSH10_1 = fTmp1B_2 * fS1_2;
    float pSH15_1 = -0.59004360437393188f * (x_10 * fC1_2 - y_9 * fS1_2);
    float pSH9_1 = -0.59004360437393188f * (x_10 * fS1_2 + y_9 * fC1_2);
    float3  * _S232 = coeffs_11 + int(8);
    float3  * _S233 = coeffs_11 + int(9);
    float3  * _S234 = coeffs_11 + int(10);
    float3  * _S235 = coeffs_11 + int(11);
    float3  * _S236 = coeffs_11 + int(12);
    float3  * _S237 = coeffs_11 + int(13);
    float3  * _S238 = coeffs_11 + int(14);
    float3  colors_7 = make_float3 (0.282094806432724f) * coeff_dc_11 + make_float3 (0.48860251903533936f) * (make_float3 (- y_9) * *_S223 + make_float3 (z_7) * *_S224 - make_float3 (x_10) * *_S225) + (make_float3 (pSH4_3) * *_S227 + make_float3 (pSH5_3) * *_S228 + make_float3 (pSH6_3) * *_S229 + make_float3 (pSH7_3) * *_S230 + make_float3 (pSH8_3) * *_S231) + (make_float3 (pSH9_1) * *_S232 + make_float3 (pSH10_1) * *_S233 + make_float3 (pSH11_1) * *_S234 + make_float3 (pSH12_1) * *_S235 + make_float3 (pSH13_1) * *_S236 + make_float3 (pSH14_1) * *_S237 + make_float3 (pSH15_1) * *_S238);
    float3  _S239 = v_colors_7 * make_float3 (float((colors_7.x) >= -0.5f), float((colors_7.y) >= -0.5f), float((colors_7.z) >= -0.5f));
    float3  v_viewdir_12 = {};
    *v_coeff_dc_7 = *v_coeff_dc_7 + make_float3 (0.282094806432724f) * _S239;
    float3  temp_11 = make_float3 (-0.48860251903533936f * y_9) * _S239;
    float _S240 = dot_0(temp_11, temp_11);
    bool _S241;
    if((F32_isfinite((_S240))))
    {
        _S241 = _S240 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S242 = v_coeffs_7 + int(0);
        float _S243 = atomicAdd(&(_S242->x), temp_11.x);
        float _S244 = atomicAdd(&(_S242->y), temp_11.y);
        float _S245 = atomicAdd(&(_S242->z), temp_11.z);
    }
    float3  temp_12 = make_float3 (0.48860251903533936f * z_7) * _S239;
    float _S246 = dot_0(temp_12, temp_12);
    if((F32_isfinite((_S246))))
    {
        _S241 = _S246 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S247 = v_coeffs_7 + int(1);
        float _S248 = atomicAdd(&(_S247->x), temp_12.x);
        float _S249 = atomicAdd(&(_S247->y), temp_12.y);
        float _S250 = atomicAdd(&(_S247->z), temp_12.z);
    }
    float3  temp_13 = make_float3 (-0.48860251903533936f * x_10) * _S239;
    float _S251 = dot_0(temp_13, temp_13);
    if((F32_isfinite((_S251))))
    {
        _S241 = _S251 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S252 = v_coeffs_7 + int(2);
        float _S253 = atomicAdd(&(_S252->x), temp_13.x);
        float _S254 = atomicAdd(&(_S252->y), temp_13.y);
        float _S255 = atomicAdd(&(_S252->z), temp_13.z);
    }
    float _S256 = -0.48860251903533936f * dot_0(*_S225, _S239);
    float _S257 = -0.48860251903533936f * dot_0(*_S223, _S239);
    float _S258 = 0.48860251903533936f * dot_0(*_S224, _S239);
    float3  temp_14 = make_float3 (pSH4_3) * _S239;
    float _S259 = dot_0(temp_14, temp_14);
    if((F32_isfinite((_S259))))
    {
        _S241 = _S259 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S260 = v_coeffs_7 + int(3);
        float _S261 = atomicAdd(&(_S260->x), temp_14.x);
        float _S262 = atomicAdd(&(_S260->y), temp_14.y);
        float _S263 = atomicAdd(&(_S260->z), temp_14.z);
    }
    float3  temp_15 = make_float3 (pSH5_3) * _S239;
    float _S264 = dot_0(temp_15, temp_15);
    if((F32_isfinite((_S264))))
    {
        _S241 = _S264 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S265 = v_coeffs_7 + int(4);
        float _S266 = atomicAdd(&(_S265->x), temp_15.x);
        float _S267 = atomicAdd(&(_S265->y), temp_15.y);
        float _S268 = atomicAdd(&(_S265->z), temp_15.z);
    }
    float3  temp_16 = make_float3 (pSH6_3) * _S239;
    float _S269 = dot_0(temp_16, temp_16);
    if((F32_isfinite((_S269))))
    {
        _S241 = _S269 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S270 = v_coeffs_7 + int(5);
        float _S271 = atomicAdd(&(_S270->x), temp_16.x);
        float _S272 = atomicAdd(&(_S270->y), temp_16.y);
        float _S273 = atomicAdd(&(_S270->z), temp_16.z);
    }
    float3  temp_17 = make_float3 (pSH7_3) * _S239;
    float _S274 = dot_0(temp_17, temp_17);
    if((F32_isfinite((_S274))))
    {
        _S241 = _S274 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S275 = v_coeffs_7 + int(6);
        float _S276 = atomicAdd(&(_S275->x), temp_17.x);
        float _S277 = atomicAdd(&(_S275->y), temp_17.y);
        float _S278 = atomicAdd(&(_S275->z), temp_17.z);
    }
    float3  temp_18 = make_float3 (pSH8_3) * _S239;
    float _S279 = dot_0(temp_18, temp_18);
    if((F32_isfinite((_S279))))
    {
        _S241 = _S279 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S280 = v_coeffs_7 + int(7);
        float _S281 = atomicAdd(&(_S280->x), temp_18.x);
        float _S282 = atomicAdd(&(_S280->y), temp_18.y);
        float _S283 = atomicAdd(&(_S280->z), temp_18.z);
    }
    float fC1_y_1 = -2.0f * y_9;
    float fS1_x_1 = 2.0f * y_9;
    float pSH8_x_3 = 0.54627424478530884f * _S226;
    float v_x_1 = _S256 + dot_0(_S239, make_float3 (0.54627424478530884f * fS1_x_1) * *_S227 + make_float3 (pSH8_x_3) * *_S231 + make_float3 (fTmp0B_5) * *_S230);
    float v_y_1 = _S257 + dot_0(_S239, make_float3 (pSH8_x_3) * *_S227 + make_float3 (0.54627424478530884f * fC1_y_1) * *_S231 + make_float3 (fTmp0B_5) * *_S228);
    float v_z_1 = _S258 + dot_0(_S239, make_float3 (1.89234936237335205f * z_7) * *_S229 + make_float3 (-1.09254848957061768f * x_10) * *_S230 + make_float3 (-1.09254848957061768f * y_9) * *_S228);
    float3  temp_19 = make_float3 (pSH9_1) * _S239;
    float _S284 = dot_0(temp_19, temp_19);
    if((F32_isfinite((_S284))))
    {
        _S241 = _S284 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S285 = v_coeffs_7 + int(8);
        float _S286 = atomicAdd(&(_S285->x), temp_19.x);
        float _S287 = atomicAdd(&(_S285->y), temp_19.y);
        float _S288 = atomicAdd(&(_S285->z), temp_19.z);
    }
    float3  temp_20 = make_float3 (pSH10_1) * _S239;
    float _S289 = dot_0(temp_20, temp_20);
    if((F32_isfinite((_S289))))
    {
        _S241 = _S289 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S290 = v_coeffs_7 + int(9);
        float _S291 = atomicAdd(&(_S290->x), temp_20.x);
        float _S292 = atomicAdd(&(_S290->y), temp_20.y);
        float _S293 = atomicAdd(&(_S290->z), temp_20.z);
    }
    float3  temp_21 = make_float3 (pSH11_1) * _S239;
    float _S294 = dot_0(temp_21, temp_21);
    if((F32_isfinite((_S294))))
    {
        _S241 = _S294 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S295 = v_coeffs_7 + int(10);
        float _S296 = atomicAdd(&(_S295->x), temp_21.x);
        float _S297 = atomicAdd(&(_S295->y), temp_21.y);
        float _S298 = atomicAdd(&(_S295->z), temp_21.z);
    }
    float3  temp_22 = make_float3 (pSH12_1) * _S239;
    float _S299 = dot_0(temp_22, temp_22);
    if((F32_isfinite((_S299))))
    {
        _S241 = _S299 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S300 = v_coeffs_7 + int(11);
        float _S301 = atomicAdd(&(_S300->x), temp_22.x);
        float _S302 = atomicAdd(&(_S300->y), temp_22.y);
        float _S303 = atomicAdd(&(_S300->z), temp_22.z);
    }
    float3  temp_23 = make_float3 (pSH13_1) * _S239;
    float _S304 = dot_0(temp_23, temp_23);
    if((F32_isfinite((_S304))))
    {
        _S241 = _S304 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S305 = v_coeffs_7 + int(12);
        float _S306 = atomicAdd(&(_S305->x), temp_23.x);
        float _S307 = atomicAdd(&(_S305->y), temp_23.y);
        float _S308 = atomicAdd(&(_S305->z), temp_23.z);
    }
    float3  temp_24 = make_float3 (pSH14_1) * _S239;
    float _S309 = dot_0(temp_24, temp_24);
    if((F32_isfinite((_S309))))
    {
        _S241 = _S309 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S310 = v_coeffs_7 + int(13);
        float _S311 = atomicAdd(&(_S310->x), temp_24.x);
        float _S312 = atomicAdd(&(_S310->y), temp_24.y);
        float _S313 = atomicAdd(&(_S310->z), temp_24.z);
    }
    float3  temp_25 = make_float3 (pSH15_1) * _S239;
    float _S314 = dot_0(temp_25, temp_25);
    if((F32_isfinite((_S314))))
    {
        _S241 = _S314 != 0.0f;
    }
    else
    {
        _S241 = false;
    }
    if(_S241)
    {
        float3  * _S315 = v_coeffs_7 + int(14);
        float _S316 = atomicAdd(&(_S315->x), temp_25.x);
        float _S317 = atomicAdd(&(_S315->y), temp_25.y);
        float _S318 = atomicAdd(&(_S315->z), temp_25.z);
    }
    float fTmp0C_z_1 = -4.57045793533325195f * z_7;
    float _S319 = x_10 * _S226;
    float _S320 = y_9 * _S226;
    float pSH14_x_1 = fTmp1B_2 * _S226;
    float3  dir_n_5 = make_float3 (x_10, y_9, z_7);
    float3  v_dir_n_5 = make_float3 (v_x_1 + dot_0(_S239, make_float3 (-0.59004360437393188f * (fS1_2 + x_10 * fS1_x_1 + _S320)) * *_S232 + make_float3 (-0.59004360437393188f * (fC1_2 + _S319 - y_9 * fS1_x_1)) * *_S238 + make_float3 (fTmp1B_2 * fS1_x_1) * *_S233 + make_float3 (pSH14_x_1) * *_S237 + make_float3 (fTmp0C_2) * *_S236), v_y_1 + dot_0(_S239, make_float3 (-0.59004360437393188f * (_S319 + fC1_2 + y_9 * fC1_y_1)) * *_S232 + make_float3 (-0.59004360437393188f * (x_10 * fC1_y_1 - fS1_2 - _S320)) * *_S238 + make_float3 (pSH14_x_1) * *_S233 + make_float3 (fTmp1B_2 * fC1_y_1) * *_S237 + make_float3 (fTmp0C_2) * *_S234), v_z_1 + dot_0(_S239, make_float3 (5.59764480590820312f * z2_2 - 1.11952900886535645f) * *_S235 + make_float3 (fTmp0C_z_1 * x_10) * *_S236 + make_float3 (fTmp0C_z_1 * y_9) * *_S234 + make_float3 (1.44530570507049561f * fC1_2) * *_S237 + make_float3 (1.44530570507049561f * fS1_2) * *_S233));
    float3  v_viewdir_13 = v_viewdir_12 + (v_dir_n_5 - make_float3 (dot_0(v_dir_n_5, dir_n_5)) * dir_n_5) * make_float3 (inv_norm_8);
    Matrix<float, 3, 3>  _S321 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S322;
    (&_S322)->primal_0 = _S218;
    (&_S322)->differential_0 = _S321;
    float3  _S323 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S324;
    (&_S324)->primal_0 = t_11;
    (&_S324)->differential_0 = _S323;
    s_bwd_prop_mul_0(&_S322, &_S324, v_viewdir_13);
    Matrix<float, 3, 3>  _S325 = transpose_0(_S322.differential_0);
    *v_mean_7 = *v_mean_7 + v_viewdir_13;
    *v_R_7 = *v_R_7 + _S325;
    *v_t_7 = *v_t_7 + _S324.differential_0;
    return;
}

inline __device__ float3  sh4_to_color(float3  mean_12, Matrix<float, 3, 3>  R_12, float3  t_12, float3  coeff_dc_12, float3  * coeffs_12)
{
    float3  _S326 = mean_12 + mul_0(transpose_0(R_12), t_12);
    float _S327 = _S326.x;
    float _S328 = _S326.y;
    float _S329 = _S326.z;
    float inv_norm_9 = (F32_rsqrt((_S327 * _S327 + _S328 * _S328 + _S329 * _S329)));
    float x_11 = _S327 * inv_norm_9;
    float y_10 = _S328 * inv_norm_9;
    float z_8 = _S329 * inv_norm_9;
    float z2_3 = z_8 * z_8;
    float fTmp0B_6 = -1.09254848957061768f * z_8;
    float fC1_3 = x_11 * x_11 - y_10 * y_10;
    float fS1_3 = 2.0f * x_11 * y_10;
    float pSH6_4 = 0.94617468118667603f * z2_3 - 0.31539157032966614f;
    float fTmp0C_3 = -2.28522896766662598f * z2_3 + 0.4570457935333252f;
    float fTmp1B_3 = 1.44530570507049561f * z_8;
    float fC2_0 = x_11 * fC1_3 - y_10 * fS1_3;
    float fS2_0 = x_11 * fS1_3 + y_10 * fC1_3;
    float pSH12_2 = z_8 * (1.86588168144226074f * z2_3 - 1.11952900886535645f);
    float fTmp0D_0 = z_8 * (-4.68332576751708984f * z2_3 + 2.00713968276977539f);
    float fTmp1C_0 = 3.31161141395568848f * z2_3 - 0.47308734059333801f;
    float fTmp2B_0 = -1.77013075351715088f * z_8;
    return max_0(make_float3 (0.282094806432724f) * coeff_dc_12 + make_float3 (0.48860251903533936f) * (make_float3 (- y_10) * *(coeffs_12 + int(0)) + make_float3 (z_8) * *(coeffs_12 + int(1)) - make_float3 (x_11) * *(coeffs_12 + int(2))) + (make_float3 (0.54627424478530884f * fS1_3) * *(coeffs_12 + int(3)) + make_float3 (fTmp0B_6 * y_10) * *(coeffs_12 + int(4)) + make_float3 (pSH6_4) * *(coeffs_12 + int(5)) + make_float3 (fTmp0B_6 * x_11) * *(coeffs_12 + int(6)) + make_float3 (0.54627424478530884f * fC1_3) * *(coeffs_12 + int(7))) + (make_float3 (-0.59004360437393188f * fS2_0) * *(coeffs_12 + int(8)) + make_float3 (fTmp1B_3 * fS1_3) * *(coeffs_12 + int(9)) + make_float3 (fTmp0C_3 * y_10) * *(coeffs_12 + int(10)) + make_float3 (pSH12_2) * *(coeffs_12 + int(11)) + make_float3 (fTmp0C_3 * x_11) * *(coeffs_12 + int(12)) + make_float3 (fTmp1B_3 * fC1_3) * *(coeffs_12 + int(13)) + make_float3 (-0.59004360437393188f * fC2_0) * *(coeffs_12 + int(14))) + (make_float3 (0.62583571672439575f * (x_11 * fS2_0 + y_10 * fC2_0)) * *(coeffs_12 + int(15)) + make_float3 (fTmp2B_0 * fS2_0) * *(coeffs_12 + int(16)) + make_float3 (fTmp1C_0 * fS1_3) * *(coeffs_12 + int(17)) + make_float3 (fTmp0D_0 * y_10) * *(coeffs_12 + int(18)) + make_float3 (1.9843134880065918f * z_8 * pSH12_2 - 1.00623059272766113f * pSH6_4) * *(coeffs_12 + int(19)) + make_float3 (fTmp0D_0 * x_11) * *(coeffs_12 + int(20)) + make_float3 (fTmp1C_0 * fC1_3) * *(coeffs_12 + int(21)) + make_float3 (fTmp2B_0 * fC2_0) * *(coeffs_12 + int(22)) + make_float3 (0.62583571672439575f * (x_11 * fC2_0 - y_10 * fS2_0)) * *(coeffs_12 + int(23))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh4_to_color_vjp_inplace(float3  mean_13, Matrix<float, 3, 3>  R_13, float3  t_13, float3  coeff_dc_13, float3  * coeffs_13, float3  v_colors_8, float3  * v_coeff_dc_8, float3  * v_coeffs_8, float3  * v_mean_8, Matrix<float, 3, 3>  * v_R_8, float3  * v_t_8)
{
    Matrix<float, 3, 3>  _S330 = transpose_0(R_13);
    float3  _S331 = mean_13 + mul_0(_S330, t_13);
    float _S332 = _S331.x;
    float _S333 = _S331.y;
    float _S334 = _S331.z;
    float inv_norm_10 = (F32_rsqrt((_S332 * _S332 + _S333 * _S333 + _S334 * _S334)));
    float x_12 = _S332 * inv_norm_10;
    float y_11 = _S333 * inv_norm_10;
    float z_9 = _S334 * inv_norm_10;
    float3  * _S335 = coeffs_13 + int(0);
    float3  * _S336 = coeffs_13 + int(1);
    float3  * _S337 = coeffs_13 + int(2);
    float z2_4 = z_9 * z_9;
    float fTmp0B_7 = -1.09254848957061768f * z_9;
    float fC1_4 = x_12 * x_12 - y_11 * y_11;
    float _S338 = 2.0f * x_12;
    float fS1_4 = _S338 * y_11;
    float pSH6_5 = 0.94617468118667603f * z2_4 - 0.31539157032966614f;
    float pSH7_4 = fTmp0B_7 * x_12;
    float pSH5_4 = fTmp0B_7 * y_11;
    float pSH8_4 = 0.54627424478530884f * fC1_4;
    float pSH4_4 = 0.54627424478530884f * fS1_4;
    float3  * _S339 = coeffs_13 + int(3);
    float3  * _S340 = coeffs_13 + int(4);
    float3  * _S341 = coeffs_13 + int(5);
    float3  * _S342 = coeffs_13 + int(6);
    float3  * _S343 = coeffs_13 + int(7);
    float fTmp0C_4 = -2.28522896766662598f * z2_4 + 0.4570457935333252f;
    float fTmp1B_4 = 1.44530570507049561f * z_9;
    float fC2_1 = x_12 * fC1_4 - y_11 * fS1_4;
    float fS2_1 = x_12 * fS1_4 + y_11 * fC1_4;
    float pSH12_3 = z_9 * (1.86588168144226074f * z2_4 - 1.11952900886535645f);
    float pSH13_2 = fTmp0C_4 * x_12;
    float pSH11_2 = fTmp0C_4 * y_11;
    float pSH14_2 = fTmp1B_4 * fC1_4;
    float pSH10_2 = fTmp1B_4 * fS1_4;
    float pSH15_2 = -0.59004360437393188f * fC2_1;
    float pSH9_2 = -0.59004360437393188f * fS2_1;
    float3  * _S344 = coeffs_13 + int(8);
    float3  * _S345 = coeffs_13 + int(9);
    float3  * _S346 = coeffs_13 + int(10);
    float3  * _S347 = coeffs_13 + int(11);
    float3  * _S348 = coeffs_13 + int(12);
    float3  * _S349 = coeffs_13 + int(13);
    float3  * _S350 = coeffs_13 + int(14);
    float fTmp0D_1 = z_9 * (-4.68332576751708984f * z2_4 + 2.00713968276977539f);
    float fTmp1C_1 = 3.31161141395568848f * z2_4 - 0.47308734059333801f;
    float fTmp2B_1 = -1.77013075351715088f * z_9;
    float _S351 = 1.9843134880065918f * z_9 * pSH12_3;
    float pSH21_0 = fTmp0D_1 * x_12;
    float pSH19_0 = fTmp0D_1 * y_11;
    float pSH22_0 = fTmp1C_1 * fC1_4;
    float pSH18_0 = fTmp1C_1 * fS1_4;
    float pSH23_0 = fTmp2B_1 * fC2_1;
    float pSH17_0 = fTmp2B_1 * fS2_1;
    float pSH24_0 = 0.62583571672439575f * (x_12 * fC2_1 - y_11 * fS2_1);
    float pSH16_0 = 0.62583571672439575f * (x_12 * fS2_1 + y_11 * fC2_1);
    float3  * _S352 = coeffs_13 + int(15);
    float3  * _S353 = coeffs_13 + int(16);
    float3  * _S354 = coeffs_13 + int(17);
    float3  * _S355 = coeffs_13 + int(18);
    float3  * _S356 = coeffs_13 + int(19);
    float3  * _S357 = coeffs_13 + int(20);
    float3  * _S358 = coeffs_13 + int(21);
    float3  * _S359 = coeffs_13 + int(22);
    float3  * _S360 = coeffs_13 + int(23);
    float3  colors_8 = make_float3 (0.282094806432724f) * coeff_dc_13 + make_float3 (0.48860251903533936f) * (make_float3 (- y_11) * *_S335 + make_float3 (z_9) * *_S336 - make_float3 (x_12) * *_S337) + (make_float3 (pSH4_4) * *_S339 + make_float3 (pSH5_4) * *_S340 + make_float3 (pSH6_5) * *_S341 + make_float3 (pSH7_4) * *_S342 + make_float3 (pSH8_4) * *_S343) + (make_float3 (pSH9_2) * *_S344 + make_float3 (pSH10_2) * *_S345 + make_float3 (pSH11_2) * *_S346 + make_float3 (pSH12_3) * *_S347 + make_float3 (pSH13_2) * *_S348 + make_float3 (pSH14_2) * *_S349 + make_float3 (pSH15_2) * *_S350) + (make_float3 (pSH16_0) * *_S352 + make_float3 (pSH17_0) * *_S353 + make_float3 (pSH18_0) * *_S354 + make_float3 (pSH19_0) * *_S355 + make_float3 (_S351 - 1.00623059272766113f * pSH6_5) * *_S356 + make_float3 (pSH21_0) * *_S357 + make_float3 (pSH22_0) * *_S358 + make_float3 (pSH23_0) * *_S359 + make_float3 (pSH24_0) * *_S360);
    float3  _S361 = v_colors_8 * make_float3 (float((colors_8.x) >= -0.5f), float((colors_8.y) >= -0.5f), float((colors_8.z) >= -0.5f));
    float3  v_viewdir_14 = {};
    *v_coeff_dc_8 = *v_coeff_dc_8 + make_float3 (0.282094806432724f) * _S361;
    float3  * _S362 = v_coeffs_8 + int(0);
    *_S362 = *_S362 + make_float3 (-0.48860251903533936f * y_11) * _S361;
    float3  * _S363 = v_coeffs_8 + int(1);
    *_S363 = *_S363 + make_float3 (0.48860251903533936f * z_9) * _S361;
    float3  * _S364 = v_coeffs_8 + int(2);
    *_S364 = *_S364 + make_float3 (-0.48860251903533936f * x_12) * _S361;
    float _S365 = -0.48860251903533936f * dot_0(*_S337, _S361);
    float _S366 = -0.48860251903533936f * dot_0(*_S335, _S361);
    float _S367 = 0.48860251903533936f * dot_0(*_S336, _S361);
    float3  * _S368 = v_coeffs_8 + int(3);
    *_S368 = *_S368 + make_float3 (pSH4_4) * _S361;
    float3  * _S369 = v_coeffs_8 + int(4);
    *_S369 = *_S369 + make_float3 (pSH5_4) * _S361;
    float3  * _S370 = v_coeffs_8 + int(5);
    *_S370 = *_S370 + make_float3 (pSH6_5) * _S361;
    float3  * _S371 = v_coeffs_8 + int(6);
    *_S371 = *_S371 + make_float3 (pSH7_4) * _S361;
    float3  * _S372 = v_coeffs_8 + int(7);
    *_S372 = *_S372 + make_float3 (pSH8_4) * _S361;
    float fC1_y_2 = -2.0f * y_11;
    float fS1_x_2 = 2.0f * y_11;
    float pSH6_z_0 = 1.89234936237335205f * z_9;
    float pSH8_x_4 = 0.54627424478530884f * _S338;
    float v_x_2 = _S365 + dot_0(_S361, make_float3 (0.54627424478530884f * fS1_x_2) * *_S339 + make_float3 (pSH8_x_4) * *_S343 + make_float3 (fTmp0B_7) * *_S342);
    float v_y_2 = _S366 + dot_0(_S361, make_float3 (pSH8_x_4) * *_S339 + make_float3 (0.54627424478530884f * fC1_y_2) * *_S343 + make_float3 (fTmp0B_7) * *_S340);
    float v_z_2 = _S367 + dot_0(_S361, make_float3 (pSH6_z_0) * *_S341 + make_float3 (-1.09254848957061768f * x_12) * *_S342 + make_float3 (-1.09254848957061768f * y_11) * *_S340);
    float3  * _S373 = v_coeffs_8 + int(8);
    *_S373 = *_S373 + make_float3 (pSH9_2) * _S361;
    float3  * _S374 = v_coeffs_8 + int(9);
    *_S374 = *_S374 + make_float3 (pSH10_2) * _S361;
    float3  * _S375 = v_coeffs_8 + int(10);
    *_S375 = *_S375 + make_float3 (pSH11_2) * _S361;
    float3  * _S376 = v_coeffs_8 + int(11);
    *_S376 = *_S376 + make_float3 (pSH12_3) * _S361;
    float3  * _S377 = v_coeffs_8 + int(12);
    *_S377 = *_S377 + make_float3 (pSH13_2) * _S361;
    float3  * _S378 = v_coeffs_8 + int(13);
    *_S378 = *_S378 + make_float3 (pSH14_2) * _S361;
    float3  * _S379 = v_coeffs_8 + int(14);
    *_S379 = *_S379 + make_float3 (pSH15_2) * _S361;
    float fTmp0C_z_2 = -4.57045793533325195f * z_9;
    float _S380 = x_12 * _S338;
    float fC2_x_0 = fC1_4 + _S380 - y_11 * fS1_x_2;
    float _S381 = y_11 * _S338;
    float fC2_y_0 = x_12 * fC1_y_2 - fS1_4 - _S381;
    float fS2_x_0 = fS1_4 + x_12 * fS1_x_2 + _S381;
    float fS2_y_0 = _S380 + fC1_4 + y_11 * fC1_y_2;
    float pSH12_z_0 = 5.59764480590820312f * z2_4 - 1.11952900886535645f;
    float pSH14_x_2 = fTmp1B_4 * _S338;
    float v_x_3 = v_x_2 + dot_0(_S361, make_float3 (-0.59004360437393188f * fS2_x_0) * *_S344 + make_float3 (-0.59004360437393188f * fC2_x_0) * *_S350 + make_float3 (fTmp1B_4 * fS1_x_2) * *_S345 + make_float3 (pSH14_x_2) * *_S349 + make_float3 (fTmp0C_4) * *_S348);
    float v_y_3 = v_y_2 + dot_0(_S361, make_float3 (-0.59004360437393188f * fS2_y_0) * *_S344 + make_float3 (-0.59004360437393188f * fC2_y_0) * *_S350 + make_float3 (pSH14_x_2) * *_S345 + make_float3 (fTmp1B_4 * fC1_y_2) * *_S349 + make_float3 (fTmp0C_4) * *_S346);
    float v_z_3 = v_z_2 + dot_0(_S361, make_float3 (pSH12_z_0) * *_S347 + make_float3 (fTmp0C_z_2 * x_12) * *_S348 + make_float3 (fTmp0C_z_2 * y_11) * *_S346 + make_float3 (1.44530570507049561f * fC1_4) * *_S349 + make_float3 (1.44530570507049561f * fS1_4) * *_S345);
    float pSH20_0 = _S351 + -1.00623059272766113f * pSH6_5;
    float3  * _S382 = v_coeffs_8 + int(15);
    *_S382 = *_S382 + make_float3 (pSH16_0) * _S361;
    float3  * _S383 = v_coeffs_8 + int(16);
    *_S383 = *_S383 + make_float3 (pSH17_0) * _S361;
    float3  * _S384 = v_coeffs_8 + int(17);
    *_S384 = *_S384 + make_float3 (pSH18_0) * _S361;
    float3  * _S385 = v_coeffs_8 + int(18);
    *_S385 = *_S385 + make_float3 (pSH19_0) * _S361;
    float3  * _S386 = v_coeffs_8 + int(19);
    *_S386 = *_S386 + make_float3 (pSH20_0) * _S361;
    float3  * _S387 = v_coeffs_8 + int(20);
    *_S387 = *_S387 + make_float3 (pSH21_0) * _S361;
    float3  * _S388 = v_coeffs_8 + int(21);
    *_S388 = *_S388 + make_float3 (pSH22_0) * _S361;
    float3  * _S389 = v_coeffs_8 + int(22);
    *_S389 = *_S389 + make_float3 (pSH23_0) * _S361;
    float3  * _S390 = v_coeffs_8 + int(23);
    *_S390 = *_S390 + make_float3 (pSH24_0) * _S361;
    float fTmp0D_z_0 = -14.04997730255126953f * z2_4 + 2.00713968276977539f;
    float fTmp1C_z_0 = 6.62322282791137695f * z_9;
    float pSH22_x_0 = fTmp1C_1 * _S338;
    float3  dir_n_6 = make_float3 (x_12, y_11, z_9);
    float3  v_dir_n_6 = make_float3 (v_x_3 + dot_0(_S361, make_float3 (0.62583571672439575f * (fS2_1 + y_11 * fC2_x_0 + x_12 * fS2_x_0)) * *_S352 + make_float3 (0.62583571672439575f * (fC2_1 + x_12 * fC2_x_0 - y_11 * fS2_x_0)) * *_S360 + make_float3 (fTmp2B_1 * fS2_x_0) * *_S353 + make_float3 (fTmp2B_1 * fC2_x_0) * *_S359 + make_float3 (fTmp1C_1 * fS1_x_2) * *_S354 + make_float3 (pSH22_x_0) * *_S358 + make_float3 (fTmp0D_1) * *_S357), v_y_3 + dot_0(_S361, make_float3 (0.62583571672439575f * (x_12 * fS2_y_0 + fC2_1 + y_11 * fC2_y_0)) * *_S352 + make_float3 (0.62583571672439575f * (x_12 * fC2_y_0 - fS2_1 - y_11 * fS2_y_0)) * *_S360 + make_float3 (fTmp2B_1 * fS2_y_0) * *_S353 + make_float3 (fTmp2B_1 * fC2_y_0) * *_S359 + make_float3 (pSH22_x_0) * *_S354 + make_float3 (fTmp1C_1 * fC1_y_2) * *_S358 + make_float3 (fTmp0D_1) * *_S355), v_z_3 + dot_0(_S361, make_float3 (1.9843134880065918f * (pSH12_3 + z_9 * pSH12_z_0) + -1.00623059272766113f * pSH6_z_0) * *_S356 + make_float3 (fTmp0D_z_0 * x_12) * *_S357 + make_float3 (fTmp0D_z_0 * y_11) * *_S355 + make_float3 (fTmp1C_z_0 * fC1_4) * *_S358 + make_float3 (fTmp1C_z_0 * fS1_4) * *_S354 + make_float3 (-1.77013075351715088f * fC2_1) * *_S359 + make_float3 (-1.77013075351715088f * fS2_1) * *_S353));
    float3  v_viewdir_15 = v_viewdir_14 + (v_dir_n_6 - make_float3 (dot_0(v_dir_n_6, dir_n_6)) * dir_n_6) * make_float3 (inv_norm_10);
    Matrix<float, 3, 3>  _S391 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S392;
    (&_S392)->primal_0 = _S330;
    (&_S392)->differential_0 = _S391;
    float3  _S393 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S394;
    (&_S394)->primal_0 = t_13;
    (&_S394)->differential_0 = _S393;
    s_bwd_prop_mul_0(&_S392, &_S394, v_viewdir_15);
    Matrix<float, 3, 3>  _S395 = transpose_0(_S392.differential_0);
    *v_mean_8 = *v_mean_8 + v_viewdir_15;
    *v_R_8 = *v_R_8 + _S395;
    *v_t_8 = *v_t_8 + _S394.differential_0;
    return;
}

inline __device__ void sh4_to_color_vjp_atomic(float3  mean_14, Matrix<float, 3, 3>  R_14, float3  t_14, float3  coeff_dc_14, float3  * coeffs_14, float3  v_colors_9, float3  * v_coeff_dc_9, float3  * v_coeffs_9, float3  * v_mean_9, Matrix<float, 3, 3>  * v_R_9, float3  * v_t_9)
{
    Matrix<float, 3, 3>  _S396 = transpose_0(R_14);
    float3  _S397 = mean_14 + mul_0(_S396, t_14);
    float _S398 = _S397.x;
    float _S399 = _S397.y;
    float _S400 = _S397.z;
    float inv_norm_11 = (F32_rsqrt((_S398 * _S398 + _S399 * _S399 + _S400 * _S400)));
    float x_13 = _S398 * inv_norm_11;
    float y_12 = _S399 * inv_norm_11;
    float z_10 = _S400 * inv_norm_11;
    float3  * _S401 = coeffs_14 + int(0);
    float3  * _S402 = coeffs_14 + int(1);
    float3  * _S403 = coeffs_14 + int(2);
    float z2_5 = z_10 * z_10;
    float fTmp0B_8 = -1.09254848957061768f * z_10;
    float fC1_5 = x_13 * x_13 - y_12 * y_12;
    float _S404 = 2.0f * x_13;
    float fS1_5 = _S404 * y_12;
    float pSH6_6 = 0.94617468118667603f * z2_5 - 0.31539157032966614f;
    float pSH7_5 = fTmp0B_8 * x_13;
    float pSH5_5 = fTmp0B_8 * y_12;
    float pSH8_5 = 0.54627424478530884f * fC1_5;
    float pSH4_5 = 0.54627424478530884f * fS1_5;
    float3  * _S405 = coeffs_14 + int(3);
    float3  * _S406 = coeffs_14 + int(4);
    float3  * _S407 = coeffs_14 + int(5);
    float3  * _S408 = coeffs_14 + int(6);
    float3  * _S409 = coeffs_14 + int(7);
    float fTmp0C_5 = -2.28522896766662598f * z2_5 + 0.4570457935333252f;
    float fTmp1B_5 = 1.44530570507049561f * z_10;
    float fC2_2 = x_13 * fC1_5 - y_12 * fS1_5;
    float fS2_2 = x_13 * fS1_5 + y_12 * fC1_5;
    float pSH12_4 = z_10 * (1.86588168144226074f * z2_5 - 1.11952900886535645f);
    float pSH13_3 = fTmp0C_5 * x_13;
    float pSH11_3 = fTmp0C_5 * y_12;
    float pSH14_3 = fTmp1B_5 * fC1_5;
    float pSH10_3 = fTmp1B_5 * fS1_5;
    float pSH15_3 = -0.59004360437393188f * fC2_2;
    float pSH9_3 = -0.59004360437393188f * fS2_2;
    float3  * _S410 = coeffs_14 + int(8);
    float3  * _S411 = coeffs_14 + int(9);
    float3  * _S412 = coeffs_14 + int(10);
    float3  * _S413 = coeffs_14 + int(11);
    float3  * _S414 = coeffs_14 + int(12);
    float3  * _S415 = coeffs_14 + int(13);
    float3  * _S416 = coeffs_14 + int(14);
    float fTmp0D_2 = z_10 * (-4.68332576751708984f * z2_5 + 2.00713968276977539f);
    float fTmp1C_2 = 3.31161141395568848f * z2_5 - 0.47308734059333801f;
    float fTmp2B_2 = -1.77013075351715088f * z_10;
    float _S417 = 1.9843134880065918f * z_10 * pSH12_4;
    float pSH21_1 = fTmp0D_2 * x_13;
    float pSH19_1 = fTmp0D_2 * y_12;
    float pSH22_1 = fTmp1C_2 * fC1_5;
    float pSH18_1 = fTmp1C_2 * fS1_5;
    float pSH23_1 = fTmp2B_2 * fC2_2;
    float pSH17_1 = fTmp2B_2 * fS2_2;
    float pSH24_1 = 0.62583571672439575f * (x_13 * fC2_2 - y_12 * fS2_2);
    float pSH16_1 = 0.62583571672439575f * (x_13 * fS2_2 + y_12 * fC2_2);
    float3  * _S418 = coeffs_14 + int(15);
    float3  * _S419 = coeffs_14 + int(16);
    float3  * _S420 = coeffs_14 + int(17);
    float3  * _S421 = coeffs_14 + int(18);
    float3  * _S422 = coeffs_14 + int(19);
    float3  * _S423 = coeffs_14 + int(20);
    float3  * _S424 = coeffs_14 + int(21);
    float3  * _S425 = coeffs_14 + int(22);
    float3  * _S426 = coeffs_14 + int(23);
    float3  colors_9 = make_float3 (0.282094806432724f) * coeff_dc_14 + make_float3 (0.48860251903533936f) * (make_float3 (- y_12) * *_S401 + make_float3 (z_10) * *_S402 - make_float3 (x_13) * *_S403) + (make_float3 (pSH4_5) * *_S405 + make_float3 (pSH5_5) * *_S406 + make_float3 (pSH6_6) * *_S407 + make_float3 (pSH7_5) * *_S408 + make_float3 (pSH8_5) * *_S409) + (make_float3 (pSH9_3) * *_S410 + make_float3 (pSH10_3) * *_S411 + make_float3 (pSH11_3) * *_S412 + make_float3 (pSH12_4) * *_S413 + make_float3 (pSH13_3) * *_S414 + make_float3 (pSH14_3) * *_S415 + make_float3 (pSH15_3) * *_S416) + (make_float3 (pSH16_1) * *_S418 + make_float3 (pSH17_1) * *_S419 + make_float3 (pSH18_1) * *_S420 + make_float3 (pSH19_1) * *_S421 + make_float3 (_S417 - 1.00623059272766113f * pSH6_6) * *_S422 + make_float3 (pSH21_1) * *_S423 + make_float3 (pSH22_1) * *_S424 + make_float3 (pSH23_1) * *_S425 + make_float3 (pSH24_1) * *_S426);
    float3  _S427 = v_colors_9 * make_float3 (float((colors_9.x) >= -0.5f), float((colors_9.y) >= -0.5f), float((colors_9.z) >= -0.5f));
    float3  v_viewdir_16 = {};
    *v_coeff_dc_9 = *v_coeff_dc_9 + make_float3 (0.282094806432724f) * _S427;
    float3  temp_26 = make_float3 (-0.48860251903533936f * y_12) * _S427;
    float _S428 = dot_0(temp_26, temp_26);
    bool _S429;
    if((F32_isfinite((_S428))))
    {
        _S429 = _S428 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S430 = v_coeffs_9 + int(0);
        float _S431 = atomicAdd(&(_S430->x), temp_26.x);
        float _S432 = atomicAdd(&(_S430->y), temp_26.y);
        float _S433 = atomicAdd(&(_S430->z), temp_26.z);
    }
    float3  temp_27 = make_float3 (0.48860251903533936f * z_10) * _S427;
    float _S434 = dot_0(temp_27, temp_27);
    if((F32_isfinite((_S434))))
    {
        _S429 = _S434 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S435 = v_coeffs_9 + int(1);
        float _S436 = atomicAdd(&(_S435->x), temp_27.x);
        float _S437 = atomicAdd(&(_S435->y), temp_27.y);
        float _S438 = atomicAdd(&(_S435->z), temp_27.z);
    }
    float3  temp_28 = make_float3 (-0.48860251903533936f * x_13) * _S427;
    float _S439 = dot_0(temp_28, temp_28);
    if((F32_isfinite((_S439))))
    {
        _S429 = _S439 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S440 = v_coeffs_9 + int(2);
        float _S441 = atomicAdd(&(_S440->x), temp_28.x);
        float _S442 = atomicAdd(&(_S440->y), temp_28.y);
        float _S443 = atomicAdd(&(_S440->z), temp_28.z);
    }
    float _S444 = -0.48860251903533936f * dot_0(*_S403, _S427);
    float _S445 = -0.48860251903533936f * dot_0(*_S401, _S427);
    float _S446 = 0.48860251903533936f * dot_0(*_S402, _S427);
    float3  temp_29 = make_float3 (pSH4_5) * _S427;
    float _S447 = dot_0(temp_29, temp_29);
    if((F32_isfinite((_S447))))
    {
        _S429 = _S447 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S448 = v_coeffs_9 + int(3);
        float _S449 = atomicAdd(&(_S448->x), temp_29.x);
        float _S450 = atomicAdd(&(_S448->y), temp_29.y);
        float _S451 = atomicAdd(&(_S448->z), temp_29.z);
    }
    float3  temp_30 = make_float3 (pSH5_5) * _S427;
    float _S452 = dot_0(temp_30, temp_30);
    if((F32_isfinite((_S452))))
    {
        _S429 = _S452 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S453 = v_coeffs_9 + int(4);
        float _S454 = atomicAdd(&(_S453->x), temp_30.x);
        float _S455 = atomicAdd(&(_S453->y), temp_30.y);
        float _S456 = atomicAdd(&(_S453->z), temp_30.z);
    }
    float3  temp_31 = make_float3 (pSH6_6) * _S427;
    float _S457 = dot_0(temp_31, temp_31);
    if((F32_isfinite((_S457))))
    {
        _S429 = _S457 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S458 = v_coeffs_9 + int(5);
        float _S459 = atomicAdd(&(_S458->x), temp_31.x);
        float _S460 = atomicAdd(&(_S458->y), temp_31.y);
        float _S461 = atomicAdd(&(_S458->z), temp_31.z);
    }
    float3  temp_32 = make_float3 (pSH7_5) * _S427;
    float _S462 = dot_0(temp_32, temp_32);
    if((F32_isfinite((_S462))))
    {
        _S429 = _S462 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S463 = v_coeffs_9 + int(6);
        float _S464 = atomicAdd(&(_S463->x), temp_32.x);
        float _S465 = atomicAdd(&(_S463->y), temp_32.y);
        float _S466 = atomicAdd(&(_S463->z), temp_32.z);
    }
    float3  temp_33 = make_float3 (pSH8_5) * _S427;
    float _S467 = dot_0(temp_33, temp_33);
    if((F32_isfinite((_S467))))
    {
        _S429 = _S467 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S468 = v_coeffs_9 + int(7);
        float _S469 = atomicAdd(&(_S468->x), temp_33.x);
        float _S470 = atomicAdd(&(_S468->y), temp_33.y);
        float _S471 = atomicAdd(&(_S468->z), temp_33.z);
    }
    float fC1_y_3 = -2.0f * y_12;
    float fS1_x_3 = 2.0f * y_12;
    float pSH6_z_1 = 1.89234936237335205f * z_10;
    float pSH8_x_5 = 0.54627424478530884f * _S404;
    float v_x_4 = _S444 + dot_0(_S427, make_float3 (0.54627424478530884f * fS1_x_3) * *_S405 + make_float3 (pSH8_x_5) * *_S409 + make_float3 (fTmp0B_8) * *_S408);
    float v_y_4 = _S445 + dot_0(_S427, make_float3 (pSH8_x_5) * *_S405 + make_float3 (0.54627424478530884f * fC1_y_3) * *_S409 + make_float3 (fTmp0B_8) * *_S406);
    float v_z_4 = _S446 + dot_0(_S427, make_float3 (pSH6_z_1) * *_S407 + make_float3 (-1.09254848957061768f * x_13) * *_S408 + make_float3 (-1.09254848957061768f * y_12) * *_S406);
    float3  temp_34 = make_float3 (pSH9_3) * _S427;
    float _S472 = dot_0(temp_34, temp_34);
    if((F32_isfinite((_S472))))
    {
        _S429 = _S472 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S473 = v_coeffs_9 + int(8);
        float _S474 = atomicAdd(&(_S473->x), temp_34.x);
        float _S475 = atomicAdd(&(_S473->y), temp_34.y);
        float _S476 = atomicAdd(&(_S473->z), temp_34.z);
    }
    float3  temp_35 = make_float3 (pSH10_3) * _S427;
    float _S477 = dot_0(temp_35, temp_35);
    if((F32_isfinite((_S477))))
    {
        _S429 = _S477 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S478 = v_coeffs_9 + int(9);
        float _S479 = atomicAdd(&(_S478->x), temp_35.x);
        float _S480 = atomicAdd(&(_S478->y), temp_35.y);
        float _S481 = atomicAdd(&(_S478->z), temp_35.z);
    }
    float3  temp_36 = make_float3 (pSH11_3) * _S427;
    float _S482 = dot_0(temp_36, temp_36);
    if((F32_isfinite((_S482))))
    {
        _S429 = _S482 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S483 = v_coeffs_9 + int(10);
        float _S484 = atomicAdd(&(_S483->x), temp_36.x);
        float _S485 = atomicAdd(&(_S483->y), temp_36.y);
        float _S486 = atomicAdd(&(_S483->z), temp_36.z);
    }
    float3  temp_37 = make_float3 (pSH12_4) * _S427;
    float _S487 = dot_0(temp_37, temp_37);
    if((F32_isfinite((_S487))))
    {
        _S429 = _S487 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S488 = v_coeffs_9 + int(11);
        float _S489 = atomicAdd(&(_S488->x), temp_37.x);
        float _S490 = atomicAdd(&(_S488->y), temp_37.y);
        float _S491 = atomicAdd(&(_S488->z), temp_37.z);
    }
    float3  temp_38 = make_float3 (pSH13_3) * _S427;
    float _S492 = dot_0(temp_38, temp_38);
    if((F32_isfinite((_S492))))
    {
        _S429 = _S492 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S493 = v_coeffs_9 + int(12);
        float _S494 = atomicAdd(&(_S493->x), temp_38.x);
        float _S495 = atomicAdd(&(_S493->y), temp_38.y);
        float _S496 = atomicAdd(&(_S493->z), temp_38.z);
    }
    float3  temp_39 = make_float3 (pSH14_3) * _S427;
    float _S497 = dot_0(temp_39, temp_39);
    if((F32_isfinite((_S497))))
    {
        _S429 = _S497 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S498 = v_coeffs_9 + int(13);
        float _S499 = atomicAdd(&(_S498->x), temp_39.x);
        float _S500 = atomicAdd(&(_S498->y), temp_39.y);
        float _S501 = atomicAdd(&(_S498->z), temp_39.z);
    }
    float3  temp_40 = make_float3 (pSH15_3) * _S427;
    float _S502 = dot_0(temp_40, temp_40);
    if((F32_isfinite((_S502))))
    {
        _S429 = _S502 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S503 = v_coeffs_9 + int(14);
        float _S504 = atomicAdd(&(_S503->x), temp_40.x);
        float _S505 = atomicAdd(&(_S503->y), temp_40.y);
        float _S506 = atomicAdd(&(_S503->z), temp_40.z);
    }
    float fTmp0C_z_3 = -4.57045793533325195f * z_10;
    float _S507 = x_13 * _S404;
    float fC2_x_1 = fC1_5 + _S507 - y_12 * fS1_x_3;
    float _S508 = y_12 * _S404;
    float fC2_y_1 = x_13 * fC1_y_3 - fS1_5 - _S508;
    float fS2_x_1 = fS1_5 + x_13 * fS1_x_3 + _S508;
    float fS2_y_1 = _S507 + fC1_5 + y_12 * fC1_y_3;
    float pSH12_z_1 = 5.59764480590820312f * z2_5 - 1.11952900886535645f;
    float pSH14_x_3 = fTmp1B_5 * _S404;
    float v_x_5 = v_x_4 + dot_0(_S427, make_float3 (-0.59004360437393188f * fS2_x_1) * *_S410 + make_float3 (-0.59004360437393188f * fC2_x_1) * *_S416 + make_float3 (fTmp1B_5 * fS1_x_3) * *_S411 + make_float3 (pSH14_x_3) * *_S415 + make_float3 (fTmp0C_5) * *_S414);
    float v_y_5 = v_y_4 + dot_0(_S427, make_float3 (-0.59004360437393188f * fS2_y_1) * *_S410 + make_float3 (-0.59004360437393188f * fC2_y_1) * *_S416 + make_float3 (pSH14_x_3) * *_S411 + make_float3 (fTmp1B_5 * fC1_y_3) * *_S415 + make_float3 (fTmp0C_5) * *_S412);
    float v_z_5 = v_z_4 + dot_0(_S427, make_float3 (pSH12_z_1) * *_S413 + make_float3 (fTmp0C_z_3 * x_13) * *_S414 + make_float3 (fTmp0C_z_3 * y_12) * *_S412 + make_float3 (1.44530570507049561f * fC1_5) * *_S415 + make_float3 (1.44530570507049561f * fS1_5) * *_S411);
    float pSH20_1 = _S417 + -1.00623059272766113f * pSH6_6;
    float3  temp_41 = make_float3 (pSH16_1) * _S427;
    float _S509 = dot_0(temp_41, temp_41);
    if((F32_isfinite((_S509))))
    {
        _S429 = _S509 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S510 = v_coeffs_9 + int(15);
        float _S511 = atomicAdd(&(_S510->x), temp_41.x);
        float _S512 = atomicAdd(&(_S510->y), temp_41.y);
        float _S513 = atomicAdd(&(_S510->z), temp_41.z);
    }
    float3  temp_42 = make_float3 (pSH17_1) * _S427;
    float _S514 = dot_0(temp_42, temp_42);
    if((F32_isfinite((_S514))))
    {
        _S429 = _S514 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S515 = v_coeffs_9 + int(16);
        float _S516 = atomicAdd(&(_S515->x), temp_42.x);
        float _S517 = atomicAdd(&(_S515->y), temp_42.y);
        float _S518 = atomicAdd(&(_S515->z), temp_42.z);
    }
    float3  temp_43 = make_float3 (pSH18_1) * _S427;
    float _S519 = dot_0(temp_43, temp_43);
    if((F32_isfinite((_S519))))
    {
        _S429 = _S519 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S520 = v_coeffs_9 + int(17);
        float _S521 = atomicAdd(&(_S520->x), temp_43.x);
        float _S522 = atomicAdd(&(_S520->y), temp_43.y);
        float _S523 = atomicAdd(&(_S520->z), temp_43.z);
    }
    float3  temp_44 = make_float3 (pSH19_1) * _S427;
    float _S524 = dot_0(temp_44, temp_44);
    if((F32_isfinite((_S524))))
    {
        _S429 = _S524 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S525 = v_coeffs_9 + int(18);
        float _S526 = atomicAdd(&(_S525->x), temp_44.x);
        float _S527 = atomicAdd(&(_S525->y), temp_44.y);
        float _S528 = atomicAdd(&(_S525->z), temp_44.z);
    }
    float3  temp_45 = make_float3 (pSH20_1) * _S427;
    float _S529 = dot_0(temp_45, temp_45);
    if((F32_isfinite((_S529))))
    {
        _S429 = _S529 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S530 = v_coeffs_9 + int(19);
        float _S531 = atomicAdd(&(_S530->x), temp_45.x);
        float _S532 = atomicAdd(&(_S530->y), temp_45.y);
        float _S533 = atomicAdd(&(_S530->z), temp_45.z);
    }
    float3  temp_46 = make_float3 (pSH21_1) * _S427;
    float _S534 = dot_0(temp_46, temp_46);
    if((F32_isfinite((_S534))))
    {
        _S429 = _S534 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S535 = v_coeffs_9 + int(20);
        float _S536 = atomicAdd(&(_S535->x), temp_46.x);
        float _S537 = atomicAdd(&(_S535->y), temp_46.y);
        float _S538 = atomicAdd(&(_S535->z), temp_46.z);
    }
    float3  temp_47 = make_float3 (pSH22_1) * _S427;
    float _S539 = dot_0(temp_47, temp_47);
    if((F32_isfinite((_S539))))
    {
        _S429 = _S539 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S540 = v_coeffs_9 + int(21);
        float _S541 = atomicAdd(&(_S540->x), temp_47.x);
        float _S542 = atomicAdd(&(_S540->y), temp_47.y);
        float _S543 = atomicAdd(&(_S540->z), temp_47.z);
    }
    float3  temp_48 = make_float3 (pSH23_1) * _S427;
    float _S544 = dot_0(temp_48, temp_48);
    if((F32_isfinite((_S544))))
    {
        _S429 = _S544 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S545 = v_coeffs_9 + int(22);
        float _S546 = atomicAdd(&(_S545->x), temp_48.x);
        float _S547 = atomicAdd(&(_S545->y), temp_48.y);
        float _S548 = atomicAdd(&(_S545->z), temp_48.z);
    }
    float3  temp_49 = make_float3 (pSH24_1) * _S427;
    float _S549 = dot_0(temp_49, temp_49);
    if((F32_isfinite((_S549))))
    {
        _S429 = _S549 != 0.0f;
    }
    else
    {
        _S429 = false;
    }
    if(_S429)
    {
        float3  * _S550 = v_coeffs_9 + int(23);
        float _S551 = atomicAdd(&(_S550->x), temp_49.x);
        float _S552 = atomicAdd(&(_S550->y), temp_49.y);
        float _S553 = atomicAdd(&(_S550->z), temp_49.z);
    }
    float fTmp0D_z_1 = -14.04997730255126953f * z2_5 + 2.00713968276977539f;
    float fTmp1C_z_1 = 6.62322282791137695f * z_10;
    float pSH22_x_1 = fTmp1C_2 * _S404;
    float3  dir_n_7 = make_float3 (x_13, y_12, z_10);
    float3  v_dir_n_7 = make_float3 (v_x_5 + dot_0(_S427, make_float3 (0.62583571672439575f * (fS2_2 + y_12 * fC2_x_1 + x_13 * fS2_x_1)) * *_S418 + make_float3 (0.62583571672439575f * (fC2_2 + x_13 * fC2_x_1 - y_12 * fS2_x_1)) * *_S426 + make_float3 (fTmp2B_2 * fS2_x_1) * *_S419 + make_float3 (fTmp2B_2 * fC2_x_1) * *_S425 + make_float3 (fTmp1C_2 * fS1_x_3) * *_S420 + make_float3 (pSH22_x_1) * *_S424 + make_float3 (fTmp0D_2) * *_S423), v_y_5 + dot_0(_S427, make_float3 (0.62583571672439575f * (x_13 * fS2_y_1 + fC2_2 + y_12 * fC2_y_1)) * *_S418 + make_float3 (0.62583571672439575f * (x_13 * fC2_y_1 - fS2_2 - y_12 * fS2_y_1)) * *_S426 + make_float3 (fTmp2B_2 * fS2_y_1) * *_S419 + make_float3 (fTmp2B_2 * fC2_y_1) * *_S425 + make_float3 (pSH22_x_1) * *_S420 + make_float3 (fTmp1C_2 * fC1_y_3) * *_S424 + make_float3 (fTmp0D_2) * *_S421), v_z_5 + dot_0(_S427, make_float3 (1.9843134880065918f * (pSH12_4 + z_10 * pSH12_z_1) + -1.00623059272766113f * pSH6_z_1) * *_S422 + make_float3 (fTmp0D_z_1 * x_13) * *_S423 + make_float3 (fTmp0D_z_1 * y_12) * *_S421 + make_float3 (fTmp1C_z_1 * fC1_5) * *_S424 + make_float3 (fTmp1C_z_1 * fS1_5) * *_S420 + make_float3 (-1.77013075351715088f * fC2_2) * *_S425 + make_float3 (-1.77013075351715088f * fS2_2) * *_S419));
    float3  v_viewdir_17 = v_viewdir_16 + (v_dir_n_7 - make_float3 (dot_0(v_dir_n_7, dir_n_7)) * dir_n_7) * make_float3 (inv_norm_11);
    Matrix<float, 3, 3>  _S554 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S555;
    (&_S555)->primal_0 = _S396;
    (&_S555)->differential_0 = _S554;
    float3  _S556 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S557;
    (&_S557)->primal_0 = t_14;
    (&_S557)->differential_0 = _S556;
    s_bwd_prop_mul_0(&_S555, &_S557, v_viewdir_17);
    Matrix<float, 3, 3>  _S558 = transpose_0(_S555.differential_0);
    *v_mean_9 = *v_mean_9 + v_viewdir_17;
    *v_R_9 = *v_R_9 + _S558;
    *v_t_9 = *v_t_9 + _S557.differential_0;
    return;
}

inline __device__ float3  sh0_to_color(float3  mean_15, Matrix<float, 3, 3>  R_15, float3  t_15, float3  coeff_dc_15, float * coeffs_15)
{
    return max_0(make_float3 (0.282094806432724f * coeff_dc_15.x, 0.282094806432724f * coeff_dc_15.y, 0.282094806432724f * coeff_dc_15.z) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh0_to_color_vjp_inplace(float3  mean_16, Matrix<float, 3, 3>  R_16, float3  t_16, float3  coeff_dc_16, float * coeffs_16, float3  v_colors_10, float3  * v_coeff_dc_10, float * v_coeffs_10, float3  * v_mean_10, Matrix<float, 3, 3>  * v_R_10, float3  * v_t_10)
{
    float3  _S559 = v_colors_10 * make_float3 (float((0.282094806432724f * coeff_dc_16.x) >= -0.5f), float((0.282094806432724f * coeff_dc_16.y) >= -0.5f), float((0.282094806432724f * coeff_dc_16.z) >= -0.5f));
    float3  v_viewdir_18 = {};
    *&(v_coeff_dc_10->x) = *&(v_coeff_dc_10->x) + 0.282094806432724f * _S559.x;
    *&(v_coeff_dc_10->y) = *&(v_coeff_dc_10->y) + 0.282094806432724f * _S559.y;
    *&(v_coeff_dc_10->z) = *&(v_coeff_dc_10->z) + 0.282094806432724f * _S559.z;
    Matrix<float, 3, 3>  _S560 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S561;
    (&_S561)->primal_0 = transpose_0(R_16);
    (&_S561)->differential_0 = _S560;
    float3  _S562 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S563;
    (&_S563)->primal_0 = t_16;
    (&_S563)->differential_0 = _S562;
    s_bwd_prop_mul_0(&_S561, &_S563, v_viewdir_18);
    Matrix<float, 3, 3>  _S564 = transpose_0(_S561.differential_0);
    *v_mean_10 = *v_mean_10 + v_viewdir_18;
    *v_R_10 = *v_R_10 + _S564;
    *v_t_10 = *v_t_10 + _S563.differential_0;
    return;
}

inline __device__ void sh0_to_color_vjp_atomic(float3  mean_17, Matrix<float, 3, 3>  R_17, float3  t_17, float3  coeff_dc_17, float * coeffs_17, float3  v_colors_11, float3  * v_coeff_dc_11, float * v_coeffs_11, float3  * v_mean_11, Matrix<float, 3, 3>  * v_R_11, float3  * v_t_11)
{
    float3  _S565 = v_colors_11 * make_float3 (float((0.282094806432724f * coeff_dc_17.x) >= -0.5f), float((0.282094806432724f * coeff_dc_17.y) >= -0.5f), float((0.282094806432724f * coeff_dc_17.z) >= -0.5f));
    float3  v_viewdir_19 = {};
    *&(v_coeff_dc_11->x) = *&(v_coeff_dc_11->x) + 0.282094806432724f * _S565.x;
    *&(v_coeff_dc_11->y) = *&(v_coeff_dc_11->y) + 0.282094806432724f * _S565.y;
    *&(v_coeff_dc_11->z) = *&(v_coeff_dc_11->z) + 0.282094806432724f * _S565.z;
    Matrix<float, 3, 3>  _S566 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S567;
    (&_S567)->primal_0 = transpose_0(R_17);
    (&_S567)->differential_0 = _S566;
    float3  _S568 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S569;
    (&_S569)->primal_0 = t_17;
    (&_S569)->differential_0 = _S568;
    s_bwd_prop_mul_0(&_S567, &_S569, v_viewdir_19);
    Matrix<float, 3, 3>  _S570 = transpose_0(_S567.differential_0);
    *v_mean_11 = *v_mean_11 + v_viewdir_19;
    *v_R_11 = *v_R_11 + _S570;
    *v_t_11 = *v_t_11 + _S569.differential_0;
    return;
}

inline __device__ float3  sh1_to_color(float3  mean_18, Matrix<float, 3, 3>  R_18, float3  t_18, float3  coeff_dc_18, float * coeffs_18)
{
    float3  _S571 = mean_18 + mul_0(transpose_0(R_18), t_18);
    float _S572 = _S571.x;
    float _S573 = _S571.y;
    float _S574 = _S571.z;
    float inv_norm_12 = (F32_rsqrt((_S572 * _S572 + _S573 * _S573 + _S574 * _S574)));
    float x_14 = _S572 * inv_norm_12;
    float z_11 = _S574 * inv_norm_12;
    float _S575 = - (_S573 * inv_norm_12);
    return max_0(make_float3 (0.282094806432724f * coeff_dc_18.x + 0.48860251903533936f * (_S575 * *(coeffs_18 + int(0)) + z_11 * *(coeffs_18 + int(3)) - x_14 * *(coeffs_18 + int(6))), 0.282094806432724f * coeff_dc_18.y + 0.48860251903533936f * (_S575 * *(coeffs_18 + int(1)) + z_11 * *(coeffs_18 + int(4)) - x_14 * *(coeffs_18 + int(7))), 0.282094806432724f * coeff_dc_18.z + 0.48860251903533936f * (_S575 * *(coeffs_18 + int(2)) + z_11 * *(coeffs_18 + int(5)) - x_14 * *(coeffs_18 + int(8)))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh1_to_color_vjp_inplace(float3  mean_19, Matrix<float, 3, 3>  R_19, float3  t_19, float3  coeff_dc_19, float * coeffs_19, float3  v_colors_12, float3  * v_coeff_dc_12, float * v_coeffs_12, float3  * v_mean_12, Matrix<float, 3, 3>  * v_R_12, float3  * v_t_12)
{
    Matrix<float, 3, 3>  _S576 = transpose_0(R_19);
    float3  _S577 = mean_19 + mul_0(_S576, t_19);
    float _S578 = _S577.x;
    float _S579 = _S577.y;
    float _S580 = _S577.z;
    float inv_norm_13 = (F32_rsqrt((_S578 * _S578 + _S579 * _S579 + _S580 * _S580)));
    float x_15 = _S578 * inv_norm_13;
    float y_13 = _S579 * inv_norm_13;
    float z_12 = _S580 * inv_norm_13;
    float _S581 = - y_13;
    float * _S582 = coeffs_19 + int(0);
    float * _S583 = coeffs_19 + int(3);
    float * _S584 = coeffs_19 + int(6);
    float * _S585 = coeffs_19 + int(1);
    float * _S586 = coeffs_19 + int(4);
    float * _S587 = coeffs_19 + int(7);
    float * _S588 = coeffs_19 + int(2);
    float * _S589 = coeffs_19 + int(5);
    float * _S590 = coeffs_19 + int(8);
    float3  _S591 = v_colors_12 * make_float3 (float((0.282094806432724f * coeff_dc_19.x + 0.48860251903533936f * (_S581 * *_S582 + z_12 * *_S583 - x_15 * *_S584)) >= -0.5f), float((0.282094806432724f * coeff_dc_19.y + 0.48860251903533936f * (_S581 * *_S585 + z_12 * *_S586 - x_15 * *_S587)) >= -0.5f), float((0.282094806432724f * coeff_dc_19.z + 0.48860251903533936f * (_S581 * *_S588 + z_12 * *_S589 - x_15 * *_S590)) >= -0.5f));
    float3  v_viewdir_20 = {};
    float _S592 = _S591.x;
    *&(v_coeff_dc_12->x) = *&(v_coeff_dc_12->x) + 0.282094806432724f * _S592;
    float * _S593 = v_coeffs_12 + int(0);
    float _S594 = -0.48860251903533936f * y_13;
    *_S593 = *_S593 + _S594 * _S592;
    float * _S595 = v_coeffs_12 + int(3);
    float _S596 = 0.48860251903533936f * z_12;
    *_S595 = *_S595 + _S596 * _S592;
    float * _S597 = v_coeffs_12 + int(6);
    float _S598 = -0.48860251903533936f * x_15;
    *_S597 = *_S597 + _S598 * _S592;
    float3  dir_n_8 = make_float3 (x_15, y_13, z_12);
    float3  v_dir_n_8 = make_float3 (-0.48860251903533936f * *_S584 * _S592, -0.48860251903533936f * *_S582 * _S592, 0.48860251903533936f * *_S583 * _S592);
    float3  v_viewdir_21 = v_viewdir_20 + (v_dir_n_8 - make_float3 (dot_0(v_dir_n_8, dir_n_8)) * dir_n_8) * make_float3 (inv_norm_13);
    float _S599 = _S591.y;
    *&(v_coeff_dc_12->y) = *&(v_coeff_dc_12->y) + 0.282094806432724f * _S599;
    float * _S600 = v_coeffs_12 + int(1);
    *_S600 = *_S600 + _S594 * _S599;
    float * _S601 = v_coeffs_12 + int(4);
    *_S601 = *_S601 + _S596 * _S599;
    float * _S602 = v_coeffs_12 + int(7);
    *_S602 = *_S602 + _S598 * _S599;
    float3  v_dir_n_9 = make_float3 (-0.48860251903533936f * *_S587 * _S599, -0.48860251903533936f * *_S585 * _S599, 0.48860251903533936f * *_S586 * _S599);
    float3  v_viewdir_22 = v_viewdir_21 + (v_dir_n_9 - make_float3 (dot_0(v_dir_n_9, dir_n_8)) * dir_n_8) * make_float3 (inv_norm_13);
    float _S603 = _S591.z;
    *&(v_coeff_dc_12->z) = *&(v_coeff_dc_12->z) + 0.282094806432724f * _S603;
    float * _S604 = v_coeffs_12 + int(2);
    *_S604 = *_S604 + _S594 * _S603;
    float * _S605 = v_coeffs_12 + int(5);
    *_S605 = *_S605 + _S596 * _S603;
    float * _S606 = v_coeffs_12 + int(8);
    *_S606 = *_S606 + _S598 * _S603;
    float3  v_dir_n_10 = make_float3 (-0.48860251903533936f * *_S590 * _S603, -0.48860251903533936f * *_S588 * _S603, 0.48860251903533936f * *_S589 * _S603);
    float3  v_viewdir_23 = v_viewdir_22 + (v_dir_n_10 - make_float3 (dot_0(v_dir_n_10, dir_n_8)) * dir_n_8) * make_float3 (inv_norm_13);
    Matrix<float, 3, 3>  _S607 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S608;
    (&_S608)->primal_0 = _S576;
    (&_S608)->differential_0 = _S607;
    float3  _S609 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S610;
    (&_S610)->primal_0 = t_19;
    (&_S610)->differential_0 = _S609;
    s_bwd_prop_mul_0(&_S608, &_S610, v_viewdir_23);
    Matrix<float, 3, 3>  _S611 = transpose_0(_S608.differential_0);
    *v_mean_12 = *v_mean_12 + v_viewdir_23;
    *v_R_12 = *v_R_12 + _S611;
    *v_t_12 = *v_t_12 + _S610.differential_0;
    return;
}

inline __device__ void sh1_to_color_vjp_atomic(float3  mean_20, Matrix<float, 3, 3>  R_20, float3  t_20, float3  coeff_dc_20, float * coeffs_20, float3  v_colors_13, float3  * v_coeff_dc_13, float * v_coeffs_13, float3  * v_mean_13, Matrix<float, 3, 3>  * v_R_13, float3  * v_t_13)
{
    Matrix<float, 3, 3>  _S612 = transpose_0(R_20);
    float3  _S613 = mean_20 + mul_0(_S612, t_20);
    float _S614 = _S613.x;
    float _S615 = _S613.y;
    float _S616 = _S613.z;
    float inv_norm_14 = (F32_rsqrt((_S614 * _S614 + _S615 * _S615 + _S616 * _S616)));
    float x_16 = _S614 * inv_norm_14;
    float y_14 = _S615 * inv_norm_14;
    float z_13 = _S616 * inv_norm_14;
    float _S617 = - y_14;
    float * _S618 = coeffs_20 + int(0);
    float * _S619 = coeffs_20 + int(3);
    float * _S620 = coeffs_20 + int(6);
    float * _S621 = coeffs_20 + int(1);
    float * _S622 = coeffs_20 + int(4);
    float * _S623 = coeffs_20 + int(7);
    float * _S624 = coeffs_20 + int(2);
    float * _S625 = coeffs_20 + int(5);
    float * _S626 = coeffs_20 + int(8);
    float3  _S627 = v_colors_13 * make_float3 (float((0.282094806432724f * coeff_dc_20.x + 0.48860251903533936f * (_S617 * *_S618 + z_13 * *_S619 - x_16 * *_S620)) >= -0.5f), float((0.282094806432724f * coeff_dc_20.y + 0.48860251903533936f * (_S617 * *_S621 + z_13 * *_S622 - x_16 * *_S623)) >= -0.5f), float((0.282094806432724f * coeff_dc_20.z + 0.48860251903533936f * (_S617 * *_S624 + z_13 * *_S625 - x_16 * *_S626)) >= -0.5f));
    float3  v_viewdir_24 = {};
    float _S628 = _S627.x;
    *&(v_coeff_dc_13->x) = *&(v_coeff_dc_13->x) + 0.282094806432724f * _S628;
    float _S629 = -0.48860251903533936f * y_14;
    float temp_50 = _S629 * _S628;
    bool _S630;
    if((F32_isfinite((temp_50))))
    {
        _S630 = temp_50 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S631 = atomicAdd(v_coeffs_13 + int(0), temp_50);
    }
    float _S632 = 0.48860251903533936f * z_13;
    float temp_51 = _S632 * _S628;
    if((F32_isfinite((temp_51))))
    {
        _S630 = temp_51 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S633 = atomicAdd(v_coeffs_13 + int(3), temp_51);
    }
    float _S634 = -0.48860251903533936f * x_16;
    float temp_52 = _S634 * _S628;
    if((F32_isfinite((temp_52))))
    {
        _S630 = temp_52 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S635 = atomicAdd(v_coeffs_13 + int(6), temp_52);
    }
    float3  dir_n_9 = make_float3 (x_16, y_14, z_13);
    float3  v_dir_n_11 = make_float3 (-0.48860251903533936f * *_S620 * _S628, -0.48860251903533936f * *_S618 * _S628, 0.48860251903533936f * *_S619 * _S628);
    float3  v_viewdir_25 = v_viewdir_24 + (v_dir_n_11 - make_float3 (dot_0(v_dir_n_11, dir_n_9)) * dir_n_9) * make_float3 (inv_norm_14);
    float _S636 = _S627.y;
    *&(v_coeff_dc_13->y) = *&(v_coeff_dc_13->y) + 0.282094806432724f * _S636;
    float temp_53 = _S629 * _S636;
    if((F32_isfinite((temp_53))))
    {
        _S630 = temp_53 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S637 = atomicAdd(v_coeffs_13 + int(1), temp_53);
    }
    float temp_54 = _S632 * _S636;
    if((F32_isfinite((temp_54))))
    {
        _S630 = temp_54 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S638 = atomicAdd(v_coeffs_13 + int(4), temp_54);
    }
    float temp_55 = _S634 * _S636;
    if((F32_isfinite((temp_55))))
    {
        _S630 = temp_55 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S639 = atomicAdd(v_coeffs_13 + int(7), temp_55);
    }
    float3  v_dir_n_12 = make_float3 (-0.48860251903533936f * *_S623 * _S636, -0.48860251903533936f * *_S621 * _S636, 0.48860251903533936f * *_S622 * _S636);
    float3  v_viewdir_26 = v_viewdir_25 + (v_dir_n_12 - make_float3 (dot_0(v_dir_n_12, dir_n_9)) * dir_n_9) * make_float3 (inv_norm_14);
    float _S640 = _S627.z;
    *&(v_coeff_dc_13->z) = *&(v_coeff_dc_13->z) + 0.282094806432724f * _S640;
    float temp_56 = _S629 * _S640;
    if((F32_isfinite((temp_56))))
    {
        _S630 = temp_56 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S641 = atomicAdd(v_coeffs_13 + int(2), temp_56);
    }
    float temp_57 = _S632 * _S640;
    if((F32_isfinite((temp_57))))
    {
        _S630 = temp_57 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S642 = atomicAdd(v_coeffs_13 + int(5), temp_57);
    }
    float temp_58 = _S634 * _S640;
    if((F32_isfinite((temp_58))))
    {
        _S630 = temp_58 != 0.0f;
    }
    else
    {
        _S630 = false;
    }
    if(_S630)
    {
        float _S643 = atomicAdd(v_coeffs_13 + int(8), temp_58);
    }
    float3  v_dir_n_13 = make_float3 (-0.48860251903533936f * *_S626 * _S640, -0.48860251903533936f * *_S624 * _S640, 0.48860251903533936f * *_S625 * _S640);
    float3  v_viewdir_27 = v_viewdir_26 + (v_dir_n_13 - make_float3 (dot_0(v_dir_n_13, dir_n_9)) * dir_n_9) * make_float3 (inv_norm_14);
    Matrix<float, 3, 3>  _S644 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S645;
    (&_S645)->primal_0 = _S612;
    (&_S645)->differential_0 = _S644;
    float3  _S646 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S647;
    (&_S647)->primal_0 = t_20;
    (&_S647)->differential_0 = _S646;
    s_bwd_prop_mul_0(&_S645, &_S647, v_viewdir_27);
    Matrix<float, 3, 3>  _S648 = transpose_0(_S645.differential_0);
    *v_mean_13 = *v_mean_13 + v_viewdir_27;
    *v_R_13 = *v_R_13 + _S648;
    *v_t_13 = *v_t_13 + _S647.differential_0;
    return;
}

inline __device__ float3  sh2_to_color(float3  mean_21, Matrix<float, 3, 3>  R_21, float3  t_21, float3  coeff_dc_21, float * coeffs_21)
{
    float3  _S649 = mean_21 + mul_0(transpose_0(R_21), t_21);
    float _S650 = _S649.x;
    float _S651 = _S649.y;
    float _S652 = _S649.z;
    float inv_norm_15 = (F32_rsqrt((_S650 * _S650 + _S651 * _S651 + _S652 * _S652)));
    float x_17 = _S650 * inv_norm_15;
    float y_15 = _S651 * inv_norm_15;
    float z_14 = _S652 * inv_norm_15;
    float _S653 = - y_15;
    float fTmp0B_9 = -1.09254848957061768f * z_14;
    float pSH6_7 = 0.94617468118667603f * (z_14 * z_14) - 0.31539157032966614f;
    float pSH7_6 = fTmp0B_9 * x_17;
    float pSH5_6 = fTmp0B_9 * y_15;
    float pSH8_6 = 0.54627424478530884f * (x_17 * x_17 - y_15 * y_15);
    float pSH4_6 = 0.54627424478530884f * (2.0f * x_17 * y_15);
    return max_0(make_float3 (0.282094806432724f * coeff_dc_21.x + 0.48860251903533936f * (_S653 * *(coeffs_21 + int(0)) + z_14 * *(coeffs_21 + int(3)) - x_17 * *(coeffs_21 + int(6))) + (pSH4_6 * *(coeffs_21 + int(9)) + pSH5_6 * *(coeffs_21 + int(12)) + pSH6_7 * *(coeffs_21 + int(15)) + pSH7_6 * *(coeffs_21 + int(18)) + pSH8_6 * *(coeffs_21 + int(21))), 0.282094806432724f * coeff_dc_21.y + 0.48860251903533936f * (_S653 * *(coeffs_21 + int(1)) + z_14 * *(coeffs_21 + int(4)) - x_17 * *(coeffs_21 + int(7))) + (pSH4_6 * *(coeffs_21 + int(10)) + pSH5_6 * *(coeffs_21 + int(13)) + pSH6_7 * *(coeffs_21 + int(16)) + pSH7_6 * *(coeffs_21 + int(19)) + pSH8_6 * *(coeffs_21 + int(22))), 0.282094806432724f * coeff_dc_21.z + 0.48860251903533936f * (_S653 * *(coeffs_21 + int(2)) + z_14 * *(coeffs_21 + int(5)) - x_17 * *(coeffs_21 + int(8))) + (pSH4_6 * *(coeffs_21 + int(11)) + pSH5_6 * *(coeffs_21 + int(14)) + pSH6_7 * *(coeffs_21 + int(17)) + pSH7_6 * *(coeffs_21 + int(20)) + pSH8_6 * *(coeffs_21 + int(23)))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh2_to_color_vjp_inplace(float3  mean_22, Matrix<float, 3, 3>  R_22, float3  t_22, float3  coeff_dc_22, float * coeffs_22, float3  v_colors_14, float3  * v_coeff_dc_14, float * v_coeffs_14, float3  * v_mean_14, Matrix<float, 3, 3>  * v_R_14, float3  * v_t_14)
{
    Matrix<float, 3, 3>  _S654 = transpose_0(R_22);
    float3  _S655 = mean_22 + mul_0(_S654, t_22);
    float _S656 = _S655.x;
    float _S657 = _S655.y;
    float _S658 = _S655.z;
    float inv_norm_16 = (F32_rsqrt((_S656 * _S656 + _S657 * _S657 + _S658 * _S658)));
    float x_18 = _S656 * inv_norm_16;
    float y_16 = _S657 * inv_norm_16;
    float z_15 = _S658 * inv_norm_16;
    float _S659 = - y_16;
    float * _S660 = coeffs_22 + int(0);
    float * _S661 = coeffs_22 + int(3);
    float * _S662 = coeffs_22 + int(6);
    float fTmp0B_10 = -1.09254848957061768f * z_15;
    float _S663 = 2.0f * x_18;
    float pSH6_8 = 0.94617468118667603f * (z_15 * z_15) - 0.31539157032966614f;
    float pSH7_7 = fTmp0B_10 * x_18;
    float pSH5_7 = fTmp0B_10 * y_16;
    float pSH8_7 = 0.54627424478530884f * (x_18 * x_18 - y_16 * y_16);
    float pSH4_7 = 0.54627424478530884f * (_S663 * y_16);
    float * _S664 = coeffs_22 + int(9);
    float * _S665 = coeffs_22 + int(12);
    float * _S666 = coeffs_22 + int(15);
    float * _S667 = coeffs_22 + int(18);
    float * _S668 = coeffs_22 + int(21);
    float * _S669 = coeffs_22 + int(1);
    float * _S670 = coeffs_22 + int(4);
    float * _S671 = coeffs_22 + int(7);
    float * _S672 = coeffs_22 + int(10);
    float * _S673 = coeffs_22 + int(13);
    float * _S674 = coeffs_22 + int(16);
    float * _S675 = coeffs_22 + int(19);
    float * _S676 = coeffs_22 + int(22);
    float * _S677 = coeffs_22 + int(2);
    float * _S678 = coeffs_22 + int(5);
    float * _S679 = coeffs_22 + int(8);
    float * _S680 = coeffs_22 + int(11);
    float * _S681 = coeffs_22 + int(14);
    float * _S682 = coeffs_22 + int(17);
    float * _S683 = coeffs_22 + int(20);
    float * _S684 = coeffs_22 + int(23);
    float3  _S685 = v_colors_14 * make_float3 (float((0.282094806432724f * coeff_dc_22.x + 0.48860251903533936f * (_S659 * *_S660 + z_15 * *_S661 - x_18 * *_S662) + (pSH4_7 * *_S664 + pSH5_7 * *_S665 + pSH6_8 * *_S666 + pSH7_7 * *_S667 + pSH8_7 * *_S668)) >= -0.5f), float((0.282094806432724f * coeff_dc_22.y + 0.48860251903533936f * (_S659 * *_S669 + z_15 * *_S670 - x_18 * *_S671) + (pSH4_7 * *_S672 + pSH5_7 * *_S673 + pSH6_8 * *_S674 + pSH7_7 * *_S675 + pSH8_7 * *_S676)) >= -0.5f), float((0.282094806432724f * coeff_dc_22.z + 0.48860251903533936f * (_S659 * *_S677 + z_15 * *_S678 - x_18 * *_S679) + (pSH4_7 * *_S680 + pSH5_7 * *_S681 + pSH6_8 * *_S682 + pSH7_7 * *_S683 + pSH8_7 * *_S684)) >= -0.5f));
    float3  v_viewdir_28 = {};
    float _S686 = _S685.x;
    *&(v_coeff_dc_14->x) = *&(v_coeff_dc_14->x) + 0.282094806432724f * _S686;
    float * _S687 = v_coeffs_14 + int(0);
    float _S688 = -0.48860251903533936f * y_16;
    *_S687 = *_S687 + _S688 * _S686;
    float * _S689 = v_coeffs_14 + int(3);
    float _S690 = 0.48860251903533936f * z_15;
    *_S689 = *_S689 + _S690 * _S686;
    float * _S691 = v_coeffs_14 + int(6);
    float _S692 = -0.48860251903533936f * x_18;
    *_S691 = *_S691 + _S692 * _S686;
    float _S693 = -0.48860251903533936f * *_S662 * _S686;
    float _S694 = -0.48860251903533936f * *_S660 * _S686;
    float _S695 = 0.48860251903533936f * *_S661 * _S686;
    float * _S696 = v_coeffs_14 + int(9);
    *_S696 = *_S696 + pSH4_7 * _S686;
    float * _S697 = v_coeffs_14 + int(12);
    *_S697 = *_S697 + pSH5_7 * _S686;
    float * _S698 = v_coeffs_14 + int(15);
    *_S698 = *_S698 + pSH6_8 * _S686;
    float * _S699 = v_coeffs_14 + int(18);
    *_S699 = *_S699 + pSH7_7 * _S686;
    float * _S700 = v_coeffs_14 + int(21);
    *_S700 = *_S700 + pSH8_7 * _S686;
    float pSH6_z_2 = 1.89234936237335205f * z_15;
    float pSH7_z_0 = -1.09254848957061768f * x_18;
    float pSH5_z_0 = -1.09254848957061768f * y_16;
    float pSH8_x_6 = 0.54627424478530884f * _S663;
    float pSH8_y_0 = 0.54627424478530884f * (-2.0f * y_16);
    float pSH4_x_0 = 0.54627424478530884f * (2.0f * y_16);
    float3  dir_n_10 = make_float3 (x_18, y_16, z_15);
    float3  v_dir_n_14 = make_float3 (_S693 + _S686 * (pSH4_x_0 * *_S664 + pSH8_x_6 * *_S668 + fTmp0B_10 * *_S667), _S694 + _S686 * (pSH8_x_6 * *_S664 + pSH8_y_0 * *_S668 + fTmp0B_10 * *_S665), _S695 + _S686 * (pSH6_z_2 * *_S666 + pSH7_z_0 * *_S667 + pSH5_z_0 * *_S665));
    float3  v_viewdir_29 = v_viewdir_28 + (v_dir_n_14 - make_float3 (dot_0(v_dir_n_14, dir_n_10)) * dir_n_10) * make_float3 (inv_norm_16);
    float _S701 = _S685.y;
    *&(v_coeff_dc_14->y) = *&(v_coeff_dc_14->y) + 0.282094806432724f * _S701;
    float * _S702 = v_coeffs_14 + int(1);
    *_S702 = *_S702 + _S688 * _S701;
    float * _S703 = v_coeffs_14 + int(4);
    *_S703 = *_S703 + _S690 * _S701;
    float * _S704 = v_coeffs_14 + int(7);
    *_S704 = *_S704 + _S692 * _S701;
    float _S705 = -0.48860251903533936f * *_S671 * _S701;
    float _S706 = -0.48860251903533936f * *_S669 * _S701;
    float _S707 = 0.48860251903533936f * *_S670 * _S701;
    float * _S708 = v_coeffs_14 + int(10);
    *_S708 = *_S708 + pSH4_7 * _S701;
    float * _S709 = v_coeffs_14 + int(13);
    *_S709 = *_S709 + pSH5_7 * _S701;
    float * _S710 = v_coeffs_14 + int(16);
    *_S710 = *_S710 + pSH6_8 * _S701;
    float * _S711 = v_coeffs_14 + int(19);
    *_S711 = *_S711 + pSH7_7 * _S701;
    float * _S712 = v_coeffs_14 + int(22);
    *_S712 = *_S712 + pSH8_7 * _S701;
    float3  v_dir_n_15 = make_float3 (_S705 + _S701 * (pSH4_x_0 * *_S672 + pSH8_x_6 * *_S676 + fTmp0B_10 * *_S675), _S706 + _S701 * (pSH8_x_6 * *_S672 + pSH8_y_0 * *_S676 + fTmp0B_10 * *_S673), _S707 + _S701 * (pSH6_z_2 * *_S674 + pSH7_z_0 * *_S675 + pSH5_z_0 * *_S673));
    float3  v_viewdir_30 = v_viewdir_29 + (v_dir_n_15 - make_float3 (dot_0(v_dir_n_15, dir_n_10)) * dir_n_10) * make_float3 (inv_norm_16);
    float _S713 = _S685.z;
    *&(v_coeff_dc_14->z) = *&(v_coeff_dc_14->z) + 0.282094806432724f * _S713;
    float * _S714 = v_coeffs_14 + int(2);
    *_S714 = *_S714 + _S688 * _S713;
    float * _S715 = v_coeffs_14 + int(5);
    *_S715 = *_S715 + _S690 * _S713;
    float * _S716 = v_coeffs_14 + int(8);
    *_S716 = *_S716 + _S692 * _S713;
    float _S717 = -0.48860251903533936f * *_S679 * _S713;
    float _S718 = -0.48860251903533936f * *_S677 * _S713;
    float _S719 = 0.48860251903533936f * *_S678 * _S713;
    float * _S720 = v_coeffs_14 + int(11);
    *_S720 = *_S720 + pSH4_7 * _S713;
    float * _S721 = v_coeffs_14 + int(14);
    *_S721 = *_S721 + pSH5_7 * _S713;
    float * _S722 = v_coeffs_14 + int(17);
    *_S722 = *_S722 + pSH6_8 * _S713;
    float * _S723 = v_coeffs_14 + int(20);
    *_S723 = *_S723 + pSH7_7 * _S713;
    float * _S724 = v_coeffs_14 + int(23);
    *_S724 = *_S724 + pSH8_7 * _S713;
    float3  v_dir_n_16 = make_float3 (_S717 + _S713 * (pSH4_x_0 * *_S680 + pSH8_x_6 * *_S684 + fTmp0B_10 * *_S683), _S718 + _S713 * (pSH8_x_6 * *_S680 + pSH8_y_0 * *_S684 + fTmp0B_10 * *_S681), _S719 + _S713 * (pSH6_z_2 * *_S682 + pSH7_z_0 * *_S683 + pSH5_z_0 * *_S681));
    float3  v_viewdir_31 = v_viewdir_30 + (v_dir_n_16 - make_float3 (dot_0(v_dir_n_16, dir_n_10)) * dir_n_10) * make_float3 (inv_norm_16);
    Matrix<float, 3, 3>  _S725 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S726;
    (&_S726)->primal_0 = _S654;
    (&_S726)->differential_0 = _S725;
    float3  _S727 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S728;
    (&_S728)->primal_0 = t_22;
    (&_S728)->differential_0 = _S727;
    s_bwd_prop_mul_0(&_S726, &_S728, v_viewdir_31);
    Matrix<float, 3, 3>  _S729 = transpose_0(_S726.differential_0);
    *v_mean_14 = *v_mean_14 + v_viewdir_31;
    *v_R_14 = *v_R_14 + _S729;
    *v_t_14 = *v_t_14 + _S728.differential_0;
    return;
}

inline __device__ void sh2_to_color_vjp_atomic(float3  mean_23, Matrix<float, 3, 3>  R_23, float3  t_23, float3  coeff_dc_23, float * coeffs_23, float3  v_colors_15, float3  * v_coeff_dc_15, float * v_coeffs_15, float3  * v_mean_15, Matrix<float, 3, 3>  * v_R_15, float3  * v_t_15)
{
    Matrix<float, 3, 3>  _S730 = transpose_0(R_23);
    float3  _S731 = mean_23 + mul_0(_S730, t_23);
    float _S732 = _S731.x;
    float _S733 = _S731.y;
    float _S734 = _S731.z;
    float inv_norm_17 = (F32_rsqrt((_S732 * _S732 + _S733 * _S733 + _S734 * _S734)));
    float x_19 = _S732 * inv_norm_17;
    float y_17 = _S733 * inv_norm_17;
    float z_16 = _S734 * inv_norm_17;
    float _S735 = - y_17;
    float * _S736 = coeffs_23 + int(0);
    float * _S737 = coeffs_23 + int(3);
    float * _S738 = coeffs_23 + int(6);
    float fTmp0B_11 = -1.09254848957061768f * z_16;
    float _S739 = 2.0f * x_19;
    float pSH6_9 = 0.94617468118667603f * (z_16 * z_16) - 0.31539157032966614f;
    float pSH7_8 = fTmp0B_11 * x_19;
    float pSH5_8 = fTmp0B_11 * y_17;
    float pSH8_8 = 0.54627424478530884f * (x_19 * x_19 - y_17 * y_17);
    float pSH4_8 = 0.54627424478530884f * (_S739 * y_17);
    float * _S740 = coeffs_23 + int(9);
    float * _S741 = coeffs_23 + int(12);
    float * _S742 = coeffs_23 + int(15);
    float * _S743 = coeffs_23 + int(18);
    float * _S744 = coeffs_23 + int(21);
    float * _S745 = coeffs_23 + int(1);
    float * _S746 = coeffs_23 + int(4);
    float * _S747 = coeffs_23 + int(7);
    float * _S748 = coeffs_23 + int(10);
    float * _S749 = coeffs_23 + int(13);
    float * _S750 = coeffs_23 + int(16);
    float * _S751 = coeffs_23 + int(19);
    float * _S752 = coeffs_23 + int(22);
    float * _S753 = coeffs_23 + int(2);
    float * _S754 = coeffs_23 + int(5);
    float * _S755 = coeffs_23 + int(8);
    float * _S756 = coeffs_23 + int(11);
    float * _S757 = coeffs_23 + int(14);
    float * _S758 = coeffs_23 + int(17);
    float * _S759 = coeffs_23 + int(20);
    float * _S760 = coeffs_23 + int(23);
    float3  _S761 = v_colors_15 * make_float3 (float((0.282094806432724f * coeff_dc_23.x + 0.48860251903533936f * (_S735 * *_S736 + z_16 * *_S737 - x_19 * *_S738) + (pSH4_8 * *_S740 + pSH5_8 * *_S741 + pSH6_9 * *_S742 + pSH7_8 * *_S743 + pSH8_8 * *_S744)) >= -0.5f), float((0.282094806432724f * coeff_dc_23.y + 0.48860251903533936f * (_S735 * *_S745 + z_16 * *_S746 - x_19 * *_S747) + (pSH4_8 * *_S748 + pSH5_8 * *_S749 + pSH6_9 * *_S750 + pSH7_8 * *_S751 + pSH8_8 * *_S752)) >= -0.5f), float((0.282094806432724f * coeff_dc_23.z + 0.48860251903533936f * (_S735 * *_S753 + z_16 * *_S754 - x_19 * *_S755) + (pSH4_8 * *_S756 + pSH5_8 * *_S757 + pSH6_9 * *_S758 + pSH7_8 * *_S759 + pSH8_8 * *_S760)) >= -0.5f));
    float3  v_viewdir_32 = {};
    float _S762 = _S761.x;
    *&(v_coeff_dc_15->x) = *&(v_coeff_dc_15->x) + 0.282094806432724f * _S762;
    float _S763 = -0.48860251903533936f * y_17;
    float temp_59 = _S763 * _S762;
    bool _S764;
    if((F32_isfinite((temp_59))))
    {
        _S764 = temp_59 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S765 = atomicAdd(v_coeffs_15 + int(0), temp_59);
    }
    float _S766 = 0.48860251903533936f * z_16;
    float temp_60 = _S766 * _S762;
    if((F32_isfinite((temp_60))))
    {
        _S764 = temp_60 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S767 = atomicAdd(v_coeffs_15 + int(3), temp_60);
    }
    float _S768 = -0.48860251903533936f * x_19;
    float temp_61 = _S768 * _S762;
    if((F32_isfinite((temp_61))))
    {
        _S764 = temp_61 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S769 = atomicAdd(v_coeffs_15 + int(6), temp_61);
    }
    float _S770 = -0.48860251903533936f * *_S738 * _S762;
    float _S771 = -0.48860251903533936f * *_S736 * _S762;
    float _S772 = 0.48860251903533936f * *_S737 * _S762;
    float temp_62 = pSH4_8 * _S762;
    if((F32_isfinite((temp_62))))
    {
        _S764 = temp_62 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S773 = atomicAdd(v_coeffs_15 + int(9), temp_62);
    }
    float temp_63 = pSH5_8 * _S762;
    if((F32_isfinite((temp_63))))
    {
        _S764 = temp_63 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S774 = atomicAdd(v_coeffs_15 + int(12), temp_63);
    }
    float temp_64 = pSH6_9 * _S762;
    if((F32_isfinite((temp_64))))
    {
        _S764 = temp_64 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S775 = atomicAdd(v_coeffs_15 + int(15), temp_64);
    }
    float temp_65 = pSH7_8 * _S762;
    if((F32_isfinite((temp_65))))
    {
        _S764 = temp_65 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S776 = atomicAdd(v_coeffs_15 + int(18), temp_65);
    }
    float temp_66 = pSH8_8 * _S762;
    if((F32_isfinite((temp_66))))
    {
        _S764 = temp_66 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S777 = atomicAdd(v_coeffs_15 + int(21), temp_66);
    }
    float pSH6_z_3 = 1.89234936237335205f * z_16;
    float pSH7_z_1 = -1.09254848957061768f * x_19;
    float pSH5_z_1 = -1.09254848957061768f * y_17;
    float pSH8_x_7 = 0.54627424478530884f * _S739;
    float pSH8_y_1 = 0.54627424478530884f * (-2.0f * y_17);
    float pSH4_x_1 = 0.54627424478530884f * (2.0f * y_17);
    float3  dir_n_11 = make_float3 (x_19, y_17, z_16);
    float3  v_dir_n_17 = make_float3 (_S770 + _S762 * (pSH4_x_1 * *_S740 + pSH8_x_7 * *_S744 + fTmp0B_11 * *_S743), _S771 + _S762 * (pSH8_x_7 * *_S740 + pSH8_y_1 * *_S744 + fTmp0B_11 * *_S741), _S772 + _S762 * (pSH6_z_3 * *_S742 + pSH7_z_1 * *_S743 + pSH5_z_1 * *_S741));
    float3  v_viewdir_33 = v_viewdir_32 + (v_dir_n_17 - make_float3 (dot_0(v_dir_n_17, dir_n_11)) * dir_n_11) * make_float3 (inv_norm_17);
    float _S778 = _S761.y;
    *&(v_coeff_dc_15->y) = *&(v_coeff_dc_15->y) + 0.282094806432724f * _S778;
    float temp_67 = _S763 * _S778;
    if((F32_isfinite((temp_67))))
    {
        _S764 = temp_67 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S779 = atomicAdd(v_coeffs_15 + int(1), temp_67);
    }
    float temp_68 = _S766 * _S778;
    if((F32_isfinite((temp_68))))
    {
        _S764 = temp_68 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S780 = atomicAdd(v_coeffs_15 + int(4), temp_68);
    }
    float temp_69 = _S768 * _S778;
    if((F32_isfinite((temp_69))))
    {
        _S764 = temp_69 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S781 = atomicAdd(v_coeffs_15 + int(7), temp_69);
    }
    float _S782 = -0.48860251903533936f * *_S747 * _S778;
    float _S783 = -0.48860251903533936f * *_S745 * _S778;
    float _S784 = 0.48860251903533936f * *_S746 * _S778;
    float temp_70 = pSH4_8 * _S778;
    if((F32_isfinite((temp_70))))
    {
        _S764 = temp_70 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S785 = atomicAdd(v_coeffs_15 + int(10), temp_70);
    }
    float temp_71 = pSH5_8 * _S778;
    if((F32_isfinite((temp_71))))
    {
        _S764 = temp_71 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S786 = atomicAdd(v_coeffs_15 + int(13), temp_71);
    }
    float temp_72 = pSH6_9 * _S778;
    if((F32_isfinite((temp_72))))
    {
        _S764 = temp_72 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S787 = atomicAdd(v_coeffs_15 + int(16), temp_72);
    }
    float temp_73 = pSH7_8 * _S778;
    if((F32_isfinite((temp_73))))
    {
        _S764 = temp_73 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S788 = atomicAdd(v_coeffs_15 + int(19), temp_73);
    }
    float temp_74 = pSH8_8 * _S778;
    if((F32_isfinite((temp_74))))
    {
        _S764 = temp_74 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S789 = atomicAdd(v_coeffs_15 + int(22), temp_74);
    }
    float3  v_dir_n_18 = make_float3 (_S782 + _S778 * (pSH4_x_1 * *_S748 + pSH8_x_7 * *_S752 + fTmp0B_11 * *_S751), _S783 + _S778 * (pSH8_x_7 * *_S748 + pSH8_y_1 * *_S752 + fTmp0B_11 * *_S749), _S784 + _S778 * (pSH6_z_3 * *_S750 + pSH7_z_1 * *_S751 + pSH5_z_1 * *_S749));
    float3  v_viewdir_34 = v_viewdir_33 + (v_dir_n_18 - make_float3 (dot_0(v_dir_n_18, dir_n_11)) * dir_n_11) * make_float3 (inv_norm_17);
    float _S790 = _S761.z;
    *&(v_coeff_dc_15->z) = *&(v_coeff_dc_15->z) + 0.282094806432724f * _S790;
    float temp_75 = _S763 * _S790;
    if((F32_isfinite((temp_75))))
    {
        _S764 = temp_75 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S791 = atomicAdd(v_coeffs_15 + int(2), temp_75);
    }
    float temp_76 = _S766 * _S790;
    if((F32_isfinite((temp_76))))
    {
        _S764 = temp_76 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S792 = atomicAdd(v_coeffs_15 + int(5), temp_76);
    }
    float temp_77 = _S768 * _S790;
    if((F32_isfinite((temp_77))))
    {
        _S764 = temp_77 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S793 = atomicAdd(v_coeffs_15 + int(8), temp_77);
    }
    float _S794 = -0.48860251903533936f * *_S755 * _S790;
    float _S795 = -0.48860251903533936f * *_S753 * _S790;
    float _S796 = 0.48860251903533936f * *_S754 * _S790;
    float temp_78 = pSH4_8 * _S790;
    if((F32_isfinite((temp_78))))
    {
        _S764 = temp_78 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S797 = atomicAdd(v_coeffs_15 + int(11), temp_78);
    }
    float temp_79 = pSH5_8 * _S790;
    if((F32_isfinite((temp_79))))
    {
        _S764 = temp_79 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S798 = atomicAdd(v_coeffs_15 + int(14), temp_79);
    }
    float temp_80 = pSH6_9 * _S790;
    if((F32_isfinite((temp_80))))
    {
        _S764 = temp_80 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S799 = atomicAdd(v_coeffs_15 + int(17), temp_80);
    }
    float temp_81 = pSH7_8 * _S790;
    if((F32_isfinite((temp_81))))
    {
        _S764 = temp_81 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S800 = atomicAdd(v_coeffs_15 + int(20), temp_81);
    }
    float temp_82 = pSH8_8 * _S790;
    if((F32_isfinite((temp_82))))
    {
        _S764 = temp_82 != 0.0f;
    }
    else
    {
        _S764 = false;
    }
    if(_S764)
    {
        float _S801 = atomicAdd(v_coeffs_15 + int(23), temp_82);
    }
    float3  v_dir_n_19 = make_float3 (_S794 + _S790 * (pSH4_x_1 * *_S756 + pSH8_x_7 * *_S760 + fTmp0B_11 * *_S759), _S795 + _S790 * (pSH8_x_7 * *_S756 + pSH8_y_1 * *_S760 + fTmp0B_11 * *_S757), _S796 + _S790 * (pSH6_z_3 * *_S758 + pSH7_z_1 * *_S759 + pSH5_z_1 * *_S757));
    float3  v_viewdir_35 = v_viewdir_34 + (v_dir_n_19 - make_float3 (dot_0(v_dir_n_19, dir_n_11)) * dir_n_11) * make_float3 (inv_norm_17);
    Matrix<float, 3, 3>  _S802 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S803;
    (&_S803)->primal_0 = _S730;
    (&_S803)->differential_0 = _S802;
    float3  _S804 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S805;
    (&_S805)->primal_0 = t_23;
    (&_S805)->differential_0 = _S804;
    s_bwd_prop_mul_0(&_S803, &_S805, v_viewdir_35);
    Matrix<float, 3, 3>  _S806 = transpose_0(_S803.differential_0);
    *v_mean_15 = *v_mean_15 + v_viewdir_35;
    *v_R_15 = *v_R_15 + _S806;
    *v_t_15 = *v_t_15 + _S805.differential_0;
    return;
}

inline __device__ float3  sh3_to_color(float3  mean_24, Matrix<float, 3, 3>  R_24, float3  t_24, float3  coeff_dc_24, float * coeffs_24)
{
    float3  _S807 = mean_24 + mul_0(transpose_0(R_24), t_24);
    float _S808 = _S807.x;
    float _S809 = _S807.y;
    float _S810 = _S807.z;
    float inv_norm_18 = (F32_rsqrt((_S808 * _S808 + _S809 * _S809 + _S810 * _S810)));
    float x_20 = _S808 * inv_norm_18;
    float y_18 = _S809 * inv_norm_18;
    float z_17 = _S810 * inv_norm_18;
    float _S811 = - y_18;
    float z2_6 = z_17 * z_17;
    float fTmp0B_12 = -1.09254848957061768f * z_17;
    float fC1_6 = x_20 * x_20 - y_18 * y_18;
    float fS1_6 = 2.0f * x_20 * y_18;
    float pSH6_10 = 0.94617468118667603f * z2_6 - 0.31539157032966614f;
    float pSH7_9 = fTmp0B_12 * x_20;
    float pSH5_9 = fTmp0B_12 * y_18;
    float pSH8_9 = 0.54627424478530884f * fC1_6;
    float pSH4_9 = 0.54627424478530884f * fS1_6;
    float fTmp0C_6 = -2.28522896766662598f * z2_6 + 0.4570457935333252f;
    float fTmp1B_6 = 1.44530570507049561f * z_17;
    float pSH12_5 = z_17 * (1.86588168144226074f * z2_6 - 1.11952900886535645f);
    float pSH13_4 = fTmp0C_6 * x_20;
    float pSH11_4 = fTmp0C_6 * y_18;
    float pSH14_4 = fTmp1B_6 * fC1_6;
    float pSH10_4 = fTmp1B_6 * fS1_6;
    float pSH15_4 = -0.59004360437393188f * (x_20 * fC1_6 - y_18 * fS1_6);
    float pSH9_4 = -0.59004360437393188f * (x_20 * fS1_6 + y_18 * fC1_6);
    return max_0(make_float3 (0.282094806432724f * coeff_dc_24.x + 0.48860251903533936f * (_S811 * *(coeffs_24 + int(0)) + z_17 * *(coeffs_24 + int(3)) - x_20 * *(coeffs_24 + int(6))) + (pSH4_9 * *(coeffs_24 + int(9)) + pSH5_9 * *(coeffs_24 + int(12)) + pSH6_10 * *(coeffs_24 + int(15)) + pSH7_9 * *(coeffs_24 + int(18)) + pSH8_9 * *(coeffs_24 + int(21))) + (pSH9_4 * *(coeffs_24 + int(24)) + pSH10_4 * *(coeffs_24 + int(27)) + pSH11_4 * *(coeffs_24 + int(30)) + pSH12_5 * *(coeffs_24 + int(33)) + pSH13_4 * *(coeffs_24 + int(36)) + pSH14_4 * *(coeffs_24 + int(39)) + pSH15_4 * *(coeffs_24 + int(42))), 0.282094806432724f * coeff_dc_24.y + 0.48860251903533936f * (_S811 * *(coeffs_24 + int(1)) + z_17 * *(coeffs_24 + int(4)) - x_20 * *(coeffs_24 + int(7))) + (pSH4_9 * *(coeffs_24 + int(10)) + pSH5_9 * *(coeffs_24 + int(13)) + pSH6_10 * *(coeffs_24 + int(16)) + pSH7_9 * *(coeffs_24 + int(19)) + pSH8_9 * *(coeffs_24 + int(22))) + (pSH9_4 * *(coeffs_24 + int(25)) + pSH10_4 * *(coeffs_24 + int(28)) + pSH11_4 * *(coeffs_24 + int(31)) + pSH12_5 * *(coeffs_24 + int(34)) + pSH13_4 * *(coeffs_24 + int(37)) + pSH14_4 * *(coeffs_24 + int(40)) + pSH15_4 * *(coeffs_24 + int(43))), 0.282094806432724f * coeff_dc_24.z + 0.48860251903533936f * (_S811 * *(coeffs_24 + int(2)) + z_17 * *(coeffs_24 + int(5)) - x_20 * *(coeffs_24 + int(8))) + (pSH4_9 * *(coeffs_24 + int(11)) + pSH5_9 * *(coeffs_24 + int(14)) + pSH6_10 * *(coeffs_24 + int(17)) + pSH7_9 * *(coeffs_24 + int(20)) + pSH8_9 * *(coeffs_24 + int(23))) + (pSH9_4 * *(coeffs_24 + int(26)) + pSH10_4 * *(coeffs_24 + int(29)) + pSH11_4 * *(coeffs_24 + int(32)) + pSH12_5 * *(coeffs_24 + int(35)) + pSH13_4 * *(coeffs_24 + int(38)) + pSH14_4 * *(coeffs_24 + int(41)) + pSH15_4 * *(coeffs_24 + int(44)))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh3_to_color_vjp_inplace(float3  mean_25, Matrix<float, 3, 3>  R_25, float3  t_25, float3  coeff_dc_25, float * coeffs_25, float3  v_colors_16, float3  * v_coeff_dc_16, float * v_coeffs_16, float3  * v_mean_16, Matrix<float, 3, 3>  * v_R_16, float3  * v_t_16)
{
    Matrix<float, 3, 3>  _S812 = transpose_0(R_25);
    float3  _S813 = mean_25 + mul_0(_S812, t_25);
    float _S814 = _S813.x;
    float _S815 = _S813.y;
    float _S816 = _S813.z;
    float inv_norm_19 = (F32_rsqrt((_S814 * _S814 + _S815 * _S815 + _S816 * _S816)));
    float x_21 = _S814 * inv_norm_19;
    float y_19 = _S815 * inv_norm_19;
    float z_18 = _S816 * inv_norm_19;
    float _S817 = - y_19;
    float * _S818 = coeffs_25 + int(0);
    float * _S819 = coeffs_25 + int(3);
    float * _S820 = coeffs_25 + int(6);
    float z2_7 = z_18 * z_18;
    float fTmp0B_13 = -1.09254848957061768f * z_18;
    float fC1_7 = x_21 * x_21 - y_19 * y_19;
    float _S821 = 2.0f * x_21;
    float fS1_7 = _S821 * y_19;
    float pSH6_11 = 0.94617468118667603f * z2_7 - 0.31539157032966614f;
    float pSH7_10 = fTmp0B_13 * x_21;
    float pSH5_10 = fTmp0B_13 * y_19;
    float pSH8_10 = 0.54627424478530884f * fC1_7;
    float pSH4_10 = 0.54627424478530884f * fS1_7;
    float * _S822 = coeffs_25 + int(9);
    float * _S823 = coeffs_25 + int(12);
    float * _S824 = coeffs_25 + int(15);
    float * _S825 = coeffs_25 + int(18);
    float * _S826 = coeffs_25 + int(21);
    float fTmp0C_7 = -2.28522896766662598f * z2_7 + 0.4570457935333252f;
    float fTmp1B_7 = 1.44530570507049561f * z_18;
    float pSH12_6 = z_18 * (1.86588168144226074f * z2_7 - 1.11952900886535645f);
    float pSH13_5 = fTmp0C_7 * x_21;
    float pSH11_5 = fTmp0C_7 * y_19;
    float pSH14_5 = fTmp1B_7 * fC1_7;
    float pSH10_5 = fTmp1B_7 * fS1_7;
    float pSH15_5 = -0.59004360437393188f * (x_21 * fC1_7 - y_19 * fS1_7);
    float pSH9_5 = -0.59004360437393188f * (x_21 * fS1_7 + y_19 * fC1_7);
    float * _S827 = coeffs_25 + int(24);
    float * _S828 = coeffs_25 + int(27);
    float * _S829 = coeffs_25 + int(30);
    float * _S830 = coeffs_25 + int(33);
    float * _S831 = coeffs_25 + int(36);
    float * _S832 = coeffs_25 + int(39);
    float * _S833 = coeffs_25 + int(42);
    float * _S834 = coeffs_25 + int(1);
    float * _S835 = coeffs_25 + int(4);
    float * _S836 = coeffs_25 + int(7);
    float * _S837 = coeffs_25 + int(10);
    float * _S838 = coeffs_25 + int(13);
    float * _S839 = coeffs_25 + int(16);
    float * _S840 = coeffs_25 + int(19);
    float * _S841 = coeffs_25 + int(22);
    float * _S842 = coeffs_25 + int(25);
    float * _S843 = coeffs_25 + int(28);
    float * _S844 = coeffs_25 + int(31);
    float * _S845 = coeffs_25 + int(34);
    float * _S846 = coeffs_25 + int(37);
    float * _S847 = coeffs_25 + int(40);
    float * _S848 = coeffs_25 + int(43);
    float * _S849 = coeffs_25 + int(2);
    float * _S850 = coeffs_25 + int(5);
    float * _S851 = coeffs_25 + int(8);
    float * _S852 = coeffs_25 + int(11);
    float * _S853 = coeffs_25 + int(14);
    float * _S854 = coeffs_25 + int(17);
    float * _S855 = coeffs_25 + int(20);
    float * _S856 = coeffs_25 + int(23);
    float * _S857 = coeffs_25 + int(26);
    float * _S858 = coeffs_25 + int(29);
    float * _S859 = coeffs_25 + int(32);
    float * _S860 = coeffs_25 + int(35);
    float * _S861 = coeffs_25 + int(38);
    float * _S862 = coeffs_25 + int(41);
    float * _S863 = coeffs_25 + int(44);
    float3  _S864 = v_colors_16 * make_float3 (float((0.282094806432724f * coeff_dc_25.x + 0.48860251903533936f * (_S817 * *_S818 + z_18 * *_S819 - x_21 * *_S820) + (pSH4_10 * *_S822 + pSH5_10 * *_S823 + pSH6_11 * *_S824 + pSH7_10 * *_S825 + pSH8_10 * *_S826) + (pSH9_5 * *_S827 + pSH10_5 * *_S828 + pSH11_5 * *_S829 + pSH12_6 * *_S830 + pSH13_5 * *_S831 + pSH14_5 * *_S832 + pSH15_5 * *_S833)) >= -0.5f), float((0.282094806432724f * coeff_dc_25.y + 0.48860251903533936f * (_S817 * *_S834 + z_18 * *_S835 - x_21 * *_S836) + (pSH4_10 * *_S837 + pSH5_10 * *_S838 + pSH6_11 * *_S839 + pSH7_10 * *_S840 + pSH8_10 * *_S841) + (pSH9_5 * *_S842 + pSH10_5 * *_S843 + pSH11_5 * *_S844 + pSH12_6 * *_S845 + pSH13_5 * *_S846 + pSH14_5 * *_S847 + pSH15_5 * *_S848)) >= -0.5f), float((0.282094806432724f * coeff_dc_25.z + 0.48860251903533936f * (_S817 * *_S849 + z_18 * *_S850 - x_21 * *_S851) + (pSH4_10 * *_S852 + pSH5_10 * *_S853 + pSH6_11 * *_S854 + pSH7_10 * *_S855 + pSH8_10 * *_S856) + (pSH9_5 * *_S857 + pSH10_5 * *_S858 + pSH11_5 * *_S859 + pSH12_6 * *_S860 + pSH13_5 * *_S861 + pSH14_5 * *_S862 + pSH15_5 * *_S863)) >= -0.5f));
    float3  v_viewdir_36 = {};
    float _S865 = _S864.x;
    *&(v_coeff_dc_16->x) = *&(v_coeff_dc_16->x) + 0.282094806432724f * _S865;
    float * _S866 = v_coeffs_16 + int(0);
    float _S867 = -0.48860251903533936f * y_19;
    *_S866 = *_S866 + _S867 * _S865;
    float * _S868 = v_coeffs_16 + int(3);
    float _S869 = 0.48860251903533936f * z_18;
    *_S868 = *_S868 + _S869 * _S865;
    float * _S870 = v_coeffs_16 + int(6);
    float _S871 = -0.48860251903533936f * x_21;
    *_S870 = *_S870 + _S871 * _S865;
    float _S872 = -0.48860251903533936f * *_S820 * _S865;
    float _S873 = -0.48860251903533936f * *_S818 * _S865;
    float _S874 = 0.48860251903533936f * *_S819 * _S865;
    float * _S875 = v_coeffs_16 + int(9);
    *_S875 = *_S875 + pSH4_10 * _S865;
    float * _S876 = v_coeffs_16 + int(12);
    *_S876 = *_S876 + pSH5_10 * _S865;
    float * _S877 = v_coeffs_16 + int(15);
    *_S877 = *_S877 + pSH6_11 * _S865;
    float * _S878 = v_coeffs_16 + int(18);
    *_S878 = *_S878 + pSH7_10 * _S865;
    float * _S879 = v_coeffs_16 + int(21);
    *_S879 = *_S879 + pSH8_10 * _S865;
    float fC1_y_4 = -2.0f * y_19;
    float fS1_x_4 = 2.0f * y_19;
    float pSH6_z_4 = 1.89234936237335205f * z_18;
    float pSH7_z_2 = -1.09254848957061768f * x_21;
    float pSH5_z_2 = -1.09254848957061768f * y_19;
    float pSH8_x_8 = 0.54627424478530884f * _S821;
    float pSH8_y_2 = 0.54627424478530884f * fC1_y_4;
    float pSH4_x_2 = 0.54627424478530884f * fS1_x_4;
    float v_x_6 = _S872 + _S865 * (pSH4_x_2 * *_S822 + pSH8_x_8 * *_S826 + fTmp0B_13 * *_S825);
    float v_y_6 = _S873 + _S865 * (pSH8_x_8 * *_S822 + pSH8_y_2 * *_S826 + fTmp0B_13 * *_S823);
    float v_z_6 = _S874 + _S865 * (pSH6_z_4 * *_S824 + pSH7_z_2 * *_S825 + pSH5_z_2 * *_S823);
    float * _S880 = v_coeffs_16 + int(24);
    *_S880 = *_S880 + pSH9_5 * _S865;
    float * _S881 = v_coeffs_16 + int(27);
    *_S881 = *_S881 + pSH10_5 * _S865;
    float * _S882 = v_coeffs_16 + int(30);
    *_S882 = *_S882 + pSH11_5 * _S865;
    float * _S883 = v_coeffs_16 + int(33);
    *_S883 = *_S883 + pSH12_6 * _S865;
    float * _S884 = v_coeffs_16 + int(36);
    *_S884 = *_S884 + pSH13_5 * _S865;
    float * _S885 = v_coeffs_16 + int(39);
    *_S885 = *_S885 + pSH14_5 * _S865;
    float * _S886 = v_coeffs_16 + int(42);
    *_S886 = *_S886 + pSH15_5 * _S865;
    float fTmp0C_z_4 = -4.57045793533325195f * z_18;
    float _S887 = x_21 * _S821;
    float _S888 = y_19 * _S821;
    float pSH12_z_2 = 5.59764480590820312f * z2_7 - 1.11952900886535645f;
    float pSH13_z_0 = fTmp0C_z_4 * x_21;
    float pSH11_z_0 = fTmp0C_z_4 * y_19;
    float pSH14_x_4 = fTmp1B_7 * _S821;
    float pSH14_y_0 = fTmp1B_7 * fC1_y_4;
    float pSH14_z_0 = 1.44530570507049561f * fC1_7;
    float pSH10_x_0 = fTmp1B_7 * fS1_x_4;
    float pSH10_z_0 = 1.44530570507049561f * fS1_7;
    float pSH15_x_0 = -0.59004360437393188f * (fC1_7 + _S887 - y_19 * fS1_x_4);
    float pSH15_y_0 = -0.59004360437393188f * (x_21 * fC1_y_4 - fS1_7 - _S888);
    float pSH9_x_0 = -0.59004360437393188f * (fS1_7 + x_21 * fS1_x_4 + _S888);
    float pSH9_y_0 = -0.59004360437393188f * (_S887 + fC1_7 + y_19 * fC1_y_4);
    float3  dir_n_12 = make_float3 (x_21, y_19, z_18);
    float3  v_dir_n_20 = make_float3 (v_x_6 + _S865 * (pSH9_x_0 * *_S827 + pSH15_x_0 * *_S833 + pSH10_x_0 * *_S828 + pSH14_x_4 * *_S832 + fTmp0C_7 * *_S831), v_y_6 + _S865 * (pSH9_y_0 * *_S827 + pSH15_y_0 * *_S833 + pSH14_x_4 * *_S828 + pSH14_y_0 * *_S832 + fTmp0C_7 * *_S829), v_z_6 + _S865 * (pSH12_z_2 * *_S830 + pSH13_z_0 * *_S831 + pSH11_z_0 * *_S829 + pSH14_z_0 * *_S832 + pSH10_z_0 * *_S828));
    float3  v_viewdir_37 = v_viewdir_36 + (v_dir_n_20 - make_float3 (dot_0(v_dir_n_20, dir_n_12)) * dir_n_12) * make_float3 (inv_norm_19);
    float _S889 = _S864.y;
    *&(v_coeff_dc_16->y) = *&(v_coeff_dc_16->y) + 0.282094806432724f * _S889;
    float * _S890 = v_coeffs_16 + int(1);
    *_S890 = *_S890 + _S867 * _S889;
    float * _S891 = v_coeffs_16 + int(4);
    *_S891 = *_S891 + _S869 * _S889;
    float * _S892 = v_coeffs_16 + int(7);
    *_S892 = *_S892 + _S871 * _S889;
    float _S893 = -0.48860251903533936f * *_S836 * _S889;
    float _S894 = -0.48860251903533936f * *_S834 * _S889;
    float _S895 = 0.48860251903533936f * *_S835 * _S889;
    float * _S896 = v_coeffs_16 + int(10);
    *_S896 = *_S896 + pSH4_10 * _S889;
    float * _S897 = v_coeffs_16 + int(13);
    *_S897 = *_S897 + pSH5_10 * _S889;
    float * _S898 = v_coeffs_16 + int(16);
    *_S898 = *_S898 + pSH6_11 * _S889;
    float * _S899 = v_coeffs_16 + int(19);
    *_S899 = *_S899 + pSH7_10 * _S889;
    float * _S900 = v_coeffs_16 + int(22);
    *_S900 = *_S900 + pSH8_10 * _S889;
    float v_x_7 = _S893 + _S889 * (pSH4_x_2 * *_S837 + pSH8_x_8 * *_S841 + fTmp0B_13 * *_S840);
    float v_y_7 = _S894 + _S889 * (pSH8_x_8 * *_S837 + pSH8_y_2 * *_S841 + fTmp0B_13 * *_S838);
    float v_z_7 = _S895 + _S889 * (pSH6_z_4 * *_S839 + pSH7_z_2 * *_S840 + pSH5_z_2 * *_S838);
    float * _S901 = v_coeffs_16 + int(25);
    *_S901 = *_S901 + pSH9_5 * _S889;
    float * _S902 = v_coeffs_16 + int(28);
    *_S902 = *_S902 + pSH10_5 * _S889;
    float * _S903 = v_coeffs_16 + int(31);
    *_S903 = *_S903 + pSH11_5 * _S889;
    float * _S904 = v_coeffs_16 + int(34);
    *_S904 = *_S904 + pSH12_6 * _S889;
    float * _S905 = v_coeffs_16 + int(37);
    *_S905 = *_S905 + pSH13_5 * _S889;
    float * _S906 = v_coeffs_16 + int(40);
    *_S906 = *_S906 + pSH14_5 * _S889;
    float * _S907 = v_coeffs_16 + int(43);
    *_S907 = *_S907 + pSH15_5 * _S889;
    float3  v_dir_n_21 = make_float3 (v_x_7 + _S889 * (pSH9_x_0 * *_S842 + pSH15_x_0 * *_S848 + pSH10_x_0 * *_S843 + pSH14_x_4 * *_S847 + fTmp0C_7 * *_S846), v_y_7 + _S889 * (pSH9_y_0 * *_S842 + pSH15_y_0 * *_S848 + pSH14_x_4 * *_S843 + pSH14_y_0 * *_S847 + fTmp0C_7 * *_S844), v_z_7 + _S889 * (pSH12_z_2 * *_S845 + pSH13_z_0 * *_S846 + pSH11_z_0 * *_S844 + pSH14_z_0 * *_S847 + pSH10_z_0 * *_S843));
    float3  v_viewdir_38 = v_viewdir_37 + (v_dir_n_21 - make_float3 (dot_0(v_dir_n_21, dir_n_12)) * dir_n_12) * make_float3 (inv_norm_19);
    float _S908 = _S864.z;
    *&(v_coeff_dc_16->z) = *&(v_coeff_dc_16->z) + 0.282094806432724f * _S908;
    float * _S909 = v_coeffs_16 + int(2);
    *_S909 = *_S909 + _S867 * _S908;
    float * _S910 = v_coeffs_16 + int(5);
    *_S910 = *_S910 + _S869 * _S908;
    float * _S911 = v_coeffs_16 + int(8);
    *_S911 = *_S911 + _S871 * _S908;
    float _S912 = -0.48860251903533936f * *_S851 * _S908;
    float _S913 = -0.48860251903533936f * *_S849 * _S908;
    float _S914 = 0.48860251903533936f * *_S850 * _S908;
    float * _S915 = v_coeffs_16 + int(11);
    *_S915 = *_S915 + pSH4_10 * _S908;
    float * _S916 = v_coeffs_16 + int(14);
    *_S916 = *_S916 + pSH5_10 * _S908;
    float * _S917 = v_coeffs_16 + int(17);
    *_S917 = *_S917 + pSH6_11 * _S908;
    float * _S918 = v_coeffs_16 + int(20);
    *_S918 = *_S918 + pSH7_10 * _S908;
    float * _S919 = v_coeffs_16 + int(23);
    *_S919 = *_S919 + pSH8_10 * _S908;
    float v_x_8 = _S912 + _S908 * (pSH4_x_2 * *_S852 + pSH8_x_8 * *_S856 + fTmp0B_13 * *_S855);
    float v_y_8 = _S913 + _S908 * (pSH8_x_8 * *_S852 + pSH8_y_2 * *_S856 + fTmp0B_13 * *_S853);
    float v_z_8 = _S914 + _S908 * (pSH6_z_4 * *_S854 + pSH7_z_2 * *_S855 + pSH5_z_2 * *_S853);
    float * _S920 = v_coeffs_16 + int(26);
    *_S920 = *_S920 + pSH9_5 * _S908;
    float * _S921 = v_coeffs_16 + int(29);
    *_S921 = *_S921 + pSH10_5 * _S908;
    float * _S922 = v_coeffs_16 + int(32);
    *_S922 = *_S922 + pSH11_5 * _S908;
    float * _S923 = v_coeffs_16 + int(35);
    *_S923 = *_S923 + pSH12_6 * _S908;
    float * _S924 = v_coeffs_16 + int(38);
    *_S924 = *_S924 + pSH13_5 * _S908;
    float * _S925 = v_coeffs_16 + int(41);
    *_S925 = *_S925 + pSH14_5 * _S908;
    float * _S926 = v_coeffs_16 + int(44);
    *_S926 = *_S926 + pSH15_5 * _S908;
    float3  v_dir_n_22 = make_float3 (v_x_8 + _S908 * (pSH9_x_0 * *_S857 + pSH15_x_0 * *_S863 + pSH10_x_0 * *_S858 + pSH14_x_4 * *_S862 + fTmp0C_7 * *_S861), v_y_8 + _S908 * (pSH9_y_0 * *_S857 + pSH15_y_0 * *_S863 + pSH14_x_4 * *_S858 + pSH14_y_0 * *_S862 + fTmp0C_7 * *_S859), v_z_8 + _S908 * (pSH12_z_2 * *_S860 + pSH13_z_0 * *_S861 + pSH11_z_0 * *_S859 + pSH14_z_0 * *_S862 + pSH10_z_0 * *_S858));
    float3  v_viewdir_39 = v_viewdir_38 + (v_dir_n_22 - make_float3 (dot_0(v_dir_n_22, dir_n_12)) * dir_n_12) * make_float3 (inv_norm_19);
    Matrix<float, 3, 3>  _S927 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S928;
    (&_S928)->primal_0 = _S812;
    (&_S928)->differential_0 = _S927;
    float3  _S929 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S930;
    (&_S930)->primal_0 = t_25;
    (&_S930)->differential_0 = _S929;
    s_bwd_prop_mul_0(&_S928, &_S930, v_viewdir_39);
    Matrix<float, 3, 3>  _S931 = transpose_0(_S928.differential_0);
    *v_mean_16 = *v_mean_16 + v_viewdir_39;
    *v_R_16 = *v_R_16 + _S931;
    *v_t_16 = *v_t_16 + _S930.differential_0;
    return;
}

inline __device__ void sh3_to_color_vjp_atomic(float3  mean_26, Matrix<float, 3, 3>  R_26, float3  t_26, float3  coeff_dc_26, float * coeffs_26, float3  v_colors_17, float3  * v_coeff_dc_17, float * v_coeffs_17, float3  * v_mean_17, Matrix<float, 3, 3>  * v_R_17, float3  * v_t_17)
{
    Matrix<float, 3, 3>  _S932 = transpose_0(R_26);
    float3  _S933 = mean_26 + mul_0(_S932, t_26);
    float _S934 = _S933.x;
    float _S935 = _S933.y;
    float _S936 = _S933.z;
    float inv_norm_20 = (F32_rsqrt((_S934 * _S934 + _S935 * _S935 + _S936 * _S936)));
    float x_22 = _S934 * inv_norm_20;
    float y_20 = _S935 * inv_norm_20;
    float z_19 = _S936 * inv_norm_20;
    float _S937 = - y_20;
    float * _S938 = coeffs_26 + int(0);
    float * _S939 = coeffs_26 + int(3);
    float * _S940 = coeffs_26 + int(6);
    float z2_8 = z_19 * z_19;
    float fTmp0B_14 = -1.09254848957061768f * z_19;
    float fC1_8 = x_22 * x_22 - y_20 * y_20;
    float _S941 = 2.0f * x_22;
    float fS1_8 = _S941 * y_20;
    float pSH6_12 = 0.94617468118667603f * z2_8 - 0.31539157032966614f;
    float pSH7_11 = fTmp0B_14 * x_22;
    float pSH5_11 = fTmp0B_14 * y_20;
    float pSH8_11 = 0.54627424478530884f * fC1_8;
    float pSH4_11 = 0.54627424478530884f * fS1_8;
    float * _S942 = coeffs_26 + int(9);
    float * _S943 = coeffs_26 + int(12);
    float * _S944 = coeffs_26 + int(15);
    float * _S945 = coeffs_26 + int(18);
    float * _S946 = coeffs_26 + int(21);
    float fTmp0C_8 = -2.28522896766662598f * z2_8 + 0.4570457935333252f;
    float fTmp1B_8 = 1.44530570507049561f * z_19;
    float pSH12_7 = z_19 * (1.86588168144226074f * z2_8 - 1.11952900886535645f);
    float pSH13_6 = fTmp0C_8 * x_22;
    float pSH11_6 = fTmp0C_8 * y_20;
    float pSH14_6 = fTmp1B_8 * fC1_8;
    float pSH10_6 = fTmp1B_8 * fS1_8;
    float pSH15_6 = -0.59004360437393188f * (x_22 * fC1_8 - y_20 * fS1_8);
    float pSH9_6 = -0.59004360437393188f * (x_22 * fS1_8 + y_20 * fC1_8);
    float * _S947 = coeffs_26 + int(24);
    float * _S948 = coeffs_26 + int(27);
    float * _S949 = coeffs_26 + int(30);
    float * _S950 = coeffs_26 + int(33);
    float * _S951 = coeffs_26 + int(36);
    float * _S952 = coeffs_26 + int(39);
    float * _S953 = coeffs_26 + int(42);
    float * _S954 = coeffs_26 + int(1);
    float * _S955 = coeffs_26 + int(4);
    float * _S956 = coeffs_26 + int(7);
    float * _S957 = coeffs_26 + int(10);
    float * _S958 = coeffs_26 + int(13);
    float * _S959 = coeffs_26 + int(16);
    float * _S960 = coeffs_26 + int(19);
    float * _S961 = coeffs_26 + int(22);
    float * _S962 = coeffs_26 + int(25);
    float * _S963 = coeffs_26 + int(28);
    float * _S964 = coeffs_26 + int(31);
    float * _S965 = coeffs_26 + int(34);
    float * _S966 = coeffs_26 + int(37);
    float * _S967 = coeffs_26 + int(40);
    float * _S968 = coeffs_26 + int(43);
    float * _S969 = coeffs_26 + int(2);
    float * _S970 = coeffs_26 + int(5);
    float * _S971 = coeffs_26 + int(8);
    float * _S972 = coeffs_26 + int(11);
    float * _S973 = coeffs_26 + int(14);
    float * _S974 = coeffs_26 + int(17);
    float * _S975 = coeffs_26 + int(20);
    float * _S976 = coeffs_26 + int(23);
    float * _S977 = coeffs_26 + int(26);
    float * _S978 = coeffs_26 + int(29);
    float * _S979 = coeffs_26 + int(32);
    float * _S980 = coeffs_26 + int(35);
    float * _S981 = coeffs_26 + int(38);
    float * _S982 = coeffs_26 + int(41);
    float * _S983 = coeffs_26 + int(44);
    float3  _S984 = v_colors_17 * make_float3 (float((0.282094806432724f * coeff_dc_26.x + 0.48860251903533936f * (_S937 * *_S938 + z_19 * *_S939 - x_22 * *_S940) + (pSH4_11 * *_S942 + pSH5_11 * *_S943 + pSH6_12 * *_S944 + pSH7_11 * *_S945 + pSH8_11 * *_S946) + (pSH9_6 * *_S947 + pSH10_6 * *_S948 + pSH11_6 * *_S949 + pSH12_7 * *_S950 + pSH13_6 * *_S951 + pSH14_6 * *_S952 + pSH15_6 * *_S953)) >= -0.5f), float((0.282094806432724f * coeff_dc_26.y + 0.48860251903533936f * (_S937 * *_S954 + z_19 * *_S955 - x_22 * *_S956) + (pSH4_11 * *_S957 + pSH5_11 * *_S958 + pSH6_12 * *_S959 + pSH7_11 * *_S960 + pSH8_11 * *_S961) + (pSH9_6 * *_S962 + pSH10_6 * *_S963 + pSH11_6 * *_S964 + pSH12_7 * *_S965 + pSH13_6 * *_S966 + pSH14_6 * *_S967 + pSH15_6 * *_S968)) >= -0.5f), float((0.282094806432724f * coeff_dc_26.z + 0.48860251903533936f * (_S937 * *_S969 + z_19 * *_S970 - x_22 * *_S971) + (pSH4_11 * *_S972 + pSH5_11 * *_S973 + pSH6_12 * *_S974 + pSH7_11 * *_S975 + pSH8_11 * *_S976) + (pSH9_6 * *_S977 + pSH10_6 * *_S978 + pSH11_6 * *_S979 + pSH12_7 * *_S980 + pSH13_6 * *_S981 + pSH14_6 * *_S982 + pSH15_6 * *_S983)) >= -0.5f));
    float3  v_viewdir_40 = {};
    float _S985 = _S984.x;
    *&(v_coeff_dc_17->x) = *&(v_coeff_dc_17->x) + 0.282094806432724f * _S985;
    float _S986 = -0.48860251903533936f * y_20;
    float temp_83 = _S986 * _S985;
    bool _S987;
    if((F32_isfinite((temp_83))))
    {
        _S987 = temp_83 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S988 = atomicAdd(v_coeffs_17 + int(0), temp_83);
    }
    float _S989 = 0.48860251903533936f * z_19;
    float temp_84 = _S989 * _S985;
    if((F32_isfinite((temp_84))))
    {
        _S987 = temp_84 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S990 = atomicAdd(v_coeffs_17 + int(3), temp_84);
    }
    float _S991 = -0.48860251903533936f * x_22;
    float temp_85 = _S991 * _S985;
    if((F32_isfinite((temp_85))))
    {
        _S987 = temp_85 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S992 = atomicAdd(v_coeffs_17 + int(6), temp_85);
    }
    float _S993 = -0.48860251903533936f * *_S940 * _S985;
    float _S994 = -0.48860251903533936f * *_S938 * _S985;
    float _S995 = 0.48860251903533936f * *_S939 * _S985;
    float temp_86 = pSH4_11 * _S985;
    if((F32_isfinite((temp_86))))
    {
        _S987 = temp_86 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S996 = atomicAdd(v_coeffs_17 + int(9), temp_86);
    }
    float temp_87 = pSH5_11 * _S985;
    if((F32_isfinite((temp_87))))
    {
        _S987 = temp_87 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S997 = atomicAdd(v_coeffs_17 + int(12), temp_87);
    }
    float temp_88 = pSH6_12 * _S985;
    if((F32_isfinite((temp_88))))
    {
        _S987 = temp_88 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S998 = atomicAdd(v_coeffs_17 + int(15), temp_88);
    }
    float temp_89 = pSH7_11 * _S985;
    if((F32_isfinite((temp_89))))
    {
        _S987 = temp_89 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S999 = atomicAdd(v_coeffs_17 + int(18), temp_89);
    }
    float temp_90 = pSH8_11 * _S985;
    if((F32_isfinite((temp_90))))
    {
        _S987 = temp_90 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1000 = atomicAdd(v_coeffs_17 + int(21), temp_90);
    }
    float fC1_y_5 = -2.0f * y_20;
    float fS1_x_5 = 2.0f * y_20;
    float pSH6_z_5 = 1.89234936237335205f * z_19;
    float pSH7_z_3 = -1.09254848957061768f * x_22;
    float pSH5_z_3 = -1.09254848957061768f * y_20;
    float pSH8_x_9 = 0.54627424478530884f * _S941;
    float pSH8_y_3 = 0.54627424478530884f * fC1_y_5;
    float pSH4_x_3 = 0.54627424478530884f * fS1_x_5;
    float v_x_9 = _S993 + _S985 * (pSH4_x_3 * *_S942 + pSH8_x_9 * *_S946 + fTmp0B_14 * *_S945);
    float v_y_9 = _S994 + _S985 * (pSH8_x_9 * *_S942 + pSH8_y_3 * *_S946 + fTmp0B_14 * *_S943);
    float v_z_9 = _S995 + _S985 * (pSH6_z_5 * *_S944 + pSH7_z_3 * *_S945 + pSH5_z_3 * *_S943);
    float temp_91 = pSH9_6 * _S985;
    if((F32_isfinite((temp_91))))
    {
        _S987 = temp_91 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1001 = atomicAdd(v_coeffs_17 + int(24), temp_91);
    }
    float temp_92 = pSH10_6 * _S985;
    if((F32_isfinite((temp_92))))
    {
        _S987 = temp_92 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1002 = atomicAdd(v_coeffs_17 + int(27), temp_92);
    }
    float temp_93 = pSH11_6 * _S985;
    if((F32_isfinite((temp_93))))
    {
        _S987 = temp_93 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1003 = atomicAdd(v_coeffs_17 + int(30), temp_93);
    }
    float temp_94 = pSH12_7 * _S985;
    if((F32_isfinite((temp_94))))
    {
        _S987 = temp_94 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1004 = atomicAdd(v_coeffs_17 + int(33), temp_94);
    }
    float temp_95 = pSH13_6 * _S985;
    if((F32_isfinite((temp_95))))
    {
        _S987 = temp_95 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1005 = atomicAdd(v_coeffs_17 + int(36), temp_95);
    }
    float temp_96 = pSH14_6 * _S985;
    if((F32_isfinite((temp_96))))
    {
        _S987 = temp_96 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1006 = atomicAdd(v_coeffs_17 + int(39), temp_96);
    }
    float temp_97 = pSH15_6 * _S985;
    if((F32_isfinite((temp_97))))
    {
        _S987 = temp_97 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1007 = atomicAdd(v_coeffs_17 + int(42), temp_97);
    }
    float fTmp0C_z_5 = -4.57045793533325195f * z_19;
    float _S1008 = x_22 * _S941;
    float _S1009 = y_20 * _S941;
    float pSH12_z_3 = 5.59764480590820312f * z2_8 - 1.11952900886535645f;
    float pSH13_z_1 = fTmp0C_z_5 * x_22;
    float pSH11_z_1 = fTmp0C_z_5 * y_20;
    float pSH14_x_5 = fTmp1B_8 * _S941;
    float pSH14_y_1 = fTmp1B_8 * fC1_y_5;
    float pSH14_z_1 = 1.44530570507049561f * fC1_8;
    float pSH10_x_1 = fTmp1B_8 * fS1_x_5;
    float pSH10_z_1 = 1.44530570507049561f * fS1_8;
    float pSH15_x_1 = -0.59004360437393188f * (fC1_8 + _S1008 - y_20 * fS1_x_5);
    float pSH15_y_1 = -0.59004360437393188f * (x_22 * fC1_y_5 - fS1_8 - _S1009);
    float pSH9_x_1 = -0.59004360437393188f * (fS1_8 + x_22 * fS1_x_5 + _S1009);
    float pSH9_y_1 = -0.59004360437393188f * (_S1008 + fC1_8 + y_20 * fC1_y_5);
    float3  dir_n_13 = make_float3 (x_22, y_20, z_19);
    float3  v_dir_n_23 = make_float3 (v_x_9 + _S985 * (pSH9_x_1 * *_S947 + pSH15_x_1 * *_S953 + pSH10_x_1 * *_S948 + pSH14_x_5 * *_S952 + fTmp0C_8 * *_S951), v_y_9 + _S985 * (pSH9_y_1 * *_S947 + pSH15_y_1 * *_S953 + pSH14_x_5 * *_S948 + pSH14_y_1 * *_S952 + fTmp0C_8 * *_S949), v_z_9 + _S985 * (pSH12_z_3 * *_S950 + pSH13_z_1 * *_S951 + pSH11_z_1 * *_S949 + pSH14_z_1 * *_S952 + pSH10_z_1 * *_S948));
    float3  v_viewdir_41 = v_viewdir_40 + (v_dir_n_23 - make_float3 (dot_0(v_dir_n_23, dir_n_13)) * dir_n_13) * make_float3 (inv_norm_20);
    float _S1010 = _S984.y;
    *&(v_coeff_dc_17->y) = *&(v_coeff_dc_17->y) + 0.282094806432724f * _S1010;
    float temp_98 = _S986 * _S1010;
    if((F32_isfinite((temp_98))))
    {
        _S987 = temp_98 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1011 = atomicAdd(v_coeffs_17 + int(1), temp_98);
    }
    float temp_99 = _S989 * _S1010;
    if((F32_isfinite((temp_99))))
    {
        _S987 = temp_99 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1012 = atomicAdd(v_coeffs_17 + int(4), temp_99);
    }
    float temp_100 = _S991 * _S1010;
    if((F32_isfinite((temp_100))))
    {
        _S987 = temp_100 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1013 = atomicAdd(v_coeffs_17 + int(7), temp_100);
    }
    float _S1014 = -0.48860251903533936f * *_S956 * _S1010;
    float _S1015 = -0.48860251903533936f * *_S954 * _S1010;
    float _S1016 = 0.48860251903533936f * *_S955 * _S1010;
    float temp_101 = pSH4_11 * _S1010;
    if((F32_isfinite((temp_101))))
    {
        _S987 = temp_101 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1017 = atomicAdd(v_coeffs_17 + int(10), temp_101);
    }
    float temp_102 = pSH5_11 * _S1010;
    if((F32_isfinite((temp_102))))
    {
        _S987 = temp_102 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1018 = atomicAdd(v_coeffs_17 + int(13), temp_102);
    }
    float temp_103 = pSH6_12 * _S1010;
    if((F32_isfinite((temp_103))))
    {
        _S987 = temp_103 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1019 = atomicAdd(v_coeffs_17 + int(16), temp_103);
    }
    float temp_104 = pSH7_11 * _S1010;
    if((F32_isfinite((temp_104))))
    {
        _S987 = temp_104 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1020 = atomicAdd(v_coeffs_17 + int(19), temp_104);
    }
    float temp_105 = pSH8_11 * _S1010;
    if((F32_isfinite((temp_105))))
    {
        _S987 = temp_105 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1021 = atomicAdd(v_coeffs_17 + int(22), temp_105);
    }
    float v_x_10 = _S1014 + _S1010 * (pSH4_x_3 * *_S957 + pSH8_x_9 * *_S961 + fTmp0B_14 * *_S960);
    float v_y_10 = _S1015 + _S1010 * (pSH8_x_9 * *_S957 + pSH8_y_3 * *_S961 + fTmp0B_14 * *_S958);
    float v_z_10 = _S1016 + _S1010 * (pSH6_z_5 * *_S959 + pSH7_z_3 * *_S960 + pSH5_z_3 * *_S958);
    float temp_106 = pSH9_6 * _S1010;
    if((F32_isfinite((temp_106))))
    {
        _S987 = temp_106 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1022 = atomicAdd(v_coeffs_17 + int(25), temp_106);
    }
    float temp_107 = pSH10_6 * _S1010;
    if((F32_isfinite((temp_107))))
    {
        _S987 = temp_107 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1023 = atomicAdd(v_coeffs_17 + int(28), temp_107);
    }
    float temp_108 = pSH11_6 * _S1010;
    if((F32_isfinite((temp_108))))
    {
        _S987 = temp_108 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1024 = atomicAdd(v_coeffs_17 + int(31), temp_108);
    }
    float temp_109 = pSH12_7 * _S1010;
    if((F32_isfinite((temp_109))))
    {
        _S987 = temp_109 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1025 = atomicAdd(v_coeffs_17 + int(34), temp_109);
    }
    float temp_110 = pSH13_6 * _S1010;
    if((F32_isfinite((temp_110))))
    {
        _S987 = temp_110 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1026 = atomicAdd(v_coeffs_17 + int(37), temp_110);
    }
    float temp_111 = pSH14_6 * _S1010;
    if((F32_isfinite((temp_111))))
    {
        _S987 = temp_111 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1027 = atomicAdd(v_coeffs_17 + int(40), temp_111);
    }
    float temp_112 = pSH15_6 * _S1010;
    if((F32_isfinite((temp_112))))
    {
        _S987 = temp_112 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1028 = atomicAdd(v_coeffs_17 + int(43), temp_112);
    }
    float3  v_dir_n_24 = make_float3 (v_x_10 + _S1010 * (pSH9_x_1 * *_S962 + pSH15_x_1 * *_S968 + pSH10_x_1 * *_S963 + pSH14_x_5 * *_S967 + fTmp0C_8 * *_S966), v_y_10 + _S1010 * (pSH9_y_1 * *_S962 + pSH15_y_1 * *_S968 + pSH14_x_5 * *_S963 + pSH14_y_1 * *_S967 + fTmp0C_8 * *_S964), v_z_10 + _S1010 * (pSH12_z_3 * *_S965 + pSH13_z_1 * *_S966 + pSH11_z_1 * *_S964 + pSH14_z_1 * *_S967 + pSH10_z_1 * *_S963));
    float3  v_viewdir_42 = v_viewdir_41 + (v_dir_n_24 - make_float3 (dot_0(v_dir_n_24, dir_n_13)) * dir_n_13) * make_float3 (inv_norm_20);
    float _S1029 = _S984.z;
    *&(v_coeff_dc_17->z) = *&(v_coeff_dc_17->z) + 0.282094806432724f * _S1029;
    float temp_113 = _S986 * _S1029;
    if((F32_isfinite((temp_113))))
    {
        _S987 = temp_113 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1030 = atomicAdd(v_coeffs_17 + int(2), temp_113);
    }
    float temp_114 = _S989 * _S1029;
    if((F32_isfinite((temp_114))))
    {
        _S987 = temp_114 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1031 = atomicAdd(v_coeffs_17 + int(5), temp_114);
    }
    float temp_115 = _S991 * _S1029;
    if((F32_isfinite((temp_115))))
    {
        _S987 = temp_115 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1032 = atomicAdd(v_coeffs_17 + int(8), temp_115);
    }
    float _S1033 = -0.48860251903533936f * *_S971 * _S1029;
    float _S1034 = -0.48860251903533936f * *_S969 * _S1029;
    float _S1035 = 0.48860251903533936f * *_S970 * _S1029;
    float temp_116 = pSH4_11 * _S1029;
    if((F32_isfinite((temp_116))))
    {
        _S987 = temp_116 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1036 = atomicAdd(v_coeffs_17 + int(11), temp_116);
    }
    float temp_117 = pSH5_11 * _S1029;
    if((F32_isfinite((temp_117))))
    {
        _S987 = temp_117 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1037 = atomicAdd(v_coeffs_17 + int(14), temp_117);
    }
    float temp_118 = pSH6_12 * _S1029;
    if((F32_isfinite((temp_118))))
    {
        _S987 = temp_118 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1038 = atomicAdd(v_coeffs_17 + int(17), temp_118);
    }
    float temp_119 = pSH7_11 * _S1029;
    if((F32_isfinite((temp_119))))
    {
        _S987 = temp_119 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1039 = atomicAdd(v_coeffs_17 + int(20), temp_119);
    }
    float temp_120 = pSH8_11 * _S1029;
    if((F32_isfinite((temp_120))))
    {
        _S987 = temp_120 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1040 = atomicAdd(v_coeffs_17 + int(23), temp_120);
    }
    float v_x_11 = _S1033 + _S1029 * (pSH4_x_3 * *_S972 + pSH8_x_9 * *_S976 + fTmp0B_14 * *_S975);
    float v_y_11 = _S1034 + _S1029 * (pSH8_x_9 * *_S972 + pSH8_y_3 * *_S976 + fTmp0B_14 * *_S973);
    float v_z_11 = _S1035 + _S1029 * (pSH6_z_5 * *_S974 + pSH7_z_3 * *_S975 + pSH5_z_3 * *_S973);
    float temp_121 = pSH9_6 * _S1029;
    if((F32_isfinite((temp_121))))
    {
        _S987 = temp_121 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1041 = atomicAdd(v_coeffs_17 + int(26), temp_121);
    }
    float temp_122 = pSH10_6 * _S1029;
    if((F32_isfinite((temp_122))))
    {
        _S987 = temp_122 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1042 = atomicAdd(v_coeffs_17 + int(29), temp_122);
    }
    float temp_123 = pSH11_6 * _S1029;
    if((F32_isfinite((temp_123))))
    {
        _S987 = temp_123 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1043 = atomicAdd(v_coeffs_17 + int(32), temp_123);
    }
    float temp_124 = pSH12_7 * _S1029;
    if((F32_isfinite((temp_124))))
    {
        _S987 = temp_124 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1044 = atomicAdd(v_coeffs_17 + int(35), temp_124);
    }
    float temp_125 = pSH13_6 * _S1029;
    if((F32_isfinite((temp_125))))
    {
        _S987 = temp_125 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1045 = atomicAdd(v_coeffs_17 + int(38), temp_125);
    }
    float temp_126 = pSH14_6 * _S1029;
    if((F32_isfinite((temp_126))))
    {
        _S987 = temp_126 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1046 = atomicAdd(v_coeffs_17 + int(41), temp_126);
    }
    float temp_127 = pSH15_6 * _S1029;
    if((F32_isfinite((temp_127))))
    {
        _S987 = temp_127 != 0.0f;
    }
    else
    {
        _S987 = false;
    }
    if(_S987)
    {
        float _S1047 = atomicAdd(v_coeffs_17 + int(44), temp_127);
    }
    float3  v_dir_n_25 = make_float3 (v_x_11 + _S1029 * (pSH9_x_1 * *_S977 + pSH15_x_1 * *_S983 + pSH10_x_1 * *_S978 + pSH14_x_5 * *_S982 + fTmp0C_8 * *_S981), v_y_11 + _S1029 * (pSH9_y_1 * *_S977 + pSH15_y_1 * *_S983 + pSH14_x_5 * *_S978 + pSH14_y_1 * *_S982 + fTmp0C_8 * *_S979), v_z_11 + _S1029 * (pSH12_z_3 * *_S980 + pSH13_z_1 * *_S981 + pSH11_z_1 * *_S979 + pSH14_z_1 * *_S982 + pSH10_z_1 * *_S978));
    float3  v_viewdir_43 = v_viewdir_42 + (v_dir_n_25 - make_float3 (dot_0(v_dir_n_25, dir_n_13)) * dir_n_13) * make_float3 (inv_norm_20);
    Matrix<float, 3, 3>  _S1048 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S1049;
    (&_S1049)->primal_0 = _S932;
    (&_S1049)->differential_0 = _S1048;
    float3  _S1050 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S1051;
    (&_S1051)->primal_0 = t_26;
    (&_S1051)->differential_0 = _S1050;
    s_bwd_prop_mul_0(&_S1049, &_S1051, v_viewdir_43);
    Matrix<float, 3, 3>  _S1052 = transpose_0(_S1049.differential_0);
    *v_mean_17 = *v_mean_17 + v_viewdir_43;
    *v_R_17 = *v_R_17 + _S1052;
    *v_t_17 = *v_t_17 + _S1051.differential_0;
    return;
}

inline __device__ float3  sh4_to_color(float3  mean_27, Matrix<float, 3, 3>  R_27, float3  t_27, float3  coeff_dc_27, float * coeffs_27)
{
    float3  _S1053 = mean_27 + mul_0(transpose_0(R_27), t_27);
    float _S1054 = _S1053.x;
    float _S1055 = _S1053.y;
    float _S1056 = _S1053.z;
    float inv_norm_21 = (F32_rsqrt((_S1054 * _S1054 + _S1055 * _S1055 + _S1056 * _S1056)));
    float x_23 = _S1054 * inv_norm_21;
    float y_21 = _S1055 * inv_norm_21;
    float z_20 = _S1056 * inv_norm_21;
    float _S1057 = - y_21;
    float z2_9 = z_20 * z_20;
    float fTmp0B_15 = -1.09254848957061768f * z_20;
    float fC1_9 = x_23 * x_23 - y_21 * y_21;
    float fS1_9 = 2.0f * x_23 * y_21;
    float pSH6_13 = 0.94617468118667603f * z2_9 - 0.31539157032966614f;
    float pSH7_12 = fTmp0B_15 * x_23;
    float pSH5_12 = fTmp0B_15 * y_21;
    float pSH8_12 = 0.54627424478530884f * fC1_9;
    float pSH4_12 = 0.54627424478530884f * fS1_9;
    float fTmp0C_9 = -2.28522896766662598f * z2_9 + 0.4570457935333252f;
    float fTmp1B_9 = 1.44530570507049561f * z_20;
    float fC2_3 = x_23 * fC1_9 - y_21 * fS1_9;
    float fS2_3 = x_23 * fS1_9 + y_21 * fC1_9;
    float pSH12_8 = z_20 * (1.86588168144226074f * z2_9 - 1.11952900886535645f);
    float pSH13_7 = fTmp0C_9 * x_23;
    float pSH11_7 = fTmp0C_9 * y_21;
    float pSH14_7 = fTmp1B_9 * fC1_9;
    float pSH10_7 = fTmp1B_9 * fS1_9;
    float pSH15_7 = -0.59004360437393188f * fC2_3;
    float pSH9_7 = -0.59004360437393188f * fS2_3;
    float fTmp0D_3 = z_20 * (-4.68332576751708984f * z2_9 + 2.00713968276977539f);
    float fTmp1C_3 = 3.31161141395568848f * z2_9 - 0.47308734059333801f;
    float fTmp2B_3 = -1.77013075351715088f * z_20;
    float pSH20_2 = 1.9843134880065918f * z_20 * pSH12_8 - 1.00623059272766113f * pSH6_13;
    float pSH21_2 = fTmp0D_3 * x_23;
    float pSH19_2 = fTmp0D_3 * y_21;
    float pSH22_2 = fTmp1C_3 * fC1_9;
    float pSH18_2 = fTmp1C_3 * fS1_9;
    float pSH23_2 = fTmp2B_3 * fC2_3;
    float pSH17_2 = fTmp2B_3 * fS2_3;
    float pSH24_2 = 0.62583571672439575f * (x_23 * fC2_3 - y_21 * fS2_3);
    float pSH16_2 = 0.62583571672439575f * (x_23 * fS2_3 + y_21 * fC2_3);
    return max_0(make_float3 (0.282094806432724f * coeff_dc_27.x + 0.48860251903533936f * (_S1057 * *(coeffs_27 + int(0)) + z_20 * *(coeffs_27 + int(3)) - x_23 * *(coeffs_27 + int(6))) + (pSH4_12 * *(coeffs_27 + int(9)) + pSH5_12 * *(coeffs_27 + int(12)) + pSH6_13 * *(coeffs_27 + int(15)) + pSH7_12 * *(coeffs_27 + int(18)) + pSH8_12 * *(coeffs_27 + int(21))) + (pSH9_7 * *(coeffs_27 + int(24)) + pSH10_7 * *(coeffs_27 + int(27)) + pSH11_7 * *(coeffs_27 + int(30)) + pSH12_8 * *(coeffs_27 + int(33)) + pSH13_7 * *(coeffs_27 + int(36)) + pSH14_7 * *(coeffs_27 + int(39)) + pSH15_7 * *(coeffs_27 + int(42))) + (pSH16_2 * *(coeffs_27 + int(45)) + pSH17_2 * *(coeffs_27 + int(48)) + pSH18_2 * *(coeffs_27 + int(51)) + pSH19_2 * *(coeffs_27 + int(54)) + pSH20_2 * *(coeffs_27 + int(57)) + pSH21_2 * *(coeffs_27 + int(60)) + pSH22_2 * *(coeffs_27 + int(63)) + pSH23_2 * *(coeffs_27 + int(66)) + pSH24_2 * *(coeffs_27 + int(69))), 0.282094806432724f * coeff_dc_27.y + 0.48860251903533936f * (_S1057 * *(coeffs_27 + int(1)) + z_20 * *(coeffs_27 + int(4)) - x_23 * *(coeffs_27 + int(7))) + (pSH4_12 * *(coeffs_27 + int(10)) + pSH5_12 * *(coeffs_27 + int(13)) + pSH6_13 * *(coeffs_27 + int(16)) + pSH7_12 * *(coeffs_27 + int(19)) + pSH8_12 * *(coeffs_27 + int(22))) + (pSH9_7 * *(coeffs_27 + int(25)) + pSH10_7 * *(coeffs_27 + int(28)) + pSH11_7 * *(coeffs_27 + int(31)) + pSH12_8 * *(coeffs_27 + int(34)) + pSH13_7 * *(coeffs_27 + int(37)) + pSH14_7 * *(coeffs_27 + int(40)) + pSH15_7 * *(coeffs_27 + int(43))) + (pSH16_2 * *(coeffs_27 + int(46)) + pSH17_2 * *(coeffs_27 + int(49)) + pSH18_2 * *(coeffs_27 + int(52)) + pSH19_2 * *(coeffs_27 + int(55)) + pSH20_2 * *(coeffs_27 + int(58)) + pSH21_2 * *(coeffs_27 + int(61)) + pSH22_2 * *(coeffs_27 + int(64)) + pSH23_2 * *(coeffs_27 + int(67)) + pSH24_2 * *(coeffs_27 + int(70))), 0.282094806432724f * coeff_dc_27.z + 0.48860251903533936f * (_S1057 * *(coeffs_27 + int(2)) + z_20 * *(coeffs_27 + int(5)) - x_23 * *(coeffs_27 + int(8))) + (pSH4_12 * *(coeffs_27 + int(11)) + pSH5_12 * *(coeffs_27 + int(14)) + pSH6_13 * *(coeffs_27 + int(17)) + pSH7_12 * *(coeffs_27 + int(20)) + pSH8_12 * *(coeffs_27 + int(23))) + (pSH9_7 * *(coeffs_27 + int(26)) + pSH10_7 * *(coeffs_27 + int(29)) + pSH11_7 * *(coeffs_27 + int(32)) + pSH12_8 * *(coeffs_27 + int(35)) + pSH13_7 * *(coeffs_27 + int(38)) + pSH14_7 * *(coeffs_27 + int(41)) + pSH15_7 * *(coeffs_27 + int(44))) + (pSH16_2 * *(coeffs_27 + int(47)) + pSH17_2 * *(coeffs_27 + int(50)) + pSH18_2 * *(coeffs_27 + int(53)) + pSH19_2 * *(coeffs_27 + int(56)) + pSH20_2 * *(coeffs_27 + int(59)) + pSH21_2 * *(coeffs_27 + int(62)) + pSH22_2 * *(coeffs_27 + int(65)) + pSH23_2 * *(coeffs_27 + int(68)) + pSH24_2 * *(coeffs_27 + int(71)))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh4_to_color_vjp_inplace(float3  mean_28, Matrix<float, 3, 3>  R_28, float3  t_28, float3  coeff_dc_28, float * coeffs_28, float3  v_colors_18, float3  * v_coeff_dc_18, float * v_coeffs_18, float3  * v_mean_18, Matrix<float, 3, 3>  * v_R_18, float3  * v_t_18)
{
    Matrix<float, 3, 3>  _S1058 = transpose_0(R_28);
    float3  _S1059 = mean_28 + mul_0(_S1058, t_28);
    float _S1060 = _S1059.x;
    float _S1061 = _S1059.y;
    float _S1062 = _S1059.z;
    float inv_norm_22 = (F32_rsqrt((_S1060 * _S1060 + _S1061 * _S1061 + _S1062 * _S1062)));
    float x_24 = _S1060 * inv_norm_22;
    float y_22 = _S1061 * inv_norm_22;
    float z_21 = _S1062 * inv_norm_22;
    float _S1063 = - y_22;
    float * _S1064 = coeffs_28 + int(0);
    float * _S1065 = coeffs_28 + int(3);
    float * _S1066 = coeffs_28 + int(6);
    float z2_10 = z_21 * z_21;
    float fTmp0B_16 = -1.09254848957061768f * z_21;
    float fC1_10 = x_24 * x_24 - y_22 * y_22;
    float _S1067 = 2.0f * x_24;
    float fS1_10 = _S1067 * y_22;
    float pSH6_14 = 0.94617468118667603f * z2_10 - 0.31539157032966614f;
    float pSH7_13 = fTmp0B_16 * x_24;
    float pSH5_13 = fTmp0B_16 * y_22;
    float pSH8_13 = 0.54627424478530884f * fC1_10;
    float pSH4_13 = 0.54627424478530884f * fS1_10;
    float * _S1068 = coeffs_28 + int(9);
    float * _S1069 = coeffs_28 + int(12);
    float * _S1070 = coeffs_28 + int(15);
    float * _S1071 = coeffs_28 + int(18);
    float * _S1072 = coeffs_28 + int(21);
    float fTmp0C_10 = -2.28522896766662598f * z2_10 + 0.4570457935333252f;
    float fTmp1B_10 = 1.44530570507049561f * z_21;
    float fC2_4 = x_24 * fC1_10 - y_22 * fS1_10;
    float fS2_4 = x_24 * fS1_10 + y_22 * fC1_10;
    float pSH12_9 = z_21 * (1.86588168144226074f * z2_10 - 1.11952900886535645f);
    float pSH13_8 = fTmp0C_10 * x_24;
    float pSH11_8 = fTmp0C_10 * y_22;
    float pSH14_8 = fTmp1B_10 * fC1_10;
    float pSH10_8 = fTmp1B_10 * fS1_10;
    float pSH15_8 = -0.59004360437393188f * fC2_4;
    float pSH9_8 = -0.59004360437393188f * fS2_4;
    float * _S1073 = coeffs_28 + int(24);
    float * _S1074 = coeffs_28 + int(27);
    float * _S1075 = coeffs_28 + int(30);
    float * _S1076 = coeffs_28 + int(33);
    float * _S1077 = coeffs_28 + int(36);
    float * _S1078 = coeffs_28 + int(39);
    float * _S1079 = coeffs_28 + int(42);
    float fTmp0D_4 = z_21 * (-4.68332576751708984f * z2_10 + 2.00713968276977539f);
    float fTmp1C_4 = 3.31161141395568848f * z2_10 - 0.47308734059333801f;
    float fTmp2B_4 = -1.77013075351715088f * z_21;
    float _S1080 = 1.9843134880065918f * z_21 * pSH12_9;
    float pSH20_3 = _S1080 - 1.00623059272766113f * pSH6_14;
    float pSH21_3 = fTmp0D_4 * x_24;
    float pSH19_3 = fTmp0D_4 * y_22;
    float pSH22_3 = fTmp1C_4 * fC1_10;
    float pSH18_3 = fTmp1C_4 * fS1_10;
    float pSH23_3 = fTmp2B_4 * fC2_4;
    float pSH17_3 = fTmp2B_4 * fS2_4;
    float pSH24_3 = 0.62583571672439575f * (x_24 * fC2_4 - y_22 * fS2_4);
    float pSH16_3 = 0.62583571672439575f * (x_24 * fS2_4 + y_22 * fC2_4);
    float * _S1081 = coeffs_28 + int(45);
    float * _S1082 = coeffs_28 + int(48);
    float * _S1083 = coeffs_28 + int(51);
    float * _S1084 = coeffs_28 + int(54);
    float * _S1085 = coeffs_28 + int(57);
    float * _S1086 = coeffs_28 + int(60);
    float * _S1087 = coeffs_28 + int(63);
    float * _S1088 = coeffs_28 + int(66);
    float * _S1089 = coeffs_28 + int(69);
    float * _S1090 = coeffs_28 + int(1);
    float * _S1091 = coeffs_28 + int(4);
    float * _S1092 = coeffs_28 + int(7);
    float * _S1093 = coeffs_28 + int(10);
    float * _S1094 = coeffs_28 + int(13);
    float * _S1095 = coeffs_28 + int(16);
    float * _S1096 = coeffs_28 + int(19);
    float * _S1097 = coeffs_28 + int(22);
    float * _S1098 = coeffs_28 + int(25);
    float * _S1099 = coeffs_28 + int(28);
    float * _S1100 = coeffs_28 + int(31);
    float * _S1101 = coeffs_28 + int(34);
    float * _S1102 = coeffs_28 + int(37);
    float * _S1103 = coeffs_28 + int(40);
    float * _S1104 = coeffs_28 + int(43);
    float * _S1105 = coeffs_28 + int(46);
    float * _S1106 = coeffs_28 + int(49);
    float * _S1107 = coeffs_28 + int(52);
    float * _S1108 = coeffs_28 + int(55);
    float * _S1109 = coeffs_28 + int(58);
    float * _S1110 = coeffs_28 + int(61);
    float * _S1111 = coeffs_28 + int(64);
    float * _S1112 = coeffs_28 + int(67);
    float * _S1113 = coeffs_28 + int(70);
    float * _S1114 = coeffs_28 + int(2);
    float * _S1115 = coeffs_28 + int(5);
    float * _S1116 = coeffs_28 + int(8);
    float * _S1117 = coeffs_28 + int(11);
    float * _S1118 = coeffs_28 + int(14);
    float * _S1119 = coeffs_28 + int(17);
    float * _S1120 = coeffs_28 + int(20);
    float * _S1121 = coeffs_28 + int(23);
    float * _S1122 = coeffs_28 + int(26);
    float * _S1123 = coeffs_28 + int(29);
    float * _S1124 = coeffs_28 + int(32);
    float * _S1125 = coeffs_28 + int(35);
    float * _S1126 = coeffs_28 + int(38);
    float * _S1127 = coeffs_28 + int(41);
    float * _S1128 = coeffs_28 + int(44);
    float * _S1129 = coeffs_28 + int(47);
    float * _S1130 = coeffs_28 + int(50);
    float * _S1131 = coeffs_28 + int(53);
    float * _S1132 = coeffs_28 + int(56);
    float * _S1133 = coeffs_28 + int(59);
    float * _S1134 = coeffs_28 + int(62);
    float * _S1135 = coeffs_28 + int(65);
    float * _S1136 = coeffs_28 + int(68);
    float * _S1137 = coeffs_28 + int(71);
    float3  _S1138 = v_colors_18 * make_float3 (float((0.282094806432724f * coeff_dc_28.x + 0.48860251903533936f * (_S1063 * *_S1064 + z_21 * *_S1065 - x_24 * *_S1066) + (pSH4_13 * *_S1068 + pSH5_13 * *_S1069 + pSH6_14 * *_S1070 + pSH7_13 * *_S1071 + pSH8_13 * *_S1072) + (pSH9_8 * *_S1073 + pSH10_8 * *_S1074 + pSH11_8 * *_S1075 + pSH12_9 * *_S1076 + pSH13_8 * *_S1077 + pSH14_8 * *_S1078 + pSH15_8 * *_S1079) + (pSH16_3 * *_S1081 + pSH17_3 * *_S1082 + pSH18_3 * *_S1083 + pSH19_3 * *_S1084 + pSH20_3 * *_S1085 + pSH21_3 * *_S1086 + pSH22_3 * *_S1087 + pSH23_3 * *_S1088 + pSH24_3 * *_S1089)) >= -0.5f), float((0.282094806432724f * coeff_dc_28.y + 0.48860251903533936f * (_S1063 * *_S1090 + z_21 * *_S1091 - x_24 * *_S1092) + (pSH4_13 * *_S1093 + pSH5_13 * *_S1094 + pSH6_14 * *_S1095 + pSH7_13 * *_S1096 + pSH8_13 * *_S1097) + (pSH9_8 * *_S1098 + pSH10_8 * *_S1099 + pSH11_8 * *_S1100 + pSH12_9 * *_S1101 + pSH13_8 * *_S1102 + pSH14_8 * *_S1103 + pSH15_8 * *_S1104) + (pSH16_3 * *_S1105 + pSH17_3 * *_S1106 + pSH18_3 * *_S1107 + pSH19_3 * *_S1108 + pSH20_3 * *_S1109 + pSH21_3 * *_S1110 + pSH22_3 * *_S1111 + pSH23_3 * *_S1112 + pSH24_3 * *_S1113)) >= -0.5f), float((0.282094806432724f * coeff_dc_28.z + 0.48860251903533936f * (_S1063 * *_S1114 + z_21 * *_S1115 - x_24 * *_S1116) + (pSH4_13 * *_S1117 + pSH5_13 * *_S1118 + pSH6_14 * *_S1119 + pSH7_13 * *_S1120 + pSH8_13 * *_S1121) + (pSH9_8 * *_S1122 + pSH10_8 * *_S1123 + pSH11_8 * *_S1124 + pSH12_9 * *_S1125 + pSH13_8 * *_S1126 + pSH14_8 * *_S1127 + pSH15_8 * *_S1128) + (pSH16_3 * *_S1129 + pSH17_3 * *_S1130 + pSH18_3 * *_S1131 + pSH19_3 * *_S1132 + pSH20_3 * *_S1133 + pSH21_3 * *_S1134 + pSH22_3 * *_S1135 + pSH23_3 * *_S1136 + pSH24_3 * *_S1137)) >= -0.5f));
    float3  v_viewdir_44 = {};
    float _S1139 = _S1138.x;
    *&(v_coeff_dc_18->x) = *&(v_coeff_dc_18->x) + 0.282094806432724f * _S1139;
    float * _S1140 = v_coeffs_18 + int(0);
    float _S1141 = -0.48860251903533936f * y_22;
    *_S1140 = *_S1140 + _S1141 * _S1139;
    float * _S1142 = v_coeffs_18 + int(3);
    float _S1143 = 0.48860251903533936f * z_21;
    *_S1142 = *_S1142 + _S1143 * _S1139;
    float * _S1144 = v_coeffs_18 + int(6);
    float _S1145 = -0.48860251903533936f * x_24;
    *_S1144 = *_S1144 + _S1145 * _S1139;
    float _S1146 = -0.48860251903533936f * *_S1066 * _S1139;
    float _S1147 = -0.48860251903533936f * *_S1064 * _S1139;
    float _S1148 = 0.48860251903533936f * *_S1065 * _S1139;
    float * _S1149 = v_coeffs_18 + int(9);
    *_S1149 = *_S1149 + pSH4_13 * _S1139;
    float * _S1150 = v_coeffs_18 + int(12);
    *_S1150 = *_S1150 + pSH5_13 * _S1139;
    float * _S1151 = v_coeffs_18 + int(15);
    *_S1151 = *_S1151 + pSH6_14 * _S1139;
    float * _S1152 = v_coeffs_18 + int(18);
    *_S1152 = *_S1152 + pSH7_13 * _S1139;
    float * _S1153 = v_coeffs_18 + int(21);
    *_S1153 = *_S1153 + pSH8_13 * _S1139;
    float fC1_y_6 = -2.0f * y_22;
    float fS1_x_6 = 2.0f * y_22;
    float pSH6_z_6 = 1.89234936237335205f * z_21;
    float pSH7_z_4 = -1.09254848957061768f * x_24;
    float pSH5_z_4 = -1.09254848957061768f * y_22;
    float pSH8_x_10 = 0.54627424478530884f * _S1067;
    float pSH8_y_4 = 0.54627424478530884f * fC1_y_6;
    float pSH4_x_4 = 0.54627424478530884f * fS1_x_6;
    float v_x_12 = _S1146 + _S1139 * (pSH4_x_4 * *_S1068 + pSH8_x_10 * *_S1072 + fTmp0B_16 * *_S1071);
    float v_y_12 = _S1147 + _S1139 * (pSH8_x_10 * *_S1068 + pSH8_y_4 * *_S1072 + fTmp0B_16 * *_S1069);
    float v_z_12 = _S1148 + _S1139 * (pSH6_z_6 * *_S1070 + pSH7_z_4 * *_S1071 + pSH5_z_4 * *_S1069);
    float * _S1154 = v_coeffs_18 + int(24);
    *_S1154 = *_S1154 + pSH9_8 * _S1139;
    float * _S1155 = v_coeffs_18 + int(27);
    *_S1155 = *_S1155 + pSH10_8 * _S1139;
    float * _S1156 = v_coeffs_18 + int(30);
    *_S1156 = *_S1156 + pSH11_8 * _S1139;
    float * _S1157 = v_coeffs_18 + int(33);
    *_S1157 = *_S1157 + pSH12_9 * _S1139;
    float * _S1158 = v_coeffs_18 + int(36);
    *_S1158 = *_S1158 + pSH13_8 * _S1139;
    float * _S1159 = v_coeffs_18 + int(39);
    *_S1159 = *_S1159 + pSH14_8 * _S1139;
    float * _S1160 = v_coeffs_18 + int(42);
    *_S1160 = *_S1160 + pSH15_8 * _S1139;
    float fTmp0C_z_6 = -4.57045793533325195f * z_21;
    float _S1161 = x_24 * _S1067;
    float fC2_x_2 = fC1_10 + _S1161 - y_22 * fS1_x_6;
    float _S1162 = y_22 * _S1067;
    float fC2_y_2 = x_24 * fC1_y_6 - fS1_10 - _S1162;
    float fS2_x_2 = fS1_10 + x_24 * fS1_x_6 + _S1162;
    float fS2_y_2 = _S1161 + fC1_10 + y_22 * fC1_y_6;
    float pSH12_z_4 = 5.59764480590820312f * z2_10 - 1.11952900886535645f;
    float pSH13_z_2 = fTmp0C_z_6 * x_24;
    float pSH11_z_2 = fTmp0C_z_6 * y_22;
    float pSH14_x_6 = fTmp1B_10 * _S1067;
    float pSH14_y_2 = fTmp1B_10 * fC1_y_6;
    float pSH14_z_2 = 1.44530570507049561f * fC1_10;
    float pSH10_x_2 = fTmp1B_10 * fS1_x_6;
    float pSH10_z_2 = 1.44530570507049561f * fS1_10;
    float pSH15_x_2 = -0.59004360437393188f * fC2_x_2;
    float pSH15_y_2 = -0.59004360437393188f * fC2_y_2;
    float pSH9_x_2 = -0.59004360437393188f * fS2_x_2;
    float pSH9_y_2 = -0.59004360437393188f * fS2_y_2;
    float v_x_13 = v_x_12 + _S1139 * (pSH9_x_2 * *_S1073 + pSH15_x_2 * *_S1079 + pSH10_x_2 * *_S1074 + pSH14_x_6 * *_S1078 + fTmp0C_10 * *_S1077);
    float v_y_13 = v_y_12 + _S1139 * (pSH9_y_2 * *_S1073 + pSH15_y_2 * *_S1079 + pSH14_x_6 * *_S1074 + pSH14_y_2 * *_S1078 + fTmp0C_10 * *_S1075);
    float v_z_13 = v_z_12 + _S1139 * (pSH12_z_4 * *_S1076 + pSH13_z_2 * *_S1077 + pSH11_z_2 * *_S1075 + pSH14_z_2 * *_S1078 + pSH10_z_2 * *_S1074);
    float pSH20_4 = _S1080 + -1.00623059272766113f * pSH6_14;
    float * _S1163 = v_coeffs_18 + int(45);
    *_S1163 = *_S1163 + pSH16_3 * _S1139;
    float * _S1164 = v_coeffs_18 + int(48);
    *_S1164 = *_S1164 + pSH17_3 * _S1139;
    float * _S1165 = v_coeffs_18 + int(51);
    *_S1165 = *_S1165 + pSH18_3 * _S1139;
    float * _S1166 = v_coeffs_18 + int(54);
    *_S1166 = *_S1166 + pSH19_3 * _S1139;
    float * _S1167 = v_coeffs_18 + int(57);
    *_S1167 = *_S1167 + pSH20_4 * _S1139;
    float * _S1168 = v_coeffs_18 + int(60);
    *_S1168 = *_S1168 + pSH21_3 * _S1139;
    float * _S1169 = v_coeffs_18 + int(63);
    *_S1169 = *_S1169 + pSH22_3 * _S1139;
    float * _S1170 = v_coeffs_18 + int(66);
    *_S1170 = *_S1170 + pSH23_3 * _S1139;
    float * _S1171 = v_coeffs_18 + int(69);
    *_S1171 = *_S1171 + pSH24_3 * _S1139;
    float fTmp0D_z_2 = -14.04997730255126953f * z2_10 + 2.00713968276977539f;
    float fTmp1C_z_2 = 6.62322282791137695f * z_21;
    float pSH20_z_0 = 1.9843134880065918f * (pSH12_9 + z_21 * pSH12_z_4) + -1.00623059272766113f * pSH6_z_6;
    float pSH21_z_0 = fTmp0D_z_2 * x_24;
    float pSH19_z_0 = fTmp0D_z_2 * y_22;
    float pSH22_x_2 = fTmp1C_4 * _S1067;
    float pSH22_y_0 = fTmp1C_4 * fC1_y_6;
    float pSH22_z_0 = fTmp1C_z_2 * fC1_10;
    float pSH18_x_0 = fTmp1C_4 * fS1_x_6;
    float pSH18_z_0 = fTmp1C_z_2 * fS1_10;
    float pSH23_x_0 = fTmp2B_4 * fC2_x_2;
    float pSH23_y_0 = fTmp2B_4 * fC2_y_2;
    float pSH23_z_0 = -1.77013075351715088f * fC2_4;
    float pSH17_x_0 = fTmp2B_4 * fS2_x_2;
    float pSH17_y_0 = fTmp2B_4 * fS2_y_2;
    float pSH17_z_0 = -1.77013075351715088f * fS2_4;
    float pSH24_x_0 = 0.62583571672439575f * (fC2_4 + x_24 * fC2_x_2 - y_22 * fS2_x_2);
    float pSH24_y_0 = 0.62583571672439575f * (x_24 * fC2_y_2 - fS2_4 - y_22 * fS2_y_2);
    float pSH16_x_0 = 0.62583571672439575f * (fS2_4 + y_22 * fC2_x_2 + x_24 * fS2_x_2);
    float pSH16_y_0 = 0.62583571672439575f * (x_24 * fS2_y_2 + fC2_4 + y_22 * fC2_y_2);
    float3  dir_n_14 = make_float3 (x_24, y_22, z_21);
    float3  v_dir_n_26 = make_float3 (v_x_13 + _S1139 * (pSH16_x_0 * *_S1081 + pSH24_x_0 * *_S1089 + pSH17_x_0 * *_S1082 + pSH23_x_0 * *_S1088 + pSH18_x_0 * *_S1083 + pSH22_x_2 * *_S1087 + fTmp0D_4 * *_S1086), v_y_13 + _S1139 * (pSH16_y_0 * *_S1081 + pSH24_y_0 * *_S1089 + pSH17_y_0 * *_S1082 + pSH23_y_0 * *_S1088 + pSH22_x_2 * *_S1083 + pSH22_y_0 * *_S1087 + fTmp0D_4 * *_S1084), v_z_13 + _S1139 * (pSH20_z_0 * *_S1085 + pSH21_z_0 * *_S1086 + pSH19_z_0 * *_S1084 + pSH22_z_0 * *_S1087 + pSH18_z_0 * *_S1083 + pSH23_z_0 * *_S1088 + pSH17_z_0 * *_S1082));
    float3  v_viewdir_45 = v_viewdir_44 + (v_dir_n_26 - make_float3 (dot_0(v_dir_n_26, dir_n_14)) * dir_n_14) * make_float3 (inv_norm_22);
    float _S1172 = _S1138.y;
    *&(v_coeff_dc_18->y) = *&(v_coeff_dc_18->y) + 0.282094806432724f * _S1172;
    float * _S1173 = v_coeffs_18 + int(1);
    *_S1173 = *_S1173 + _S1141 * _S1172;
    float * _S1174 = v_coeffs_18 + int(4);
    *_S1174 = *_S1174 + _S1143 * _S1172;
    float * _S1175 = v_coeffs_18 + int(7);
    *_S1175 = *_S1175 + _S1145 * _S1172;
    float _S1176 = -0.48860251903533936f * *_S1092 * _S1172;
    float _S1177 = -0.48860251903533936f * *_S1090 * _S1172;
    float _S1178 = 0.48860251903533936f * *_S1091 * _S1172;
    float * _S1179 = v_coeffs_18 + int(10);
    *_S1179 = *_S1179 + pSH4_13 * _S1172;
    float * _S1180 = v_coeffs_18 + int(13);
    *_S1180 = *_S1180 + pSH5_13 * _S1172;
    float * _S1181 = v_coeffs_18 + int(16);
    *_S1181 = *_S1181 + pSH6_14 * _S1172;
    float * _S1182 = v_coeffs_18 + int(19);
    *_S1182 = *_S1182 + pSH7_13 * _S1172;
    float * _S1183 = v_coeffs_18 + int(22);
    *_S1183 = *_S1183 + pSH8_13 * _S1172;
    float v_x_14 = _S1176 + _S1172 * (pSH4_x_4 * *_S1093 + pSH8_x_10 * *_S1097 + fTmp0B_16 * *_S1096);
    float v_y_14 = _S1177 + _S1172 * (pSH8_x_10 * *_S1093 + pSH8_y_4 * *_S1097 + fTmp0B_16 * *_S1094);
    float v_z_14 = _S1178 + _S1172 * (pSH6_z_6 * *_S1095 + pSH7_z_4 * *_S1096 + pSH5_z_4 * *_S1094);
    float * _S1184 = v_coeffs_18 + int(25);
    *_S1184 = *_S1184 + pSH9_8 * _S1172;
    float * _S1185 = v_coeffs_18 + int(28);
    *_S1185 = *_S1185 + pSH10_8 * _S1172;
    float * _S1186 = v_coeffs_18 + int(31);
    *_S1186 = *_S1186 + pSH11_8 * _S1172;
    float * _S1187 = v_coeffs_18 + int(34);
    *_S1187 = *_S1187 + pSH12_9 * _S1172;
    float * _S1188 = v_coeffs_18 + int(37);
    *_S1188 = *_S1188 + pSH13_8 * _S1172;
    float * _S1189 = v_coeffs_18 + int(40);
    *_S1189 = *_S1189 + pSH14_8 * _S1172;
    float * _S1190 = v_coeffs_18 + int(43);
    *_S1190 = *_S1190 + pSH15_8 * _S1172;
    float v_x_15 = v_x_14 + _S1172 * (pSH9_x_2 * *_S1098 + pSH15_x_2 * *_S1104 + pSH10_x_2 * *_S1099 + pSH14_x_6 * *_S1103 + fTmp0C_10 * *_S1102);
    float v_y_15 = v_y_14 + _S1172 * (pSH9_y_2 * *_S1098 + pSH15_y_2 * *_S1104 + pSH14_x_6 * *_S1099 + pSH14_y_2 * *_S1103 + fTmp0C_10 * *_S1100);
    float v_z_15 = v_z_14 + _S1172 * (pSH12_z_4 * *_S1101 + pSH13_z_2 * *_S1102 + pSH11_z_2 * *_S1100 + pSH14_z_2 * *_S1103 + pSH10_z_2 * *_S1099);
    float * _S1191 = v_coeffs_18 + int(46);
    *_S1191 = *_S1191 + pSH16_3 * _S1172;
    float * _S1192 = v_coeffs_18 + int(49);
    *_S1192 = *_S1192 + pSH17_3 * _S1172;
    float * _S1193 = v_coeffs_18 + int(52);
    *_S1193 = *_S1193 + pSH18_3 * _S1172;
    float * _S1194 = v_coeffs_18 + int(55);
    *_S1194 = *_S1194 + pSH19_3 * _S1172;
    float * _S1195 = v_coeffs_18 + int(58);
    *_S1195 = *_S1195 + pSH20_4 * _S1172;
    float * _S1196 = v_coeffs_18 + int(61);
    *_S1196 = *_S1196 + pSH21_3 * _S1172;
    float * _S1197 = v_coeffs_18 + int(64);
    *_S1197 = *_S1197 + pSH22_3 * _S1172;
    float * _S1198 = v_coeffs_18 + int(67);
    *_S1198 = *_S1198 + pSH23_3 * _S1172;
    float * _S1199 = v_coeffs_18 + int(70);
    *_S1199 = *_S1199 + pSH24_3 * _S1172;
    float3  v_dir_n_27 = make_float3 (v_x_15 + _S1172 * (pSH16_x_0 * *_S1105 + pSH24_x_0 * *_S1113 + pSH17_x_0 * *_S1106 + pSH23_x_0 * *_S1112 + pSH18_x_0 * *_S1107 + pSH22_x_2 * *_S1111 + fTmp0D_4 * *_S1110), v_y_15 + _S1172 * (pSH16_y_0 * *_S1105 + pSH24_y_0 * *_S1113 + pSH17_y_0 * *_S1106 + pSH23_y_0 * *_S1112 + pSH22_x_2 * *_S1107 + pSH22_y_0 * *_S1111 + fTmp0D_4 * *_S1108), v_z_15 + _S1172 * (pSH20_z_0 * *_S1109 + pSH21_z_0 * *_S1110 + pSH19_z_0 * *_S1108 + pSH22_z_0 * *_S1111 + pSH18_z_0 * *_S1107 + pSH23_z_0 * *_S1112 + pSH17_z_0 * *_S1106));
    float3  v_viewdir_46 = v_viewdir_45 + (v_dir_n_27 - make_float3 (dot_0(v_dir_n_27, dir_n_14)) * dir_n_14) * make_float3 (inv_norm_22);
    float _S1200 = _S1138.z;
    *&(v_coeff_dc_18->z) = *&(v_coeff_dc_18->z) + 0.282094806432724f * _S1200;
    float * _S1201 = v_coeffs_18 + int(2);
    *_S1201 = *_S1201 + _S1141 * _S1200;
    float * _S1202 = v_coeffs_18 + int(5);
    *_S1202 = *_S1202 + _S1143 * _S1200;
    float * _S1203 = v_coeffs_18 + int(8);
    *_S1203 = *_S1203 + _S1145 * _S1200;
    float _S1204 = -0.48860251903533936f * *_S1116 * _S1200;
    float _S1205 = -0.48860251903533936f * *_S1114 * _S1200;
    float _S1206 = 0.48860251903533936f * *_S1115 * _S1200;
    float * _S1207 = v_coeffs_18 + int(11);
    *_S1207 = *_S1207 + pSH4_13 * _S1200;
    float * _S1208 = v_coeffs_18 + int(14);
    *_S1208 = *_S1208 + pSH5_13 * _S1200;
    float * _S1209 = v_coeffs_18 + int(17);
    *_S1209 = *_S1209 + pSH6_14 * _S1200;
    float * _S1210 = v_coeffs_18 + int(20);
    *_S1210 = *_S1210 + pSH7_13 * _S1200;
    float * _S1211 = v_coeffs_18 + int(23);
    *_S1211 = *_S1211 + pSH8_13 * _S1200;
    float v_x_16 = _S1204 + _S1200 * (pSH4_x_4 * *_S1117 + pSH8_x_10 * *_S1121 + fTmp0B_16 * *_S1120);
    float v_y_16 = _S1205 + _S1200 * (pSH8_x_10 * *_S1117 + pSH8_y_4 * *_S1121 + fTmp0B_16 * *_S1118);
    float v_z_16 = _S1206 + _S1200 * (pSH6_z_6 * *_S1119 + pSH7_z_4 * *_S1120 + pSH5_z_4 * *_S1118);
    float * _S1212 = v_coeffs_18 + int(26);
    *_S1212 = *_S1212 + pSH9_8 * _S1200;
    float * _S1213 = v_coeffs_18 + int(29);
    *_S1213 = *_S1213 + pSH10_8 * _S1200;
    float * _S1214 = v_coeffs_18 + int(32);
    *_S1214 = *_S1214 + pSH11_8 * _S1200;
    float * _S1215 = v_coeffs_18 + int(35);
    *_S1215 = *_S1215 + pSH12_9 * _S1200;
    float * _S1216 = v_coeffs_18 + int(38);
    *_S1216 = *_S1216 + pSH13_8 * _S1200;
    float * _S1217 = v_coeffs_18 + int(41);
    *_S1217 = *_S1217 + pSH14_8 * _S1200;
    float * _S1218 = v_coeffs_18 + int(44);
    *_S1218 = *_S1218 + pSH15_8 * _S1200;
    float v_x_17 = v_x_16 + _S1200 * (pSH9_x_2 * *_S1122 + pSH15_x_2 * *_S1128 + pSH10_x_2 * *_S1123 + pSH14_x_6 * *_S1127 + fTmp0C_10 * *_S1126);
    float v_y_17 = v_y_16 + _S1200 * (pSH9_y_2 * *_S1122 + pSH15_y_2 * *_S1128 + pSH14_x_6 * *_S1123 + pSH14_y_2 * *_S1127 + fTmp0C_10 * *_S1124);
    float v_z_17 = v_z_16 + _S1200 * (pSH12_z_4 * *_S1125 + pSH13_z_2 * *_S1126 + pSH11_z_2 * *_S1124 + pSH14_z_2 * *_S1127 + pSH10_z_2 * *_S1123);
    float * _S1219 = v_coeffs_18 + int(47);
    *_S1219 = *_S1219 + pSH16_3 * _S1200;
    float * _S1220 = v_coeffs_18 + int(50);
    *_S1220 = *_S1220 + pSH17_3 * _S1200;
    float * _S1221 = v_coeffs_18 + int(53);
    *_S1221 = *_S1221 + pSH18_3 * _S1200;
    float * _S1222 = v_coeffs_18 + int(56);
    *_S1222 = *_S1222 + pSH19_3 * _S1200;
    float * _S1223 = v_coeffs_18 + int(59);
    *_S1223 = *_S1223 + pSH20_4 * _S1200;
    float * _S1224 = v_coeffs_18 + int(62);
    *_S1224 = *_S1224 + pSH21_3 * _S1200;
    float * _S1225 = v_coeffs_18 + int(65);
    *_S1225 = *_S1225 + pSH22_3 * _S1200;
    float * _S1226 = v_coeffs_18 + int(68);
    *_S1226 = *_S1226 + pSH23_3 * _S1200;
    float * _S1227 = v_coeffs_18 + int(71);
    *_S1227 = *_S1227 + pSH24_3 * _S1200;
    float3  v_dir_n_28 = make_float3 (v_x_17 + _S1200 * (pSH16_x_0 * *_S1129 + pSH24_x_0 * *_S1137 + pSH17_x_0 * *_S1130 + pSH23_x_0 * *_S1136 + pSH18_x_0 * *_S1131 + pSH22_x_2 * *_S1135 + fTmp0D_4 * *_S1134), v_y_17 + _S1200 * (pSH16_y_0 * *_S1129 + pSH24_y_0 * *_S1137 + pSH17_y_0 * *_S1130 + pSH23_y_0 * *_S1136 + pSH22_x_2 * *_S1131 + pSH22_y_0 * *_S1135 + fTmp0D_4 * *_S1132), v_z_17 + _S1200 * (pSH20_z_0 * *_S1133 + pSH21_z_0 * *_S1134 + pSH19_z_0 * *_S1132 + pSH22_z_0 * *_S1135 + pSH18_z_0 * *_S1131 + pSH23_z_0 * *_S1136 + pSH17_z_0 * *_S1130));
    float3  v_viewdir_47 = v_viewdir_46 + (v_dir_n_28 - make_float3 (dot_0(v_dir_n_28, dir_n_14)) * dir_n_14) * make_float3 (inv_norm_22);
    Matrix<float, 3, 3>  _S1228 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S1229;
    (&_S1229)->primal_0 = _S1058;
    (&_S1229)->differential_0 = _S1228;
    float3  _S1230 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S1231;
    (&_S1231)->primal_0 = t_28;
    (&_S1231)->differential_0 = _S1230;
    s_bwd_prop_mul_0(&_S1229, &_S1231, v_viewdir_47);
    Matrix<float, 3, 3>  _S1232 = transpose_0(_S1229.differential_0);
    *v_mean_18 = *v_mean_18 + v_viewdir_47;
    *v_R_18 = *v_R_18 + _S1232;
    *v_t_18 = *v_t_18 + _S1231.differential_0;
    return;
}

inline __device__ void sh4_to_color_vjp_atomic(float3  mean_29, Matrix<float, 3, 3>  R_29, float3  t_29, float3  coeff_dc_29, float * coeffs_29, float3  v_colors_19, float3  * v_coeff_dc_19, float * v_coeffs_19, float3  * v_mean_19, Matrix<float, 3, 3>  * v_R_19, float3  * v_t_19)
{
    Matrix<float, 3, 3>  _S1233 = transpose_0(R_29);
    float3  _S1234 = mean_29 + mul_0(_S1233, t_29);
    float _S1235 = _S1234.x;
    float _S1236 = _S1234.y;
    float _S1237 = _S1234.z;
    float inv_norm_23 = (F32_rsqrt((_S1235 * _S1235 + _S1236 * _S1236 + _S1237 * _S1237)));
    float x_25 = _S1235 * inv_norm_23;
    float y_23 = _S1236 * inv_norm_23;
    float z_22 = _S1237 * inv_norm_23;
    float _S1238 = - y_23;
    float * _S1239 = coeffs_29 + int(0);
    float * _S1240 = coeffs_29 + int(3);
    float * _S1241 = coeffs_29 + int(6);
    float z2_11 = z_22 * z_22;
    float fTmp0B_17 = -1.09254848957061768f * z_22;
    float fC1_11 = x_25 * x_25 - y_23 * y_23;
    float _S1242 = 2.0f * x_25;
    float fS1_11 = _S1242 * y_23;
    float pSH6_15 = 0.94617468118667603f * z2_11 - 0.31539157032966614f;
    float pSH7_14 = fTmp0B_17 * x_25;
    float pSH5_14 = fTmp0B_17 * y_23;
    float pSH8_14 = 0.54627424478530884f * fC1_11;
    float pSH4_14 = 0.54627424478530884f * fS1_11;
    float * _S1243 = coeffs_29 + int(9);
    float * _S1244 = coeffs_29 + int(12);
    float * _S1245 = coeffs_29 + int(15);
    float * _S1246 = coeffs_29 + int(18);
    float * _S1247 = coeffs_29 + int(21);
    float fTmp0C_11 = -2.28522896766662598f * z2_11 + 0.4570457935333252f;
    float fTmp1B_11 = 1.44530570507049561f * z_22;
    float fC2_5 = x_25 * fC1_11 - y_23 * fS1_11;
    float fS2_5 = x_25 * fS1_11 + y_23 * fC1_11;
    float pSH12_10 = z_22 * (1.86588168144226074f * z2_11 - 1.11952900886535645f);
    float pSH13_9 = fTmp0C_11 * x_25;
    float pSH11_9 = fTmp0C_11 * y_23;
    float pSH14_9 = fTmp1B_11 * fC1_11;
    float pSH10_9 = fTmp1B_11 * fS1_11;
    float pSH15_9 = -0.59004360437393188f * fC2_5;
    float pSH9_9 = -0.59004360437393188f * fS2_5;
    float * _S1248 = coeffs_29 + int(24);
    float * _S1249 = coeffs_29 + int(27);
    float * _S1250 = coeffs_29 + int(30);
    float * _S1251 = coeffs_29 + int(33);
    float * _S1252 = coeffs_29 + int(36);
    float * _S1253 = coeffs_29 + int(39);
    float * _S1254 = coeffs_29 + int(42);
    float fTmp0D_5 = z_22 * (-4.68332576751708984f * z2_11 + 2.00713968276977539f);
    float fTmp1C_5 = 3.31161141395568848f * z2_11 - 0.47308734059333801f;
    float fTmp2B_5 = -1.77013075351715088f * z_22;
    float _S1255 = 1.9843134880065918f * z_22 * pSH12_10;
    float pSH20_5 = _S1255 - 1.00623059272766113f * pSH6_15;
    float pSH21_4 = fTmp0D_5 * x_25;
    float pSH19_4 = fTmp0D_5 * y_23;
    float pSH22_4 = fTmp1C_5 * fC1_11;
    float pSH18_4 = fTmp1C_5 * fS1_11;
    float pSH23_4 = fTmp2B_5 * fC2_5;
    float pSH17_4 = fTmp2B_5 * fS2_5;
    float pSH24_4 = 0.62583571672439575f * (x_25 * fC2_5 - y_23 * fS2_5);
    float pSH16_4 = 0.62583571672439575f * (x_25 * fS2_5 + y_23 * fC2_5);
    float * _S1256 = coeffs_29 + int(45);
    float * _S1257 = coeffs_29 + int(48);
    float * _S1258 = coeffs_29 + int(51);
    float * _S1259 = coeffs_29 + int(54);
    float * _S1260 = coeffs_29 + int(57);
    float * _S1261 = coeffs_29 + int(60);
    float * _S1262 = coeffs_29 + int(63);
    float * _S1263 = coeffs_29 + int(66);
    float * _S1264 = coeffs_29 + int(69);
    float * _S1265 = coeffs_29 + int(1);
    float * _S1266 = coeffs_29 + int(4);
    float * _S1267 = coeffs_29 + int(7);
    float * _S1268 = coeffs_29 + int(10);
    float * _S1269 = coeffs_29 + int(13);
    float * _S1270 = coeffs_29 + int(16);
    float * _S1271 = coeffs_29 + int(19);
    float * _S1272 = coeffs_29 + int(22);
    float * _S1273 = coeffs_29 + int(25);
    float * _S1274 = coeffs_29 + int(28);
    float * _S1275 = coeffs_29 + int(31);
    float * _S1276 = coeffs_29 + int(34);
    float * _S1277 = coeffs_29 + int(37);
    float * _S1278 = coeffs_29 + int(40);
    float * _S1279 = coeffs_29 + int(43);
    float * _S1280 = coeffs_29 + int(46);
    float * _S1281 = coeffs_29 + int(49);
    float * _S1282 = coeffs_29 + int(52);
    float * _S1283 = coeffs_29 + int(55);
    float * _S1284 = coeffs_29 + int(58);
    float * _S1285 = coeffs_29 + int(61);
    float * _S1286 = coeffs_29 + int(64);
    float * _S1287 = coeffs_29 + int(67);
    float * _S1288 = coeffs_29 + int(70);
    float * _S1289 = coeffs_29 + int(2);
    float * _S1290 = coeffs_29 + int(5);
    float * _S1291 = coeffs_29 + int(8);
    float * _S1292 = coeffs_29 + int(11);
    float * _S1293 = coeffs_29 + int(14);
    float * _S1294 = coeffs_29 + int(17);
    float * _S1295 = coeffs_29 + int(20);
    float * _S1296 = coeffs_29 + int(23);
    float * _S1297 = coeffs_29 + int(26);
    float * _S1298 = coeffs_29 + int(29);
    float * _S1299 = coeffs_29 + int(32);
    float * _S1300 = coeffs_29 + int(35);
    float * _S1301 = coeffs_29 + int(38);
    float * _S1302 = coeffs_29 + int(41);
    float * _S1303 = coeffs_29 + int(44);
    float * _S1304 = coeffs_29 + int(47);
    float * _S1305 = coeffs_29 + int(50);
    float * _S1306 = coeffs_29 + int(53);
    float * _S1307 = coeffs_29 + int(56);
    float * _S1308 = coeffs_29 + int(59);
    float * _S1309 = coeffs_29 + int(62);
    float * _S1310 = coeffs_29 + int(65);
    float * _S1311 = coeffs_29 + int(68);
    float * _S1312 = coeffs_29 + int(71);
    float3  _S1313 = v_colors_19 * make_float3 (float((0.282094806432724f * coeff_dc_29.x + 0.48860251903533936f * (_S1238 * *_S1239 + z_22 * *_S1240 - x_25 * *_S1241) + (pSH4_14 * *_S1243 + pSH5_14 * *_S1244 + pSH6_15 * *_S1245 + pSH7_14 * *_S1246 + pSH8_14 * *_S1247) + (pSH9_9 * *_S1248 + pSH10_9 * *_S1249 + pSH11_9 * *_S1250 + pSH12_10 * *_S1251 + pSH13_9 * *_S1252 + pSH14_9 * *_S1253 + pSH15_9 * *_S1254) + (pSH16_4 * *_S1256 + pSH17_4 * *_S1257 + pSH18_4 * *_S1258 + pSH19_4 * *_S1259 + pSH20_5 * *_S1260 + pSH21_4 * *_S1261 + pSH22_4 * *_S1262 + pSH23_4 * *_S1263 + pSH24_4 * *_S1264)) >= -0.5f), float((0.282094806432724f * coeff_dc_29.y + 0.48860251903533936f * (_S1238 * *_S1265 + z_22 * *_S1266 - x_25 * *_S1267) + (pSH4_14 * *_S1268 + pSH5_14 * *_S1269 + pSH6_15 * *_S1270 + pSH7_14 * *_S1271 + pSH8_14 * *_S1272) + (pSH9_9 * *_S1273 + pSH10_9 * *_S1274 + pSH11_9 * *_S1275 + pSH12_10 * *_S1276 + pSH13_9 * *_S1277 + pSH14_9 * *_S1278 + pSH15_9 * *_S1279) + (pSH16_4 * *_S1280 + pSH17_4 * *_S1281 + pSH18_4 * *_S1282 + pSH19_4 * *_S1283 + pSH20_5 * *_S1284 + pSH21_4 * *_S1285 + pSH22_4 * *_S1286 + pSH23_4 * *_S1287 + pSH24_4 * *_S1288)) >= -0.5f), float((0.282094806432724f * coeff_dc_29.z + 0.48860251903533936f * (_S1238 * *_S1289 + z_22 * *_S1290 - x_25 * *_S1291) + (pSH4_14 * *_S1292 + pSH5_14 * *_S1293 + pSH6_15 * *_S1294 + pSH7_14 * *_S1295 + pSH8_14 * *_S1296) + (pSH9_9 * *_S1297 + pSH10_9 * *_S1298 + pSH11_9 * *_S1299 + pSH12_10 * *_S1300 + pSH13_9 * *_S1301 + pSH14_9 * *_S1302 + pSH15_9 * *_S1303) + (pSH16_4 * *_S1304 + pSH17_4 * *_S1305 + pSH18_4 * *_S1306 + pSH19_4 * *_S1307 + pSH20_5 * *_S1308 + pSH21_4 * *_S1309 + pSH22_4 * *_S1310 + pSH23_4 * *_S1311 + pSH24_4 * *_S1312)) >= -0.5f));
    float3  v_viewdir_48 = {};
    float _S1314 = _S1313.x;
    *&(v_coeff_dc_19->x) = *&(v_coeff_dc_19->x) + 0.282094806432724f * _S1314;
    float _S1315 = -0.48860251903533936f * y_23;
    float temp_128 = _S1315 * _S1314;
    bool _S1316;
    if((F32_isfinite((temp_128))))
    {
        _S1316 = temp_128 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1317 = atomicAdd(v_coeffs_19 + int(0), temp_128);
    }
    float _S1318 = 0.48860251903533936f * z_22;
    float temp_129 = _S1318 * _S1314;
    if((F32_isfinite((temp_129))))
    {
        _S1316 = temp_129 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1319 = atomicAdd(v_coeffs_19 + int(3), temp_129);
    }
    float _S1320 = -0.48860251903533936f * x_25;
    float temp_130 = _S1320 * _S1314;
    if((F32_isfinite((temp_130))))
    {
        _S1316 = temp_130 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1321 = atomicAdd(v_coeffs_19 + int(6), temp_130);
    }
    float _S1322 = -0.48860251903533936f * *_S1241 * _S1314;
    float _S1323 = -0.48860251903533936f * *_S1239 * _S1314;
    float _S1324 = 0.48860251903533936f * *_S1240 * _S1314;
    float temp_131 = pSH4_14 * _S1314;
    if((F32_isfinite((temp_131))))
    {
        _S1316 = temp_131 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1325 = atomicAdd(v_coeffs_19 + int(9), temp_131);
    }
    float temp_132 = pSH5_14 * _S1314;
    if((F32_isfinite((temp_132))))
    {
        _S1316 = temp_132 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1326 = atomicAdd(v_coeffs_19 + int(12), temp_132);
    }
    float temp_133 = pSH6_15 * _S1314;
    if((F32_isfinite((temp_133))))
    {
        _S1316 = temp_133 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1327 = atomicAdd(v_coeffs_19 + int(15), temp_133);
    }
    float temp_134 = pSH7_14 * _S1314;
    if((F32_isfinite((temp_134))))
    {
        _S1316 = temp_134 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1328 = atomicAdd(v_coeffs_19 + int(18), temp_134);
    }
    float temp_135 = pSH8_14 * _S1314;
    if((F32_isfinite((temp_135))))
    {
        _S1316 = temp_135 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1329 = atomicAdd(v_coeffs_19 + int(21), temp_135);
    }
    float fC1_y_7 = -2.0f * y_23;
    float fS1_x_7 = 2.0f * y_23;
    float pSH6_z_7 = 1.89234936237335205f * z_22;
    float pSH7_z_5 = -1.09254848957061768f * x_25;
    float pSH5_z_5 = -1.09254848957061768f * y_23;
    float pSH8_x_11 = 0.54627424478530884f * _S1242;
    float pSH8_y_5 = 0.54627424478530884f * fC1_y_7;
    float pSH4_x_5 = 0.54627424478530884f * fS1_x_7;
    float v_x_18 = _S1322 + _S1314 * (pSH4_x_5 * *_S1243 + pSH8_x_11 * *_S1247 + fTmp0B_17 * *_S1246);
    float v_y_18 = _S1323 + _S1314 * (pSH8_x_11 * *_S1243 + pSH8_y_5 * *_S1247 + fTmp0B_17 * *_S1244);
    float v_z_18 = _S1324 + _S1314 * (pSH6_z_7 * *_S1245 + pSH7_z_5 * *_S1246 + pSH5_z_5 * *_S1244);
    float temp_136 = pSH9_9 * _S1314;
    if((F32_isfinite((temp_136))))
    {
        _S1316 = temp_136 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1330 = atomicAdd(v_coeffs_19 + int(24), temp_136);
    }
    float temp_137 = pSH10_9 * _S1314;
    if((F32_isfinite((temp_137))))
    {
        _S1316 = temp_137 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1331 = atomicAdd(v_coeffs_19 + int(27), temp_137);
    }
    float temp_138 = pSH11_9 * _S1314;
    if((F32_isfinite((temp_138))))
    {
        _S1316 = temp_138 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1332 = atomicAdd(v_coeffs_19 + int(30), temp_138);
    }
    float temp_139 = pSH12_10 * _S1314;
    if((F32_isfinite((temp_139))))
    {
        _S1316 = temp_139 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1333 = atomicAdd(v_coeffs_19 + int(33), temp_139);
    }
    float temp_140 = pSH13_9 * _S1314;
    if((F32_isfinite((temp_140))))
    {
        _S1316 = temp_140 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1334 = atomicAdd(v_coeffs_19 + int(36), temp_140);
    }
    float temp_141 = pSH14_9 * _S1314;
    if((F32_isfinite((temp_141))))
    {
        _S1316 = temp_141 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1335 = atomicAdd(v_coeffs_19 + int(39), temp_141);
    }
    float temp_142 = pSH15_9 * _S1314;
    if((F32_isfinite((temp_142))))
    {
        _S1316 = temp_142 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1336 = atomicAdd(v_coeffs_19 + int(42), temp_142);
    }
    float fTmp0C_z_7 = -4.57045793533325195f * z_22;
    float _S1337 = x_25 * _S1242;
    float fC2_x_3 = fC1_11 + _S1337 - y_23 * fS1_x_7;
    float _S1338 = y_23 * _S1242;
    float fC2_y_3 = x_25 * fC1_y_7 - fS1_11 - _S1338;
    float fS2_x_3 = fS1_11 + x_25 * fS1_x_7 + _S1338;
    float fS2_y_3 = _S1337 + fC1_11 + y_23 * fC1_y_7;
    float pSH12_z_5 = 5.59764480590820312f * z2_11 - 1.11952900886535645f;
    float pSH13_z_3 = fTmp0C_z_7 * x_25;
    float pSH11_z_3 = fTmp0C_z_7 * y_23;
    float pSH14_x_7 = fTmp1B_11 * _S1242;
    float pSH14_y_3 = fTmp1B_11 * fC1_y_7;
    float pSH14_z_3 = 1.44530570507049561f * fC1_11;
    float pSH10_x_3 = fTmp1B_11 * fS1_x_7;
    float pSH10_z_3 = 1.44530570507049561f * fS1_11;
    float pSH15_x_3 = -0.59004360437393188f * fC2_x_3;
    float pSH15_y_3 = -0.59004360437393188f * fC2_y_3;
    float pSH9_x_3 = -0.59004360437393188f * fS2_x_3;
    float pSH9_y_3 = -0.59004360437393188f * fS2_y_3;
    float v_x_19 = v_x_18 + _S1314 * (pSH9_x_3 * *_S1248 + pSH15_x_3 * *_S1254 + pSH10_x_3 * *_S1249 + pSH14_x_7 * *_S1253 + fTmp0C_11 * *_S1252);
    float v_y_19 = v_y_18 + _S1314 * (pSH9_y_3 * *_S1248 + pSH15_y_3 * *_S1254 + pSH14_x_7 * *_S1249 + pSH14_y_3 * *_S1253 + fTmp0C_11 * *_S1250);
    float v_z_19 = v_z_18 + _S1314 * (pSH12_z_5 * *_S1251 + pSH13_z_3 * *_S1252 + pSH11_z_3 * *_S1250 + pSH14_z_3 * *_S1253 + pSH10_z_3 * *_S1249);
    float pSH20_6 = _S1255 + -1.00623059272766113f * pSH6_15;
    float temp_143 = pSH16_4 * _S1314;
    if((F32_isfinite((temp_143))))
    {
        _S1316 = temp_143 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1339 = atomicAdd(v_coeffs_19 + int(45), temp_143);
    }
    float temp_144 = pSH17_4 * _S1314;
    if((F32_isfinite((temp_144))))
    {
        _S1316 = temp_144 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1340 = atomicAdd(v_coeffs_19 + int(48), temp_144);
    }
    float temp_145 = pSH18_4 * _S1314;
    if((F32_isfinite((temp_145))))
    {
        _S1316 = temp_145 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1341 = atomicAdd(v_coeffs_19 + int(51), temp_145);
    }
    float temp_146 = pSH19_4 * _S1314;
    if((F32_isfinite((temp_146))))
    {
        _S1316 = temp_146 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1342 = atomicAdd(v_coeffs_19 + int(54), temp_146);
    }
    float temp_147 = pSH20_6 * _S1314;
    if((F32_isfinite((temp_147))))
    {
        _S1316 = temp_147 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1343 = atomicAdd(v_coeffs_19 + int(57), temp_147);
    }
    float temp_148 = pSH21_4 * _S1314;
    if((F32_isfinite((temp_148))))
    {
        _S1316 = temp_148 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1344 = atomicAdd(v_coeffs_19 + int(60), temp_148);
    }
    float temp_149 = pSH22_4 * _S1314;
    if((F32_isfinite((temp_149))))
    {
        _S1316 = temp_149 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1345 = atomicAdd(v_coeffs_19 + int(63), temp_149);
    }
    float temp_150 = pSH23_4 * _S1314;
    if((F32_isfinite((temp_150))))
    {
        _S1316 = temp_150 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1346 = atomicAdd(v_coeffs_19 + int(66), temp_150);
    }
    float temp_151 = pSH24_4 * _S1314;
    if((F32_isfinite((temp_151))))
    {
        _S1316 = temp_151 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1347 = atomicAdd(v_coeffs_19 + int(69), temp_151);
    }
    float fTmp0D_z_3 = -14.04997730255126953f * z2_11 + 2.00713968276977539f;
    float fTmp1C_z_3 = 6.62322282791137695f * z_22;
    float pSH20_z_1 = 1.9843134880065918f * (pSH12_10 + z_22 * pSH12_z_5) + -1.00623059272766113f * pSH6_z_7;
    float pSH21_z_1 = fTmp0D_z_3 * x_25;
    float pSH19_z_1 = fTmp0D_z_3 * y_23;
    float pSH22_x_3 = fTmp1C_5 * _S1242;
    float pSH22_y_1 = fTmp1C_5 * fC1_y_7;
    float pSH22_z_1 = fTmp1C_z_3 * fC1_11;
    float pSH18_x_1 = fTmp1C_5 * fS1_x_7;
    float pSH18_z_1 = fTmp1C_z_3 * fS1_11;
    float pSH23_x_1 = fTmp2B_5 * fC2_x_3;
    float pSH23_y_1 = fTmp2B_5 * fC2_y_3;
    float pSH23_z_1 = -1.77013075351715088f * fC2_5;
    float pSH17_x_1 = fTmp2B_5 * fS2_x_3;
    float pSH17_y_1 = fTmp2B_5 * fS2_y_3;
    float pSH17_z_1 = -1.77013075351715088f * fS2_5;
    float pSH24_x_1 = 0.62583571672439575f * (fC2_5 + x_25 * fC2_x_3 - y_23 * fS2_x_3);
    float pSH24_y_1 = 0.62583571672439575f * (x_25 * fC2_y_3 - fS2_5 - y_23 * fS2_y_3);
    float pSH16_x_1 = 0.62583571672439575f * (fS2_5 + y_23 * fC2_x_3 + x_25 * fS2_x_3);
    float pSH16_y_1 = 0.62583571672439575f * (x_25 * fS2_y_3 + fC2_5 + y_23 * fC2_y_3);
    float3  dir_n_15 = make_float3 (x_25, y_23, z_22);
    float3  v_dir_n_29 = make_float3 (v_x_19 + _S1314 * (pSH16_x_1 * *_S1256 + pSH24_x_1 * *_S1264 + pSH17_x_1 * *_S1257 + pSH23_x_1 * *_S1263 + pSH18_x_1 * *_S1258 + pSH22_x_3 * *_S1262 + fTmp0D_5 * *_S1261), v_y_19 + _S1314 * (pSH16_y_1 * *_S1256 + pSH24_y_1 * *_S1264 + pSH17_y_1 * *_S1257 + pSH23_y_1 * *_S1263 + pSH22_x_3 * *_S1258 + pSH22_y_1 * *_S1262 + fTmp0D_5 * *_S1259), v_z_19 + _S1314 * (pSH20_z_1 * *_S1260 + pSH21_z_1 * *_S1261 + pSH19_z_1 * *_S1259 + pSH22_z_1 * *_S1262 + pSH18_z_1 * *_S1258 + pSH23_z_1 * *_S1263 + pSH17_z_1 * *_S1257));
    float3  v_viewdir_49 = v_viewdir_48 + (v_dir_n_29 - make_float3 (dot_0(v_dir_n_29, dir_n_15)) * dir_n_15) * make_float3 (inv_norm_23);
    float _S1348 = _S1313.y;
    *&(v_coeff_dc_19->y) = *&(v_coeff_dc_19->y) + 0.282094806432724f * _S1348;
    float temp_152 = _S1315 * _S1348;
    if((F32_isfinite((temp_152))))
    {
        _S1316 = temp_152 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1349 = atomicAdd(v_coeffs_19 + int(1), temp_152);
    }
    float temp_153 = _S1318 * _S1348;
    if((F32_isfinite((temp_153))))
    {
        _S1316 = temp_153 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1350 = atomicAdd(v_coeffs_19 + int(4), temp_153);
    }
    float temp_154 = _S1320 * _S1348;
    if((F32_isfinite((temp_154))))
    {
        _S1316 = temp_154 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1351 = atomicAdd(v_coeffs_19 + int(7), temp_154);
    }
    float _S1352 = -0.48860251903533936f * *_S1267 * _S1348;
    float _S1353 = -0.48860251903533936f * *_S1265 * _S1348;
    float _S1354 = 0.48860251903533936f * *_S1266 * _S1348;
    float temp_155 = pSH4_14 * _S1348;
    if((F32_isfinite((temp_155))))
    {
        _S1316 = temp_155 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1355 = atomicAdd(v_coeffs_19 + int(10), temp_155);
    }
    float temp_156 = pSH5_14 * _S1348;
    if((F32_isfinite((temp_156))))
    {
        _S1316 = temp_156 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1356 = atomicAdd(v_coeffs_19 + int(13), temp_156);
    }
    float temp_157 = pSH6_15 * _S1348;
    if((F32_isfinite((temp_157))))
    {
        _S1316 = temp_157 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1357 = atomicAdd(v_coeffs_19 + int(16), temp_157);
    }
    float temp_158 = pSH7_14 * _S1348;
    if((F32_isfinite((temp_158))))
    {
        _S1316 = temp_158 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1358 = atomicAdd(v_coeffs_19 + int(19), temp_158);
    }
    float temp_159 = pSH8_14 * _S1348;
    if((F32_isfinite((temp_159))))
    {
        _S1316 = temp_159 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1359 = atomicAdd(v_coeffs_19 + int(22), temp_159);
    }
    float v_x_20 = _S1352 + _S1348 * (pSH4_x_5 * *_S1268 + pSH8_x_11 * *_S1272 + fTmp0B_17 * *_S1271);
    float v_y_20 = _S1353 + _S1348 * (pSH8_x_11 * *_S1268 + pSH8_y_5 * *_S1272 + fTmp0B_17 * *_S1269);
    float v_z_20 = _S1354 + _S1348 * (pSH6_z_7 * *_S1270 + pSH7_z_5 * *_S1271 + pSH5_z_5 * *_S1269);
    float temp_160 = pSH9_9 * _S1348;
    if((F32_isfinite((temp_160))))
    {
        _S1316 = temp_160 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1360 = atomicAdd(v_coeffs_19 + int(25), temp_160);
    }
    float temp_161 = pSH10_9 * _S1348;
    if((F32_isfinite((temp_161))))
    {
        _S1316 = temp_161 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1361 = atomicAdd(v_coeffs_19 + int(28), temp_161);
    }
    float temp_162 = pSH11_9 * _S1348;
    if((F32_isfinite((temp_162))))
    {
        _S1316 = temp_162 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1362 = atomicAdd(v_coeffs_19 + int(31), temp_162);
    }
    float temp_163 = pSH12_10 * _S1348;
    if((F32_isfinite((temp_163))))
    {
        _S1316 = temp_163 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1363 = atomicAdd(v_coeffs_19 + int(34), temp_163);
    }
    float temp_164 = pSH13_9 * _S1348;
    if((F32_isfinite((temp_164))))
    {
        _S1316 = temp_164 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1364 = atomicAdd(v_coeffs_19 + int(37), temp_164);
    }
    float temp_165 = pSH14_9 * _S1348;
    if((F32_isfinite((temp_165))))
    {
        _S1316 = temp_165 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1365 = atomicAdd(v_coeffs_19 + int(40), temp_165);
    }
    float temp_166 = pSH15_9 * _S1348;
    if((F32_isfinite((temp_166))))
    {
        _S1316 = temp_166 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1366 = atomicAdd(v_coeffs_19 + int(43), temp_166);
    }
    float v_x_21 = v_x_20 + _S1348 * (pSH9_x_3 * *_S1273 + pSH15_x_3 * *_S1279 + pSH10_x_3 * *_S1274 + pSH14_x_7 * *_S1278 + fTmp0C_11 * *_S1277);
    float v_y_21 = v_y_20 + _S1348 * (pSH9_y_3 * *_S1273 + pSH15_y_3 * *_S1279 + pSH14_x_7 * *_S1274 + pSH14_y_3 * *_S1278 + fTmp0C_11 * *_S1275);
    float v_z_21 = v_z_20 + _S1348 * (pSH12_z_5 * *_S1276 + pSH13_z_3 * *_S1277 + pSH11_z_3 * *_S1275 + pSH14_z_3 * *_S1278 + pSH10_z_3 * *_S1274);
    float temp_167 = pSH16_4 * _S1348;
    if((F32_isfinite((temp_167))))
    {
        _S1316 = temp_167 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1367 = atomicAdd(v_coeffs_19 + int(46), temp_167);
    }
    float temp_168 = pSH17_4 * _S1348;
    if((F32_isfinite((temp_168))))
    {
        _S1316 = temp_168 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1368 = atomicAdd(v_coeffs_19 + int(49), temp_168);
    }
    float temp_169 = pSH18_4 * _S1348;
    if((F32_isfinite((temp_169))))
    {
        _S1316 = temp_169 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1369 = atomicAdd(v_coeffs_19 + int(52), temp_169);
    }
    float temp_170 = pSH19_4 * _S1348;
    if((F32_isfinite((temp_170))))
    {
        _S1316 = temp_170 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1370 = atomicAdd(v_coeffs_19 + int(55), temp_170);
    }
    float temp_171 = pSH20_6 * _S1348;
    if((F32_isfinite((temp_171))))
    {
        _S1316 = temp_171 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1371 = atomicAdd(v_coeffs_19 + int(58), temp_171);
    }
    float temp_172 = pSH21_4 * _S1348;
    if((F32_isfinite((temp_172))))
    {
        _S1316 = temp_172 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1372 = atomicAdd(v_coeffs_19 + int(61), temp_172);
    }
    float temp_173 = pSH22_4 * _S1348;
    if((F32_isfinite((temp_173))))
    {
        _S1316 = temp_173 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1373 = atomicAdd(v_coeffs_19 + int(64), temp_173);
    }
    float temp_174 = pSH23_4 * _S1348;
    if((F32_isfinite((temp_174))))
    {
        _S1316 = temp_174 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1374 = atomicAdd(v_coeffs_19 + int(67), temp_174);
    }
    float temp_175 = pSH24_4 * _S1348;
    if((F32_isfinite((temp_175))))
    {
        _S1316 = temp_175 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1375 = atomicAdd(v_coeffs_19 + int(70), temp_175);
    }
    float3  v_dir_n_30 = make_float3 (v_x_21 + _S1348 * (pSH16_x_1 * *_S1280 + pSH24_x_1 * *_S1288 + pSH17_x_1 * *_S1281 + pSH23_x_1 * *_S1287 + pSH18_x_1 * *_S1282 + pSH22_x_3 * *_S1286 + fTmp0D_5 * *_S1285), v_y_21 + _S1348 * (pSH16_y_1 * *_S1280 + pSH24_y_1 * *_S1288 + pSH17_y_1 * *_S1281 + pSH23_y_1 * *_S1287 + pSH22_x_3 * *_S1282 + pSH22_y_1 * *_S1286 + fTmp0D_5 * *_S1283), v_z_21 + _S1348 * (pSH20_z_1 * *_S1284 + pSH21_z_1 * *_S1285 + pSH19_z_1 * *_S1283 + pSH22_z_1 * *_S1286 + pSH18_z_1 * *_S1282 + pSH23_z_1 * *_S1287 + pSH17_z_1 * *_S1281));
    float3  v_viewdir_50 = v_viewdir_49 + (v_dir_n_30 - make_float3 (dot_0(v_dir_n_30, dir_n_15)) * dir_n_15) * make_float3 (inv_norm_23);
    float _S1376 = _S1313.z;
    *&(v_coeff_dc_19->z) = *&(v_coeff_dc_19->z) + 0.282094806432724f * _S1376;
    float temp_176 = _S1315 * _S1376;
    if((F32_isfinite((temp_176))))
    {
        _S1316 = temp_176 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1377 = atomicAdd(v_coeffs_19 + int(2), temp_176);
    }
    float temp_177 = _S1318 * _S1376;
    if((F32_isfinite((temp_177))))
    {
        _S1316 = temp_177 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1378 = atomicAdd(v_coeffs_19 + int(5), temp_177);
    }
    float temp_178 = _S1320 * _S1376;
    if((F32_isfinite((temp_178))))
    {
        _S1316 = temp_178 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1379 = atomicAdd(v_coeffs_19 + int(8), temp_178);
    }
    float _S1380 = -0.48860251903533936f * *_S1291 * _S1376;
    float _S1381 = -0.48860251903533936f * *_S1289 * _S1376;
    float _S1382 = 0.48860251903533936f * *_S1290 * _S1376;
    float temp_179 = pSH4_14 * _S1376;
    if((F32_isfinite((temp_179))))
    {
        _S1316 = temp_179 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1383 = atomicAdd(v_coeffs_19 + int(11), temp_179);
    }
    float temp_180 = pSH5_14 * _S1376;
    if((F32_isfinite((temp_180))))
    {
        _S1316 = temp_180 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1384 = atomicAdd(v_coeffs_19 + int(14), temp_180);
    }
    float temp_181 = pSH6_15 * _S1376;
    if((F32_isfinite((temp_181))))
    {
        _S1316 = temp_181 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1385 = atomicAdd(v_coeffs_19 + int(17), temp_181);
    }
    float temp_182 = pSH7_14 * _S1376;
    if((F32_isfinite((temp_182))))
    {
        _S1316 = temp_182 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1386 = atomicAdd(v_coeffs_19 + int(20), temp_182);
    }
    float temp_183 = pSH8_14 * _S1376;
    if((F32_isfinite((temp_183))))
    {
        _S1316 = temp_183 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1387 = atomicAdd(v_coeffs_19 + int(23), temp_183);
    }
    float v_x_22 = _S1380 + _S1376 * (pSH4_x_5 * *_S1292 + pSH8_x_11 * *_S1296 + fTmp0B_17 * *_S1295);
    float v_y_22 = _S1381 + _S1376 * (pSH8_x_11 * *_S1292 + pSH8_y_5 * *_S1296 + fTmp0B_17 * *_S1293);
    float v_z_22 = _S1382 + _S1376 * (pSH6_z_7 * *_S1294 + pSH7_z_5 * *_S1295 + pSH5_z_5 * *_S1293);
    float temp_184 = pSH9_9 * _S1376;
    if((F32_isfinite((temp_184))))
    {
        _S1316 = temp_184 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1388 = atomicAdd(v_coeffs_19 + int(26), temp_184);
    }
    float temp_185 = pSH10_9 * _S1376;
    if((F32_isfinite((temp_185))))
    {
        _S1316 = temp_185 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1389 = atomicAdd(v_coeffs_19 + int(29), temp_185);
    }
    float temp_186 = pSH11_9 * _S1376;
    if((F32_isfinite((temp_186))))
    {
        _S1316 = temp_186 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1390 = atomicAdd(v_coeffs_19 + int(32), temp_186);
    }
    float temp_187 = pSH12_10 * _S1376;
    if((F32_isfinite((temp_187))))
    {
        _S1316 = temp_187 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1391 = atomicAdd(v_coeffs_19 + int(35), temp_187);
    }
    float temp_188 = pSH13_9 * _S1376;
    if((F32_isfinite((temp_188))))
    {
        _S1316 = temp_188 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1392 = atomicAdd(v_coeffs_19 + int(38), temp_188);
    }
    float temp_189 = pSH14_9 * _S1376;
    if((F32_isfinite((temp_189))))
    {
        _S1316 = temp_189 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1393 = atomicAdd(v_coeffs_19 + int(41), temp_189);
    }
    float temp_190 = pSH15_9 * _S1376;
    if((F32_isfinite((temp_190))))
    {
        _S1316 = temp_190 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1394 = atomicAdd(v_coeffs_19 + int(44), temp_190);
    }
    float v_x_23 = v_x_22 + _S1376 * (pSH9_x_3 * *_S1297 + pSH15_x_3 * *_S1303 + pSH10_x_3 * *_S1298 + pSH14_x_7 * *_S1302 + fTmp0C_11 * *_S1301);
    float v_y_23 = v_y_22 + _S1376 * (pSH9_y_3 * *_S1297 + pSH15_y_3 * *_S1303 + pSH14_x_7 * *_S1298 + pSH14_y_3 * *_S1302 + fTmp0C_11 * *_S1299);
    float v_z_23 = v_z_22 + _S1376 * (pSH12_z_5 * *_S1300 + pSH13_z_3 * *_S1301 + pSH11_z_3 * *_S1299 + pSH14_z_3 * *_S1302 + pSH10_z_3 * *_S1298);
    float temp_191 = pSH16_4 * _S1376;
    if((F32_isfinite((temp_191))))
    {
        _S1316 = temp_191 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1395 = atomicAdd(v_coeffs_19 + int(47), temp_191);
    }
    float temp_192 = pSH17_4 * _S1376;
    if((F32_isfinite((temp_192))))
    {
        _S1316 = temp_192 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1396 = atomicAdd(v_coeffs_19 + int(50), temp_192);
    }
    float temp_193 = pSH18_4 * _S1376;
    if((F32_isfinite((temp_193))))
    {
        _S1316 = temp_193 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1397 = atomicAdd(v_coeffs_19 + int(53), temp_193);
    }
    float temp_194 = pSH19_4 * _S1376;
    if((F32_isfinite((temp_194))))
    {
        _S1316 = temp_194 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1398 = atomicAdd(v_coeffs_19 + int(56), temp_194);
    }
    float temp_195 = pSH20_6 * _S1376;
    if((F32_isfinite((temp_195))))
    {
        _S1316 = temp_195 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1399 = atomicAdd(v_coeffs_19 + int(59), temp_195);
    }
    float temp_196 = pSH21_4 * _S1376;
    if((F32_isfinite((temp_196))))
    {
        _S1316 = temp_196 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1400 = atomicAdd(v_coeffs_19 + int(62), temp_196);
    }
    float temp_197 = pSH22_4 * _S1376;
    if((F32_isfinite((temp_197))))
    {
        _S1316 = temp_197 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1401 = atomicAdd(v_coeffs_19 + int(65), temp_197);
    }
    float temp_198 = pSH23_4 * _S1376;
    if((F32_isfinite((temp_198))))
    {
        _S1316 = temp_198 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1402 = atomicAdd(v_coeffs_19 + int(68), temp_198);
    }
    float temp_199 = pSH24_4 * _S1376;
    if((F32_isfinite((temp_199))))
    {
        _S1316 = temp_199 != 0.0f;
    }
    else
    {
        _S1316 = false;
    }
    if(_S1316)
    {
        float _S1403 = atomicAdd(v_coeffs_19 + int(71), temp_199);
    }
    float3  v_dir_n_31 = make_float3 (v_x_23 + _S1376 * (pSH16_x_1 * *_S1304 + pSH24_x_1 * *_S1312 + pSH17_x_1 * *_S1305 + pSH23_x_1 * *_S1311 + pSH18_x_1 * *_S1306 + pSH22_x_3 * *_S1310 + fTmp0D_5 * *_S1309), v_y_23 + _S1376 * (pSH16_y_1 * *_S1304 + pSH24_y_1 * *_S1312 + pSH17_y_1 * *_S1305 + pSH23_y_1 * *_S1311 + pSH22_x_3 * *_S1306 + pSH22_y_1 * *_S1310 + fTmp0D_5 * *_S1307), v_z_23 + _S1376 * (pSH20_z_1 * *_S1308 + pSH21_z_1 * *_S1309 + pSH19_z_1 * *_S1307 + pSH22_z_1 * *_S1310 + pSH18_z_1 * *_S1306 + pSH23_z_1 * *_S1311 + pSH17_z_1 * *_S1305));
    float3  v_viewdir_51 = v_viewdir_50 + (v_dir_n_31 - make_float3 (dot_0(v_dir_n_31, dir_n_15)) * dir_n_15) * make_float3 (inv_norm_23);
    Matrix<float, 3, 3>  _S1404 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S1405;
    (&_S1405)->primal_0 = _S1233;
    (&_S1405)->differential_0 = _S1404;
    float3  _S1406 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S1407;
    (&_S1407)->primal_0 = t_29;
    (&_S1407)->differential_0 = _S1406;
    s_bwd_prop_mul_0(&_S1405, &_S1407, v_viewdir_51);
    Matrix<float, 3, 3>  _S1408 = transpose_0(_S1405.differential_0);
    *v_mean_19 = *v_mean_19 + v_viewdir_51;
    *v_R_19 = *v_R_19 + _S1408;
    *v_t_19 = *v_t_19 + _S1407.differential_0;
    return;
}

inline __device__ float3  sh0_to_color_dir(float3  dir_0, float3  coeff_dc_30, float3  * coeffs_30)
{
    return make_float3 (0.282094806432724f) * coeff_dc_30;
}

inline __device__ float3  sh1_to_color_dir(float3  dir_1, float3  coeff_dc_31, float3  * coeffs_31)
{
    float _S1409 = dir_1.x;
    float _S1410 = dir_1.y;
    float _S1411 = dir_1.z;
    float inv_norm_24 = (F32_rsqrt((_S1409 * _S1409 + _S1410 * _S1410 + _S1411 * _S1411)));
    return make_float3 (0.282094806432724f) * coeff_dc_31 + make_float3 (0.48860251903533936f) * (make_float3 (- (_S1410 * inv_norm_24)) * *(coeffs_31 + int(0)) + make_float3 (_S1411 * inv_norm_24) * *(coeffs_31 + int(1)) - make_float3 (_S1409 * inv_norm_24) * *(coeffs_31 + int(2)));
}

inline __device__ float3  sh2_to_color_dir(float3  dir_2, float3  coeff_dc_32, float3  * coeffs_32)
{
    float _S1412 = dir_2.x;
    float _S1413 = dir_2.y;
    float _S1414 = dir_2.z;
    float inv_norm_25 = (F32_rsqrt((_S1412 * _S1412 + _S1413 * _S1413 + _S1414 * _S1414)));
    float x_26 = _S1412 * inv_norm_25;
    float y_24 = _S1413 * inv_norm_25;
    float z_23 = _S1414 * inv_norm_25;
    float fTmp0B_18 = -1.09254848957061768f * z_23;
    return make_float3 (0.282094806432724f) * coeff_dc_32 + make_float3 (0.48860251903533936f) * (make_float3 (- y_24) * *(coeffs_32 + int(0)) + make_float3 (z_23) * *(coeffs_32 + int(1)) - make_float3 (x_26) * *(coeffs_32 + int(2))) + (make_float3 (0.54627424478530884f * (2.0f * x_26 * y_24)) * *(coeffs_32 + int(3)) + make_float3 (fTmp0B_18 * y_24) * *(coeffs_32 + int(4)) + make_float3 (0.94617468118667603f * (z_23 * z_23) - 0.31539157032966614f) * *(coeffs_32 + int(5)) + make_float3 (fTmp0B_18 * x_26) * *(coeffs_32 + int(6)) + make_float3 (0.54627424478530884f * (x_26 * x_26 - y_24 * y_24)) * *(coeffs_32 + int(7)));
}

inline __device__ float3  sh3_to_color_dir(float3  dir_3, float3  coeff_dc_33, float3  * coeffs_33)
{
    float _S1415 = dir_3.x;
    float _S1416 = dir_3.y;
    float _S1417 = dir_3.z;
    float inv_norm_26 = (F32_rsqrt((_S1415 * _S1415 + _S1416 * _S1416 + _S1417 * _S1417)));
    float x_27 = _S1415 * inv_norm_26;
    float y_25 = _S1416 * inv_norm_26;
    float z_24 = _S1417 * inv_norm_26;
    float z2_12 = z_24 * z_24;
    float fTmp0B_19 = -1.09254848957061768f * z_24;
    float fC1_12 = x_27 * x_27 - y_25 * y_25;
    float fS1_12 = 2.0f * x_27 * y_25;
    float fTmp0C_12 = -2.28522896766662598f * z2_12 + 0.4570457935333252f;
    float fTmp1B_12 = 1.44530570507049561f * z_24;
    return make_float3 (0.282094806432724f) * coeff_dc_33 + make_float3 (0.48860251903533936f) * (make_float3 (- y_25) * *(coeffs_33 + int(0)) + make_float3 (z_24) * *(coeffs_33 + int(1)) - make_float3 (x_27) * *(coeffs_33 + int(2))) + (make_float3 (0.54627424478530884f * fS1_12) * *(coeffs_33 + int(3)) + make_float3 (fTmp0B_19 * y_25) * *(coeffs_33 + int(4)) + make_float3 (0.94617468118667603f * z2_12 - 0.31539157032966614f) * *(coeffs_33 + int(5)) + make_float3 (fTmp0B_19 * x_27) * *(coeffs_33 + int(6)) + make_float3 (0.54627424478530884f * fC1_12) * *(coeffs_33 + int(7))) + (make_float3 (-0.59004360437393188f * (x_27 * fS1_12 + y_25 * fC1_12)) * *(coeffs_33 + int(8)) + make_float3 (fTmp1B_12 * fS1_12) * *(coeffs_33 + int(9)) + make_float3 (fTmp0C_12 * y_25) * *(coeffs_33 + int(10)) + make_float3 (z_24 * (1.86588168144226074f * z2_12 - 1.11952900886535645f)) * *(coeffs_33 + int(11)) + make_float3 (fTmp0C_12 * x_27) * *(coeffs_33 + int(12)) + make_float3 (fTmp1B_12 * fC1_12) * *(coeffs_33 + int(13)) + make_float3 (-0.59004360437393188f * (x_27 * fC1_12 - y_25 * fS1_12)) * *(coeffs_33 + int(14)));
}

inline __device__ float3  sh4_to_color_dir(float3  dir_4, float3  coeff_dc_34, float3  * coeffs_34)
{
    float _S1418 = dir_4.x;
    float _S1419 = dir_4.y;
    float _S1420 = dir_4.z;
    float inv_norm_27 = (F32_rsqrt((_S1418 * _S1418 + _S1419 * _S1419 + _S1420 * _S1420)));
    float x_28 = _S1418 * inv_norm_27;
    float y_26 = _S1419 * inv_norm_27;
    float z_25 = _S1420 * inv_norm_27;
    float z2_13 = z_25 * z_25;
    float fTmp0B_20 = -1.09254848957061768f * z_25;
    float fC1_13 = x_28 * x_28 - y_26 * y_26;
    float fS1_13 = 2.0f * x_28 * y_26;
    float pSH6_16 = 0.94617468118667603f * z2_13 - 0.31539157032966614f;
    float fTmp0C_13 = -2.28522896766662598f * z2_13 + 0.4570457935333252f;
    float fTmp1B_13 = 1.44530570507049561f * z_25;
    float fC2_6 = x_28 * fC1_13 - y_26 * fS1_13;
    float fS2_6 = x_28 * fS1_13 + y_26 * fC1_13;
    float pSH12_11 = z_25 * (1.86588168144226074f * z2_13 - 1.11952900886535645f);
    float fTmp0D_6 = z_25 * (-4.68332576751708984f * z2_13 + 2.00713968276977539f);
    float fTmp1C_6 = 3.31161141395568848f * z2_13 - 0.47308734059333801f;
    float fTmp2B_6 = -1.77013075351715088f * z_25;
    return make_float3 (0.282094806432724f) * coeff_dc_34 + make_float3 (0.48860251903533936f) * (make_float3 (- y_26) * *(coeffs_34 + int(0)) + make_float3 (z_25) * *(coeffs_34 + int(1)) - make_float3 (x_28) * *(coeffs_34 + int(2))) + (make_float3 (0.54627424478530884f * fS1_13) * *(coeffs_34 + int(3)) + make_float3 (fTmp0B_20 * y_26) * *(coeffs_34 + int(4)) + make_float3 (pSH6_16) * *(coeffs_34 + int(5)) + make_float3 (fTmp0B_20 * x_28) * *(coeffs_34 + int(6)) + make_float3 (0.54627424478530884f * fC1_13) * *(coeffs_34 + int(7))) + (make_float3 (-0.59004360437393188f * fS2_6) * *(coeffs_34 + int(8)) + make_float3 (fTmp1B_13 * fS1_13) * *(coeffs_34 + int(9)) + make_float3 (fTmp0C_13 * y_26) * *(coeffs_34 + int(10)) + make_float3 (pSH12_11) * *(coeffs_34 + int(11)) + make_float3 (fTmp0C_13 * x_28) * *(coeffs_34 + int(12)) + make_float3 (fTmp1B_13 * fC1_13) * *(coeffs_34 + int(13)) + make_float3 (-0.59004360437393188f * fC2_6) * *(coeffs_34 + int(14))) + (make_float3 (0.62583571672439575f * (x_28 * fS2_6 + y_26 * fC2_6)) * *(coeffs_34 + int(15)) + make_float3 (fTmp2B_6 * fS2_6) * *(coeffs_34 + int(16)) + make_float3 (fTmp1C_6 * fS1_13) * *(coeffs_34 + int(17)) + make_float3 (fTmp0D_6 * y_26) * *(coeffs_34 + int(18)) + make_float3 (1.9843134880065918f * z_25 * pSH12_11 - 1.00623059272766113f * pSH6_16) * *(coeffs_34 + int(19)) + make_float3 (fTmp0D_6 * x_28) * *(coeffs_34 + int(20)) + make_float3 (fTmp1C_6 * fC1_13) * *(coeffs_34 + int(21)) + make_float3 (fTmp2B_6 * fC2_6) * *(coeffs_34 + int(22)) + make_float3 (0.62583571672439575f * (x_28 * fC2_6 - y_26 * fS2_6)) * *(coeffs_34 + int(23)));
}

inline __device__ void sh_dir_coeffs_grad_add(int degree_0, float3  dir_5, float3  v_colors_20, FixedArray<float3 , 25>  * acc_0)
{
    (*acc_0)[int(0)] = (*acc_0)[int(0)] + make_float3 (0.282094806432724f) * v_colors_20;
    if(degree_0 <= int(0))
    {
        return;
    }
    float _S1421 = dir_5.x;
    float _S1422 = dir_5.y;
    float _S1423 = dir_5.z;
    float inorm_0 = (F32_rsqrt((_S1421 * _S1421 + _S1422 * _S1422 + _S1423 * _S1423)));
    float x_29 = _S1421 * inorm_0;
    float y_27 = _S1422 * inorm_0;
    float z_26 = _S1423 * inorm_0;
    (*acc_0)[int(1)] = (*acc_0)[int(1)] + make_float3 (-0.48860251903533936f * y_27) * v_colors_20;
    (*acc_0)[int(2)] = (*acc_0)[int(2)] + make_float3 (0.48860251903533936f * z_26) * v_colors_20;
    (*acc_0)[int(3)] = (*acc_0)[int(3)] + make_float3 (-0.48860251903533936f * x_29) * v_colors_20;
    if(degree_0 <= int(1))
    {
        return;
    }
    float z2_14 = z_26 * z_26;
    float fTmp0B_21 = -1.09254848957061768f * z_26;
    float fC1_14 = x_29 * x_29 - y_27 * y_27;
    float fS1_14 = 2.0f * x_29 * y_27;
    float pSH6_17 = 0.94617468118667603f * z2_14 - 0.31539157032966614f;
    (*acc_0)[int(4)] = (*acc_0)[int(4)] + make_float3 (0.54627424478530884f * fS1_14) * v_colors_20;
    (*acc_0)[int(5)] = (*acc_0)[int(5)] + make_float3 (fTmp0B_21 * y_27) * v_colors_20;
    (*acc_0)[int(6)] = (*acc_0)[int(6)] + make_float3 (pSH6_17) * v_colors_20;
    (*acc_0)[int(7)] = (*acc_0)[int(7)] + make_float3 (fTmp0B_21 * x_29) * v_colors_20;
    (*acc_0)[int(8)] = (*acc_0)[int(8)] + make_float3 (0.54627424478530884f * fC1_14) * v_colors_20;
    if(degree_0 <= int(2))
    {
        return;
    }
    float fTmp0C_14 = -2.28522896766662598f * z2_14 + 0.4570457935333252f;
    float fTmp1B_14 = 1.44530570507049561f * z_26;
    float fC2_7 = x_29 * fC1_14 - y_27 * fS1_14;
    float fS2_7 = x_29 * fS1_14 + y_27 * fC1_14;
    float pSH12_12 = z_26 * (1.86588168144226074f * z2_14 - 1.11952900886535645f);
    (*acc_0)[int(9)] = (*acc_0)[int(9)] + make_float3 (-0.59004360437393188f * fS2_7) * v_colors_20;
    (*acc_0)[int(10)] = (*acc_0)[int(10)] + make_float3 (fTmp1B_14 * fS1_14) * v_colors_20;
    (*acc_0)[int(11)] = (*acc_0)[int(11)] + make_float3 (fTmp0C_14 * y_27) * v_colors_20;
    (*acc_0)[int(12)] = (*acc_0)[int(12)] + make_float3 (pSH12_12) * v_colors_20;
    (*acc_0)[int(13)] = (*acc_0)[int(13)] + make_float3 (fTmp0C_14 * x_29) * v_colors_20;
    (*acc_0)[int(14)] = (*acc_0)[int(14)] + make_float3 (fTmp1B_14 * fC1_14) * v_colors_20;
    (*acc_0)[int(15)] = (*acc_0)[int(15)] + make_float3 (-0.59004360437393188f * fC2_7) * v_colors_20;
    if(degree_0 <= int(3))
    {
        return;
    }
    float fTmp0D_7 = z_26 * (-4.68332576751708984f * z2_14 + 2.00713968276977539f);
    float fTmp1C_7 = 3.31161141395568848f * z2_14 - 0.47308734059333801f;
    float fTmp2B_7 = -1.77013075351715088f * z_26;
    float fC3_0 = x_29 * fC2_7 - y_27 * fS2_7;
    (*acc_0)[int(16)] = (*acc_0)[int(16)] + make_float3 (0.62583571672439575f * (x_29 * fS2_7 + y_27 * fC2_7)) * v_colors_20;
    (*acc_0)[int(17)] = (*acc_0)[int(17)] + make_float3 (fTmp2B_7 * fS2_7) * v_colors_20;
    (*acc_0)[int(18)] = (*acc_0)[int(18)] + make_float3 (fTmp1C_7 * fS1_14) * v_colors_20;
    (*acc_0)[int(19)] = (*acc_0)[int(19)] + make_float3 (fTmp0D_7 * y_27) * v_colors_20;
    (*acc_0)[int(20)] = (*acc_0)[int(20)] + make_float3 (1.9843134880065918f * z_26 * pSH12_12 + -1.00623059272766113f * pSH6_17) * v_colors_20;
    (*acc_0)[int(21)] = (*acc_0)[int(21)] + make_float3 (fTmp0D_7 * x_29) * v_colors_20;
    (*acc_0)[int(22)] = (*acc_0)[int(22)] + make_float3 (fTmp1C_7 * fC1_14) * v_colors_20;
    (*acc_0)[int(23)] = (*acc_0)[int(23)] + make_float3 (fTmp2B_7 * fC2_7) * v_colors_20;
    (*acc_0)[int(24)] = (*acc_0)[int(24)] + make_float3 (0.62583571672439575f * fC3_0) * v_colors_20;
    return;
}

inline __device__ float3  sh0_to_color_q8(float3  mean_30, Matrix<float, 3, 3>  R_30, float3  t_30, float3  coeff_dc_35, uchar * packed_0, float2  * bounds_0, longlong base_0, longlong bounds_stride_0, longlong pair_pitch_0)
{
    return max_0(make_float3 (0.282094806432724f) * coeff_dc_35 + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh0_to_color_q8_vjp_inplace(float3  mean_31, Matrix<float, 3, 3>  R_31, float3  t_31, float3  coeff_dc_36, uchar * packed_1, float2  * bounds_1, longlong base_1, longlong bounds_stride_1, longlong pair_pitch_1, float3  v_colors_21, float3  * v_coeff_dc_20, float3  * v_coeffs_20, float3  * v_mean_20, Matrix<float, 3, 3>  * v_R_20, float3  * v_t_20)
{
    float3  colors_10 = make_float3 (0.282094806432724f) * coeff_dc_36;
    *v_coeff_dc_20 = *v_coeff_dc_20 + make_float3 (0.282094806432724f) * (v_colors_21 * make_float3 (float((colors_10.x) >= -0.5f), float((colors_10.y) >= -0.5f), float((colors_10.z) >= -0.5f)));
    float3  v_viewdir_52 = {};
    Matrix<float, 3, 3>  _S1424 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S1425;
    (&_S1425)->primal_0 = transpose_0(R_31);
    (&_S1425)->differential_0 = _S1424;
    float3  _S1426 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S1427;
    (&_S1427)->primal_0 = t_31;
    (&_S1427)->differential_0 = _S1426;
    s_bwd_prop_mul_0(&_S1425, &_S1427, v_viewdir_52);
    Matrix<float, 3, 3>  _S1428 = transpose_0(_S1425.differential_0);
    *v_mean_20 = *v_mean_20 + v_viewdir_52;
    *v_R_20 = *v_R_20 + _S1428;
    *v_t_20 = *v_t_20 + _S1427.differential_0;
    return;
}

inline __device__ void sh0_to_color_q8_vjp_atomic(float3  mean_32, Matrix<float, 3, 3>  R_32, float3  t_32, float3  coeff_dc_37, uchar * packed_2, float2  * bounds_2, longlong base_2, longlong bounds_stride_2, longlong pair_pitch_2, float3  v_colors_22, float3  * v_coeff_dc_21, float3  * v_coeffs_21, float3  * v_mean_21, Matrix<float, 3, 3>  * v_R_21, float3  * v_t_21)
{
    float3  colors_11 = make_float3 (0.282094806432724f) * coeff_dc_37;
    *v_coeff_dc_21 = *v_coeff_dc_21 + make_float3 (0.282094806432724f) * (v_colors_22 * make_float3 (float((colors_11.x) >= -0.5f), float((colors_11.y) >= -0.5f), float((colors_11.z) >= -0.5f)));
    float3  v_viewdir_53 = {};
    Matrix<float, 3, 3>  _S1429 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S1430;
    (&_S1430)->primal_0 = transpose_0(R_32);
    (&_S1430)->differential_0 = _S1429;
    float3  _S1431 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S1432;
    (&_S1432)->primal_0 = t_32;
    (&_S1432)->differential_0 = _S1431;
    s_bwd_prop_mul_0(&_S1430, &_S1432, v_viewdir_53);
    Matrix<float, 3, 3>  _S1433 = transpose_0(_S1430.differential_0);
    *v_mean_21 = *v_mean_21 + v_viewdir_53;
    *v_R_21 = *v_R_21 + _S1433;
    *v_t_21 = *v_t_21 + _S1432.differential_0;
    return;
}

inline __device__ float3  sh1_to_color_q8(float3  mean_33, Matrix<float, 3, 3>  R_33, float3  t_33, float3  coeff_dc_38, uchar * packed_3, float2  * bounds_3, longlong base_3, longlong bounds_stride_3, longlong pair_pitch_3)
{
    float3  _S1434 = mean_33 + mul_0(transpose_0(R_33), t_33);
    float3  colors_12 = make_float3 (0.282094806432724f) * coeff_dc_38;
    float _S1435 = _S1434.x;
    float _S1436 = _S1434.y;
    float _S1437 = _S1434.z;
    float inv_norm_28 = (F32_rsqrt((_S1435 * _S1435 + _S1436 * _S1436 + _S1437 * _S1437)));
    float x_30 = _S1435 * inv_norm_28;
    float z_27 = _S1437 * inv_norm_28;
    float _S1438 = - (_S1436 * inv_norm_28);
    int pair_0 = int((I64_min((pair_pitch_3), (1LL))));
    longlong pitch_0 = pair_pitch_3 + longlong(int(1) - pair_0);
    longlong _S1439 = base_3 + longlong(int(0) >> pair_0) * pitch_0 + longlong(int(0) & pair_0);
    longlong _S1440 = base_3 + longlong(int(1) >> pair_0) * pitch_0 + longlong(int(1) & pair_0);
    longlong _S1441 = base_3 + longlong(int(2) >> pair_0) * pitch_0 + longlong(int(2) & pair_0);
    longlong _S1442 = _S1439 / bounds_stride_3;
    float2  mm0_0 = *(bounds_3 + int(_S1442));
    longlong _S1443 = _S1440 / bounds_stride_3;
    float2  mm1_0 = *(bounds_3 + int(_S1443));
    longlong _S1444 = _S1441 / bounds_stride_3;
    float2  * _S1445 = bounds_3 + int(_S1444);
    float _S1446 = mm0_0.x;
    float _S1447 = mm1_0.x;
    float _S1448 = (*_S1445).x;
    float3  _S1449 = make_float3 (_S1438) * make_float3 (_S1446 + (mm0_0.y - _S1446) * (float(*(packed_3 + _S1439)) * 0.00392156885936856f), _S1447 + (mm1_0.y - _S1447) * (float(*(packed_3 + _S1440)) * 0.00392156885936856f), _S1448 + ((*_S1445).y - _S1448) * (float(*(packed_3 + _S1441)) * 0.00392156885936856f));
    longlong _S1450 = base_3 + longlong(int(3) >> pair_0) * pitch_0 + longlong(int(3) & pair_0);
    longlong _S1451 = base_3 + longlong(int(4) >> pair_0) * pitch_0 + longlong(int(4) & pair_0);
    longlong _S1452 = base_3 + longlong(int(5) >> pair_0) * pitch_0 + longlong(int(5) & pair_0);
    longlong _S1453 = _S1450 / bounds_stride_3;
    float2  mm0_1 = *(bounds_3 + int(_S1453));
    longlong _S1454 = _S1451 / bounds_stride_3;
    float2  mm1_1 = *(bounds_3 + int(_S1454));
    longlong _S1455 = _S1452 / bounds_stride_3;
    float2  * _S1456 = bounds_3 + int(_S1455);
    float _S1457 = mm0_1.x;
    float _S1458 = mm1_1.x;
    float _S1459 = (*_S1456).x;
    float3  _S1460 = _S1449 + make_float3 (z_27) * make_float3 (_S1457 + (mm0_1.y - _S1457) * (float(*(packed_3 + _S1450)) * 0.00392156885936856f), _S1458 + (mm1_1.y - _S1458) * (float(*(packed_3 + _S1451)) * 0.00392156885936856f), _S1459 + ((*_S1456).y - _S1459) * (float(*(packed_3 + _S1452)) * 0.00392156885936856f));
    longlong _S1461 = base_3 + longlong(int(6) >> pair_0) * pitch_0 + longlong(int(6) & pair_0);
    longlong _S1462 = base_3 + longlong(int(7) >> pair_0) * pitch_0 + longlong(int(7) & pair_0);
    longlong _S1463 = base_3 + longlong(int(8) >> pair_0) * pitch_0 + longlong(int(8) & pair_0);
    longlong _S1464 = _S1461 / bounds_stride_3;
    float2  mm0_2 = *(bounds_3 + int(_S1464));
    longlong _S1465 = _S1462 / bounds_stride_3;
    float2  mm1_2 = *(bounds_3 + int(_S1465));
    longlong _S1466 = _S1463 / bounds_stride_3;
    float2  * _S1467 = bounds_3 + int(_S1466);
    float _S1468 = mm0_2.x;
    float _S1469 = mm1_2.x;
    float _S1470 = (*_S1467).x;
    return max_0(colors_12 + make_float3 (0.48860251903533936f) * (_S1460 - make_float3 (x_30) * make_float3 (_S1468 + (mm0_2.y - _S1468) * (float(*(packed_3 + _S1461)) * 0.00392156885936856f), _S1469 + (mm1_2.y - _S1469) * (float(*(packed_3 + _S1462)) * 0.00392156885936856f), _S1470 + ((*_S1467).y - _S1470) * (float(*(packed_3 + _S1463)) * 0.00392156885936856f))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh1_to_color_q8_vjp_inplace(float3  mean_34, Matrix<float, 3, 3>  R_34, float3  t_34, float3  coeff_dc_39, uchar * packed_4, float2  * bounds_4, longlong base_4, longlong bounds_stride_4, longlong pair_pitch_4, float3  v_colors_23, float3  * v_coeff_dc_22, float3  * v_coeffs_22, float3  * v_mean_22, Matrix<float, 3, 3>  * v_R_22, float3  * v_t_22)
{
    Matrix<float, 3, 3>  _S1471 = transpose_0(R_34);
    float3  _S1472 = mean_34 + mul_0(_S1471, t_34);
    float3  colors_13 = make_float3 (0.282094806432724f) * coeff_dc_39;
    float _S1473 = _S1472.x;
    float _S1474 = _S1472.y;
    float _S1475 = _S1472.z;
    float inv_norm_29 = (F32_rsqrt((_S1473 * _S1473 + _S1474 * _S1474 + _S1475 * _S1475)));
    float x_31 = _S1473 * inv_norm_29;
    float y_28 = _S1474 * inv_norm_29;
    float z_28 = _S1475 * inv_norm_29;
    float _S1476 = - y_28;
    int pair_1 = int((I64_min((pair_pitch_4), (1LL))));
    longlong pitch_1 = pair_pitch_4 + longlong(int(1) - pair_1);
    longlong _S1477 = base_4 + longlong(int(0) >> pair_1) * pitch_1 + longlong(int(0) & pair_1);
    longlong _S1478 = base_4 + longlong(int(1) >> pair_1) * pitch_1 + longlong(int(1) & pair_1);
    longlong _S1479 = base_4 + longlong(int(2) >> pair_1) * pitch_1 + longlong(int(2) & pair_1);
    longlong _S1480 = _S1477 / bounds_stride_4;
    float2  mm0_3 = *(bounds_4 + int(_S1480));
    longlong _S1481 = _S1478 / bounds_stride_4;
    float2  mm1_3 = *(bounds_4 + int(_S1481));
    longlong _S1482 = _S1479 / bounds_stride_4;
    float2  * _S1483 = bounds_4 + int(_S1482);
    float _S1484 = mm0_3.x;
    uchar * _S1485 = packed_4 + _S1477;
    float _S1486 = mm1_3.x;
    uchar * _S1487 = packed_4 + _S1478;
    float _S1488 = (*_S1483).x;
    uchar * _S1489 = packed_4 + _S1479;
    float3  _S1490 = make_float3 (_S1476) * make_float3 (_S1484 + (mm0_3.y - _S1484) * (float(*_S1485) * 0.00392156885936856f), _S1486 + (mm1_3.y - _S1486) * (float(*_S1487) * 0.00392156885936856f), _S1488 + ((*_S1483).y - _S1488) * (float(*_S1489) * 0.00392156885936856f));
    longlong _S1491 = base_4 + longlong(int(3) >> pair_1) * pitch_1 + longlong(int(3) & pair_1);
    longlong _S1492 = base_4 + longlong(int(4) >> pair_1) * pitch_1 + longlong(int(4) & pair_1);
    longlong _S1493 = base_4 + longlong(int(5) >> pair_1) * pitch_1 + longlong(int(5) & pair_1);
    longlong _S1494 = _S1491 / bounds_stride_4;
    float2  mm0_4 = *(bounds_4 + int(_S1494));
    longlong _S1495 = _S1492 / bounds_stride_4;
    float2  mm1_4 = *(bounds_4 + int(_S1495));
    longlong _S1496 = _S1493 / bounds_stride_4;
    float2  * _S1497 = bounds_4 + int(_S1496);
    float _S1498 = mm0_4.x;
    uchar * _S1499 = packed_4 + _S1491;
    float _S1500 = mm1_4.x;
    uchar * _S1501 = packed_4 + _S1492;
    float _S1502 = (*_S1497).x;
    uchar * _S1503 = packed_4 + _S1493;
    float3  _S1504 = _S1490 + make_float3 (z_28) * make_float3 (_S1498 + (mm0_4.y - _S1498) * (float(*_S1499) * 0.00392156885936856f), _S1500 + (mm1_4.y - _S1500) * (float(*_S1501) * 0.00392156885936856f), _S1502 + ((*_S1497).y - _S1502) * (float(*_S1503) * 0.00392156885936856f));
    longlong _S1505 = base_4 + longlong(int(6) >> pair_1) * pitch_1 + longlong(int(6) & pair_1);
    longlong _S1506 = base_4 + longlong(int(7) >> pair_1) * pitch_1 + longlong(int(7) & pair_1);
    longlong _S1507 = base_4 + longlong(int(8) >> pair_1) * pitch_1 + longlong(int(8) & pair_1);
    longlong _S1508 = _S1505 / bounds_stride_4;
    float2  mm0_5 = *(bounds_4 + int(_S1508));
    longlong _S1509 = _S1506 / bounds_stride_4;
    float2  mm1_5 = *(bounds_4 + int(_S1509));
    longlong _S1510 = _S1507 / bounds_stride_4;
    float2  * _S1511 = bounds_4 + int(_S1510);
    float _S1512 = mm0_5.x;
    uchar * _S1513 = packed_4 + _S1505;
    float _S1514 = mm1_5.x;
    uchar * _S1515 = packed_4 + _S1506;
    float _S1516 = (*_S1511).x;
    uchar * _S1517 = packed_4 + _S1507;
    float3  colors_14 = colors_13 + make_float3 (0.48860251903533936f) * (_S1504 - make_float3 (x_31) * make_float3 (_S1512 + (mm0_5.y - _S1512) * (float(*_S1513) * 0.00392156885936856f), _S1514 + (mm1_5.y - _S1514) * (float(*_S1515) * 0.00392156885936856f), _S1516 + ((*_S1511).y - _S1516) * (float(*_S1517) * 0.00392156885936856f)));
    float3  _S1518 = v_colors_23 * make_float3 (float((colors_14.x) >= -0.5f), float((colors_14.y) >= -0.5f), float((colors_14.z) >= -0.5f));
    float3  v_viewdir_54 = {};
    *v_coeff_dc_22 = *v_coeff_dc_22 + make_float3 (0.282094806432724f) * _S1518;
    float3  * _S1519 = v_coeffs_22 + int(0);
    *_S1519 = *_S1519 + make_float3 (-0.48860251903533936f * y_28) * _S1518;
    float3  * _S1520 = v_coeffs_22 + int(1);
    *_S1520 = *_S1520 + make_float3 (0.48860251903533936f * z_28) * _S1518;
    float3  * _S1521 = v_coeffs_22 + int(2);
    *_S1521 = *_S1521 + make_float3 (-0.48860251903533936f * x_31) * _S1518;
    longlong _S1522 = _S1505 / bounds_stride_4;
    float2  mm0_6 = *(bounds_4 + int(_S1522));
    longlong _S1523 = _S1506 / bounds_stride_4;
    float2  mm1_6 = *(bounds_4 + int(_S1523));
    longlong _S1524 = _S1507 / bounds_stride_4;
    float2  * _S1525 = bounds_4 + int(_S1524);
    float _S1526 = mm0_6.x;
    float _S1527 = mm1_6.x;
    float _S1528 = (*_S1525).x;
    float _S1529 = -0.48860251903533936f * dot_0(make_float3 (_S1526 + (mm0_6.y - _S1526) * (float(*_S1513) * 0.00392156885936856f), _S1527 + (mm1_6.y - _S1527) * (float(*_S1515) * 0.00392156885936856f), _S1528 + ((*_S1525).y - _S1528) * (float(*_S1517) * 0.00392156885936856f)), _S1518);
    longlong _S1530 = _S1477 / bounds_stride_4;
    float2  mm0_7 = *(bounds_4 + int(_S1530));
    longlong _S1531 = _S1478 / bounds_stride_4;
    float2  mm1_7 = *(bounds_4 + int(_S1531));
    longlong _S1532 = _S1479 / bounds_stride_4;
    float2  * _S1533 = bounds_4 + int(_S1532);
    float _S1534 = mm0_7.x;
    float _S1535 = mm1_7.x;
    float _S1536 = (*_S1533).x;
    float _S1537 = -0.48860251903533936f * dot_0(make_float3 (_S1534 + (mm0_7.y - _S1534) * (float(*_S1485) * 0.00392156885936856f), _S1535 + (mm1_7.y - _S1535) * (float(*_S1487) * 0.00392156885936856f), _S1536 + ((*_S1533).y - _S1536) * (float(*_S1489) * 0.00392156885936856f)), _S1518);
    longlong _S1538 = _S1491 / bounds_stride_4;
    float2  mm0_8 = *(bounds_4 + int(_S1538));
    longlong _S1539 = _S1492 / bounds_stride_4;
    float2  mm1_8 = *(bounds_4 + int(_S1539));
    longlong _S1540 = _S1493 / bounds_stride_4;
    float2  * _S1541 = bounds_4 + int(_S1540);
    float _S1542 = mm0_8.x;
    float _S1543 = mm1_8.x;
    float _S1544 = (*_S1541).x;
    float3  dir_n_16 = make_float3 (x_31, y_28, z_28);
    float3  v_dir_n_32 = make_float3 (_S1529, _S1537, 0.48860251903533936f * dot_0(make_float3 (_S1542 + (mm0_8.y - _S1542) * (float(*_S1499) * 0.00392156885936856f), _S1543 + (mm1_8.y - _S1543) * (float(*_S1501) * 0.00392156885936856f), _S1544 + ((*_S1541).y - _S1544) * (float(*_S1503) * 0.00392156885936856f)), _S1518));
    float3  v_viewdir_55 = v_viewdir_54 + (v_dir_n_32 - make_float3 (dot_0(v_dir_n_32, dir_n_16)) * dir_n_16) * make_float3 (inv_norm_29);
    Matrix<float, 3, 3>  _S1545 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S1546;
    (&_S1546)->primal_0 = _S1471;
    (&_S1546)->differential_0 = _S1545;
    float3  _S1547 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S1548;
    (&_S1548)->primal_0 = t_34;
    (&_S1548)->differential_0 = _S1547;
    s_bwd_prop_mul_0(&_S1546, &_S1548, v_viewdir_55);
    Matrix<float, 3, 3>  _S1549 = transpose_0(_S1546.differential_0);
    *v_mean_22 = *v_mean_22 + v_viewdir_55;
    *v_R_22 = *v_R_22 + _S1549;
    *v_t_22 = *v_t_22 + _S1548.differential_0;
    return;
}

inline __device__ void sh1_to_color_q8_vjp_atomic(float3  mean_35, Matrix<float, 3, 3>  R_35, float3  t_35, float3  coeff_dc_40, uchar * packed_5, float2  * bounds_5, longlong base_5, longlong bounds_stride_5, longlong pair_pitch_5, float3  v_colors_24, float3  * v_coeff_dc_23, float3  * v_coeffs_23, float3  * v_mean_23, Matrix<float, 3, 3>  * v_R_23, float3  * v_t_23)
{
    Matrix<float, 3, 3>  _S1550 = transpose_0(R_35);
    float3  _S1551 = mean_35 + mul_0(_S1550, t_35);
    float3  colors_15 = make_float3 (0.282094806432724f) * coeff_dc_40;
    float _S1552 = _S1551.x;
    float _S1553 = _S1551.y;
    float _S1554 = _S1551.z;
    float inv_norm_30 = (F32_rsqrt((_S1552 * _S1552 + _S1553 * _S1553 + _S1554 * _S1554)));
    float x_32 = _S1552 * inv_norm_30;
    float y_29 = _S1553 * inv_norm_30;
    float z_29 = _S1554 * inv_norm_30;
    float _S1555 = - y_29;
    int pair_2 = int((I64_min((pair_pitch_5), (1LL))));
    longlong pitch_2 = pair_pitch_5 + longlong(int(1) - pair_2);
    longlong _S1556 = base_5 + longlong(int(0) >> pair_2) * pitch_2 + longlong(int(0) & pair_2);
    longlong _S1557 = base_5 + longlong(int(1) >> pair_2) * pitch_2 + longlong(int(1) & pair_2);
    longlong _S1558 = base_5 + longlong(int(2) >> pair_2) * pitch_2 + longlong(int(2) & pair_2);
    longlong _S1559 = _S1556 / bounds_stride_5;
    float2  mm0_9 = *(bounds_5 + int(_S1559));
    longlong _S1560 = _S1557 / bounds_stride_5;
    float2  mm1_9 = *(bounds_5 + int(_S1560));
    longlong _S1561 = _S1558 / bounds_stride_5;
    float2  * _S1562 = bounds_5 + int(_S1561);
    float _S1563 = mm0_9.x;
    uchar * _S1564 = packed_5 + _S1556;
    float _S1565 = mm1_9.x;
    uchar * _S1566 = packed_5 + _S1557;
    float _S1567 = (*_S1562).x;
    uchar * _S1568 = packed_5 + _S1558;
    float3  _S1569 = make_float3 (_S1555) * make_float3 (_S1563 + (mm0_9.y - _S1563) * (float(*_S1564) * 0.00392156885936856f), _S1565 + (mm1_9.y - _S1565) * (float(*_S1566) * 0.00392156885936856f), _S1567 + ((*_S1562).y - _S1567) * (float(*_S1568) * 0.00392156885936856f));
    longlong _S1570 = base_5 + longlong(int(3) >> pair_2) * pitch_2 + longlong(int(3) & pair_2);
    longlong _S1571 = base_5 + longlong(int(4) >> pair_2) * pitch_2 + longlong(int(4) & pair_2);
    longlong _S1572 = base_5 + longlong(int(5) >> pair_2) * pitch_2 + longlong(int(5) & pair_2);
    longlong _S1573 = _S1570 / bounds_stride_5;
    float2  mm0_10 = *(bounds_5 + int(_S1573));
    longlong _S1574 = _S1571 / bounds_stride_5;
    float2  mm1_10 = *(bounds_5 + int(_S1574));
    longlong _S1575 = _S1572 / bounds_stride_5;
    float2  * _S1576 = bounds_5 + int(_S1575);
    float _S1577 = mm0_10.x;
    uchar * _S1578 = packed_5 + _S1570;
    float _S1579 = mm1_10.x;
    uchar * _S1580 = packed_5 + _S1571;
    float _S1581 = (*_S1576).x;
    uchar * _S1582 = packed_5 + _S1572;
    float3  _S1583 = _S1569 + make_float3 (z_29) * make_float3 (_S1577 + (mm0_10.y - _S1577) * (float(*_S1578) * 0.00392156885936856f), _S1579 + (mm1_10.y - _S1579) * (float(*_S1580) * 0.00392156885936856f), _S1581 + ((*_S1576).y - _S1581) * (float(*_S1582) * 0.00392156885936856f));
    longlong _S1584 = base_5 + longlong(int(6) >> pair_2) * pitch_2 + longlong(int(6) & pair_2);
    longlong _S1585 = base_5 + longlong(int(7) >> pair_2) * pitch_2 + longlong(int(7) & pair_2);
    longlong _S1586 = base_5 + longlong(int(8) >> pair_2) * pitch_2 + longlong(int(8) & pair_2);
    longlong _S1587 = _S1584 / bounds_stride_5;
    float2  mm0_11 = *(bounds_5 + int(_S1587));
    longlong _S1588 = _S1585 / bounds_stride_5;
    float2  mm1_11 = *(bounds_5 + int(_S1588));
    longlong _S1589 = _S1586 / bounds_stride_5;
    float2  * _S1590 = bounds_5 + int(_S1589);
    float _S1591 = mm0_11.x;
    uchar * _S1592 = packed_5 + _S1584;
    float _S1593 = mm1_11.x;
    uchar * _S1594 = packed_5 + _S1585;
    float _S1595 = (*_S1590).x;
    uchar * _S1596 = packed_5 + _S1586;
    float3  colors_16 = colors_15 + make_float3 (0.48860251903533936f) * (_S1583 - make_float3 (x_32) * make_float3 (_S1591 + (mm0_11.y - _S1591) * (float(*_S1592) * 0.00392156885936856f), _S1593 + (mm1_11.y - _S1593) * (float(*_S1594) * 0.00392156885936856f), _S1595 + ((*_S1590).y - _S1595) * (float(*_S1596) * 0.00392156885936856f)));
    float3  _S1597 = v_colors_24 * make_float3 (float((colors_16.x) >= -0.5f), float((colors_16.y) >= -0.5f), float((colors_16.z) >= -0.5f));
    float3  v_viewdir_56 = {};
    *v_coeff_dc_23 = *v_coeff_dc_23 + make_float3 (0.282094806432724f) * _S1597;
    float3  temp_200 = make_float3 (-0.48860251903533936f * y_29) * _S1597;
    float _S1598 = dot_0(temp_200, temp_200);
    bool _S1599;
    if((F32_isfinite((_S1598))))
    {
        _S1599 = _S1598 != 0.0f;
    }
    else
    {
        _S1599 = false;
    }
    if(_S1599)
    {
        float3  * _S1600 = v_coeffs_23 + int(0);
        float _S1601 = atomicAdd(&(_S1600->x), temp_200.x);
        float _S1602 = atomicAdd(&(_S1600->y), temp_200.y);
        float _S1603 = atomicAdd(&(_S1600->z), temp_200.z);
    }
    float3  temp_201 = make_float3 (0.48860251903533936f * z_29) * _S1597;
    float _S1604 = dot_0(temp_201, temp_201);
    if((F32_isfinite((_S1604))))
    {
        _S1599 = _S1604 != 0.0f;
    }
    else
    {
        _S1599 = false;
    }
    if(_S1599)
    {
        float3  * _S1605 = v_coeffs_23 + int(1);
        float _S1606 = atomicAdd(&(_S1605->x), temp_201.x);
        float _S1607 = atomicAdd(&(_S1605->y), temp_201.y);
        float _S1608 = atomicAdd(&(_S1605->z), temp_201.z);
    }
    float3  temp_202 = make_float3 (-0.48860251903533936f * x_32) * _S1597;
    float _S1609 = dot_0(temp_202, temp_202);
    if((F32_isfinite((_S1609))))
    {
        _S1599 = _S1609 != 0.0f;
    }
    else
    {
        _S1599 = false;
    }
    if(_S1599)
    {
        float3  * _S1610 = v_coeffs_23 + int(2);
        float _S1611 = atomicAdd(&(_S1610->x), temp_202.x);
        float _S1612 = atomicAdd(&(_S1610->y), temp_202.y);
        float _S1613 = atomicAdd(&(_S1610->z), temp_202.z);
    }
    longlong _S1614 = _S1584 / bounds_stride_5;
    float2  mm0_12 = *(bounds_5 + int(_S1614));
    longlong _S1615 = _S1585 / bounds_stride_5;
    float2  mm1_12 = *(bounds_5 + int(_S1615));
    longlong _S1616 = _S1586 / bounds_stride_5;
    float2  * _S1617 = bounds_5 + int(_S1616);
    float _S1618 = mm0_12.x;
    float _S1619 = mm1_12.x;
    float _S1620 = (*_S1617).x;
    float _S1621 = -0.48860251903533936f * dot_0(make_float3 (_S1618 + (mm0_12.y - _S1618) * (float(*_S1592) * 0.00392156885936856f), _S1619 + (mm1_12.y - _S1619) * (float(*_S1594) * 0.00392156885936856f), _S1620 + ((*_S1617).y - _S1620) * (float(*_S1596) * 0.00392156885936856f)), _S1597);
    longlong _S1622 = _S1556 / bounds_stride_5;
    float2  mm0_13 = *(bounds_5 + int(_S1622));
    longlong _S1623 = _S1557 / bounds_stride_5;
    float2  mm1_13 = *(bounds_5 + int(_S1623));
    longlong _S1624 = _S1558 / bounds_stride_5;
    float2  * _S1625 = bounds_5 + int(_S1624);
    float _S1626 = mm0_13.x;
    float _S1627 = mm1_13.x;
    float _S1628 = (*_S1625).x;
    float _S1629 = -0.48860251903533936f * dot_0(make_float3 (_S1626 + (mm0_13.y - _S1626) * (float(*_S1564) * 0.00392156885936856f), _S1627 + (mm1_13.y - _S1627) * (float(*_S1566) * 0.00392156885936856f), _S1628 + ((*_S1625).y - _S1628) * (float(*_S1568) * 0.00392156885936856f)), _S1597);
    longlong _S1630 = _S1570 / bounds_stride_5;
    float2  mm0_14 = *(bounds_5 + int(_S1630));
    longlong _S1631 = _S1571 / bounds_stride_5;
    float2  mm1_14 = *(bounds_5 + int(_S1631));
    longlong _S1632 = _S1572 / bounds_stride_5;
    float2  * _S1633 = bounds_5 + int(_S1632);
    float _S1634 = mm0_14.x;
    float _S1635 = mm1_14.x;
    float _S1636 = (*_S1633).x;
    float3  dir_n_17 = make_float3 (x_32, y_29, z_29);
    float3  v_dir_n_33 = make_float3 (_S1621, _S1629, 0.48860251903533936f * dot_0(make_float3 (_S1634 + (mm0_14.y - _S1634) * (float(*_S1578) * 0.00392156885936856f), _S1635 + (mm1_14.y - _S1635) * (float(*_S1580) * 0.00392156885936856f), _S1636 + ((*_S1633).y - _S1636) * (float(*_S1582) * 0.00392156885936856f)), _S1597));
    float3  v_viewdir_57 = v_viewdir_56 + (v_dir_n_33 - make_float3 (dot_0(v_dir_n_33, dir_n_17)) * dir_n_17) * make_float3 (inv_norm_30);
    Matrix<float, 3, 3>  _S1637 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S1638;
    (&_S1638)->primal_0 = _S1550;
    (&_S1638)->differential_0 = _S1637;
    float3  _S1639 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S1640;
    (&_S1640)->primal_0 = t_35;
    (&_S1640)->differential_0 = _S1639;
    s_bwd_prop_mul_0(&_S1638, &_S1640, v_viewdir_57);
    Matrix<float, 3, 3>  _S1641 = transpose_0(_S1638.differential_0);
    *v_mean_23 = *v_mean_23 + v_viewdir_57;
    *v_R_23 = *v_R_23 + _S1641;
    *v_t_23 = *v_t_23 + _S1640.differential_0;
    return;
}

inline __device__ float3  sh2_to_color_q8(float3  mean_36, Matrix<float, 3, 3>  R_36, float3  t_36, float3  coeff_dc_41, uchar * packed_6, float2  * bounds_6, longlong base_6, longlong bounds_stride_6, longlong pair_pitch_6)
{
    float3  _S1642 = mean_36 + mul_0(transpose_0(R_36), t_36);
    float3  colors_17 = make_float3 (0.282094806432724f) * coeff_dc_41;
    float _S1643 = _S1642.x;
    float _S1644 = _S1642.y;
    float _S1645 = _S1642.z;
    float inv_norm_31 = (F32_rsqrt((_S1643 * _S1643 + _S1644 * _S1644 + _S1645 * _S1645)));
    float x_33 = _S1643 * inv_norm_31;
    float y_30 = _S1644 * inv_norm_31;
    float z_30 = _S1645 * inv_norm_31;
    float _S1646 = - y_30;
    int pair_3 = int((I64_min((pair_pitch_6), (1LL))));
    longlong pitch_3 = pair_pitch_6 + longlong(int(1) - pair_3);
    longlong _S1647 = base_6 + longlong(int(0) >> pair_3) * pitch_3 + longlong(int(0) & pair_3);
    longlong _S1648 = base_6 + longlong(int(1) >> pair_3) * pitch_3 + longlong(int(1) & pair_3);
    longlong _S1649 = base_6 + longlong(int(2) >> pair_3) * pitch_3 + longlong(int(2) & pair_3);
    longlong _S1650 = _S1647 / bounds_stride_6;
    float2  mm0_15 = *(bounds_6 + int(_S1650));
    longlong _S1651 = _S1648 / bounds_stride_6;
    float2  mm1_15 = *(bounds_6 + int(_S1651));
    longlong _S1652 = _S1649 / bounds_stride_6;
    float2  * _S1653 = bounds_6 + int(_S1652);
    float _S1654 = mm0_15.x;
    float _S1655 = mm1_15.x;
    float _S1656 = (*_S1653).x;
    float3  _S1657 = make_float3 (_S1646) * make_float3 (_S1654 + (mm0_15.y - _S1654) * (float(*(packed_6 + _S1647)) * 0.00392156885936856f), _S1655 + (mm1_15.y - _S1655) * (float(*(packed_6 + _S1648)) * 0.00392156885936856f), _S1656 + ((*_S1653).y - _S1656) * (float(*(packed_6 + _S1649)) * 0.00392156885936856f));
    longlong _S1658 = base_6 + longlong(int(3) >> pair_3) * pitch_3 + longlong(int(3) & pair_3);
    longlong _S1659 = base_6 + longlong(int(4) >> pair_3) * pitch_3 + longlong(int(4) & pair_3);
    longlong _S1660 = base_6 + longlong(int(5) >> pair_3) * pitch_3 + longlong(int(5) & pair_3);
    longlong _S1661 = _S1658 / bounds_stride_6;
    float2  mm0_16 = *(bounds_6 + int(_S1661));
    longlong _S1662 = _S1659 / bounds_stride_6;
    float2  mm1_16 = *(bounds_6 + int(_S1662));
    longlong _S1663 = _S1660 / bounds_stride_6;
    float2  * _S1664 = bounds_6 + int(_S1663);
    float _S1665 = mm0_16.x;
    float _S1666 = mm1_16.x;
    float _S1667 = (*_S1664).x;
    float3  _S1668 = _S1657 + make_float3 (z_30) * make_float3 (_S1665 + (mm0_16.y - _S1665) * (float(*(packed_6 + _S1658)) * 0.00392156885936856f), _S1666 + (mm1_16.y - _S1666) * (float(*(packed_6 + _S1659)) * 0.00392156885936856f), _S1667 + ((*_S1664).y - _S1667) * (float(*(packed_6 + _S1660)) * 0.00392156885936856f));
    longlong _S1669 = base_6 + longlong(int(6) >> pair_3) * pitch_3 + longlong(int(6) & pair_3);
    longlong _S1670 = base_6 + longlong(int(7) >> pair_3) * pitch_3 + longlong(int(7) & pair_3);
    longlong _S1671 = base_6 + longlong(int(8) >> pair_3) * pitch_3 + longlong(int(8) & pair_3);
    longlong _S1672 = _S1669 / bounds_stride_6;
    float2  mm0_17 = *(bounds_6 + int(_S1672));
    longlong _S1673 = _S1670 / bounds_stride_6;
    float2  mm1_17 = *(bounds_6 + int(_S1673));
    longlong _S1674 = _S1671 / bounds_stride_6;
    float2  * _S1675 = bounds_6 + int(_S1674);
    float _S1676 = mm0_17.x;
    float _S1677 = mm1_17.x;
    float _S1678 = (*_S1675).x;
    float3  colors_18 = colors_17 + make_float3 (0.48860251903533936f) * (_S1668 - make_float3 (x_33) * make_float3 (_S1676 + (mm0_17.y - _S1676) * (float(*(packed_6 + _S1669)) * 0.00392156885936856f), _S1677 + (mm1_17.y - _S1677) * (float(*(packed_6 + _S1670)) * 0.00392156885936856f), _S1678 + ((*_S1675).y - _S1678) * (float(*(packed_6 + _S1671)) * 0.00392156885936856f)));
    float fTmp0B_22 = -1.09254848957061768f * z_30;
    float pSH6_18 = 0.94617468118667603f * (z_30 * z_30) - 0.31539157032966614f;
    float pSH7_15 = fTmp0B_22 * x_33;
    float pSH5_15 = fTmp0B_22 * y_30;
    float pSH8_15 = 0.54627424478530884f * (x_33 * x_33 - y_30 * y_30);
    float pSH4_15 = 0.54627424478530884f * (2.0f * x_33 * y_30);
    longlong _S1679 = base_6 + longlong(int(9) >> pair_3) * pitch_3 + longlong(int(9) & pair_3);
    longlong _S1680 = base_6 + longlong(int(10) >> pair_3) * pitch_3 + longlong(int(10) & pair_3);
    longlong _S1681 = base_6 + longlong(int(11) >> pair_3) * pitch_3 + longlong(int(11) & pair_3);
    longlong _S1682 = _S1679 / bounds_stride_6;
    float2  mm0_18 = *(bounds_6 + int(_S1682));
    longlong _S1683 = _S1680 / bounds_stride_6;
    float2  mm1_18 = *(bounds_6 + int(_S1683));
    longlong _S1684 = _S1681 / bounds_stride_6;
    float2  * _S1685 = bounds_6 + int(_S1684);
    float _S1686 = mm0_18.x;
    float _S1687 = mm1_18.x;
    float _S1688 = (*_S1685).x;
    float3  _S1689 = make_float3 (pSH4_15) * make_float3 (_S1686 + (mm0_18.y - _S1686) * (float(*(packed_6 + _S1679)) * 0.00392156885936856f), _S1687 + (mm1_18.y - _S1687) * (float(*(packed_6 + _S1680)) * 0.00392156885936856f), _S1688 + ((*_S1685).y - _S1688) * (float(*(packed_6 + _S1681)) * 0.00392156885936856f));
    longlong _S1690 = base_6 + longlong(int(12) >> pair_3) * pitch_3 + longlong(int(12) & pair_3);
    longlong _S1691 = base_6 + longlong(int(13) >> pair_3) * pitch_3 + longlong(int(13) & pair_3);
    longlong _S1692 = base_6 + longlong(int(14) >> pair_3) * pitch_3 + longlong(int(14) & pair_3);
    longlong _S1693 = _S1690 / bounds_stride_6;
    float2  mm0_19 = *(bounds_6 + int(_S1693));
    longlong _S1694 = _S1691 / bounds_stride_6;
    float2  mm1_19 = *(bounds_6 + int(_S1694));
    longlong _S1695 = _S1692 / bounds_stride_6;
    float2  * _S1696 = bounds_6 + int(_S1695);
    float _S1697 = mm0_19.x;
    float _S1698 = mm1_19.x;
    float _S1699 = (*_S1696).x;
    float3  _S1700 = _S1689 + make_float3 (pSH5_15) * make_float3 (_S1697 + (mm0_19.y - _S1697) * (float(*(packed_6 + _S1690)) * 0.00392156885936856f), _S1698 + (mm1_19.y - _S1698) * (float(*(packed_6 + _S1691)) * 0.00392156885936856f), _S1699 + ((*_S1696).y - _S1699) * (float(*(packed_6 + _S1692)) * 0.00392156885936856f));
    longlong _S1701 = base_6 + longlong(int(15) >> pair_3) * pitch_3 + longlong(int(15) & pair_3);
    longlong _S1702 = base_6 + longlong(int(16) >> pair_3) * pitch_3 + longlong(int(16) & pair_3);
    longlong _S1703 = base_6 + longlong(int(17) >> pair_3) * pitch_3 + longlong(int(17) & pair_3);
    longlong _S1704 = _S1701 / bounds_stride_6;
    float2  mm0_20 = *(bounds_6 + int(_S1704));
    longlong _S1705 = _S1702 / bounds_stride_6;
    float2  mm1_20 = *(bounds_6 + int(_S1705));
    longlong _S1706 = _S1703 / bounds_stride_6;
    float2  * _S1707 = bounds_6 + int(_S1706);
    float _S1708 = mm0_20.x;
    float _S1709 = mm1_20.x;
    float _S1710 = (*_S1707).x;
    float3  _S1711 = _S1700 + make_float3 (pSH6_18) * make_float3 (_S1708 + (mm0_20.y - _S1708) * (float(*(packed_6 + _S1701)) * 0.00392156885936856f), _S1709 + (mm1_20.y - _S1709) * (float(*(packed_6 + _S1702)) * 0.00392156885936856f), _S1710 + ((*_S1707).y - _S1710) * (float(*(packed_6 + _S1703)) * 0.00392156885936856f));
    longlong _S1712 = base_6 + longlong(int(18) >> pair_3) * pitch_3 + longlong(int(18) & pair_3);
    longlong _S1713 = base_6 + longlong(int(19) >> pair_3) * pitch_3 + longlong(int(19) & pair_3);
    longlong _S1714 = base_6 + longlong(int(20) >> pair_3) * pitch_3 + longlong(int(20) & pair_3);
    longlong _S1715 = _S1712 / bounds_stride_6;
    float2  mm0_21 = *(bounds_6 + int(_S1715));
    longlong _S1716 = _S1713 / bounds_stride_6;
    float2  mm1_21 = *(bounds_6 + int(_S1716));
    longlong _S1717 = _S1714 / bounds_stride_6;
    float2  * _S1718 = bounds_6 + int(_S1717);
    float _S1719 = mm0_21.x;
    float _S1720 = mm1_21.x;
    float _S1721 = (*_S1718).x;
    float3  _S1722 = _S1711 + make_float3 (pSH7_15) * make_float3 (_S1719 + (mm0_21.y - _S1719) * (float(*(packed_6 + _S1712)) * 0.00392156885936856f), _S1720 + (mm1_21.y - _S1720) * (float(*(packed_6 + _S1713)) * 0.00392156885936856f), _S1721 + ((*_S1718).y - _S1721) * (float(*(packed_6 + _S1714)) * 0.00392156885936856f));
    longlong _S1723 = base_6 + longlong(int(21) >> pair_3) * pitch_3 + longlong(int(21) & pair_3);
    longlong _S1724 = base_6 + longlong(int(22) >> pair_3) * pitch_3 + longlong(int(22) & pair_3);
    longlong _S1725 = base_6 + longlong(int(23) >> pair_3) * pitch_3 + longlong(int(23) & pair_3);
    longlong _S1726 = _S1723 / bounds_stride_6;
    float2  mm0_22 = *(bounds_6 + int(_S1726));
    longlong _S1727 = _S1724 / bounds_stride_6;
    float2  mm1_22 = *(bounds_6 + int(_S1727));
    longlong _S1728 = _S1725 / bounds_stride_6;
    float2  * _S1729 = bounds_6 + int(_S1728);
    float _S1730 = mm0_22.x;
    float _S1731 = mm1_22.x;
    float _S1732 = (*_S1729).x;
    return max_0(colors_18 + (_S1722 + make_float3 (pSH8_15) * make_float3 (_S1730 + (mm0_22.y - _S1730) * (float(*(packed_6 + _S1723)) * 0.00392156885936856f), _S1731 + (mm1_22.y - _S1731) * (float(*(packed_6 + _S1724)) * 0.00392156885936856f), _S1732 + ((*_S1729).y - _S1732) * (float(*(packed_6 + _S1725)) * 0.00392156885936856f))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh2_to_color_q8_vjp_inplace(float3  mean_37, Matrix<float, 3, 3>  R_37, float3  t_37, float3  coeff_dc_42, uchar * packed_7, float2  * bounds_7, longlong base_7, longlong bounds_stride_7, longlong pair_pitch_7, float3  v_colors_25, float3  * v_coeff_dc_24, float3  * v_coeffs_24, float3  * v_mean_24, Matrix<float, 3, 3>  * v_R_24, float3  * v_t_24)
{
    Matrix<float, 3, 3>  _S1733 = transpose_0(R_37);
    float3  _S1734 = mean_37 + mul_0(_S1733, t_37);
    float3  colors_19 = make_float3 (0.282094806432724f) * coeff_dc_42;
    float _S1735 = _S1734.x;
    float _S1736 = _S1734.y;
    float _S1737 = _S1734.z;
    float inv_norm_32 = (F32_rsqrt((_S1735 * _S1735 + _S1736 * _S1736 + _S1737 * _S1737)));
    float x_34 = _S1735 * inv_norm_32;
    float y_31 = _S1736 * inv_norm_32;
    float z_31 = _S1737 * inv_norm_32;
    float _S1738 = - y_31;
    int pair_4 = int((I64_min((pair_pitch_7), (1LL))));
    longlong pitch_4 = pair_pitch_7 + longlong(int(1) - pair_4);
    longlong _S1739 = base_7 + longlong(int(0) >> pair_4) * pitch_4 + longlong(int(0) & pair_4);
    longlong _S1740 = base_7 + longlong(int(1) >> pair_4) * pitch_4 + longlong(int(1) & pair_4);
    longlong _S1741 = base_7 + longlong(int(2) >> pair_4) * pitch_4 + longlong(int(2) & pair_4);
    longlong _S1742 = _S1739 / bounds_stride_7;
    float2  mm0_23 = *(bounds_7 + int(_S1742));
    longlong _S1743 = _S1740 / bounds_stride_7;
    float2  mm1_23 = *(bounds_7 + int(_S1743));
    longlong _S1744 = _S1741 / bounds_stride_7;
    float2  * _S1745 = bounds_7 + int(_S1744);
    float _S1746 = mm0_23.x;
    uchar * _S1747 = packed_7 + _S1739;
    float _S1748 = mm1_23.x;
    uchar * _S1749 = packed_7 + _S1740;
    float _S1750 = (*_S1745).x;
    uchar * _S1751 = packed_7 + _S1741;
    float3  _S1752 = make_float3 (_S1738) * make_float3 (_S1746 + (mm0_23.y - _S1746) * (float(*_S1747) * 0.00392156885936856f), _S1748 + (mm1_23.y - _S1748) * (float(*_S1749) * 0.00392156885936856f), _S1750 + ((*_S1745).y - _S1750) * (float(*_S1751) * 0.00392156885936856f));
    longlong _S1753 = base_7 + longlong(int(3) >> pair_4) * pitch_4 + longlong(int(3) & pair_4);
    longlong _S1754 = base_7 + longlong(int(4) >> pair_4) * pitch_4 + longlong(int(4) & pair_4);
    longlong _S1755 = base_7 + longlong(int(5) >> pair_4) * pitch_4 + longlong(int(5) & pair_4);
    longlong _S1756 = _S1753 / bounds_stride_7;
    float2  mm0_24 = *(bounds_7 + int(_S1756));
    longlong _S1757 = _S1754 / bounds_stride_7;
    float2  mm1_24 = *(bounds_7 + int(_S1757));
    longlong _S1758 = _S1755 / bounds_stride_7;
    float2  * _S1759 = bounds_7 + int(_S1758);
    float _S1760 = mm0_24.x;
    uchar * _S1761 = packed_7 + _S1753;
    float _S1762 = mm1_24.x;
    uchar * _S1763 = packed_7 + _S1754;
    float _S1764 = (*_S1759).x;
    uchar * _S1765 = packed_7 + _S1755;
    float3  _S1766 = _S1752 + make_float3 (z_31) * make_float3 (_S1760 + (mm0_24.y - _S1760) * (float(*_S1761) * 0.00392156885936856f), _S1762 + (mm1_24.y - _S1762) * (float(*_S1763) * 0.00392156885936856f), _S1764 + ((*_S1759).y - _S1764) * (float(*_S1765) * 0.00392156885936856f));
    longlong _S1767 = base_7 + longlong(int(6) >> pair_4) * pitch_4 + longlong(int(6) & pair_4);
    longlong _S1768 = base_7 + longlong(int(7) >> pair_4) * pitch_4 + longlong(int(7) & pair_4);
    longlong _S1769 = base_7 + longlong(int(8) >> pair_4) * pitch_4 + longlong(int(8) & pair_4);
    longlong _S1770 = _S1767 / bounds_stride_7;
    float2  mm0_25 = *(bounds_7 + int(_S1770));
    longlong _S1771 = _S1768 / bounds_stride_7;
    float2  mm1_25 = *(bounds_7 + int(_S1771));
    longlong _S1772 = _S1769 / bounds_stride_7;
    float2  * _S1773 = bounds_7 + int(_S1772);
    float _S1774 = mm0_25.x;
    uchar * _S1775 = packed_7 + _S1767;
    float _S1776 = mm1_25.x;
    uchar * _S1777 = packed_7 + _S1768;
    float _S1778 = (*_S1773).x;
    uchar * _S1779 = packed_7 + _S1769;
    float3  colors_20 = colors_19 + make_float3 (0.48860251903533936f) * (_S1766 - make_float3 (x_34) * make_float3 (_S1774 + (mm0_25.y - _S1774) * (float(*_S1775) * 0.00392156885936856f), _S1776 + (mm1_25.y - _S1776) * (float(*_S1777) * 0.00392156885936856f), _S1778 + ((*_S1773).y - _S1778) * (float(*_S1779) * 0.00392156885936856f)));
    float fTmp0B_23 = -1.09254848957061768f * z_31;
    float _S1780 = 2.0f * x_34;
    float pSH6_19 = 0.94617468118667603f * (z_31 * z_31) - 0.31539157032966614f;
    float pSH7_16 = fTmp0B_23 * x_34;
    float pSH5_16 = fTmp0B_23 * y_31;
    float pSH8_16 = 0.54627424478530884f * (x_34 * x_34 - y_31 * y_31);
    float pSH4_16 = 0.54627424478530884f * (_S1780 * y_31);
    longlong _S1781 = base_7 + longlong(int(9) >> pair_4) * pitch_4 + longlong(int(9) & pair_4);
    longlong _S1782 = base_7 + longlong(int(10) >> pair_4) * pitch_4 + longlong(int(10) & pair_4);
    longlong _S1783 = base_7 + longlong(int(11) >> pair_4) * pitch_4 + longlong(int(11) & pair_4);
    longlong _S1784 = _S1781 / bounds_stride_7;
    float2  mm0_26 = *(bounds_7 + int(_S1784));
    longlong _S1785 = _S1782 / bounds_stride_7;
    float2  mm1_26 = *(bounds_7 + int(_S1785));
    longlong _S1786 = _S1783 / bounds_stride_7;
    float2  * _S1787 = bounds_7 + int(_S1786);
    float _S1788 = mm0_26.x;
    uchar * _S1789 = packed_7 + _S1781;
    float _S1790 = mm1_26.x;
    uchar * _S1791 = packed_7 + _S1782;
    float _S1792 = (*_S1787).x;
    uchar * _S1793 = packed_7 + _S1783;
    float3  _S1794 = make_float3 (pSH4_16) * make_float3 (_S1788 + (mm0_26.y - _S1788) * (float(*_S1789) * 0.00392156885936856f), _S1790 + (mm1_26.y - _S1790) * (float(*_S1791) * 0.00392156885936856f), _S1792 + ((*_S1787).y - _S1792) * (float(*_S1793) * 0.00392156885936856f));
    longlong _S1795 = base_7 + longlong(int(12) >> pair_4) * pitch_4 + longlong(int(12) & pair_4);
    longlong _S1796 = base_7 + longlong(int(13) >> pair_4) * pitch_4 + longlong(int(13) & pair_4);
    longlong _S1797 = base_7 + longlong(int(14) >> pair_4) * pitch_4 + longlong(int(14) & pair_4);
    longlong _S1798 = _S1795 / bounds_stride_7;
    float2  mm0_27 = *(bounds_7 + int(_S1798));
    longlong _S1799 = _S1796 / bounds_stride_7;
    float2  mm1_27 = *(bounds_7 + int(_S1799));
    longlong _S1800 = _S1797 / bounds_stride_7;
    float2  * _S1801 = bounds_7 + int(_S1800);
    float _S1802 = mm0_27.x;
    uchar * _S1803 = packed_7 + _S1795;
    float _S1804 = mm1_27.x;
    uchar * _S1805 = packed_7 + _S1796;
    float _S1806 = (*_S1801).x;
    uchar * _S1807 = packed_7 + _S1797;
    float3  _S1808 = _S1794 + make_float3 (pSH5_16) * make_float3 (_S1802 + (mm0_27.y - _S1802) * (float(*_S1803) * 0.00392156885936856f), _S1804 + (mm1_27.y - _S1804) * (float(*_S1805) * 0.00392156885936856f), _S1806 + ((*_S1801).y - _S1806) * (float(*_S1807) * 0.00392156885936856f));
    longlong _S1809 = base_7 + longlong(int(15) >> pair_4) * pitch_4 + longlong(int(15) & pair_4);
    longlong _S1810 = base_7 + longlong(int(16) >> pair_4) * pitch_4 + longlong(int(16) & pair_4);
    longlong _S1811 = base_7 + longlong(int(17) >> pair_4) * pitch_4 + longlong(int(17) & pair_4);
    longlong _S1812 = _S1809 / bounds_stride_7;
    float2  mm0_28 = *(bounds_7 + int(_S1812));
    longlong _S1813 = _S1810 / bounds_stride_7;
    float2  mm1_28 = *(bounds_7 + int(_S1813));
    longlong _S1814 = _S1811 / bounds_stride_7;
    float2  * _S1815 = bounds_7 + int(_S1814);
    float _S1816 = mm0_28.x;
    uchar * _S1817 = packed_7 + _S1809;
    float _S1818 = mm1_28.x;
    uchar * _S1819 = packed_7 + _S1810;
    float _S1820 = (*_S1815).x;
    uchar * _S1821 = packed_7 + _S1811;
    float3  _S1822 = _S1808 + make_float3 (pSH6_19) * make_float3 (_S1816 + (mm0_28.y - _S1816) * (float(*_S1817) * 0.00392156885936856f), _S1818 + (mm1_28.y - _S1818) * (float(*_S1819) * 0.00392156885936856f), _S1820 + ((*_S1815).y - _S1820) * (float(*_S1821) * 0.00392156885936856f));
    longlong _S1823 = base_7 + longlong(int(18) >> pair_4) * pitch_4 + longlong(int(18) & pair_4);
    longlong _S1824 = base_7 + longlong(int(19) >> pair_4) * pitch_4 + longlong(int(19) & pair_4);
    longlong _S1825 = base_7 + longlong(int(20) >> pair_4) * pitch_4 + longlong(int(20) & pair_4);
    longlong _S1826 = _S1823 / bounds_stride_7;
    float2  mm0_29 = *(bounds_7 + int(_S1826));
    longlong _S1827 = _S1824 / bounds_stride_7;
    float2  mm1_29 = *(bounds_7 + int(_S1827));
    longlong _S1828 = _S1825 / bounds_stride_7;
    float2  * _S1829 = bounds_7 + int(_S1828);
    float _S1830 = mm0_29.x;
    uchar * _S1831 = packed_7 + _S1823;
    float _S1832 = mm1_29.x;
    uchar * _S1833 = packed_7 + _S1824;
    float _S1834 = (*_S1829).x;
    uchar * _S1835 = packed_7 + _S1825;
    float3  _S1836 = _S1822 + make_float3 (pSH7_16) * make_float3 (_S1830 + (mm0_29.y - _S1830) * (float(*_S1831) * 0.00392156885936856f), _S1832 + (mm1_29.y - _S1832) * (float(*_S1833) * 0.00392156885936856f), _S1834 + ((*_S1829).y - _S1834) * (float(*_S1835) * 0.00392156885936856f));
    longlong _S1837 = base_7 + longlong(int(21) >> pair_4) * pitch_4 + longlong(int(21) & pair_4);
    longlong _S1838 = base_7 + longlong(int(22) >> pair_4) * pitch_4 + longlong(int(22) & pair_4);
    longlong _S1839 = base_7 + longlong(int(23) >> pair_4) * pitch_4 + longlong(int(23) & pair_4);
    longlong _S1840 = _S1837 / bounds_stride_7;
    float2  mm0_30 = *(bounds_7 + int(_S1840));
    longlong _S1841 = _S1838 / bounds_stride_7;
    float2  mm1_30 = *(bounds_7 + int(_S1841));
    longlong _S1842 = _S1839 / bounds_stride_7;
    float2  * _S1843 = bounds_7 + int(_S1842);
    float _S1844 = mm0_30.x;
    uchar * _S1845 = packed_7 + _S1837;
    float _S1846 = mm1_30.x;
    uchar * _S1847 = packed_7 + _S1838;
    float _S1848 = (*_S1843).x;
    uchar * _S1849 = packed_7 + _S1839;
    float3  colors_21 = colors_20 + (_S1836 + make_float3 (pSH8_16) * make_float3 (_S1844 + (mm0_30.y - _S1844) * (float(*_S1845) * 0.00392156885936856f), _S1846 + (mm1_30.y - _S1846) * (float(*_S1847) * 0.00392156885936856f), _S1848 + ((*_S1843).y - _S1848) * (float(*_S1849) * 0.00392156885936856f)));
    float3  _S1850 = v_colors_25 * make_float3 (float((colors_21.x) >= -0.5f), float((colors_21.y) >= -0.5f), float((colors_21.z) >= -0.5f));
    *v_coeff_dc_24 = *v_coeff_dc_24 + make_float3 (0.282094806432724f) * _S1850;
    float3  v_viewdir_58 = {};
    float3  * _S1851 = v_coeffs_24 + int(0);
    *_S1851 = *_S1851 + make_float3 (-0.48860251903533936f * y_31) * _S1850;
    float3  * _S1852 = v_coeffs_24 + int(1);
    *_S1852 = *_S1852 + make_float3 (0.48860251903533936f * z_31) * _S1850;
    float3  * _S1853 = v_coeffs_24 + int(2);
    *_S1853 = *_S1853 + make_float3 (-0.48860251903533936f * x_34) * _S1850;
    longlong _S1854 = _S1767 / bounds_stride_7;
    float2  mm0_31 = *(bounds_7 + int(_S1854));
    longlong _S1855 = _S1768 / bounds_stride_7;
    float2  mm1_31 = *(bounds_7 + int(_S1855));
    longlong _S1856 = _S1769 / bounds_stride_7;
    float2  * _S1857 = bounds_7 + int(_S1856);
    float _S1858 = mm0_31.x;
    float _S1859 = mm1_31.x;
    float _S1860 = (*_S1857).x;
    float _S1861 = -0.48860251903533936f * dot_0(make_float3 (_S1858 + (mm0_31.y - _S1858) * (float(*_S1775) * 0.00392156885936856f), _S1859 + (mm1_31.y - _S1859) * (float(*_S1777) * 0.00392156885936856f), _S1860 + ((*_S1857).y - _S1860) * (float(*_S1779) * 0.00392156885936856f)), _S1850);
    longlong _S1862 = _S1739 / bounds_stride_7;
    float2  mm0_32 = *(bounds_7 + int(_S1862));
    longlong _S1863 = _S1740 / bounds_stride_7;
    float2  mm1_32 = *(bounds_7 + int(_S1863));
    longlong _S1864 = _S1741 / bounds_stride_7;
    float2  * _S1865 = bounds_7 + int(_S1864);
    float _S1866 = mm0_32.x;
    float _S1867 = mm1_32.x;
    float _S1868 = (*_S1865).x;
    float _S1869 = -0.48860251903533936f * dot_0(make_float3 (_S1866 + (mm0_32.y - _S1866) * (float(*_S1747) * 0.00392156885936856f), _S1867 + (mm1_32.y - _S1867) * (float(*_S1749) * 0.00392156885936856f), _S1868 + ((*_S1865).y - _S1868) * (float(*_S1751) * 0.00392156885936856f)), _S1850);
    longlong _S1870 = _S1753 / bounds_stride_7;
    float2  mm0_33 = *(bounds_7 + int(_S1870));
    longlong _S1871 = _S1754 / bounds_stride_7;
    float2  mm1_33 = *(bounds_7 + int(_S1871));
    longlong _S1872 = _S1755 / bounds_stride_7;
    float2  * _S1873 = bounds_7 + int(_S1872);
    float _S1874 = mm0_33.x;
    float _S1875 = mm1_33.x;
    float _S1876 = (*_S1873).x;
    float _S1877 = 0.48860251903533936f * dot_0(make_float3 (_S1874 + (mm0_33.y - _S1874) * (float(*_S1761) * 0.00392156885936856f), _S1875 + (mm1_33.y - _S1875) * (float(*_S1763) * 0.00392156885936856f), _S1876 + ((*_S1873).y - _S1876) * (float(*_S1765) * 0.00392156885936856f)), _S1850);
    float3  * _S1878 = v_coeffs_24 + int(3);
    *_S1878 = *_S1878 + make_float3 (pSH4_16) * _S1850;
    float3  * _S1879 = v_coeffs_24 + int(4);
    *_S1879 = *_S1879 + make_float3 (pSH5_16) * _S1850;
    float3  * _S1880 = v_coeffs_24 + int(5);
    *_S1880 = *_S1880 + make_float3 (pSH6_19) * _S1850;
    float3  * _S1881 = v_coeffs_24 + int(6);
    *_S1881 = *_S1881 + make_float3 (pSH7_16) * _S1850;
    float3  * _S1882 = v_coeffs_24 + int(7);
    *_S1882 = *_S1882 + make_float3 (pSH8_16) * _S1850;
    float pSH6_z_8 = 1.89234936237335205f * z_31;
    float pSH7_z_6 = -1.09254848957061768f * x_34;
    float pSH5_z_6 = -1.09254848957061768f * y_31;
    float pSH8_x_12 = 0.54627424478530884f * _S1780;
    float pSH8_y_6 = 0.54627424478530884f * (-2.0f * y_31);
    float pSH4_x_6 = 0.54627424478530884f * (2.0f * y_31);
    longlong _S1883 = _S1781 / bounds_stride_7;
    float2  mm0_34 = *(bounds_7 + int(_S1883));
    longlong _S1884 = _S1782 / bounds_stride_7;
    float2  mm1_34 = *(bounds_7 + int(_S1884));
    longlong _S1885 = _S1783 / bounds_stride_7;
    float2  * _S1886 = bounds_7 + int(_S1885);
    float _S1887 = mm0_34.x;
    float _S1888 = mm1_34.x;
    float _S1889 = (*_S1886).x;
    float3  _S1890 = make_float3 (pSH4_x_6) * make_float3 (_S1887 + (mm0_34.y - _S1887) * (float(*_S1789) * 0.00392156885936856f), _S1888 + (mm1_34.y - _S1888) * (float(*_S1791) * 0.00392156885936856f), _S1889 + ((*_S1886).y - _S1889) * (float(*_S1793) * 0.00392156885936856f));
    longlong _S1891 = _S1837 / bounds_stride_7;
    float2  mm0_35 = *(bounds_7 + int(_S1891));
    longlong _S1892 = _S1838 / bounds_stride_7;
    float2  mm1_35 = *(bounds_7 + int(_S1892));
    longlong _S1893 = _S1839 / bounds_stride_7;
    float2  * _S1894 = bounds_7 + int(_S1893);
    float _S1895 = mm0_35.x;
    float _S1896 = mm1_35.x;
    float _S1897 = (*_S1894).x;
    float3  _S1898 = _S1890 + make_float3 (pSH8_x_12) * make_float3 (_S1895 + (mm0_35.y - _S1895) * (float(*_S1845) * 0.00392156885936856f), _S1896 + (mm1_35.y - _S1896) * (float(*_S1847) * 0.00392156885936856f), _S1897 + ((*_S1894).y - _S1897) * (float(*_S1849) * 0.00392156885936856f));
    longlong _S1899 = _S1823 / bounds_stride_7;
    float2  mm0_36 = *(bounds_7 + int(_S1899));
    longlong _S1900 = _S1824 / bounds_stride_7;
    float2  mm1_36 = *(bounds_7 + int(_S1900));
    longlong _S1901 = _S1825 / bounds_stride_7;
    float2  * _S1902 = bounds_7 + int(_S1901);
    float _S1903 = mm0_36.x;
    float _S1904 = mm1_36.x;
    float _S1905 = (*_S1902).x;
    float v_x_24 = _S1861 + dot_0(_S1850, _S1898 + make_float3 (fTmp0B_23) * make_float3 (_S1903 + (mm0_36.y - _S1903) * (float(*_S1831) * 0.00392156885936856f), _S1904 + (mm1_36.y - _S1904) * (float(*_S1833) * 0.00392156885936856f), _S1905 + ((*_S1902).y - _S1905) * (float(*_S1835) * 0.00392156885936856f)));
    longlong _S1906 = _S1781 / bounds_stride_7;
    float2  mm0_37 = *(bounds_7 + int(_S1906));
    longlong _S1907 = _S1782 / bounds_stride_7;
    float2  mm1_37 = *(bounds_7 + int(_S1907));
    longlong _S1908 = _S1783 / bounds_stride_7;
    float2  * _S1909 = bounds_7 + int(_S1908);
    float _S1910 = mm0_37.x;
    float _S1911 = mm1_37.x;
    float _S1912 = (*_S1909).x;
    float3  _S1913 = make_float3 (pSH8_x_12) * make_float3 (_S1910 + (mm0_37.y - _S1910) * (float(*_S1789) * 0.00392156885936856f), _S1911 + (mm1_37.y - _S1911) * (float(*_S1791) * 0.00392156885936856f), _S1912 + ((*_S1909).y - _S1912) * (float(*_S1793) * 0.00392156885936856f));
    longlong _S1914 = _S1837 / bounds_stride_7;
    float2  mm0_38 = *(bounds_7 + int(_S1914));
    longlong _S1915 = _S1838 / bounds_stride_7;
    float2  mm1_38 = *(bounds_7 + int(_S1915));
    longlong _S1916 = _S1839 / bounds_stride_7;
    float2  * _S1917 = bounds_7 + int(_S1916);
    float _S1918 = mm0_38.x;
    float _S1919 = mm1_38.x;
    float _S1920 = (*_S1917).x;
    float3  _S1921 = _S1913 + make_float3 (pSH8_y_6) * make_float3 (_S1918 + (mm0_38.y - _S1918) * (float(*_S1845) * 0.00392156885936856f), _S1919 + (mm1_38.y - _S1919) * (float(*_S1847) * 0.00392156885936856f), _S1920 + ((*_S1917).y - _S1920) * (float(*_S1849) * 0.00392156885936856f));
    longlong _S1922 = _S1795 / bounds_stride_7;
    float2  mm0_39 = *(bounds_7 + int(_S1922));
    longlong _S1923 = _S1796 / bounds_stride_7;
    float2  mm1_39 = *(bounds_7 + int(_S1923));
    longlong _S1924 = _S1797 / bounds_stride_7;
    float2  * _S1925 = bounds_7 + int(_S1924);
    float _S1926 = mm0_39.x;
    float _S1927 = mm1_39.x;
    float _S1928 = (*_S1925).x;
    float v_y_24 = _S1869 + dot_0(_S1850, _S1921 + make_float3 (fTmp0B_23) * make_float3 (_S1926 + (mm0_39.y - _S1926) * (float(*_S1803) * 0.00392156885936856f), _S1927 + (mm1_39.y - _S1927) * (float(*_S1805) * 0.00392156885936856f), _S1928 + ((*_S1925).y - _S1928) * (float(*_S1807) * 0.00392156885936856f)));
    longlong _S1929 = _S1809 / bounds_stride_7;
    float2  mm0_40 = *(bounds_7 + int(_S1929));
    longlong _S1930 = _S1810 / bounds_stride_7;
    float2  mm1_40 = *(bounds_7 + int(_S1930));
    longlong _S1931 = _S1811 / bounds_stride_7;
    float2  * _S1932 = bounds_7 + int(_S1931);
    float _S1933 = mm0_40.x;
    float _S1934 = mm1_40.x;
    float _S1935 = (*_S1932).x;
    float3  _S1936 = make_float3 (pSH6_z_8) * make_float3 (_S1933 + (mm0_40.y - _S1933) * (float(*_S1817) * 0.00392156885936856f), _S1934 + (mm1_40.y - _S1934) * (float(*_S1819) * 0.00392156885936856f), _S1935 + ((*_S1932).y - _S1935) * (float(*_S1821) * 0.00392156885936856f));
    longlong _S1937 = _S1823 / bounds_stride_7;
    float2  mm0_41 = *(bounds_7 + int(_S1937));
    longlong _S1938 = _S1824 / bounds_stride_7;
    float2  mm1_41 = *(bounds_7 + int(_S1938));
    longlong _S1939 = _S1825 / bounds_stride_7;
    float2  * _S1940 = bounds_7 + int(_S1939);
    float _S1941 = mm0_41.x;
    float _S1942 = mm1_41.x;
    float _S1943 = (*_S1940).x;
    float3  _S1944 = _S1936 + make_float3 (pSH7_z_6) * make_float3 (_S1941 + (mm0_41.y - _S1941) * (float(*_S1831) * 0.00392156885936856f), _S1942 + (mm1_41.y - _S1942) * (float(*_S1833) * 0.00392156885936856f), _S1943 + ((*_S1940).y - _S1943) * (float(*_S1835) * 0.00392156885936856f));
    longlong _S1945 = _S1795 / bounds_stride_7;
    float2  mm0_42 = *(bounds_7 + int(_S1945));
    longlong _S1946 = _S1796 / bounds_stride_7;
    float2  mm1_42 = *(bounds_7 + int(_S1946));
    longlong _S1947 = _S1797 / bounds_stride_7;
    float2  * _S1948 = bounds_7 + int(_S1947);
    float _S1949 = mm0_42.x;
    float _S1950 = mm1_42.x;
    float _S1951 = (*_S1948).x;
    float3  dir_n_18 = make_float3 (x_34, y_31, z_31);
    float3  v_dir_n_34 = make_float3 (v_x_24, v_y_24, _S1877 + dot_0(_S1850, _S1944 + make_float3 (pSH5_z_6) * make_float3 (_S1949 + (mm0_42.y - _S1949) * (float(*_S1803) * 0.00392156885936856f), _S1950 + (mm1_42.y - _S1950) * (float(*_S1805) * 0.00392156885936856f), _S1951 + ((*_S1948).y - _S1951) * (float(*_S1807) * 0.00392156885936856f))));
    float3  v_viewdir_59 = v_viewdir_58 + (v_dir_n_34 - make_float3 (dot_0(v_dir_n_34, dir_n_18)) * dir_n_18) * make_float3 (inv_norm_32);
    Matrix<float, 3, 3>  _S1952 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S1953;
    (&_S1953)->primal_0 = _S1733;
    (&_S1953)->differential_0 = _S1952;
    float3  _S1954 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S1955;
    (&_S1955)->primal_0 = t_37;
    (&_S1955)->differential_0 = _S1954;
    s_bwd_prop_mul_0(&_S1953, &_S1955, v_viewdir_59);
    Matrix<float, 3, 3>  _S1956 = transpose_0(_S1953.differential_0);
    *v_mean_24 = *v_mean_24 + v_viewdir_59;
    *v_R_24 = *v_R_24 + _S1956;
    *v_t_24 = *v_t_24 + _S1955.differential_0;
    return;
}

inline __device__ void sh2_to_color_q8_vjp_atomic(float3  mean_38, Matrix<float, 3, 3>  R_38, float3  t_38, float3  coeff_dc_43, uchar * packed_8, float2  * bounds_8, longlong base_8, longlong bounds_stride_8, longlong pair_pitch_8, float3  v_colors_26, float3  * v_coeff_dc_25, float3  * v_coeffs_25, float3  * v_mean_25, Matrix<float, 3, 3>  * v_R_25, float3  * v_t_25)
{
    Matrix<float, 3, 3>  _S1957 = transpose_0(R_38);
    float3  _S1958 = mean_38 + mul_0(_S1957, t_38);
    float3  colors_22 = make_float3 (0.282094806432724f) * coeff_dc_43;
    float _S1959 = _S1958.x;
    float _S1960 = _S1958.y;
    float _S1961 = _S1958.z;
    float inv_norm_33 = (F32_rsqrt((_S1959 * _S1959 + _S1960 * _S1960 + _S1961 * _S1961)));
    float x_35 = _S1959 * inv_norm_33;
    float y_32 = _S1960 * inv_norm_33;
    float z_32 = _S1961 * inv_norm_33;
    float _S1962 = - y_32;
    int pair_5 = int((I64_min((pair_pitch_8), (1LL))));
    longlong pitch_5 = pair_pitch_8 + longlong(int(1) - pair_5);
    longlong _S1963 = base_8 + longlong(int(0) >> pair_5) * pitch_5 + longlong(int(0) & pair_5);
    longlong _S1964 = base_8 + longlong(int(1) >> pair_5) * pitch_5 + longlong(int(1) & pair_5);
    longlong _S1965 = base_8 + longlong(int(2) >> pair_5) * pitch_5 + longlong(int(2) & pair_5);
    longlong _S1966 = _S1963 / bounds_stride_8;
    float2  mm0_43 = *(bounds_8 + int(_S1966));
    longlong _S1967 = _S1964 / bounds_stride_8;
    float2  mm1_43 = *(bounds_8 + int(_S1967));
    longlong _S1968 = _S1965 / bounds_stride_8;
    float2  * _S1969 = bounds_8 + int(_S1968);
    float _S1970 = mm0_43.x;
    uchar * _S1971 = packed_8 + _S1963;
    float _S1972 = mm1_43.x;
    uchar * _S1973 = packed_8 + _S1964;
    float _S1974 = (*_S1969).x;
    uchar * _S1975 = packed_8 + _S1965;
    float3  _S1976 = make_float3 (_S1962) * make_float3 (_S1970 + (mm0_43.y - _S1970) * (float(*_S1971) * 0.00392156885936856f), _S1972 + (mm1_43.y - _S1972) * (float(*_S1973) * 0.00392156885936856f), _S1974 + ((*_S1969).y - _S1974) * (float(*_S1975) * 0.00392156885936856f));
    longlong _S1977 = base_8 + longlong(int(3) >> pair_5) * pitch_5 + longlong(int(3) & pair_5);
    longlong _S1978 = base_8 + longlong(int(4) >> pair_5) * pitch_5 + longlong(int(4) & pair_5);
    longlong _S1979 = base_8 + longlong(int(5) >> pair_5) * pitch_5 + longlong(int(5) & pair_5);
    longlong _S1980 = _S1977 / bounds_stride_8;
    float2  mm0_44 = *(bounds_8 + int(_S1980));
    longlong _S1981 = _S1978 / bounds_stride_8;
    float2  mm1_44 = *(bounds_8 + int(_S1981));
    longlong _S1982 = _S1979 / bounds_stride_8;
    float2  * _S1983 = bounds_8 + int(_S1982);
    float _S1984 = mm0_44.x;
    uchar * _S1985 = packed_8 + _S1977;
    float _S1986 = mm1_44.x;
    uchar * _S1987 = packed_8 + _S1978;
    float _S1988 = (*_S1983).x;
    uchar * _S1989 = packed_8 + _S1979;
    float3  _S1990 = _S1976 + make_float3 (z_32) * make_float3 (_S1984 + (mm0_44.y - _S1984) * (float(*_S1985) * 0.00392156885936856f), _S1986 + (mm1_44.y - _S1986) * (float(*_S1987) * 0.00392156885936856f), _S1988 + ((*_S1983).y - _S1988) * (float(*_S1989) * 0.00392156885936856f));
    longlong _S1991 = base_8 + longlong(int(6) >> pair_5) * pitch_5 + longlong(int(6) & pair_5);
    longlong _S1992 = base_8 + longlong(int(7) >> pair_5) * pitch_5 + longlong(int(7) & pair_5);
    longlong _S1993 = base_8 + longlong(int(8) >> pair_5) * pitch_5 + longlong(int(8) & pair_5);
    longlong _S1994 = _S1991 / bounds_stride_8;
    float2  mm0_45 = *(bounds_8 + int(_S1994));
    longlong _S1995 = _S1992 / bounds_stride_8;
    float2  mm1_45 = *(bounds_8 + int(_S1995));
    longlong _S1996 = _S1993 / bounds_stride_8;
    float2  * _S1997 = bounds_8 + int(_S1996);
    float _S1998 = mm0_45.x;
    uchar * _S1999 = packed_8 + _S1991;
    float _S2000 = mm1_45.x;
    uchar * _S2001 = packed_8 + _S1992;
    float _S2002 = (*_S1997).x;
    uchar * _S2003 = packed_8 + _S1993;
    float3  colors_23 = colors_22 + make_float3 (0.48860251903533936f) * (_S1990 - make_float3 (x_35) * make_float3 (_S1998 + (mm0_45.y - _S1998) * (float(*_S1999) * 0.00392156885936856f), _S2000 + (mm1_45.y - _S2000) * (float(*_S2001) * 0.00392156885936856f), _S2002 + ((*_S1997).y - _S2002) * (float(*_S2003) * 0.00392156885936856f)));
    float fTmp0B_24 = -1.09254848957061768f * z_32;
    float _S2004 = 2.0f * x_35;
    float pSH6_20 = 0.94617468118667603f * (z_32 * z_32) - 0.31539157032966614f;
    float pSH7_17 = fTmp0B_24 * x_35;
    float pSH5_17 = fTmp0B_24 * y_32;
    float pSH8_17 = 0.54627424478530884f * (x_35 * x_35 - y_32 * y_32);
    float pSH4_17 = 0.54627424478530884f * (_S2004 * y_32);
    longlong _S2005 = base_8 + longlong(int(9) >> pair_5) * pitch_5 + longlong(int(9) & pair_5);
    longlong _S2006 = base_8 + longlong(int(10) >> pair_5) * pitch_5 + longlong(int(10) & pair_5);
    longlong _S2007 = base_8 + longlong(int(11) >> pair_5) * pitch_5 + longlong(int(11) & pair_5);
    longlong _S2008 = _S2005 / bounds_stride_8;
    float2  mm0_46 = *(bounds_8 + int(_S2008));
    longlong _S2009 = _S2006 / bounds_stride_8;
    float2  mm1_46 = *(bounds_8 + int(_S2009));
    longlong _S2010 = _S2007 / bounds_stride_8;
    float2  * _S2011 = bounds_8 + int(_S2010);
    float _S2012 = mm0_46.x;
    uchar * _S2013 = packed_8 + _S2005;
    float _S2014 = mm1_46.x;
    uchar * _S2015 = packed_8 + _S2006;
    float _S2016 = (*_S2011).x;
    uchar * _S2017 = packed_8 + _S2007;
    float3  _S2018 = make_float3 (pSH4_17) * make_float3 (_S2012 + (mm0_46.y - _S2012) * (float(*_S2013) * 0.00392156885936856f), _S2014 + (mm1_46.y - _S2014) * (float(*_S2015) * 0.00392156885936856f), _S2016 + ((*_S2011).y - _S2016) * (float(*_S2017) * 0.00392156885936856f));
    longlong _S2019 = base_8 + longlong(int(12) >> pair_5) * pitch_5 + longlong(int(12) & pair_5);
    longlong _S2020 = base_8 + longlong(int(13) >> pair_5) * pitch_5 + longlong(int(13) & pair_5);
    longlong _S2021 = base_8 + longlong(int(14) >> pair_5) * pitch_5 + longlong(int(14) & pair_5);
    longlong _S2022 = _S2019 / bounds_stride_8;
    float2  mm0_47 = *(bounds_8 + int(_S2022));
    longlong _S2023 = _S2020 / bounds_stride_8;
    float2  mm1_47 = *(bounds_8 + int(_S2023));
    longlong _S2024 = _S2021 / bounds_stride_8;
    float2  * _S2025 = bounds_8 + int(_S2024);
    float _S2026 = mm0_47.x;
    uchar * _S2027 = packed_8 + _S2019;
    float _S2028 = mm1_47.x;
    uchar * _S2029 = packed_8 + _S2020;
    float _S2030 = (*_S2025).x;
    uchar * _S2031 = packed_8 + _S2021;
    float3  _S2032 = _S2018 + make_float3 (pSH5_17) * make_float3 (_S2026 + (mm0_47.y - _S2026) * (float(*_S2027) * 0.00392156885936856f), _S2028 + (mm1_47.y - _S2028) * (float(*_S2029) * 0.00392156885936856f), _S2030 + ((*_S2025).y - _S2030) * (float(*_S2031) * 0.00392156885936856f));
    longlong _S2033 = base_8 + longlong(int(15) >> pair_5) * pitch_5 + longlong(int(15) & pair_5);
    longlong _S2034 = base_8 + longlong(int(16) >> pair_5) * pitch_5 + longlong(int(16) & pair_5);
    longlong _S2035 = base_8 + longlong(int(17) >> pair_5) * pitch_5 + longlong(int(17) & pair_5);
    longlong _S2036 = _S2033 / bounds_stride_8;
    float2  mm0_48 = *(bounds_8 + int(_S2036));
    longlong _S2037 = _S2034 / bounds_stride_8;
    float2  mm1_48 = *(bounds_8 + int(_S2037));
    longlong _S2038 = _S2035 / bounds_stride_8;
    float2  * _S2039 = bounds_8 + int(_S2038);
    float _S2040 = mm0_48.x;
    uchar * _S2041 = packed_8 + _S2033;
    float _S2042 = mm1_48.x;
    uchar * _S2043 = packed_8 + _S2034;
    float _S2044 = (*_S2039).x;
    uchar * _S2045 = packed_8 + _S2035;
    float3  _S2046 = _S2032 + make_float3 (pSH6_20) * make_float3 (_S2040 + (mm0_48.y - _S2040) * (float(*_S2041) * 0.00392156885936856f), _S2042 + (mm1_48.y - _S2042) * (float(*_S2043) * 0.00392156885936856f), _S2044 + ((*_S2039).y - _S2044) * (float(*_S2045) * 0.00392156885936856f));
    longlong _S2047 = base_8 + longlong(int(18) >> pair_5) * pitch_5 + longlong(int(18) & pair_5);
    longlong _S2048 = base_8 + longlong(int(19) >> pair_5) * pitch_5 + longlong(int(19) & pair_5);
    longlong _S2049 = base_8 + longlong(int(20) >> pair_5) * pitch_5 + longlong(int(20) & pair_5);
    longlong _S2050 = _S2047 / bounds_stride_8;
    float2  mm0_49 = *(bounds_8 + int(_S2050));
    longlong _S2051 = _S2048 / bounds_stride_8;
    float2  mm1_49 = *(bounds_8 + int(_S2051));
    longlong _S2052 = _S2049 / bounds_stride_8;
    float2  * _S2053 = bounds_8 + int(_S2052);
    float _S2054 = mm0_49.x;
    uchar * _S2055 = packed_8 + _S2047;
    float _S2056 = mm1_49.x;
    uchar * _S2057 = packed_8 + _S2048;
    float _S2058 = (*_S2053).x;
    uchar * _S2059 = packed_8 + _S2049;
    float3  _S2060 = _S2046 + make_float3 (pSH7_17) * make_float3 (_S2054 + (mm0_49.y - _S2054) * (float(*_S2055) * 0.00392156885936856f), _S2056 + (mm1_49.y - _S2056) * (float(*_S2057) * 0.00392156885936856f), _S2058 + ((*_S2053).y - _S2058) * (float(*_S2059) * 0.00392156885936856f));
    longlong _S2061 = base_8 + longlong(int(21) >> pair_5) * pitch_5 + longlong(int(21) & pair_5);
    longlong _S2062 = base_8 + longlong(int(22) >> pair_5) * pitch_5 + longlong(int(22) & pair_5);
    longlong _S2063 = base_8 + longlong(int(23) >> pair_5) * pitch_5 + longlong(int(23) & pair_5);
    longlong _S2064 = _S2061 / bounds_stride_8;
    float2  mm0_50 = *(bounds_8 + int(_S2064));
    longlong _S2065 = _S2062 / bounds_stride_8;
    float2  mm1_50 = *(bounds_8 + int(_S2065));
    longlong _S2066 = _S2063 / bounds_stride_8;
    float2  * _S2067 = bounds_8 + int(_S2066);
    float _S2068 = mm0_50.x;
    uchar * _S2069 = packed_8 + _S2061;
    float _S2070 = mm1_50.x;
    uchar * _S2071 = packed_8 + _S2062;
    float _S2072 = (*_S2067).x;
    uchar * _S2073 = packed_8 + _S2063;
    float3  colors_24 = colors_23 + (_S2060 + make_float3 (pSH8_17) * make_float3 (_S2068 + (mm0_50.y - _S2068) * (float(*_S2069) * 0.00392156885936856f), _S2070 + (mm1_50.y - _S2070) * (float(*_S2071) * 0.00392156885936856f), _S2072 + ((*_S2067).y - _S2072) * (float(*_S2073) * 0.00392156885936856f)));
    float3  _S2074 = v_colors_26 * make_float3 (float((colors_24.x) >= -0.5f), float((colors_24.y) >= -0.5f), float((colors_24.z) >= -0.5f));
    *v_coeff_dc_25 = *v_coeff_dc_25 + make_float3 (0.282094806432724f) * _S2074;
    float3  v_viewdir_60 = {};
    float3  temp_203 = make_float3 (-0.48860251903533936f * y_32) * _S2074;
    float _S2075 = dot_0(temp_203, temp_203);
    bool _S2076;
    if((F32_isfinite((_S2075))))
    {
        _S2076 = _S2075 != 0.0f;
    }
    else
    {
        _S2076 = false;
    }
    if(_S2076)
    {
        float3  * _S2077 = v_coeffs_25 + int(0);
        float _S2078 = atomicAdd(&(_S2077->x), temp_203.x);
        float _S2079 = atomicAdd(&(_S2077->y), temp_203.y);
        float _S2080 = atomicAdd(&(_S2077->z), temp_203.z);
    }
    float3  temp_204 = make_float3 (0.48860251903533936f * z_32) * _S2074;
    float _S2081 = dot_0(temp_204, temp_204);
    if((F32_isfinite((_S2081))))
    {
        _S2076 = _S2081 != 0.0f;
    }
    else
    {
        _S2076 = false;
    }
    if(_S2076)
    {
        float3  * _S2082 = v_coeffs_25 + int(1);
        float _S2083 = atomicAdd(&(_S2082->x), temp_204.x);
        float _S2084 = atomicAdd(&(_S2082->y), temp_204.y);
        float _S2085 = atomicAdd(&(_S2082->z), temp_204.z);
    }
    float3  temp_205 = make_float3 (-0.48860251903533936f * x_35) * _S2074;
    float _S2086 = dot_0(temp_205, temp_205);
    if((F32_isfinite((_S2086))))
    {
        _S2076 = _S2086 != 0.0f;
    }
    else
    {
        _S2076 = false;
    }
    if(_S2076)
    {
        float3  * _S2087 = v_coeffs_25 + int(2);
        float _S2088 = atomicAdd(&(_S2087->x), temp_205.x);
        float _S2089 = atomicAdd(&(_S2087->y), temp_205.y);
        float _S2090 = atomicAdd(&(_S2087->z), temp_205.z);
    }
    longlong _S2091 = _S1991 / bounds_stride_8;
    float2  mm0_51 = *(bounds_8 + int(_S2091));
    longlong _S2092 = _S1992 / bounds_stride_8;
    float2  mm1_51 = *(bounds_8 + int(_S2092));
    longlong _S2093 = _S1993 / bounds_stride_8;
    float2  * _S2094 = bounds_8 + int(_S2093);
    float _S2095 = mm0_51.x;
    float _S2096 = mm1_51.x;
    float _S2097 = (*_S2094).x;
    float _S2098 = -0.48860251903533936f * dot_0(make_float3 (_S2095 + (mm0_51.y - _S2095) * (float(*_S1999) * 0.00392156885936856f), _S2096 + (mm1_51.y - _S2096) * (float(*_S2001) * 0.00392156885936856f), _S2097 + ((*_S2094).y - _S2097) * (float(*_S2003) * 0.00392156885936856f)), _S2074);
    longlong _S2099 = _S1963 / bounds_stride_8;
    float2  mm0_52 = *(bounds_8 + int(_S2099));
    longlong _S2100 = _S1964 / bounds_stride_8;
    float2  mm1_52 = *(bounds_8 + int(_S2100));
    longlong _S2101 = _S1965 / bounds_stride_8;
    float2  * _S2102 = bounds_8 + int(_S2101);
    float _S2103 = mm0_52.x;
    float _S2104 = mm1_52.x;
    float _S2105 = (*_S2102).x;
    float _S2106 = -0.48860251903533936f * dot_0(make_float3 (_S2103 + (mm0_52.y - _S2103) * (float(*_S1971) * 0.00392156885936856f), _S2104 + (mm1_52.y - _S2104) * (float(*_S1973) * 0.00392156885936856f), _S2105 + ((*_S2102).y - _S2105) * (float(*_S1975) * 0.00392156885936856f)), _S2074);
    longlong _S2107 = _S1977 / bounds_stride_8;
    float2  mm0_53 = *(bounds_8 + int(_S2107));
    longlong _S2108 = _S1978 / bounds_stride_8;
    float2  mm1_53 = *(bounds_8 + int(_S2108));
    longlong _S2109 = _S1979 / bounds_stride_8;
    float2  * _S2110 = bounds_8 + int(_S2109);
    float _S2111 = mm0_53.x;
    float _S2112 = mm1_53.x;
    float _S2113 = (*_S2110).x;
    float _S2114 = 0.48860251903533936f * dot_0(make_float3 (_S2111 + (mm0_53.y - _S2111) * (float(*_S1985) * 0.00392156885936856f), _S2112 + (mm1_53.y - _S2112) * (float(*_S1987) * 0.00392156885936856f), _S2113 + ((*_S2110).y - _S2113) * (float(*_S1989) * 0.00392156885936856f)), _S2074);
    float3  temp_206 = make_float3 (pSH4_17) * _S2074;
    float _S2115 = dot_0(temp_206, temp_206);
    if((F32_isfinite((_S2115))))
    {
        _S2076 = _S2115 != 0.0f;
    }
    else
    {
        _S2076 = false;
    }
    if(_S2076)
    {
        float3  * _S2116 = v_coeffs_25 + int(3);
        float _S2117 = atomicAdd(&(_S2116->x), temp_206.x);
        float _S2118 = atomicAdd(&(_S2116->y), temp_206.y);
        float _S2119 = atomicAdd(&(_S2116->z), temp_206.z);
    }
    float3  temp_207 = make_float3 (pSH5_17) * _S2074;
    float _S2120 = dot_0(temp_207, temp_207);
    if((F32_isfinite((_S2120))))
    {
        _S2076 = _S2120 != 0.0f;
    }
    else
    {
        _S2076 = false;
    }
    if(_S2076)
    {
        float3  * _S2121 = v_coeffs_25 + int(4);
        float _S2122 = atomicAdd(&(_S2121->x), temp_207.x);
        float _S2123 = atomicAdd(&(_S2121->y), temp_207.y);
        float _S2124 = atomicAdd(&(_S2121->z), temp_207.z);
    }
    float3  temp_208 = make_float3 (pSH6_20) * _S2074;
    float _S2125 = dot_0(temp_208, temp_208);
    if((F32_isfinite((_S2125))))
    {
        _S2076 = _S2125 != 0.0f;
    }
    else
    {
        _S2076 = false;
    }
    if(_S2076)
    {
        float3  * _S2126 = v_coeffs_25 + int(5);
        float _S2127 = atomicAdd(&(_S2126->x), temp_208.x);
        float _S2128 = atomicAdd(&(_S2126->y), temp_208.y);
        float _S2129 = atomicAdd(&(_S2126->z), temp_208.z);
    }
    float3  temp_209 = make_float3 (pSH7_17) * _S2074;
    float _S2130 = dot_0(temp_209, temp_209);
    if((F32_isfinite((_S2130))))
    {
        _S2076 = _S2130 != 0.0f;
    }
    else
    {
        _S2076 = false;
    }
    if(_S2076)
    {
        float3  * _S2131 = v_coeffs_25 + int(6);
        float _S2132 = atomicAdd(&(_S2131->x), temp_209.x);
        float _S2133 = atomicAdd(&(_S2131->y), temp_209.y);
        float _S2134 = atomicAdd(&(_S2131->z), temp_209.z);
    }
    float3  temp_210 = make_float3 (pSH8_17) * _S2074;
    float _S2135 = dot_0(temp_210, temp_210);
    if((F32_isfinite((_S2135))))
    {
        _S2076 = _S2135 != 0.0f;
    }
    else
    {
        _S2076 = false;
    }
    if(_S2076)
    {
        float3  * _S2136 = v_coeffs_25 + int(7);
        float _S2137 = atomicAdd(&(_S2136->x), temp_210.x);
        float _S2138 = atomicAdd(&(_S2136->y), temp_210.y);
        float _S2139 = atomicAdd(&(_S2136->z), temp_210.z);
    }
    float pSH6_z_9 = 1.89234936237335205f * z_32;
    float pSH7_z_7 = -1.09254848957061768f * x_35;
    float pSH5_z_7 = -1.09254848957061768f * y_32;
    float pSH8_x_13 = 0.54627424478530884f * _S2004;
    float pSH8_y_7 = 0.54627424478530884f * (-2.0f * y_32);
    float pSH4_x_7 = 0.54627424478530884f * (2.0f * y_32);
    longlong _S2140 = _S2005 / bounds_stride_8;
    float2  mm0_54 = *(bounds_8 + int(_S2140));
    longlong _S2141 = _S2006 / bounds_stride_8;
    float2  mm1_54 = *(bounds_8 + int(_S2141));
    longlong _S2142 = _S2007 / bounds_stride_8;
    float2  * _S2143 = bounds_8 + int(_S2142);
    float _S2144 = mm0_54.x;
    float _S2145 = mm1_54.x;
    float _S2146 = (*_S2143).x;
    float3  _S2147 = make_float3 (pSH4_x_7) * make_float3 (_S2144 + (mm0_54.y - _S2144) * (float(*_S2013) * 0.00392156885936856f), _S2145 + (mm1_54.y - _S2145) * (float(*_S2015) * 0.00392156885936856f), _S2146 + ((*_S2143).y - _S2146) * (float(*_S2017) * 0.00392156885936856f));
    longlong _S2148 = _S2061 / bounds_stride_8;
    float2  mm0_55 = *(bounds_8 + int(_S2148));
    longlong _S2149 = _S2062 / bounds_stride_8;
    float2  mm1_55 = *(bounds_8 + int(_S2149));
    longlong _S2150 = _S2063 / bounds_stride_8;
    float2  * _S2151 = bounds_8 + int(_S2150);
    float _S2152 = mm0_55.x;
    float _S2153 = mm1_55.x;
    float _S2154 = (*_S2151).x;
    float3  _S2155 = _S2147 + make_float3 (pSH8_x_13) * make_float3 (_S2152 + (mm0_55.y - _S2152) * (float(*_S2069) * 0.00392156885936856f), _S2153 + (mm1_55.y - _S2153) * (float(*_S2071) * 0.00392156885936856f), _S2154 + ((*_S2151).y - _S2154) * (float(*_S2073) * 0.00392156885936856f));
    longlong _S2156 = _S2047 / bounds_stride_8;
    float2  mm0_56 = *(bounds_8 + int(_S2156));
    longlong _S2157 = _S2048 / bounds_stride_8;
    float2  mm1_56 = *(bounds_8 + int(_S2157));
    longlong _S2158 = _S2049 / bounds_stride_8;
    float2  * _S2159 = bounds_8 + int(_S2158);
    float _S2160 = mm0_56.x;
    float _S2161 = mm1_56.x;
    float _S2162 = (*_S2159).x;
    float v_x_25 = _S2098 + dot_0(_S2074, _S2155 + make_float3 (fTmp0B_24) * make_float3 (_S2160 + (mm0_56.y - _S2160) * (float(*_S2055) * 0.00392156885936856f), _S2161 + (mm1_56.y - _S2161) * (float(*_S2057) * 0.00392156885936856f), _S2162 + ((*_S2159).y - _S2162) * (float(*_S2059) * 0.00392156885936856f)));
    longlong _S2163 = _S2005 / bounds_stride_8;
    float2  mm0_57 = *(bounds_8 + int(_S2163));
    longlong _S2164 = _S2006 / bounds_stride_8;
    float2  mm1_57 = *(bounds_8 + int(_S2164));
    longlong _S2165 = _S2007 / bounds_stride_8;
    float2  * _S2166 = bounds_8 + int(_S2165);
    float _S2167 = mm0_57.x;
    float _S2168 = mm1_57.x;
    float _S2169 = (*_S2166).x;
    float3  _S2170 = make_float3 (pSH8_x_13) * make_float3 (_S2167 + (mm0_57.y - _S2167) * (float(*_S2013) * 0.00392156885936856f), _S2168 + (mm1_57.y - _S2168) * (float(*_S2015) * 0.00392156885936856f), _S2169 + ((*_S2166).y - _S2169) * (float(*_S2017) * 0.00392156885936856f));
    longlong _S2171 = _S2061 / bounds_stride_8;
    float2  mm0_58 = *(bounds_8 + int(_S2171));
    longlong _S2172 = _S2062 / bounds_stride_8;
    float2  mm1_58 = *(bounds_8 + int(_S2172));
    longlong _S2173 = _S2063 / bounds_stride_8;
    float2  * _S2174 = bounds_8 + int(_S2173);
    float _S2175 = mm0_58.x;
    float _S2176 = mm1_58.x;
    float _S2177 = (*_S2174).x;
    float3  _S2178 = _S2170 + make_float3 (pSH8_y_7) * make_float3 (_S2175 + (mm0_58.y - _S2175) * (float(*_S2069) * 0.00392156885936856f), _S2176 + (mm1_58.y - _S2176) * (float(*_S2071) * 0.00392156885936856f), _S2177 + ((*_S2174).y - _S2177) * (float(*_S2073) * 0.00392156885936856f));
    longlong _S2179 = _S2019 / bounds_stride_8;
    float2  mm0_59 = *(bounds_8 + int(_S2179));
    longlong _S2180 = _S2020 / bounds_stride_8;
    float2  mm1_59 = *(bounds_8 + int(_S2180));
    longlong _S2181 = _S2021 / bounds_stride_8;
    float2  * _S2182 = bounds_8 + int(_S2181);
    float _S2183 = mm0_59.x;
    float _S2184 = mm1_59.x;
    float _S2185 = (*_S2182).x;
    float v_y_25 = _S2106 + dot_0(_S2074, _S2178 + make_float3 (fTmp0B_24) * make_float3 (_S2183 + (mm0_59.y - _S2183) * (float(*_S2027) * 0.00392156885936856f), _S2184 + (mm1_59.y - _S2184) * (float(*_S2029) * 0.00392156885936856f), _S2185 + ((*_S2182).y - _S2185) * (float(*_S2031) * 0.00392156885936856f)));
    longlong _S2186 = _S2033 / bounds_stride_8;
    float2  mm0_60 = *(bounds_8 + int(_S2186));
    longlong _S2187 = _S2034 / bounds_stride_8;
    float2  mm1_60 = *(bounds_8 + int(_S2187));
    longlong _S2188 = _S2035 / bounds_stride_8;
    float2  * _S2189 = bounds_8 + int(_S2188);
    float _S2190 = mm0_60.x;
    float _S2191 = mm1_60.x;
    float _S2192 = (*_S2189).x;
    float3  _S2193 = make_float3 (pSH6_z_9) * make_float3 (_S2190 + (mm0_60.y - _S2190) * (float(*_S2041) * 0.00392156885936856f), _S2191 + (mm1_60.y - _S2191) * (float(*_S2043) * 0.00392156885936856f), _S2192 + ((*_S2189).y - _S2192) * (float(*_S2045) * 0.00392156885936856f));
    longlong _S2194 = _S2047 / bounds_stride_8;
    float2  mm0_61 = *(bounds_8 + int(_S2194));
    longlong _S2195 = _S2048 / bounds_stride_8;
    float2  mm1_61 = *(bounds_8 + int(_S2195));
    longlong _S2196 = _S2049 / bounds_stride_8;
    float2  * _S2197 = bounds_8 + int(_S2196);
    float _S2198 = mm0_61.x;
    float _S2199 = mm1_61.x;
    float _S2200 = (*_S2197).x;
    float3  _S2201 = _S2193 + make_float3 (pSH7_z_7) * make_float3 (_S2198 + (mm0_61.y - _S2198) * (float(*_S2055) * 0.00392156885936856f), _S2199 + (mm1_61.y - _S2199) * (float(*_S2057) * 0.00392156885936856f), _S2200 + ((*_S2197).y - _S2200) * (float(*_S2059) * 0.00392156885936856f));
    longlong _S2202 = _S2019 / bounds_stride_8;
    float2  mm0_62 = *(bounds_8 + int(_S2202));
    longlong _S2203 = _S2020 / bounds_stride_8;
    float2  mm1_62 = *(bounds_8 + int(_S2203));
    longlong _S2204 = _S2021 / bounds_stride_8;
    float2  * _S2205 = bounds_8 + int(_S2204);
    float _S2206 = mm0_62.x;
    float _S2207 = mm1_62.x;
    float _S2208 = (*_S2205).x;
    float3  dir_n_19 = make_float3 (x_35, y_32, z_32);
    float3  v_dir_n_35 = make_float3 (v_x_25, v_y_25, _S2114 + dot_0(_S2074, _S2201 + make_float3 (pSH5_z_7) * make_float3 (_S2206 + (mm0_62.y - _S2206) * (float(*_S2027) * 0.00392156885936856f), _S2207 + (mm1_62.y - _S2207) * (float(*_S2029) * 0.00392156885936856f), _S2208 + ((*_S2205).y - _S2208) * (float(*_S2031) * 0.00392156885936856f))));
    float3  v_viewdir_61 = v_viewdir_60 + (v_dir_n_35 - make_float3 (dot_0(v_dir_n_35, dir_n_19)) * dir_n_19) * make_float3 (inv_norm_33);
    Matrix<float, 3, 3>  _S2209 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S2210;
    (&_S2210)->primal_0 = _S1957;
    (&_S2210)->differential_0 = _S2209;
    float3  _S2211 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S2212;
    (&_S2212)->primal_0 = t_38;
    (&_S2212)->differential_0 = _S2211;
    s_bwd_prop_mul_0(&_S2210, &_S2212, v_viewdir_61);
    Matrix<float, 3, 3>  _S2213 = transpose_0(_S2210.differential_0);
    *v_mean_25 = *v_mean_25 + v_viewdir_61;
    *v_R_25 = *v_R_25 + _S2213;
    *v_t_25 = *v_t_25 + _S2212.differential_0;
    return;
}

inline __device__ float3  sh3_to_color_q8(float3  mean_39, Matrix<float, 3, 3>  R_39, float3  t_39, float3  coeff_dc_44, uchar * packed_9, float2  * bounds_9, longlong base_9, longlong bounds_stride_9, longlong pair_pitch_9)
{
    float3  _S2214 = mean_39 + mul_0(transpose_0(R_39), t_39);
    float3  colors_25 = make_float3 (0.282094806432724f) * coeff_dc_44;
    float _S2215 = _S2214.x;
    float _S2216 = _S2214.y;
    float _S2217 = _S2214.z;
    float inv_norm_34 = (F32_rsqrt((_S2215 * _S2215 + _S2216 * _S2216 + _S2217 * _S2217)));
    float x_36 = _S2215 * inv_norm_34;
    float y_33 = _S2216 * inv_norm_34;
    float z_33 = _S2217 * inv_norm_34;
    float _S2218 = - y_33;
    int pair_6 = int((I64_min((pair_pitch_9), (1LL))));
    longlong pitch_6 = pair_pitch_9 + longlong(int(1) - pair_6);
    longlong _S2219 = base_9 + longlong(int(0) >> pair_6) * pitch_6 + longlong(int(0) & pair_6);
    longlong _S2220 = base_9 + longlong(int(1) >> pair_6) * pitch_6 + longlong(int(1) & pair_6);
    longlong _S2221 = base_9 + longlong(int(2) >> pair_6) * pitch_6 + longlong(int(2) & pair_6);
    longlong _S2222 = _S2219 / bounds_stride_9;
    float2  mm0_63 = *(bounds_9 + int(_S2222));
    longlong _S2223 = _S2220 / bounds_stride_9;
    float2  mm1_63 = *(bounds_9 + int(_S2223));
    longlong _S2224 = _S2221 / bounds_stride_9;
    float2  * _S2225 = bounds_9 + int(_S2224);
    float _S2226 = mm0_63.x;
    float _S2227 = mm1_63.x;
    float _S2228 = (*_S2225).x;
    float3  _S2229 = make_float3 (_S2218) * make_float3 (_S2226 + (mm0_63.y - _S2226) * (float(*(packed_9 + _S2219)) * 0.00392156885936856f), _S2227 + (mm1_63.y - _S2227) * (float(*(packed_9 + _S2220)) * 0.00392156885936856f), _S2228 + ((*_S2225).y - _S2228) * (float(*(packed_9 + _S2221)) * 0.00392156885936856f));
    longlong _S2230 = base_9 + longlong(int(3) >> pair_6) * pitch_6 + longlong(int(3) & pair_6);
    longlong _S2231 = base_9 + longlong(int(4) >> pair_6) * pitch_6 + longlong(int(4) & pair_6);
    longlong _S2232 = base_9 + longlong(int(5) >> pair_6) * pitch_6 + longlong(int(5) & pair_6);
    longlong _S2233 = _S2230 / bounds_stride_9;
    float2  mm0_64 = *(bounds_9 + int(_S2233));
    longlong _S2234 = _S2231 / bounds_stride_9;
    float2  mm1_64 = *(bounds_9 + int(_S2234));
    longlong _S2235 = _S2232 / bounds_stride_9;
    float2  * _S2236 = bounds_9 + int(_S2235);
    float _S2237 = mm0_64.x;
    float _S2238 = mm1_64.x;
    float _S2239 = (*_S2236).x;
    float3  _S2240 = _S2229 + make_float3 (z_33) * make_float3 (_S2237 + (mm0_64.y - _S2237) * (float(*(packed_9 + _S2230)) * 0.00392156885936856f), _S2238 + (mm1_64.y - _S2238) * (float(*(packed_9 + _S2231)) * 0.00392156885936856f), _S2239 + ((*_S2236).y - _S2239) * (float(*(packed_9 + _S2232)) * 0.00392156885936856f));
    longlong _S2241 = base_9 + longlong(int(6) >> pair_6) * pitch_6 + longlong(int(6) & pair_6);
    longlong _S2242 = base_9 + longlong(int(7) >> pair_6) * pitch_6 + longlong(int(7) & pair_6);
    longlong _S2243 = base_9 + longlong(int(8) >> pair_6) * pitch_6 + longlong(int(8) & pair_6);
    longlong _S2244 = _S2241 / bounds_stride_9;
    float2  mm0_65 = *(bounds_9 + int(_S2244));
    longlong _S2245 = _S2242 / bounds_stride_9;
    float2  mm1_65 = *(bounds_9 + int(_S2245));
    longlong _S2246 = _S2243 / bounds_stride_9;
    float2  * _S2247 = bounds_9 + int(_S2246);
    float _S2248 = mm0_65.x;
    float _S2249 = mm1_65.x;
    float _S2250 = (*_S2247).x;
    float3  colors_26 = colors_25 + make_float3 (0.48860251903533936f) * (_S2240 - make_float3 (x_36) * make_float3 (_S2248 + (mm0_65.y - _S2248) * (float(*(packed_9 + _S2241)) * 0.00392156885936856f), _S2249 + (mm1_65.y - _S2249) * (float(*(packed_9 + _S2242)) * 0.00392156885936856f), _S2250 + ((*_S2247).y - _S2250) * (float(*(packed_9 + _S2243)) * 0.00392156885936856f)));
    float z2_15 = z_33 * z_33;
    float fTmp0B_25 = -1.09254848957061768f * z_33;
    float fC1_15 = x_36 * x_36 - y_33 * y_33;
    float fS1_15 = 2.0f * x_36 * y_33;
    float pSH6_21 = 0.94617468118667603f * z2_15 - 0.31539157032966614f;
    float pSH7_18 = fTmp0B_25 * x_36;
    float pSH5_18 = fTmp0B_25 * y_33;
    float pSH8_18 = 0.54627424478530884f * fC1_15;
    float pSH4_18 = 0.54627424478530884f * fS1_15;
    longlong _S2251 = base_9 + longlong(int(9) >> pair_6) * pitch_6 + longlong(int(9) & pair_6);
    longlong _S2252 = base_9 + longlong(int(10) >> pair_6) * pitch_6 + longlong(int(10) & pair_6);
    longlong _S2253 = base_9 + longlong(int(11) >> pair_6) * pitch_6 + longlong(int(11) & pair_6);
    longlong _S2254 = _S2251 / bounds_stride_9;
    float2  mm0_66 = *(bounds_9 + int(_S2254));
    longlong _S2255 = _S2252 / bounds_stride_9;
    float2  mm1_66 = *(bounds_9 + int(_S2255));
    longlong _S2256 = _S2253 / bounds_stride_9;
    float2  * _S2257 = bounds_9 + int(_S2256);
    float _S2258 = mm0_66.x;
    float _S2259 = mm1_66.x;
    float _S2260 = (*_S2257).x;
    float3  _S2261 = make_float3 (pSH4_18) * make_float3 (_S2258 + (mm0_66.y - _S2258) * (float(*(packed_9 + _S2251)) * 0.00392156885936856f), _S2259 + (mm1_66.y - _S2259) * (float(*(packed_9 + _S2252)) * 0.00392156885936856f), _S2260 + ((*_S2257).y - _S2260) * (float(*(packed_9 + _S2253)) * 0.00392156885936856f));
    longlong _S2262 = base_9 + longlong(int(12) >> pair_6) * pitch_6 + longlong(int(12) & pair_6);
    longlong _S2263 = base_9 + longlong(int(13) >> pair_6) * pitch_6 + longlong(int(13) & pair_6);
    longlong _S2264 = base_9 + longlong(int(14) >> pair_6) * pitch_6 + longlong(int(14) & pair_6);
    longlong _S2265 = _S2262 / bounds_stride_9;
    float2  mm0_67 = *(bounds_9 + int(_S2265));
    longlong _S2266 = _S2263 / bounds_stride_9;
    float2  mm1_67 = *(bounds_9 + int(_S2266));
    longlong _S2267 = _S2264 / bounds_stride_9;
    float2  * _S2268 = bounds_9 + int(_S2267);
    float _S2269 = mm0_67.x;
    float _S2270 = mm1_67.x;
    float _S2271 = (*_S2268).x;
    float3  _S2272 = _S2261 + make_float3 (pSH5_18) * make_float3 (_S2269 + (mm0_67.y - _S2269) * (float(*(packed_9 + _S2262)) * 0.00392156885936856f), _S2270 + (mm1_67.y - _S2270) * (float(*(packed_9 + _S2263)) * 0.00392156885936856f), _S2271 + ((*_S2268).y - _S2271) * (float(*(packed_9 + _S2264)) * 0.00392156885936856f));
    longlong _S2273 = base_9 + longlong(int(15) >> pair_6) * pitch_6 + longlong(int(15) & pair_6);
    longlong _S2274 = base_9 + longlong(int(16) >> pair_6) * pitch_6 + longlong(int(16) & pair_6);
    longlong _S2275 = base_9 + longlong(int(17) >> pair_6) * pitch_6 + longlong(int(17) & pair_6);
    longlong _S2276 = _S2273 / bounds_stride_9;
    float2  mm0_68 = *(bounds_9 + int(_S2276));
    longlong _S2277 = _S2274 / bounds_stride_9;
    float2  mm1_68 = *(bounds_9 + int(_S2277));
    longlong _S2278 = _S2275 / bounds_stride_9;
    float2  * _S2279 = bounds_9 + int(_S2278);
    float _S2280 = mm0_68.x;
    float _S2281 = mm1_68.x;
    float _S2282 = (*_S2279).x;
    float3  _S2283 = _S2272 + make_float3 (pSH6_21) * make_float3 (_S2280 + (mm0_68.y - _S2280) * (float(*(packed_9 + _S2273)) * 0.00392156885936856f), _S2281 + (mm1_68.y - _S2281) * (float(*(packed_9 + _S2274)) * 0.00392156885936856f), _S2282 + ((*_S2279).y - _S2282) * (float(*(packed_9 + _S2275)) * 0.00392156885936856f));
    longlong _S2284 = base_9 + longlong(int(18) >> pair_6) * pitch_6 + longlong(int(18) & pair_6);
    longlong _S2285 = base_9 + longlong(int(19) >> pair_6) * pitch_6 + longlong(int(19) & pair_6);
    longlong _S2286 = base_9 + longlong(int(20) >> pair_6) * pitch_6 + longlong(int(20) & pair_6);
    longlong _S2287 = _S2284 / bounds_stride_9;
    float2  mm0_69 = *(bounds_9 + int(_S2287));
    longlong _S2288 = _S2285 / bounds_stride_9;
    float2  mm1_69 = *(bounds_9 + int(_S2288));
    longlong _S2289 = _S2286 / bounds_stride_9;
    float2  * _S2290 = bounds_9 + int(_S2289);
    float _S2291 = mm0_69.x;
    float _S2292 = mm1_69.x;
    float _S2293 = (*_S2290).x;
    float3  _S2294 = _S2283 + make_float3 (pSH7_18) * make_float3 (_S2291 + (mm0_69.y - _S2291) * (float(*(packed_9 + _S2284)) * 0.00392156885936856f), _S2292 + (mm1_69.y - _S2292) * (float(*(packed_9 + _S2285)) * 0.00392156885936856f), _S2293 + ((*_S2290).y - _S2293) * (float(*(packed_9 + _S2286)) * 0.00392156885936856f));
    longlong _S2295 = base_9 + longlong(int(21) >> pair_6) * pitch_6 + longlong(int(21) & pair_6);
    longlong _S2296 = base_9 + longlong(int(22) >> pair_6) * pitch_6 + longlong(int(22) & pair_6);
    longlong _S2297 = base_9 + longlong(int(23) >> pair_6) * pitch_6 + longlong(int(23) & pair_6);
    longlong _S2298 = _S2295 / bounds_stride_9;
    float2  mm0_70 = *(bounds_9 + int(_S2298));
    longlong _S2299 = _S2296 / bounds_stride_9;
    float2  mm1_70 = *(bounds_9 + int(_S2299));
    longlong _S2300 = _S2297 / bounds_stride_9;
    float2  * _S2301 = bounds_9 + int(_S2300);
    float _S2302 = mm0_70.x;
    float _S2303 = mm1_70.x;
    float _S2304 = (*_S2301).x;
    float3  colors_27 = colors_26 + (_S2294 + make_float3 (pSH8_18) * make_float3 (_S2302 + (mm0_70.y - _S2302) * (float(*(packed_9 + _S2295)) * 0.00392156885936856f), _S2303 + (mm1_70.y - _S2303) * (float(*(packed_9 + _S2296)) * 0.00392156885936856f), _S2304 + ((*_S2301).y - _S2304) * (float(*(packed_9 + _S2297)) * 0.00392156885936856f)));
    float fTmp0C_15 = -2.28522896766662598f * z2_15 + 0.4570457935333252f;
    float fTmp1B_15 = 1.44530570507049561f * z_33;
    float pSH12_13 = z_33 * (1.86588168144226074f * z2_15 - 1.11952900886535645f);
    float pSH13_10 = fTmp0C_15 * x_36;
    float pSH11_10 = fTmp0C_15 * y_33;
    float pSH14_10 = fTmp1B_15 * fC1_15;
    float pSH10_10 = fTmp1B_15 * fS1_15;
    float pSH15_10 = -0.59004360437393188f * (x_36 * fC1_15 - y_33 * fS1_15);
    float pSH9_10 = -0.59004360437393188f * (x_36 * fS1_15 + y_33 * fC1_15);
    longlong _S2305 = base_9 + longlong(int(24) >> pair_6) * pitch_6 + longlong(int(24) & pair_6);
    longlong _S2306 = base_9 + longlong(int(25) >> pair_6) * pitch_6 + longlong(int(25) & pair_6);
    longlong _S2307 = base_9 + longlong(int(26) >> pair_6) * pitch_6 + longlong(int(26) & pair_6);
    longlong _S2308 = _S2305 / bounds_stride_9;
    float2  mm0_71 = *(bounds_9 + int(_S2308));
    longlong _S2309 = _S2306 / bounds_stride_9;
    float2  mm1_71 = *(bounds_9 + int(_S2309));
    longlong _S2310 = _S2307 / bounds_stride_9;
    float2  * _S2311 = bounds_9 + int(_S2310);
    float _S2312 = mm0_71.x;
    float _S2313 = mm1_71.x;
    float _S2314 = (*_S2311).x;
    float3  _S2315 = make_float3 (pSH9_10) * make_float3 (_S2312 + (mm0_71.y - _S2312) * (float(*(packed_9 + _S2305)) * 0.00392156885936856f), _S2313 + (mm1_71.y - _S2313) * (float(*(packed_9 + _S2306)) * 0.00392156885936856f), _S2314 + ((*_S2311).y - _S2314) * (float(*(packed_9 + _S2307)) * 0.00392156885936856f));
    longlong _S2316 = base_9 + longlong(int(27) >> pair_6) * pitch_6 + longlong(int(27) & pair_6);
    longlong _S2317 = base_9 + longlong(int(28) >> pair_6) * pitch_6 + longlong(int(28) & pair_6);
    longlong _S2318 = base_9 + longlong(int(29) >> pair_6) * pitch_6 + longlong(int(29) & pair_6);
    longlong _S2319 = _S2316 / bounds_stride_9;
    float2  mm0_72 = *(bounds_9 + int(_S2319));
    longlong _S2320 = _S2317 / bounds_stride_9;
    float2  mm1_72 = *(bounds_9 + int(_S2320));
    longlong _S2321 = _S2318 / bounds_stride_9;
    float2  * _S2322 = bounds_9 + int(_S2321);
    float _S2323 = mm0_72.x;
    float _S2324 = mm1_72.x;
    float _S2325 = (*_S2322).x;
    float3  _S2326 = _S2315 + make_float3 (pSH10_10) * make_float3 (_S2323 + (mm0_72.y - _S2323) * (float(*(packed_9 + _S2316)) * 0.00392156885936856f), _S2324 + (mm1_72.y - _S2324) * (float(*(packed_9 + _S2317)) * 0.00392156885936856f), _S2325 + ((*_S2322).y - _S2325) * (float(*(packed_9 + _S2318)) * 0.00392156885936856f));
    longlong _S2327 = base_9 + longlong(int(30) >> pair_6) * pitch_6 + longlong(int(30) & pair_6);
    longlong _S2328 = base_9 + longlong(int(31) >> pair_6) * pitch_6 + longlong(int(31) & pair_6);
    longlong _S2329 = base_9 + longlong(int(32) >> pair_6) * pitch_6 + longlong(int(32) & pair_6);
    longlong _S2330 = _S2327 / bounds_stride_9;
    float2  mm0_73 = *(bounds_9 + int(_S2330));
    longlong _S2331 = _S2328 / bounds_stride_9;
    float2  mm1_73 = *(bounds_9 + int(_S2331));
    longlong _S2332 = _S2329 / bounds_stride_9;
    float2  * _S2333 = bounds_9 + int(_S2332);
    float _S2334 = mm0_73.x;
    float _S2335 = mm1_73.x;
    float _S2336 = (*_S2333).x;
    float3  _S2337 = _S2326 + make_float3 (pSH11_10) * make_float3 (_S2334 + (mm0_73.y - _S2334) * (float(*(packed_9 + _S2327)) * 0.00392156885936856f), _S2335 + (mm1_73.y - _S2335) * (float(*(packed_9 + _S2328)) * 0.00392156885936856f), _S2336 + ((*_S2333).y - _S2336) * (float(*(packed_9 + _S2329)) * 0.00392156885936856f));
    longlong _S2338 = base_9 + longlong(int(33) >> pair_6) * pitch_6 + longlong(int(33) & pair_6);
    longlong _S2339 = base_9 + longlong(int(34) >> pair_6) * pitch_6 + longlong(int(34) & pair_6);
    longlong _S2340 = base_9 + longlong(int(35) >> pair_6) * pitch_6 + longlong(int(35) & pair_6);
    longlong _S2341 = _S2338 / bounds_stride_9;
    float2  mm0_74 = *(bounds_9 + int(_S2341));
    longlong _S2342 = _S2339 / bounds_stride_9;
    float2  mm1_74 = *(bounds_9 + int(_S2342));
    longlong _S2343 = _S2340 / bounds_stride_9;
    float2  * _S2344 = bounds_9 + int(_S2343);
    float _S2345 = mm0_74.x;
    float _S2346 = mm1_74.x;
    float _S2347 = (*_S2344).x;
    float3  _S2348 = _S2337 + make_float3 (pSH12_13) * make_float3 (_S2345 + (mm0_74.y - _S2345) * (float(*(packed_9 + _S2338)) * 0.00392156885936856f), _S2346 + (mm1_74.y - _S2346) * (float(*(packed_9 + _S2339)) * 0.00392156885936856f), _S2347 + ((*_S2344).y - _S2347) * (float(*(packed_9 + _S2340)) * 0.00392156885936856f));
    longlong _S2349 = base_9 + longlong(int(36) >> pair_6) * pitch_6 + longlong(int(36) & pair_6);
    longlong _S2350 = base_9 + longlong(int(37) >> pair_6) * pitch_6 + longlong(int(37) & pair_6);
    longlong _S2351 = base_9 + longlong(int(38) >> pair_6) * pitch_6 + longlong(int(38) & pair_6);
    longlong _S2352 = _S2349 / bounds_stride_9;
    float2  mm0_75 = *(bounds_9 + int(_S2352));
    longlong _S2353 = _S2350 / bounds_stride_9;
    float2  mm1_75 = *(bounds_9 + int(_S2353));
    longlong _S2354 = _S2351 / bounds_stride_9;
    float2  * _S2355 = bounds_9 + int(_S2354);
    float _S2356 = mm0_75.x;
    float _S2357 = mm1_75.x;
    float _S2358 = (*_S2355).x;
    float3  _S2359 = _S2348 + make_float3 (pSH13_10) * make_float3 (_S2356 + (mm0_75.y - _S2356) * (float(*(packed_9 + _S2349)) * 0.00392156885936856f), _S2357 + (mm1_75.y - _S2357) * (float(*(packed_9 + _S2350)) * 0.00392156885936856f), _S2358 + ((*_S2355).y - _S2358) * (float(*(packed_9 + _S2351)) * 0.00392156885936856f));
    longlong _S2360 = base_9 + longlong(int(39) >> pair_6) * pitch_6 + longlong(int(39) & pair_6);
    longlong _S2361 = base_9 + longlong(int(40) >> pair_6) * pitch_6 + longlong(int(40) & pair_6);
    longlong _S2362 = base_9 + longlong(int(41) >> pair_6) * pitch_6 + longlong(int(41) & pair_6);
    longlong _S2363 = _S2360 / bounds_stride_9;
    float2  mm0_76 = *(bounds_9 + int(_S2363));
    longlong _S2364 = _S2361 / bounds_stride_9;
    float2  mm1_76 = *(bounds_9 + int(_S2364));
    longlong _S2365 = _S2362 / bounds_stride_9;
    float2  * _S2366 = bounds_9 + int(_S2365);
    float _S2367 = mm0_76.x;
    float _S2368 = mm1_76.x;
    float _S2369 = (*_S2366).x;
    float3  _S2370 = _S2359 + make_float3 (pSH14_10) * make_float3 (_S2367 + (mm0_76.y - _S2367) * (float(*(packed_9 + _S2360)) * 0.00392156885936856f), _S2368 + (mm1_76.y - _S2368) * (float(*(packed_9 + _S2361)) * 0.00392156885936856f), _S2369 + ((*_S2366).y - _S2369) * (float(*(packed_9 + _S2362)) * 0.00392156885936856f));
    longlong _S2371 = base_9 + longlong(int(42) >> pair_6) * pitch_6 + longlong(int(42) & pair_6);
    longlong _S2372 = base_9 + longlong(int(43) >> pair_6) * pitch_6 + longlong(int(43) & pair_6);
    longlong _S2373 = base_9 + longlong(int(44) >> pair_6) * pitch_6 + longlong(int(44) & pair_6);
    longlong _S2374 = _S2371 / bounds_stride_9;
    float2  mm0_77 = *(bounds_9 + int(_S2374));
    longlong _S2375 = _S2372 / bounds_stride_9;
    float2  mm1_77 = *(bounds_9 + int(_S2375));
    longlong _S2376 = _S2373 / bounds_stride_9;
    float2  * _S2377 = bounds_9 + int(_S2376);
    float _S2378 = mm0_77.x;
    float _S2379 = mm1_77.x;
    float _S2380 = (*_S2377).x;
    return max_0(colors_27 + (_S2370 + make_float3 (pSH15_10) * make_float3 (_S2378 + (mm0_77.y - _S2378) * (float(*(packed_9 + _S2371)) * 0.00392156885936856f), _S2379 + (mm1_77.y - _S2379) * (float(*(packed_9 + _S2372)) * 0.00392156885936856f), _S2380 + ((*_S2377).y - _S2380) * (float(*(packed_9 + _S2373)) * 0.00392156885936856f))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh3_to_color_q8_vjp_inplace(float3  mean_40, Matrix<float, 3, 3>  R_40, float3  t_40, float3  coeff_dc_45, uchar * packed_10, float2  * bounds_10, longlong base_10, longlong bounds_stride_10, longlong pair_pitch_10, float3  v_colors_27, float3  * v_coeff_dc_26, float3  * v_coeffs_26, float3  * v_mean_26, Matrix<float, 3, 3>  * v_R_26, float3  * v_t_26)
{
    Matrix<float, 3, 3>  _S2381 = transpose_0(R_40);
    float3  _S2382 = mean_40 + mul_0(_S2381, t_40);
    float3  colors_28 = make_float3 (0.282094806432724f) * coeff_dc_45;
    float _S2383 = _S2382.x;
    float _S2384 = _S2382.y;
    float _S2385 = _S2382.z;
    float inv_norm_35 = (F32_rsqrt((_S2383 * _S2383 + _S2384 * _S2384 + _S2385 * _S2385)));
    float x_37 = _S2383 * inv_norm_35;
    float y_34 = _S2384 * inv_norm_35;
    float z_34 = _S2385 * inv_norm_35;
    float _S2386 = - y_34;
    int pair_7 = int((I64_min((pair_pitch_10), (1LL))));
    longlong pitch_7 = pair_pitch_10 + longlong(int(1) - pair_7);
    longlong _S2387 = base_10 + longlong(int(0) >> pair_7) * pitch_7 + longlong(int(0) & pair_7);
    longlong _S2388 = base_10 + longlong(int(1) >> pair_7) * pitch_7 + longlong(int(1) & pair_7);
    longlong _S2389 = base_10 + longlong(int(2) >> pair_7) * pitch_7 + longlong(int(2) & pair_7);
    longlong _S2390 = _S2387 / bounds_stride_10;
    float2  mm0_78 = *(bounds_10 + int(_S2390));
    longlong _S2391 = _S2388 / bounds_stride_10;
    float2  mm1_78 = *(bounds_10 + int(_S2391));
    longlong _S2392 = _S2389 / bounds_stride_10;
    float2  * _S2393 = bounds_10 + int(_S2392);
    float _S2394 = mm0_78.x;
    uchar * _S2395 = packed_10 + _S2387;
    float _S2396 = mm1_78.x;
    uchar * _S2397 = packed_10 + _S2388;
    float _S2398 = (*_S2393).x;
    uchar * _S2399 = packed_10 + _S2389;
    float3  _S2400 = make_float3 (_S2386) * make_float3 (_S2394 + (mm0_78.y - _S2394) * (float(*_S2395) * 0.00392156885936856f), _S2396 + (mm1_78.y - _S2396) * (float(*_S2397) * 0.00392156885936856f), _S2398 + ((*_S2393).y - _S2398) * (float(*_S2399) * 0.00392156885936856f));
    longlong _S2401 = base_10 + longlong(int(3) >> pair_7) * pitch_7 + longlong(int(3) & pair_7);
    longlong _S2402 = base_10 + longlong(int(4) >> pair_7) * pitch_7 + longlong(int(4) & pair_7);
    longlong _S2403 = base_10 + longlong(int(5) >> pair_7) * pitch_7 + longlong(int(5) & pair_7);
    longlong _S2404 = _S2401 / bounds_stride_10;
    float2  mm0_79 = *(bounds_10 + int(_S2404));
    longlong _S2405 = _S2402 / bounds_stride_10;
    float2  mm1_79 = *(bounds_10 + int(_S2405));
    longlong _S2406 = _S2403 / bounds_stride_10;
    float2  * _S2407 = bounds_10 + int(_S2406);
    float _S2408 = mm0_79.x;
    uchar * _S2409 = packed_10 + _S2401;
    float _S2410 = mm1_79.x;
    uchar * _S2411 = packed_10 + _S2402;
    float _S2412 = (*_S2407).x;
    uchar * _S2413 = packed_10 + _S2403;
    float3  _S2414 = _S2400 + make_float3 (z_34) * make_float3 (_S2408 + (mm0_79.y - _S2408) * (float(*_S2409) * 0.00392156885936856f), _S2410 + (mm1_79.y - _S2410) * (float(*_S2411) * 0.00392156885936856f), _S2412 + ((*_S2407).y - _S2412) * (float(*_S2413) * 0.00392156885936856f));
    longlong _S2415 = base_10 + longlong(int(6) >> pair_7) * pitch_7 + longlong(int(6) & pair_7);
    longlong _S2416 = base_10 + longlong(int(7) >> pair_7) * pitch_7 + longlong(int(7) & pair_7);
    longlong _S2417 = base_10 + longlong(int(8) >> pair_7) * pitch_7 + longlong(int(8) & pair_7);
    longlong _S2418 = _S2415 / bounds_stride_10;
    float2  mm0_80 = *(bounds_10 + int(_S2418));
    longlong _S2419 = _S2416 / bounds_stride_10;
    float2  mm1_80 = *(bounds_10 + int(_S2419));
    longlong _S2420 = _S2417 / bounds_stride_10;
    float2  * _S2421 = bounds_10 + int(_S2420);
    float _S2422 = mm0_80.x;
    uchar * _S2423 = packed_10 + _S2415;
    float _S2424 = mm1_80.x;
    uchar * _S2425 = packed_10 + _S2416;
    float _S2426 = (*_S2421).x;
    uchar * _S2427 = packed_10 + _S2417;
    float3  colors_29 = colors_28 + make_float3 (0.48860251903533936f) * (_S2414 - make_float3 (x_37) * make_float3 (_S2422 + (mm0_80.y - _S2422) * (float(*_S2423) * 0.00392156885936856f), _S2424 + (mm1_80.y - _S2424) * (float(*_S2425) * 0.00392156885936856f), _S2426 + ((*_S2421).y - _S2426) * (float(*_S2427) * 0.00392156885936856f)));
    float z2_16 = z_34 * z_34;
    float fTmp0B_26 = -1.09254848957061768f * z_34;
    float fC1_16 = x_37 * x_37 - y_34 * y_34;
    float _S2428 = 2.0f * x_37;
    float fS1_16 = _S2428 * y_34;
    float pSH6_22 = 0.94617468118667603f * z2_16 - 0.31539157032966614f;
    float pSH7_19 = fTmp0B_26 * x_37;
    float pSH5_19 = fTmp0B_26 * y_34;
    float pSH8_19 = 0.54627424478530884f * fC1_16;
    float pSH4_19 = 0.54627424478530884f * fS1_16;
    longlong _S2429 = base_10 + longlong(int(9) >> pair_7) * pitch_7 + longlong(int(9) & pair_7);
    longlong _S2430 = base_10 + longlong(int(10) >> pair_7) * pitch_7 + longlong(int(10) & pair_7);
    longlong _S2431 = base_10 + longlong(int(11) >> pair_7) * pitch_7 + longlong(int(11) & pair_7);
    longlong _S2432 = _S2429 / bounds_stride_10;
    float2  mm0_81 = *(bounds_10 + int(_S2432));
    longlong _S2433 = _S2430 / bounds_stride_10;
    float2  mm1_81 = *(bounds_10 + int(_S2433));
    longlong _S2434 = _S2431 / bounds_stride_10;
    float2  * _S2435 = bounds_10 + int(_S2434);
    float _S2436 = mm0_81.x;
    uchar * _S2437 = packed_10 + _S2429;
    float _S2438 = mm1_81.x;
    uchar * _S2439 = packed_10 + _S2430;
    float _S2440 = (*_S2435).x;
    uchar * _S2441 = packed_10 + _S2431;
    float3  _S2442 = make_float3 (pSH4_19) * make_float3 (_S2436 + (mm0_81.y - _S2436) * (float(*_S2437) * 0.00392156885936856f), _S2438 + (mm1_81.y - _S2438) * (float(*_S2439) * 0.00392156885936856f), _S2440 + ((*_S2435).y - _S2440) * (float(*_S2441) * 0.00392156885936856f));
    longlong _S2443 = base_10 + longlong(int(12) >> pair_7) * pitch_7 + longlong(int(12) & pair_7);
    longlong _S2444 = base_10 + longlong(int(13) >> pair_7) * pitch_7 + longlong(int(13) & pair_7);
    longlong _S2445 = base_10 + longlong(int(14) >> pair_7) * pitch_7 + longlong(int(14) & pair_7);
    longlong _S2446 = _S2443 / bounds_stride_10;
    float2  mm0_82 = *(bounds_10 + int(_S2446));
    longlong _S2447 = _S2444 / bounds_stride_10;
    float2  mm1_82 = *(bounds_10 + int(_S2447));
    longlong _S2448 = _S2445 / bounds_stride_10;
    float2  * _S2449 = bounds_10 + int(_S2448);
    float _S2450 = mm0_82.x;
    uchar * _S2451 = packed_10 + _S2443;
    float _S2452 = mm1_82.x;
    uchar * _S2453 = packed_10 + _S2444;
    float _S2454 = (*_S2449).x;
    uchar * _S2455 = packed_10 + _S2445;
    float3  _S2456 = _S2442 + make_float3 (pSH5_19) * make_float3 (_S2450 + (mm0_82.y - _S2450) * (float(*_S2451) * 0.00392156885936856f), _S2452 + (mm1_82.y - _S2452) * (float(*_S2453) * 0.00392156885936856f), _S2454 + ((*_S2449).y - _S2454) * (float(*_S2455) * 0.00392156885936856f));
    longlong _S2457 = base_10 + longlong(int(15) >> pair_7) * pitch_7 + longlong(int(15) & pair_7);
    longlong _S2458 = base_10 + longlong(int(16) >> pair_7) * pitch_7 + longlong(int(16) & pair_7);
    longlong _S2459 = base_10 + longlong(int(17) >> pair_7) * pitch_7 + longlong(int(17) & pair_7);
    longlong _S2460 = _S2457 / bounds_stride_10;
    float2  mm0_83 = *(bounds_10 + int(_S2460));
    longlong _S2461 = _S2458 / bounds_stride_10;
    float2  mm1_83 = *(bounds_10 + int(_S2461));
    longlong _S2462 = _S2459 / bounds_stride_10;
    float2  * _S2463 = bounds_10 + int(_S2462);
    float _S2464 = mm0_83.x;
    uchar * _S2465 = packed_10 + _S2457;
    float _S2466 = mm1_83.x;
    uchar * _S2467 = packed_10 + _S2458;
    float _S2468 = (*_S2463).x;
    uchar * _S2469 = packed_10 + _S2459;
    float3  _S2470 = _S2456 + make_float3 (pSH6_22) * make_float3 (_S2464 + (mm0_83.y - _S2464) * (float(*_S2465) * 0.00392156885936856f), _S2466 + (mm1_83.y - _S2466) * (float(*_S2467) * 0.00392156885936856f), _S2468 + ((*_S2463).y - _S2468) * (float(*_S2469) * 0.00392156885936856f));
    longlong _S2471 = base_10 + longlong(int(18) >> pair_7) * pitch_7 + longlong(int(18) & pair_7);
    longlong _S2472 = base_10 + longlong(int(19) >> pair_7) * pitch_7 + longlong(int(19) & pair_7);
    longlong _S2473 = base_10 + longlong(int(20) >> pair_7) * pitch_7 + longlong(int(20) & pair_7);
    longlong _S2474 = _S2471 / bounds_stride_10;
    float2  mm0_84 = *(bounds_10 + int(_S2474));
    longlong _S2475 = _S2472 / bounds_stride_10;
    float2  mm1_84 = *(bounds_10 + int(_S2475));
    longlong _S2476 = _S2473 / bounds_stride_10;
    float2  * _S2477 = bounds_10 + int(_S2476);
    float _S2478 = mm0_84.x;
    uchar * _S2479 = packed_10 + _S2471;
    float _S2480 = mm1_84.x;
    uchar * _S2481 = packed_10 + _S2472;
    float _S2482 = (*_S2477).x;
    uchar * _S2483 = packed_10 + _S2473;
    float3  _S2484 = _S2470 + make_float3 (pSH7_19) * make_float3 (_S2478 + (mm0_84.y - _S2478) * (float(*_S2479) * 0.00392156885936856f), _S2480 + (mm1_84.y - _S2480) * (float(*_S2481) * 0.00392156885936856f), _S2482 + ((*_S2477).y - _S2482) * (float(*_S2483) * 0.00392156885936856f));
    longlong _S2485 = base_10 + longlong(int(21) >> pair_7) * pitch_7 + longlong(int(21) & pair_7);
    longlong _S2486 = base_10 + longlong(int(22) >> pair_7) * pitch_7 + longlong(int(22) & pair_7);
    longlong _S2487 = base_10 + longlong(int(23) >> pair_7) * pitch_7 + longlong(int(23) & pair_7);
    longlong _S2488 = _S2485 / bounds_stride_10;
    float2  mm0_85 = *(bounds_10 + int(_S2488));
    longlong _S2489 = _S2486 / bounds_stride_10;
    float2  mm1_85 = *(bounds_10 + int(_S2489));
    longlong _S2490 = _S2487 / bounds_stride_10;
    float2  * _S2491 = bounds_10 + int(_S2490);
    float _S2492 = mm0_85.x;
    uchar * _S2493 = packed_10 + _S2485;
    float _S2494 = mm1_85.x;
    uchar * _S2495 = packed_10 + _S2486;
    float _S2496 = (*_S2491).x;
    uchar * _S2497 = packed_10 + _S2487;
    float3  colors_30 = colors_29 + (_S2484 + make_float3 (pSH8_19) * make_float3 (_S2492 + (mm0_85.y - _S2492) * (float(*_S2493) * 0.00392156885936856f), _S2494 + (mm1_85.y - _S2494) * (float(*_S2495) * 0.00392156885936856f), _S2496 + ((*_S2491).y - _S2496) * (float(*_S2497) * 0.00392156885936856f)));
    float fTmp0C_16 = -2.28522896766662598f * z2_16 + 0.4570457935333252f;
    float fTmp1B_16 = 1.44530570507049561f * z_34;
    float pSH12_14 = z_34 * (1.86588168144226074f * z2_16 - 1.11952900886535645f);
    float pSH13_11 = fTmp0C_16 * x_37;
    float pSH11_11 = fTmp0C_16 * y_34;
    float pSH14_11 = fTmp1B_16 * fC1_16;
    float pSH10_11 = fTmp1B_16 * fS1_16;
    float pSH15_11 = -0.59004360437393188f * (x_37 * fC1_16 - y_34 * fS1_16);
    float pSH9_11 = -0.59004360437393188f * (x_37 * fS1_16 + y_34 * fC1_16);
    longlong _S2498 = base_10 + longlong(int(24) >> pair_7) * pitch_7 + longlong(int(24) & pair_7);
    longlong _S2499 = base_10 + longlong(int(25) >> pair_7) * pitch_7 + longlong(int(25) & pair_7);
    longlong _S2500 = base_10 + longlong(int(26) >> pair_7) * pitch_7 + longlong(int(26) & pair_7);
    longlong _S2501 = _S2498 / bounds_stride_10;
    float2  mm0_86 = *(bounds_10 + int(_S2501));
    longlong _S2502 = _S2499 / bounds_stride_10;
    float2  mm1_86 = *(bounds_10 + int(_S2502));
    longlong _S2503 = _S2500 / bounds_stride_10;
    float2  * _S2504 = bounds_10 + int(_S2503);
    float _S2505 = mm0_86.x;
    uchar * _S2506 = packed_10 + _S2498;
    float _S2507 = mm1_86.x;
    uchar * _S2508 = packed_10 + _S2499;
    float _S2509 = (*_S2504).x;
    uchar * _S2510 = packed_10 + _S2500;
    float3  _S2511 = make_float3 (pSH9_11) * make_float3 (_S2505 + (mm0_86.y - _S2505) * (float(*_S2506) * 0.00392156885936856f), _S2507 + (mm1_86.y - _S2507) * (float(*_S2508) * 0.00392156885936856f), _S2509 + ((*_S2504).y - _S2509) * (float(*_S2510) * 0.00392156885936856f));
    longlong _S2512 = base_10 + longlong(int(27) >> pair_7) * pitch_7 + longlong(int(27) & pair_7);
    longlong _S2513 = base_10 + longlong(int(28) >> pair_7) * pitch_7 + longlong(int(28) & pair_7);
    longlong _S2514 = base_10 + longlong(int(29) >> pair_7) * pitch_7 + longlong(int(29) & pair_7);
    longlong _S2515 = _S2512 / bounds_stride_10;
    float2  mm0_87 = *(bounds_10 + int(_S2515));
    longlong _S2516 = _S2513 / bounds_stride_10;
    float2  mm1_87 = *(bounds_10 + int(_S2516));
    longlong _S2517 = _S2514 / bounds_stride_10;
    float2  * _S2518 = bounds_10 + int(_S2517);
    float _S2519 = mm0_87.x;
    uchar * _S2520 = packed_10 + _S2512;
    float _S2521 = mm1_87.x;
    uchar * _S2522 = packed_10 + _S2513;
    float _S2523 = (*_S2518).x;
    uchar * _S2524 = packed_10 + _S2514;
    float3  _S2525 = _S2511 + make_float3 (pSH10_11) * make_float3 (_S2519 + (mm0_87.y - _S2519) * (float(*_S2520) * 0.00392156885936856f), _S2521 + (mm1_87.y - _S2521) * (float(*_S2522) * 0.00392156885936856f), _S2523 + ((*_S2518).y - _S2523) * (float(*_S2524) * 0.00392156885936856f));
    longlong _S2526 = base_10 + longlong(int(30) >> pair_7) * pitch_7 + longlong(int(30) & pair_7);
    longlong _S2527 = base_10 + longlong(int(31) >> pair_7) * pitch_7 + longlong(int(31) & pair_7);
    longlong _S2528 = base_10 + longlong(int(32) >> pair_7) * pitch_7 + longlong(int(32) & pair_7);
    longlong _S2529 = _S2526 / bounds_stride_10;
    float2  mm0_88 = *(bounds_10 + int(_S2529));
    longlong _S2530 = _S2527 / bounds_stride_10;
    float2  mm1_88 = *(bounds_10 + int(_S2530));
    longlong _S2531 = _S2528 / bounds_stride_10;
    float2  * _S2532 = bounds_10 + int(_S2531);
    float _S2533 = mm0_88.x;
    uchar * _S2534 = packed_10 + _S2526;
    float _S2535 = mm1_88.x;
    uchar * _S2536 = packed_10 + _S2527;
    float _S2537 = (*_S2532).x;
    uchar * _S2538 = packed_10 + _S2528;
    float3  _S2539 = _S2525 + make_float3 (pSH11_11) * make_float3 (_S2533 + (mm0_88.y - _S2533) * (float(*_S2534) * 0.00392156885936856f), _S2535 + (mm1_88.y - _S2535) * (float(*_S2536) * 0.00392156885936856f), _S2537 + ((*_S2532).y - _S2537) * (float(*_S2538) * 0.00392156885936856f));
    longlong _S2540 = base_10 + longlong(int(33) >> pair_7) * pitch_7 + longlong(int(33) & pair_7);
    longlong _S2541 = base_10 + longlong(int(34) >> pair_7) * pitch_7 + longlong(int(34) & pair_7);
    longlong _S2542 = base_10 + longlong(int(35) >> pair_7) * pitch_7 + longlong(int(35) & pair_7);
    longlong _S2543 = _S2540 / bounds_stride_10;
    float2  mm0_89 = *(bounds_10 + int(_S2543));
    longlong _S2544 = _S2541 / bounds_stride_10;
    float2  mm1_89 = *(bounds_10 + int(_S2544));
    longlong _S2545 = _S2542 / bounds_stride_10;
    float2  * _S2546 = bounds_10 + int(_S2545);
    float _S2547 = mm0_89.x;
    uchar * _S2548 = packed_10 + _S2540;
    float _S2549 = mm1_89.x;
    uchar * _S2550 = packed_10 + _S2541;
    float _S2551 = (*_S2546).x;
    uchar * _S2552 = packed_10 + _S2542;
    float3  _S2553 = _S2539 + make_float3 (pSH12_14) * make_float3 (_S2547 + (mm0_89.y - _S2547) * (float(*_S2548) * 0.00392156885936856f), _S2549 + (mm1_89.y - _S2549) * (float(*_S2550) * 0.00392156885936856f), _S2551 + ((*_S2546).y - _S2551) * (float(*_S2552) * 0.00392156885936856f));
    longlong _S2554 = base_10 + longlong(int(36) >> pair_7) * pitch_7 + longlong(int(36) & pair_7);
    longlong _S2555 = base_10 + longlong(int(37) >> pair_7) * pitch_7 + longlong(int(37) & pair_7);
    longlong _S2556 = base_10 + longlong(int(38) >> pair_7) * pitch_7 + longlong(int(38) & pair_7);
    longlong _S2557 = _S2554 / bounds_stride_10;
    float2  mm0_90 = *(bounds_10 + int(_S2557));
    longlong _S2558 = _S2555 / bounds_stride_10;
    float2  mm1_90 = *(bounds_10 + int(_S2558));
    longlong _S2559 = _S2556 / bounds_stride_10;
    float2  * _S2560 = bounds_10 + int(_S2559);
    float _S2561 = mm0_90.x;
    uchar * _S2562 = packed_10 + _S2554;
    float _S2563 = mm1_90.x;
    uchar * _S2564 = packed_10 + _S2555;
    float _S2565 = (*_S2560).x;
    uchar * _S2566 = packed_10 + _S2556;
    float3  _S2567 = _S2553 + make_float3 (pSH13_11) * make_float3 (_S2561 + (mm0_90.y - _S2561) * (float(*_S2562) * 0.00392156885936856f), _S2563 + (mm1_90.y - _S2563) * (float(*_S2564) * 0.00392156885936856f), _S2565 + ((*_S2560).y - _S2565) * (float(*_S2566) * 0.00392156885936856f));
    longlong _S2568 = base_10 + longlong(int(39) >> pair_7) * pitch_7 + longlong(int(39) & pair_7);
    longlong _S2569 = base_10 + longlong(int(40) >> pair_7) * pitch_7 + longlong(int(40) & pair_7);
    longlong _S2570 = base_10 + longlong(int(41) >> pair_7) * pitch_7 + longlong(int(41) & pair_7);
    longlong _S2571 = _S2568 / bounds_stride_10;
    float2  mm0_91 = *(bounds_10 + int(_S2571));
    longlong _S2572 = _S2569 / bounds_stride_10;
    float2  mm1_91 = *(bounds_10 + int(_S2572));
    longlong _S2573 = _S2570 / bounds_stride_10;
    float2  * _S2574 = bounds_10 + int(_S2573);
    float _S2575 = mm0_91.x;
    uchar * _S2576 = packed_10 + _S2568;
    float _S2577 = mm1_91.x;
    uchar * _S2578 = packed_10 + _S2569;
    float _S2579 = (*_S2574).x;
    uchar * _S2580 = packed_10 + _S2570;
    float3  _S2581 = _S2567 + make_float3 (pSH14_11) * make_float3 (_S2575 + (mm0_91.y - _S2575) * (float(*_S2576) * 0.00392156885936856f), _S2577 + (mm1_91.y - _S2577) * (float(*_S2578) * 0.00392156885936856f), _S2579 + ((*_S2574).y - _S2579) * (float(*_S2580) * 0.00392156885936856f));
    longlong _S2582 = base_10 + longlong(int(42) >> pair_7) * pitch_7 + longlong(int(42) & pair_7);
    longlong _S2583 = base_10 + longlong(int(43) >> pair_7) * pitch_7 + longlong(int(43) & pair_7);
    longlong _S2584 = base_10 + longlong(int(44) >> pair_7) * pitch_7 + longlong(int(44) & pair_7);
    longlong _S2585 = _S2582 / bounds_stride_10;
    float2  mm0_92 = *(bounds_10 + int(_S2585));
    longlong _S2586 = _S2583 / bounds_stride_10;
    float2  mm1_92 = *(bounds_10 + int(_S2586));
    longlong _S2587 = _S2584 / bounds_stride_10;
    float2  * _S2588 = bounds_10 + int(_S2587);
    float _S2589 = mm0_92.x;
    uchar * _S2590 = packed_10 + _S2582;
    float _S2591 = mm1_92.x;
    uchar * _S2592 = packed_10 + _S2583;
    float _S2593 = (*_S2588).x;
    uchar * _S2594 = packed_10 + _S2584;
    float3  colors_31 = colors_30 + (_S2581 + make_float3 (pSH15_11) * make_float3 (_S2589 + (mm0_92.y - _S2589) * (float(*_S2590) * 0.00392156885936856f), _S2591 + (mm1_92.y - _S2591) * (float(*_S2592) * 0.00392156885936856f), _S2593 + ((*_S2588).y - _S2593) * (float(*_S2594) * 0.00392156885936856f)));
    float3  _S2595 = v_colors_27 * make_float3 (float((colors_31.x) >= -0.5f), float((colors_31.y) >= -0.5f), float((colors_31.z) >= -0.5f));
    float3  v_viewdir_62 = {};
    *v_coeff_dc_26 = *v_coeff_dc_26 + make_float3 (0.282094806432724f) * _S2595;
    float3  * _S2596 = v_coeffs_26 + int(0);
    *_S2596 = *_S2596 + make_float3 (-0.48860251903533936f * y_34) * _S2595;
    float3  * _S2597 = v_coeffs_26 + int(1);
    *_S2597 = *_S2597 + make_float3 (0.48860251903533936f * z_34) * _S2595;
    float3  * _S2598 = v_coeffs_26 + int(2);
    *_S2598 = *_S2598 + make_float3 (-0.48860251903533936f * x_37) * _S2595;
    longlong _S2599 = _S2415 / bounds_stride_10;
    float2  mm0_93 = *(bounds_10 + int(_S2599));
    longlong _S2600 = _S2416 / bounds_stride_10;
    float2  mm1_93 = *(bounds_10 + int(_S2600));
    longlong _S2601 = _S2417 / bounds_stride_10;
    float2  * _S2602 = bounds_10 + int(_S2601);
    float _S2603 = mm0_93.x;
    float _S2604 = mm1_93.x;
    float _S2605 = (*_S2602).x;
    float _S2606 = -0.48860251903533936f * dot_0(make_float3 (_S2603 + (mm0_93.y - _S2603) * (float(*_S2423) * 0.00392156885936856f), _S2604 + (mm1_93.y - _S2604) * (float(*_S2425) * 0.00392156885936856f), _S2605 + ((*_S2602).y - _S2605) * (float(*_S2427) * 0.00392156885936856f)), _S2595);
    longlong _S2607 = _S2387 / bounds_stride_10;
    float2  mm0_94 = *(bounds_10 + int(_S2607));
    longlong _S2608 = _S2388 / bounds_stride_10;
    float2  mm1_94 = *(bounds_10 + int(_S2608));
    longlong _S2609 = _S2389 / bounds_stride_10;
    float2  * _S2610 = bounds_10 + int(_S2609);
    float _S2611 = mm0_94.x;
    float _S2612 = mm1_94.x;
    float _S2613 = (*_S2610).x;
    float _S2614 = -0.48860251903533936f * dot_0(make_float3 (_S2611 + (mm0_94.y - _S2611) * (float(*_S2395) * 0.00392156885936856f), _S2612 + (mm1_94.y - _S2612) * (float(*_S2397) * 0.00392156885936856f), _S2613 + ((*_S2610).y - _S2613) * (float(*_S2399) * 0.00392156885936856f)), _S2595);
    longlong _S2615 = _S2401 / bounds_stride_10;
    float2  mm0_95 = *(bounds_10 + int(_S2615));
    longlong _S2616 = _S2402 / bounds_stride_10;
    float2  mm1_95 = *(bounds_10 + int(_S2616));
    longlong _S2617 = _S2403 / bounds_stride_10;
    float2  * _S2618 = bounds_10 + int(_S2617);
    float _S2619 = mm0_95.x;
    float _S2620 = mm1_95.x;
    float _S2621 = (*_S2618).x;
    float _S2622 = 0.48860251903533936f * dot_0(make_float3 (_S2619 + (mm0_95.y - _S2619) * (float(*_S2409) * 0.00392156885936856f), _S2620 + (mm1_95.y - _S2620) * (float(*_S2411) * 0.00392156885936856f), _S2621 + ((*_S2618).y - _S2621) * (float(*_S2413) * 0.00392156885936856f)), _S2595);
    float3  * _S2623 = v_coeffs_26 + int(3);
    *_S2623 = *_S2623 + make_float3 (pSH4_19) * _S2595;
    float3  * _S2624 = v_coeffs_26 + int(4);
    *_S2624 = *_S2624 + make_float3 (pSH5_19) * _S2595;
    float3  * _S2625 = v_coeffs_26 + int(5);
    *_S2625 = *_S2625 + make_float3 (pSH6_22) * _S2595;
    float3  * _S2626 = v_coeffs_26 + int(6);
    *_S2626 = *_S2626 + make_float3 (pSH7_19) * _S2595;
    float3  * _S2627 = v_coeffs_26 + int(7);
    *_S2627 = *_S2627 + make_float3 (pSH8_19) * _S2595;
    float fC1_y_8 = -2.0f * y_34;
    float fS1_x_8 = 2.0f * y_34;
    float pSH6_z_10 = 1.89234936237335205f * z_34;
    float pSH7_z_8 = -1.09254848957061768f * x_37;
    float pSH5_z_8 = -1.09254848957061768f * y_34;
    float pSH8_x_14 = 0.54627424478530884f * _S2428;
    float pSH8_y_8 = 0.54627424478530884f * fC1_y_8;
    float pSH4_x_8 = 0.54627424478530884f * fS1_x_8;
    longlong _S2628 = _S2429 / bounds_stride_10;
    float2  mm0_96 = *(bounds_10 + int(_S2628));
    longlong _S2629 = _S2430 / bounds_stride_10;
    float2  mm1_96 = *(bounds_10 + int(_S2629));
    longlong _S2630 = _S2431 / bounds_stride_10;
    float2  * _S2631 = bounds_10 + int(_S2630);
    float _S2632 = mm0_96.x;
    float _S2633 = mm1_96.x;
    float _S2634 = (*_S2631).x;
    float3  _S2635 = make_float3 (pSH4_x_8) * make_float3 (_S2632 + (mm0_96.y - _S2632) * (float(*_S2437) * 0.00392156885936856f), _S2633 + (mm1_96.y - _S2633) * (float(*_S2439) * 0.00392156885936856f), _S2634 + ((*_S2631).y - _S2634) * (float(*_S2441) * 0.00392156885936856f));
    longlong _S2636 = _S2485 / bounds_stride_10;
    float2  mm0_97 = *(bounds_10 + int(_S2636));
    longlong _S2637 = _S2486 / bounds_stride_10;
    float2  mm1_97 = *(bounds_10 + int(_S2637));
    longlong _S2638 = _S2487 / bounds_stride_10;
    float2  * _S2639 = bounds_10 + int(_S2638);
    float _S2640 = mm0_97.x;
    float _S2641 = mm1_97.x;
    float _S2642 = (*_S2639).x;
    float3  _S2643 = _S2635 + make_float3 (pSH8_x_14) * make_float3 (_S2640 + (mm0_97.y - _S2640) * (float(*_S2493) * 0.00392156885936856f), _S2641 + (mm1_97.y - _S2641) * (float(*_S2495) * 0.00392156885936856f), _S2642 + ((*_S2639).y - _S2642) * (float(*_S2497) * 0.00392156885936856f));
    longlong _S2644 = _S2471 / bounds_stride_10;
    float2  mm0_98 = *(bounds_10 + int(_S2644));
    longlong _S2645 = _S2472 / bounds_stride_10;
    float2  mm1_98 = *(bounds_10 + int(_S2645));
    longlong _S2646 = _S2473 / bounds_stride_10;
    float2  * _S2647 = bounds_10 + int(_S2646);
    float _S2648 = mm0_98.x;
    float _S2649 = mm1_98.x;
    float _S2650 = (*_S2647).x;
    float v_x_26 = _S2606 + dot_0(_S2595, _S2643 + make_float3 (fTmp0B_26) * make_float3 (_S2648 + (mm0_98.y - _S2648) * (float(*_S2479) * 0.00392156885936856f), _S2649 + (mm1_98.y - _S2649) * (float(*_S2481) * 0.00392156885936856f), _S2650 + ((*_S2647).y - _S2650) * (float(*_S2483) * 0.00392156885936856f)));
    longlong _S2651 = _S2429 / bounds_stride_10;
    float2  mm0_99 = *(bounds_10 + int(_S2651));
    longlong _S2652 = _S2430 / bounds_stride_10;
    float2  mm1_99 = *(bounds_10 + int(_S2652));
    longlong _S2653 = _S2431 / bounds_stride_10;
    float2  * _S2654 = bounds_10 + int(_S2653);
    float _S2655 = mm0_99.x;
    float _S2656 = mm1_99.x;
    float _S2657 = (*_S2654).x;
    float3  _S2658 = make_float3 (pSH8_x_14) * make_float3 (_S2655 + (mm0_99.y - _S2655) * (float(*_S2437) * 0.00392156885936856f), _S2656 + (mm1_99.y - _S2656) * (float(*_S2439) * 0.00392156885936856f), _S2657 + ((*_S2654).y - _S2657) * (float(*_S2441) * 0.00392156885936856f));
    longlong _S2659 = _S2485 / bounds_stride_10;
    float2  mm0_100 = *(bounds_10 + int(_S2659));
    longlong _S2660 = _S2486 / bounds_stride_10;
    float2  mm1_100 = *(bounds_10 + int(_S2660));
    longlong _S2661 = _S2487 / bounds_stride_10;
    float2  * _S2662 = bounds_10 + int(_S2661);
    float _S2663 = mm0_100.x;
    float _S2664 = mm1_100.x;
    float _S2665 = (*_S2662).x;
    float3  _S2666 = _S2658 + make_float3 (pSH8_y_8) * make_float3 (_S2663 + (mm0_100.y - _S2663) * (float(*_S2493) * 0.00392156885936856f), _S2664 + (mm1_100.y - _S2664) * (float(*_S2495) * 0.00392156885936856f), _S2665 + ((*_S2662).y - _S2665) * (float(*_S2497) * 0.00392156885936856f));
    longlong _S2667 = _S2443 / bounds_stride_10;
    float2  mm0_101 = *(bounds_10 + int(_S2667));
    longlong _S2668 = _S2444 / bounds_stride_10;
    float2  mm1_101 = *(bounds_10 + int(_S2668));
    longlong _S2669 = _S2445 / bounds_stride_10;
    float2  * _S2670 = bounds_10 + int(_S2669);
    float _S2671 = mm0_101.x;
    float _S2672 = mm1_101.x;
    float _S2673 = (*_S2670).x;
    float v_y_26 = _S2614 + dot_0(_S2595, _S2666 + make_float3 (fTmp0B_26) * make_float3 (_S2671 + (mm0_101.y - _S2671) * (float(*_S2451) * 0.00392156885936856f), _S2672 + (mm1_101.y - _S2672) * (float(*_S2453) * 0.00392156885936856f), _S2673 + ((*_S2670).y - _S2673) * (float(*_S2455) * 0.00392156885936856f)));
    longlong _S2674 = _S2457 / bounds_stride_10;
    float2  mm0_102 = *(bounds_10 + int(_S2674));
    longlong _S2675 = _S2458 / bounds_stride_10;
    float2  mm1_102 = *(bounds_10 + int(_S2675));
    longlong _S2676 = _S2459 / bounds_stride_10;
    float2  * _S2677 = bounds_10 + int(_S2676);
    float _S2678 = mm0_102.x;
    float _S2679 = mm1_102.x;
    float _S2680 = (*_S2677).x;
    float3  _S2681 = make_float3 (pSH6_z_10) * make_float3 (_S2678 + (mm0_102.y - _S2678) * (float(*_S2465) * 0.00392156885936856f), _S2679 + (mm1_102.y - _S2679) * (float(*_S2467) * 0.00392156885936856f), _S2680 + ((*_S2677).y - _S2680) * (float(*_S2469) * 0.00392156885936856f));
    longlong _S2682 = _S2471 / bounds_stride_10;
    float2  mm0_103 = *(bounds_10 + int(_S2682));
    longlong _S2683 = _S2472 / bounds_stride_10;
    float2  mm1_103 = *(bounds_10 + int(_S2683));
    longlong _S2684 = _S2473 / bounds_stride_10;
    float2  * _S2685 = bounds_10 + int(_S2684);
    float _S2686 = mm0_103.x;
    float _S2687 = mm1_103.x;
    float _S2688 = (*_S2685).x;
    float3  _S2689 = _S2681 + make_float3 (pSH7_z_8) * make_float3 (_S2686 + (mm0_103.y - _S2686) * (float(*_S2479) * 0.00392156885936856f), _S2687 + (mm1_103.y - _S2687) * (float(*_S2481) * 0.00392156885936856f), _S2688 + ((*_S2685).y - _S2688) * (float(*_S2483) * 0.00392156885936856f));
    longlong _S2690 = _S2443 / bounds_stride_10;
    float2  mm0_104 = *(bounds_10 + int(_S2690));
    longlong _S2691 = _S2444 / bounds_stride_10;
    float2  mm1_104 = *(bounds_10 + int(_S2691));
    longlong _S2692 = _S2445 / bounds_stride_10;
    float2  * _S2693 = bounds_10 + int(_S2692);
    float _S2694 = mm0_104.x;
    float _S2695 = mm1_104.x;
    float _S2696 = (*_S2693).x;
    float v_z_24 = _S2622 + dot_0(_S2595, _S2689 + make_float3 (pSH5_z_8) * make_float3 (_S2694 + (mm0_104.y - _S2694) * (float(*_S2451) * 0.00392156885936856f), _S2695 + (mm1_104.y - _S2695) * (float(*_S2453) * 0.00392156885936856f), _S2696 + ((*_S2693).y - _S2696) * (float(*_S2455) * 0.00392156885936856f)));
    float3  * _S2697 = v_coeffs_26 + int(8);
    *_S2697 = *_S2697 + make_float3 (pSH9_11) * _S2595;
    float3  * _S2698 = v_coeffs_26 + int(9);
    *_S2698 = *_S2698 + make_float3 (pSH10_11) * _S2595;
    float3  * _S2699 = v_coeffs_26 + int(10);
    *_S2699 = *_S2699 + make_float3 (pSH11_11) * _S2595;
    float3  * _S2700 = v_coeffs_26 + int(11);
    *_S2700 = *_S2700 + make_float3 (pSH12_14) * _S2595;
    float3  * _S2701 = v_coeffs_26 + int(12);
    *_S2701 = *_S2701 + make_float3 (pSH13_11) * _S2595;
    float3  * _S2702 = v_coeffs_26 + int(13);
    *_S2702 = *_S2702 + make_float3 (pSH14_11) * _S2595;
    float3  * _S2703 = v_coeffs_26 + int(14);
    *_S2703 = *_S2703 + make_float3 (pSH15_11) * _S2595;
    float fTmp0C_z_8 = -4.57045793533325195f * z_34;
    float _S2704 = x_37 * _S2428;
    float _S2705 = y_34 * _S2428;
    float pSH12_z_6 = 5.59764480590820312f * z2_16 - 1.11952900886535645f;
    float pSH13_z_4 = fTmp0C_z_8 * x_37;
    float pSH11_z_4 = fTmp0C_z_8 * y_34;
    float pSH14_x_8 = fTmp1B_16 * _S2428;
    float pSH14_y_4 = fTmp1B_16 * fC1_y_8;
    float pSH14_z_4 = 1.44530570507049561f * fC1_16;
    float pSH10_x_4 = fTmp1B_16 * fS1_x_8;
    float pSH10_z_4 = 1.44530570507049561f * fS1_16;
    float pSH15_x_4 = -0.59004360437393188f * (fC1_16 + _S2704 - y_34 * fS1_x_8);
    float pSH15_y_4 = -0.59004360437393188f * (x_37 * fC1_y_8 - fS1_16 - _S2705);
    float pSH9_x_4 = -0.59004360437393188f * (fS1_16 + x_37 * fS1_x_8 + _S2705);
    float pSH9_y_4 = -0.59004360437393188f * (_S2704 + fC1_16 + y_34 * fC1_y_8);
    longlong _S2706 = _S2498 / bounds_stride_10;
    float2  mm0_105 = *(bounds_10 + int(_S2706));
    longlong _S2707 = _S2499 / bounds_stride_10;
    float2  mm1_105 = *(bounds_10 + int(_S2707));
    longlong _S2708 = _S2500 / bounds_stride_10;
    float2  * _S2709 = bounds_10 + int(_S2708);
    float _S2710 = mm0_105.x;
    float _S2711 = mm1_105.x;
    float _S2712 = (*_S2709).x;
    float3  _S2713 = make_float3 (pSH9_x_4) * make_float3 (_S2710 + (mm0_105.y - _S2710) * (float(*_S2506) * 0.00392156885936856f), _S2711 + (mm1_105.y - _S2711) * (float(*_S2508) * 0.00392156885936856f), _S2712 + ((*_S2709).y - _S2712) * (float(*_S2510) * 0.00392156885936856f));
    longlong _S2714 = _S2582 / bounds_stride_10;
    float2  mm0_106 = *(bounds_10 + int(_S2714));
    longlong _S2715 = _S2583 / bounds_stride_10;
    float2  mm1_106 = *(bounds_10 + int(_S2715));
    longlong _S2716 = _S2584 / bounds_stride_10;
    float2  * _S2717 = bounds_10 + int(_S2716);
    float _S2718 = mm0_106.x;
    float _S2719 = mm1_106.x;
    float _S2720 = (*_S2717).x;
    float3  _S2721 = _S2713 + make_float3 (pSH15_x_4) * make_float3 (_S2718 + (mm0_106.y - _S2718) * (float(*_S2590) * 0.00392156885936856f), _S2719 + (mm1_106.y - _S2719) * (float(*_S2592) * 0.00392156885936856f), _S2720 + ((*_S2717).y - _S2720) * (float(*_S2594) * 0.00392156885936856f));
    longlong _S2722 = _S2512 / bounds_stride_10;
    float2  mm0_107 = *(bounds_10 + int(_S2722));
    longlong _S2723 = _S2513 / bounds_stride_10;
    float2  mm1_107 = *(bounds_10 + int(_S2723));
    longlong _S2724 = _S2514 / bounds_stride_10;
    float2  * _S2725 = bounds_10 + int(_S2724);
    float _S2726 = mm0_107.x;
    float _S2727 = mm1_107.x;
    float _S2728 = (*_S2725).x;
    float3  _S2729 = _S2721 + make_float3 (pSH10_x_4) * make_float3 (_S2726 + (mm0_107.y - _S2726) * (float(*_S2520) * 0.00392156885936856f), _S2727 + (mm1_107.y - _S2727) * (float(*_S2522) * 0.00392156885936856f), _S2728 + ((*_S2725).y - _S2728) * (float(*_S2524) * 0.00392156885936856f));
    longlong _S2730 = _S2568 / bounds_stride_10;
    float2  mm0_108 = *(bounds_10 + int(_S2730));
    longlong _S2731 = _S2569 / bounds_stride_10;
    float2  mm1_108 = *(bounds_10 + int(_S2731));
    longlong _S2732 = _S2570 / bounds_stride_10;
    float2  * _S2733 = bounds_10 + int(_S2732);
    float _S2734 = mm0_108.x;
    float _S2735 = mm1_108.x;
    float _S2736 = (*_S2733).x;
    float3  _S2737 = _S2729 + make_float3 (pSH14_x_8) * make_float3 (_S2734 + (mm0_108.y - _S2734) * (float(*_S2576) * 0.00392156885936856f), _S2735 + (mm1_108.y - _S2735) * (float(*_S2578) * 0.00392156885936856f), _S2736 + ((*_S2733).y - _S2736) * (float(*_S2580) * 0.00392156885936856f));
    longlong _S2738 = _S2554 / bounds_stride_10;
    float2  mm0_109 = *(bounds_10 + int(_S2738));
    longlong _S2739 = _S2555 / bounds_stride_10;
    float2  mm1_109 = *(bounds_10 + int(_S2739));
    longlong _S2740 = _S2556 / bounds_stride_10;
    float2  * _S2741 = bounds_10 + int(_S2740);
    float _S2742 = mm0_109.x;
    float _S2743 = mm1_109.x;
    float _S2744 = (*_S2741).x;
    float v_x_27 = v_x_26 + dot_0(_S2595, _S2737 + make_float3 (fTmp0C_16) * make_float3 (_S2742 + (mm0_109.y - _S2742) * (float(*_S2562) * 0.00392156885936856f), _S2743 + (mm1_109.y - _S2743) * (float(*_S2564) * 0.00392156885936856f), _S2744 + ((*_S2741).y - _S2744) * (float(*_S2566) * 0.00392156885936856f)));
    longlong _S2745 = _S2498 / bounds_stride_10;
    float2  mm0_110 = *(bounds_10 + int(_S2745));
    longlong _S2746 = _S2499 / bounds_stride_10;
    float2  mm1_110 = *(bounds_10 + int(_S2746));
    longlong _S2747 = _S2500 / bounds_stride_10;
    float2  * _S2748 = bounds_10 + int(_S2747);
    float _S2749 = mm0_110.x;
    float _S2750 = mm1_110.x;
    float _S2751 = (*_S2748).x;
    float3  _S2752 = make_float3 (pSH9_y_4) * make_float3 (_S2749 + (mm0_110.y - _S2749) * (float(*_S2506) * 0.00392156885936856f), _S2750 + (mm1_110.y - _S2750) * (float(*_S2508) * 0.00392156885936856f), _S2751 + ((*_S2748).y - _S2751) * (float(*_S2510) * 0.00392156885936856f));
    longlong _S2753 = _S2582 / bounds_stride_10;
    float2  mm0_111 = *(bounds_10 + int(_S2753));
    longlong _S2754 = _S2583 / bounds_stride_10;
    float2  mm1_111 = *(bounds_10 + int(_S2754));
    longlong _S2755 = _S2584 / bounds_stride_10;
    float2  * _S2756 = bounds_10 + int(_S2755);
    float _S2757 = mm0_111.x;
    float _S2758 = mm1_111.x;
    float _S2759 = (*_S2756).x;
    float3  _S2760 = _S2752 + make_float3 (pSH15_y_4) * make_float3 (_S2757 + (mm0_111.y - _S2757) * (float(*_S2590) * 0.00392156885936856f), _S2758 + (mm1_111.y - _S2758) * (float(*_S2592) * 0.00392156885936856f), _S2759 + ((*_S2756).y - _S2759) * (float(*_S2594) * 0.00392156885936856f));
    longlong _S2761 = _S2512 / bounds_stride_10;
    float2  mm0_112 = *(bounds_10 + int(_S2761));
    longlong _S2762 = _S2513 / bounds_stride_10;
    float2  mm1_112 = *(bounds_10 + int(_S2762));
    longlong _S2763 = _S2514 / bounds_stride_10;
    float2  * _S2764 = bounds_10 + int(_S2763);
    float _S2765 = mm0_112.x;
    float _S2766 = mm1_112.x;
    float _S2767 = (*_S2764).x;
    float3  _S2768 = _S2760 + make_float3 (pSH14_x_8) * make_float3 (_S2765 + (mm0_112.y - _S2765) * (float(*_S2520) * 0.00392156885936856f), _S2766 + (mm1_112.y - _S2766) * (float(*_S2522) * 0.00392156885936856f), _S2767 + ((*_S2764).y - _S2767) * (float(*_S2524) * 0.00392156885936856f));
    longlong _S2769 = _S2568 / bounds_stride_10;
    float2  mm0_113 = *(bounds_10 + int(_S2769));
    longlong _S2770 = _S2569 / bounds_stride_10;
    float2  mm1_113 = *(bounds_10 + int(_S2770));
    longlong _S2771 = _S2570 / bounds_stride_10;
    float2  * _S2772 = bounds_10 + int(_S2771);
    float _S2773 = mm0_113.x;
    float _S2774 = mm1_113.x;
    float _S2775 = (*_S2772).x;
    float3  _S2776 = _S2768 + make_float3 (pSH14_y_4) * make_float3 (_S2773 + (mm0_113.y - _S2773) * (float(*_S2576) * 0.00392156885936856f), _S2774 + (mm1_113.y - _S2774) * (float(*_S2578) * 0.00392156885936856f), _S2775 + ((*_S2772).y - _S2775) * (float(*_S2580) * 0.00392156885936856f));
    longlong _S2777 = _S2526 / bounds_stride_10;
    float2  mm0_114 = *(bounds_10 + int(_S2777));
    longlong _S2778 = _S2527 / bounds_stride_10;
    float2  mm1_114 = *(bounds_10 + int(_S2778));
    longlong _S2779 = _S2528 / bounds_stride_10;
    float2  * _S2780 = bounds_10 + int(_S2779);
    float _S2781 = mm0_114.x;
    float _S2782 = mm1_114.x;
    float _S2783 = (*_S2780).x;
    float v_y_27 = v_y_26 + dot_0(_S2595, _S2776 + make_float3 (fTmp0C_16) * make_float3 (_S2781 + (mm0_114.y - _S2781) * (float(*_S2534) * 0.00392156885936856f), _S2782 + (mm1_114.y - _S2782) * (float(*_S2536) * 0.00392156885936856f), _S2783 + ((*_S2780).y - _S2783) * (float(*_S2538) * 0.00392156885936856f)));
    longlong _S2784 = _S2540 / bounds_stride_10;
    float2  mm0_115 = *(bounds_10 + int(_S2784));
    longlong _S2785 = _S2541 / bounds_stride_10;
    float2  mm1_115 = *(bounds_10 + int(_S2785));
    longlong _S2786 = _S2542 / bounds_stride_10;
    float2  * _S2787 = bounds_10 + int(_S2786);
    float _S2788 = mm0_115.x;
    float _S2789 = mm1_115.x;
    float _S2790 = (*_S2787).x;
    float3  _S2791 = make_float3 (pSH12_z_6) * make_float3 (_S2788 + (mm0_115.y - _S2788) * (float(*_S2548) * 0.00392156885936856f), _S2789 + (mm1_115.y - _S2789) * (float(*_S2550) * 0.00392156885936856f), _S2790 + ((*_S2787).y - _S2790) * (float(*_S2552) * 0.00392156885936856f));
    longlong _S2792 = _S2554 / bounds_stride_10;
    float2  mm0_116 = *(bounds_10 + int(_S2792));
    longlong _S2793 = _S2555 / bounds_stride_10;
    float2  mm1_116 = *(bounds_10 + int(_S2793));
    longlong _S2794 = _S2556 / bounds_stride_10;
    float2  * _S2795 = bounds_10 + int(_S2794);
    float _S2796 = mm0_116.x;
    float _S2797 = mm1_116.x;
    float _S2798 = (*_S2795).x;
    float3  _S2799 = _S2791 + make_float3 (pSH13_z_4) * make_float3 (_S2796 + (mm0_116.y - _S2796) * (float(*_S2562) * 0.00392156885936856f), _S2797 + (mm1_116.y - _S2797) * (float(*_S2564) * 0.00392156885936856f), _S2798 + ((*_S2795).y - _S2798) * (float(*_S2566) * 0.00392156885936856f));
    longlong _S2800 = _S2526 / bounds_stride_10;
    float2  mm0_117 = *(bounds_10 + int(_S2800));
    longlong _S2801 = _S2527 / bounds_stride_10;
    float2  mm1_117 = *(bounds_10 + int(_S2801));
    longlong _S2802 = _S2528 / bounds_stride_10;
    float2  * _S2803 = bounds_10 + int(_S2802);
    float _S2804 = mm0_117.x;
    float _S2805 = mm1_117.x;
    float _S2806 = (*_S2803).x;
    float3  _S2807 = _S2799 + make_float3 (pSH11_z_4) * make_float3 (_S2804 + (mm0_117.y - _S2804) * (float(*_S2534) * 0.00392156885936856f), _S2805 + (mm1_117.y - _S2805) * (float(*_S2536) * 0.00392156885936856f), _S2806 + ((*_S2803).y - _S2806) * (float(*_S2538) * 0.00392156885936856f));
    longlong _S2808 = _S2568 / bounds_stride_10;
    float2  mm0_118 = *(bounds_10 + int(_S2808));
    longlong _S2809 = _S2569 / bounds_stride_10;
    float2  mm1_118 = *(bounds_10 + int(_S2809));
    longlong _S2810 = _S2570 / bounds_stride_10;
    float2  * _S2811 = bounds_10 + int(_S2810);
    float _S2812 = mm0_118.x;
    float _S2813 = mm1_118.x;
    float _S2814 = (*_S2811).x;
    float3  _S2815 = _S2807 + make_float3 (pSH14_z_4) * make_float3 (_S2812 + (mm0_118.y - _S2812) * (float(*_S2576) * 0.00392156885936856f), _S2813 + (mm1_118.y - _S2813) * (float(*_S2578) * 0.00392156885936856f), _S2814 + ((*_S2811).y - _S2814) * (float(*_S2580) * 0.00392156885936856f));
    longlong _S2816 = _S2512 / bounds_stride_10;
    float2  mm0_119 = *(bounds_10 + int(_S2816));
    longlong _S2817 = _S2513 / bounds_stride_10;
    float2  mm1_119 = *(bounds_10 + int(_S2817));
    longlong _S2818 = _S2514 / bounds_stride_10;
    float2  * _S2819 = bounds_10 + int(_S2818);
    float _S2820 = mm0_119.x;
    float _S2821 = mm1_119.x;
    float _S2822 = (*_S2819).x;
    float3  dir_n_20 = make_float3 (x_37, y_34, z_34);
    float3  v_dir_n_36 = make_float3 (v_x_27, v_y_27, v_z_24 + dot_0(_S2595, _S2815 + make_float3 (pSH10_z_4) * make_float3 (_S2820 + (mm0_119.y - _S2820) * (float(*_S2520) * 0.00392156885936856f), _S2821 + (mm1_119.y - _S2821) * (float(*_S2522) * 0.00392156885936856f), _S2822 + ((*_S2819).y - _S2822) * (float(*_S2524) * 0.00392156885936856f))));
    float3  v_viewdir_63 = v_viewdir_62 + (v_dir_n_36 - make_float3 (dot_0(v_dir_n_36, dir_n_20)) * dir_n_20) * make_float3 (inv_norm_35);
    Matrix<float, 3, 3>  _S2823 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S2824;
    (&_S2824)->primal_0 = _S2381;
    (&_S2824)->differential_0 = _S2823;
    float3  _S2825 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S2826;
    (&_S2826)->primal_0 = t_40;
    (&_S2826)->differential_0 = _S2825;
    s_bwd_prop_mul_0(&_S2824, &_S2826, v_viewdir_63);
    Matrix<float, 3, 3>  _S2827 = transpose_0(_S2824.differential_0);
    *v_mean_26 = *v_mean_26 + v_viewdir_63;
    *v_R_26 = *v_R_26 + _S2827;
    *v_t_26 = *v_t_26 + _S2826.differential_0;
    return;
}

inline __device__ void sh3_to_color_q8_vjp_atomic(float3  mean_41, Matrix<float, 3, 3>  R_41, float3  t_41, float3  coeff_dc_46, uchar * packed_11, float2  * bounds_11, longlong base_11, longlong bounds_stride_11, longlong pair_pitch_11, float3  v_colors_28, float3  * v_coeff_dc_27, float3  * v_coeffs_27, float3  * v_mean_27, Matrix<float, 3, 3>  * v_R_27, float3  * v_t_27)
{
    Matrix<float, 3, 3>  _S2828 = transpose_0(R_41);
    float3  _S2829 = mean_41 + mul_0(_S2828, t_41);
    float3  colors_32 = make_float3 (0.282094806432724f) * coeff_dc_46;
    float _S2830 = _S2829.x;
    float _S2831 = _S2829.y;
    float _S2832 = _S2829.z;
    float inv_norm_36 = (F32_rsqrt((_S2830 * _S2830 + _S2831 * _S2831 + _S2832 * _S2832)));
    float x_38 = _S2830 * inv_norm_36;
    float y_35 = _S2831 * inv_norm_36;
    float z_35 = _S2832 * inv_norm_36;
    float _S2833 = - y_35;
    int pair_8 = int((I64_min((pair_pitch_11), (1LL))));
    longlong pitch_8 = pair_pitch_11 + longlong(int(1) - pair_8);
    longlong _S2834 = base_11 + longlong(int(0) >> pair_8) * pitch_8 + longlong(int(0) & pair_8);
    longlong _S2835 = base_11 + longlong(int(1) >> pair_8) * pitch_8 + longlong(int(1) & pair_8);
    longlong _S2836 = base_11 + longlong(int(2) >> pair_8) * pitch_8 + longlong(int(2) & pair_8);
    longlong _S2837 = _S2834 / bounds_stride_11;
    float2  mm0_120 = *(bounds_11 + int(_S2837));
    longlong _S2838 = _S2835 / bounds_stride_11;
    float2  mm1_120 = *(bounds_11 + int(_S2838));
    longlong _S2839 = _S2836 / bounds_stride_11;
    float2  * _S2840 = bounds_11 + int(_S2839);
    float _S2841 = mm0_120.x;
    uchar * _S2842 = packed_11 + _S2834;
    float _S2843 = mm1_120.x;
    uchar * _S2844 = packed_11 + _S2835;
    float _S2845 = (*_S2840).x;
    uchar * _S2846 = packed_11 + _S2836;
    float3  _S2847 = make_float3 (_S2833) * make_float3 (_S2841 + (mm0_120.y - _S2841) * (float(*_S2842) * 0.00392156885936856f), _S2843 + (mm1_120.y - _S2843) * (float(*_S2844) * 0.00392156885936856f), _S2845 + ((*_S2840).y - _S2845) * (float(*_S2846) * 0.00392156885936856f));
    longlong _S2848 = base_11 + longlong(int(3) >> pair_8) * pitch_8 + longlong(int(3) & pair_8);
    longlong _S2849 = base_11 + longlong(int(4) >> pair_8) * pitch_8 + longlong(int(4) & pair_8);
    longlong _S2850 = base_11 + longlong(int(5) >> pair_8) * pitch_8 + longlong(int(5) & pair_8);
    longlong _S2851 = _S2848 / bounds_stride_11;
    float2  mm0_121 = *(bounds_11 + int(_S2851));
    longlong _S2852 = _S2849 / bounds_stride_11;
    float2  mm1_121 = *(bounds_11 + int(_S2852));
    longlong _S2853 = _S2850 / bounds_stride_11;
    float2  * _S2854 = bounds_11 + int(_S2853);
    float _S2855 = mm0_121.x;
    uchar * _S2856 = packed_11 + _S2848;
    float _S2857 = mm1_121.x;
    uchar * _S2858 = packed_11 + _S2849;
    float _S2859 = (*_S2854).x;
    uchar * _S2860 = packed_11 + _S2850;
    float3  _S2861 = _S2847 + make_float3 (z_35) * make_float3 (_S2855 + (mm0_121.y - _S2855) * (float(*_S2856) * 0.00392156885936856f), _S2857 + (mm1_121.y - _S2857) * (float(*_S2858) * 0.00392156885936856f), _S2859 + ((*_S2854).y - _S2859) * (float(*_S2860) * 0.00392156885936856f));
    longlong _S2862 = base_11 + longlong(int(6) >> pair_8) * pitch_8 + longlong(int(6) & pair_8);
    longlong _S2863 = base_11 + longlong(int(7) >> pair_8) * pitch_8 + longlong(int(7) & pair_8);
    longlong _S2864 = base_11 + longlong(int(8) >> pair_8) * pitch_8 + longlong(int(8) & pair_8);
    longlong _S2865 = _S2862 / bounds_stride_11;
    float2  mm0_122 = *(bounds_11 + int(_S2865));
    longlong _S2866 = _S2863 / bounds_stride_11;
    float2  mm1_122 = *(bounds_11 + int(_S2866));
    longlong _S2867 = _S2864 / bounds_stride_11;
    float2  * _S2868 = bounds_11 + int(_S2867);
    float _S2869 = mm0_122.x;
    uchar * _S2870 = packed_11 + _S2862;
    float _S2871 = mm1_122.x;
    uchar * _S2872 = packed_11 + _S2863;
    float _S2873 = (*_S2868).x;
    uchar * _S2874 = packed_11 + _S2864;
    float3  colors_33 = colors_32 + make_float3 (0.48860251903533936f) * (_S2861 - make_float3 (x_38) * make_float3 (_S2869 + (mm0_122.y - _S2869) * (float(*_S2870) * 0.00392156885936856f), _S2871 + (mm1_122.y - _S2871) * (float(*_S2872) * 0.00392156885936856f), _S2873 + ((*_S2868).y - _S2873) * (float(*_S2874) * 0.00392156885936856f)));
    float z2_17 = z_35 * z_35;
    float fTmp0B_27 = -1.09254848957061768f * z_35;
    float fC1_17 = x_38 * x_38 - y_35 * y_35;
    float _S2875 = 2.0f * x_38;
    float fS1_17 = _S2875 * y_35;
    float pSH6_23 = 0.94617468118667603f * z2_17 - 0.31539157032966614f;
    float pSH7_20 = fTmp0B_27 * x_38;
    float pSH5_20 = fTmp0B_27 * y_35;
    float pSH8_20 = 0.54627424478530884f * fC1_17;
    float pSH4_20 = 0.54627424478530884f * fS1_17;
    longlong _S2876 = base_11 + longlong(int(9) >> pair_8) * pitch_8 + longlong(int(9) & pair_8);
    longlong _S2877 = base_11 + longlong(int(10) >> pair_8) * pitch_8 + longlong(int(10) & pair_8);
    longlong _S2878 = base_11 + longlong(int(11) >> pair_8) * pitch_8 + longlong(int(11) & pair_8);
    longlong _S2879 = _S2876 / bounds_stride_11;
    float2  mm0_123 = *(bounds_11 + int(_S2879));
    longlong _S2880 = _S2877 / bounds_stride_11;
    float2  mm1_123 = *(bounds_11 + int(_S2880));
    longlong _S2881 = _S2878 / bounds_stride_11;
    float2  * _S2882 = bounds_11 + int(_S2881);
    float _S2883 = mm0_123.x;
    uchar * _S2884 = packed_11 + _S2876;
    float _S2885 = mm1_123.x;
    uchar * _S2886 = packed_11 + _S2877;
    float _S2887 = (*_S2882).x;
    uchar * _S2888 = packed_11 + _S2878;
    float3  _S2889 = make_float3 (pSH4_20) * make_float3 (_S2883 + (mm0_123.y - _S2883) * (float(*_S2884) * 0.00392156885936856f), _S2885 + (mm1_123.y - _S2885) * (float(*_S2886) * 0.00392156885936856f), _S2887 + ((*_S2882).y - _S2887) * (float(*_S2888) * 0.00392156885936856f));
    longlong _S2890 = base_11 + longlong(int(12) >> pair_8) * pitch_8 + longlong(int(12) & pair_8);
    longlong _S2891 = base_11 + longlong(int(13) >> pair_8) * pitch_8 + longlong(int(13) & pair_8);
    longlong _S2892 = base_11 + longlong(int(14) >> pair_8) * pitch_8 + longlong(int(14) & pair_8);
    longlong _S2893 = _S2890 / bounds_stride_11;
    float2  mm0_124 = *(bounds_11 + int(_S2893));
    longlong _S2894 = _S2891 / bounds_stride_11;
    float2  mm1_124 = *(bounds_11 + int(_S2894));
    longlong _S2895 = _S2892 / bounds_stride_11;
    float2  * _S2896 = bounds_11 + int(_S2895);
    float _S2897 = mm0_124.x;
    uchar * _S2898 = packed_11 + _S2890;
    float _S2899 = mm1_124.x;
    uchar * _S2900 = packed_11 + _S2891;
    float _S2901 = (*_S2896).x;
    uchar * _S2902 = packed_11 + _S2892;
    float3  _S2903 = _S2889 + make_float3 (pSH5_20) * make_float3 (_S2897 + (mm0_124.y - _S2897) * (float(*_S2898) * 0.00392156885936856f), _S2899 + (mm1_124.y - _S2899) * (float(*_S2900) * 0.00392156885936856f), _S2901 + ((*_S2896).y - _S2901) * (float(*_S2902) * 0.00392156885936856f));
    longlong _S2904 = base_11 + longlong(int(15) >> pair_8) * pitch_8 + longlong(int(15) & pair_8);
    longlong _S2905 = base_11 + longlong(int(16) >> pair_8) * pitch_8 + longlong(int(16) & pair_8);
    longlong _S2906 = base_11 + longlong(int(17) >> pair_8) * pitch_8 + longlong(int(17) & pair_8);
    longlong _S2907 = _S2904 / bounds_stride_11;
    float2  mm0_125 = *(bounds_11 + int(_S2907));
    longlong _S2908 = _S2905 / bounds_stride_11;
    float2  mm1_125 = *(bounds_11 + int(_S2908));
    longlong _S2909 = _S2906 / bounds_stride_11;
    float2  * _S2910 = bounds_11 + int(_S2909);
    float _S2911 = mm0_125.x;
    uchar * _S2912 = packed_11 + _S2904;
    float _S2913 = mm1_125.x;
    uchar * _S2914 = packed_11 + _S2905;
    float _S2915 = (*_S2910).x;
    uchar * _S2916 = packed_11 + _S2906;
    float3  _S2917 = _S2903 + make_float3 (pSH6_23) * make_float3 (_S2911 + (mm0_125.y - _S2911) * (float(*_S2912) * 0.00392156885936856f), _S2913 + (mm1_125.y - _S2913) * (float(*_S2914) * 0.00392156885936856f), _S2915 + ((*_S2910).y - _S2915) * (float(*_S2916) * 0.00392156885936856f));
    longlong _S2918 = base_11 + longlong(int(18) >> pair_8) * pitch_8 + longlong(int(18) & pair_8);
    longlong _S2919 = base_11 + longlong(int(19) >> pair_8) * pitch_8 + longlong(int(19) & pair_8);
    longlong _S2920 = base_11 + longlong(int(20) >> pair_8) * pitch_8 + longlong(int(20) & pair_8);
    longlong _S2921 = _S2918 / bounds_stride_11;
    float2  mm0_126 = *(bounds_11 + int(_S2921));
    longlong _S2922 = _S2919 / bounds_stride_11;
    float2  mm1_126 = *(bounds_11 + int(_S2922));
    longlong _S2923 = _S2920 / bounds_stride_11;
    float2  * _S2924 = bounds_11 + int(_S2923);
    float _S2925 = mm0_126.x;
    uchar * _S2926 = packed_11 + _S2918;
    float _S2927 = mm1_126.x;
    uchar * _S2928 = packed_11 + _S2919;
    float _S2929 = (*_S2924).x;
    uchar * _S2930 = packed_11 + _S2920;
    float3  _S2931 = _S2917 + make_float3 (pSH7_20) * make_float3 (_S2925 + (mm0_126.y - _S2925) * (float(*_S2926) * 0.00392156885936856f), _S2927 + (mm1_126.y - _S2927) * (float(*_S2928) * 0.00392156885936856f), _S2929 + ((*_S2924).y - _S2929) * (float(*_S2930) * 0.00392156885936856f));
    longlong _S2932 = base_11 + longlong(int(21) >> pair_8) * pitch_8 + longlong(int(21) & pair_8);
    longlong _S2933 = base_11 + longlong(int(22) >> pair_8) * pitch_8 + longlong(int(22) & pair_8);
    longlong _S2934 = base_11 + longlong(int(23) >> pair_8) * pitch_8 + longlong(int(23) & pair_8);
    longlong _S2935 = _S2932 / bounds_stride_11;
    float2  mm0_127 = *(bounds_11 + int(_S2935));
    longlong _S2936 = _S2933 / bounds_stride_11;
    float2  mm1_127 = *(bounds_11 + int(_S2936));
    longlong _S2937 = _S2934 / bounds_stride_11;
    float2  * _S2938 = bounds_11 + int(_S2937);
    float _S2939 = mm0_127.x;
    uchar * _S2940 = packed_11 + _S2932;
    float _S2941 = mm1_127.x;
    uchar * _S2942 = packed_11 + _S2933;
    float _S2943 = (*_S2938).x;
    uchar * _S2944 = packed_11 + _S2934;
    float3  colors_34 = colors_33 + (_S2931 + make_float3 (pSH8_20) * make_float3 (_S2939 + (mm0_127.y - _S2939) * (float(*_S2940) * 0.00392156885936856f), _S2941 + (mm1_127.y - _S2941) * (float(*_S2942) * 0.00392156885936856f), _S2943 + ((*_S2938).y - _S2943) * (float(*_S2944) * 0.00392156885936856f)));
    float fTmp0C_17 = -2.28522896766662598f * z2_17 + 0.4570457935333252f;
    float fTmp1B_17 = 1.44530570507049561f * z_35;
    float pSH12_15 = z_35 * (1.86588168144226074f * z2_17 - 1.11952900886535645f);
    float pSH13_12 = fTmp0C_17 * x_38;
    float pSH11_12 = fTmp0C_17 * y_35;
    float pSH14_12 = fTmp1B_17 * fC1_17;
    float pSH10_12 = fTmp1B_17 * fS1_17;
    float pSH15_12 = -0.59004360437393188f * (x_38 * fC1_17 - y_35 * fS1_17);
    float pSH9_12 = -0.59004360437393188f * (x_38 * fS1_17 + y_35 * fC1_17);
    longlong _S2945 = base_11 + longlong(int(24) >> pair_8) * pitch_8 + longlong(int(24) & pair_8);
    longlong _S2946 = base_11 + longlong(int(25) >> pair_8) * pitch_8 + longlong(int(25) & pair_8);
    longlong _S2947 = base_11 + longlong(int(26) >> pair_8) * pitch_8 + longlong(int(26) & pair_8);
    longlong _S2948 = _S2945 / bounds_stride_11;
    float2  mm0_128 = *(bounds_11 + int(_S2948));
    longlong _S2949 = _S2946 / bounds_stride_11;
    float2  mm1_128 = *(bounds_11 + int(_S2949));
    longlong _S2950 = _S2947 / bounds_stride_11;
    float2  * _S2951 = bounds_11 + int(_S2950);
    float _S2952 = mm0_128.x;
    uchar * _S2953 = packed_11 + _S2945;
    float _S2954 = mm1_128.x;
    uchar * _S2955 = packed_11 + _S2946;
    float _S2956 = (*_S2951).x;
    uchar * _S2957 = packed_11 + _S2947;
    float3  _S2958 = make_float3 (pSH9_12) * make_float3 (_S2952 + (mm0_128.y - _S2952) * (float(*_S2953) * 0.00392156885936856f), _S2954 + (mm1_128.y - _S2954) * (float(*_S2955) * 0.00392156885936856f), _S2956 + ((*_S2951).y - _S2956) * (float(*_S2957) * 0.00392156885936856f));
    longlong _S2959 = base_11 + longlong(int(27) >> pair_8) * pitch_8 + longlong(int(27) & pair_8);
    longlong _S2960 = base_11 + longlong(int(28) >> pair_8) * pitch_8 + longlong(int(28) & pair_8);
    longlong _S2961 = base_11 + longlong(int(29) >> pair_8) * pitch_8 + longlong(int(29) & pair_8);
    longlong _S2962 = _S2959 / bounds_stride_11;
    float2  mm0_129 = *(bounds_11 + int(_S2962));
    longlong _S2963 = _S2960 / bounds_stride_11;
    float2  mm1_129 = *(bounds_11 + int(_S2963));
    longlong _S2964 = _S2961 / bounds_stride_11;
    float2  * _S2965 = bounds_11 + int(_S2964);
    float _S2966 = mm0_129.x;
    uchar * _S2967 = packed_11 + _S2959;
    float _S2968 = mm1_129.x;
    uchar * _S2969 = packed_11 + _S2960;
    float _S2970 = (*_S2965).x;
    uchar * _S2971 = packed_11 + _S2961;
    float3  _S2972 = _S2958 + make_float3 (pSH10_12) * make_float3 (_S2966 + (mm0_129.y - _S2966) * (float(*_S2967) * 0.00392156885936856f), _S2968 + (mm1_129.y - _S2968) * (float(*_S2969) * 0.00392156885936856f), _S2970 + ((*_S2965).y - _S2970) * (float(*_S2971) * 0.00392156885936856f));
    longlong _S2973 = base_11 + longlong(int(30) >> pair_8) * pitch_8 + longlong(int(30) & pair_8);
    longlong _S2974 = base_11 + longlong(int(31) >> pair_8) * pitch_8 + longlong(int(31) & pair_8);
    longlong _S2975 = base_11 + longlong(int(32) >> pair_8) * pitch_8 + longlong(int(32) & pair_8);
    longlong _S2976 = _S2973 / bounds_stride_11;
    float2  mm0_130 = *(bounds_11 + int(_S2976));
    longlong _S2977 = _S2974 / bounds_stride_11;
    float2  mm1_130 = *(bounds_11 + int(_S2977));
    longlong _S2978 = _S2975 / bounds_stride_11;
    float2  * _S2979 = bounds_11 + int(_S2978);
    float _S2980 = mm0_130.x;
    uchar * _S2981 = packed_11 + _S2973;
    float _S2982 = mm1_130.x;
    uchar * _S2983 = packed_11 + _S2974;
    float _S2984 = (*_S2979).x;
    uchar * _S2985 = packed_11 + _S2975;
    float3  _S2986 = _S2972 + make_float3 (pSH11_12) * make_float3 (_S2980 + (mm0_130.y - _S2980) * (float(*_S2981) * 0.00392156885936856f), _S2982 + (mm1_130.y - _S2982) * (float(*_S2983) * 0.00392156885936856f), _S2984 + ((*_S2979).y - _S2984) * (float(*_S2985) * 0.00392156885936856f));
    longlong _S2987 = base_11 + longlong(int(33) >> pair_8) * pitch_8 + longlong(int(33) & pair_8);
    longlong _S2988 = base_11 + longlong(int(34) >> pair_8) * pitch_8 + longlong(int(34) & pair_8);
    longlong _S2989 = base_11 + longlong(int(35) >> pair_8) * pitch_8 + longlong(int(35) & pair_8);
    longlong _S2990 = _S2987 / bounds_stride_11;
    float2  mm0_131 = *(bounds_11 + int(_S2990));
    longlong _S2991 = _S2988 / bounds_stride_11;
    float2  mm1_131 = *(bounds_11 + int(_S2991));
    longlong _S2992 = _S2989 / bounds_stride_11;
    float2  * _S2993 = bounds_11 + int(_S2992);
    float _S2994 = mm0_131.x;
    uchar * _S2995 = packed_11 + _S2987;
    float _S2996 = mm1_131.x;
    uchar * _S2997 = packed_11 + _S2988;
    float _S2998 = (*_S2993).x;
    uchar * _S2999 = packed_11 + _S2989;
    float3  _S3000 = _S2986 + make_float3 (pSH12_15) * make_float3 (_S2994 + (mm0_131.y - _S2994) * (float(*_S2995) * 0.00392156885936856f), _S2996 + (mm1_131.y - _S2996) * (float(*_S2997) * 0.00392156885936856f), _S2998 + ((*_S2993).y - _S2998) * (float(*_S2999) * 0.00392156885936856f));
    longlong _S3001 = base_11 + longlong(int(36) >> pair_8) * pitch_8 + longlong(int(36) & pair_8);
    longlong _S3002 = base_11 + longlong(int(37) >> pair_8) * pitch_8 + longlong(int(37) & pair_8);
    longlong _S3003 = base_11 + longlong(int(38) >> pair_8) * pitch_8 + longlong(int(38) & pair_8);
    longlong _S3004 = _S3001 / bounds_stride_11;
    float2  mm0_132 = *(bounds_11 + int(_S3004));
    longlong _S3005 = _S3002 / bounds_stride_11;
    float2  mm1_132 = *(bounds_11 + int(_S3005));
    longlong _S3006 = _S3003 / bounds_stride_11;
    float2  * _S3007 = bounds_11 + int(_S3006);
    float _S3008 = mm0_132.x;
    uchar * _S3009 = packed_11 + _S3001;
    float _S3010 = mm1_132.x;
    uchar * _S3011 = packed_11 + _S3002;
    float _S3012 = (*_S3007).x;
    uchar * _S3013 = packed_11 + _S3003;
    float3  _S3014 = _S3000 + make_float3 (pSH13_12) * make_float3 (_S3008 + (mm0_132.y - _S3008) * (float(*_S3009) * 0.00392156885936856f), _S3010 + (mm1_132.y - _S3010) * (float(*_S3011) * 0.00392156885936856f), _S3012 + ((*_S3007).y - _S3012) * (float(*_S3013) * 0.00392156885936856f));
    longlong _S3015 = base_11 + longlong(int(39) >> pair_8) * pitch_8 + longlong(int(39) & pair_8);
    longlong _S3016 = base_11 + longlong(int(40) >> pair_8) * pitch_8 + longlong(int(40) & pair_8);
    longlong _S3017 = base_11 + longlong(int(41) >> pair_8) * pitch_8 + longlong(int(41) & pair_8);
    longlong _S3018 = _S3015 / bounds_stride_11;
    float2  mm0_133 = *(bounds_11 + int(_S3018));
    longlong _S3019 = _S3016 / bounds_stride_11;
    float2  mm1_133 = *(bounds_11 + int(_S3019));
    longlong _S3020 = _S3017 / bounds_stride_11;
    float2  * _S3021 = bounds_11 + int(_S3020);
    float _S3022 = mm0_133.x;
    uchar * _S3023 = packed_11 + _S3015;
    float _S3024 = mm1_133.x;
    uchar * _S3025 = packed_11 + _S3016;
    float _S3026 = (*_S3021).x;
    uchar * _S3027 = packed_11 + _S3017;
    float3  _S3028 = _S3014 + make_float3 (pSH14_12) * make_float3 (_S3022 + (mm0_133.y - _S3022) * (float(*_S3023) * 0.00392156885936856f), _S3024 + (mm1_133.y - _S3024) * (float(*_S3025) * 0.00392156885936856f), _S3026 + ((*_S3021).y - _S3026) * (float(*_S3027) * 0.00392156885936856f));
    longlong _S3029 = base_11 + longlong(int(42) >> pair_8) * pitch_8 + longlong(int(42) & pair_8);
    longlong _S3030 = base_11 + longlong(int(43) >> pair_8) * pitch_8 + longlong(int(43) & pair_8);
    longlong _S3031 = base_11 + longlong(int(44) >> pair_8) * pitch_8 + longlong(int(44) & pair_8);
    longlong _S3032 = _S3029 / bounds_stride_11;
    float2  mm0_134 = *(bounds_11 + int(_S3032));
    longlong _S3033 = _S3030 / bounds_stride_11;
    float2  mm1_134 = *(bounds_11 + int(_S3033));
    longlong _S3034 = _S3031 / bounds_stride_11;
    float2  * _S3035 = bounds_11 + int(_S3034);
    float _S3036 = mm0_134.x;
    uchar * _S3037 = packed_11 + _S3029;
    float _S3038 = mm1_134.x;
    uchar * _S3039 = packed_11 + _S3030;
    float _S3040 = (*_S3035).x;
    uchar * _S3041 = packed_11 + _S3031;
    float3  colors_35 = colors_34 + (_S3028 + make_float3 (pSH15_12) * make_float3 (_S3036 + (mm0_134.y - _S3036) * (float(*_S3037) * 0.00392156885936856f), _S3038 + (mm1_134.y - _S3038) * (float(*_S3039) * 0.00392156885936856f), _S3040 + ((*_S3035).y - _S3040) * (float(*_S3041) * 0.00392156885936856f)));
    float3  _S3042 = v_colors_28 * make_float3 (float((colors_35.x) >= -0.5f), float((colors_35.y) >= -0.5f), float((colors_35.z) >= -0.5f));
    float3  v_viewdir_64 = {};
    *v_coeff_dc_27 = *v_coeff_dc_27 + make_float3 (0.282094806432724f) * _S3042;
    float3  temp_211 = make_float3 (-0.48860251903533936f * y_35) * _S3042;
    float _S3043 = dot_0(temp_211, temp_211);
    bool _S3044;
    if((F32_isfinite((_S3043))))
    {
        _S3044 = _S3043 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3045 = v_coeffs_27 + int(0);
        float _S3046 = atomicAdd(&(_S3045->x), temp_211.x);
        float _S3047 = atomicAdd(&(_S3045->y), temp_211.y);
        float _S3048 = atomicAdd(&(_S3045->z), temp_211.z);
    }
    float3  temp_212 = make_float3 (0.48860251903533936f * z_35) * _S3042;
    float _S3049 = dot_0(temp_212, temp_212);
    if((F32_isfinite((_S3049))))
    {
        _S3044 = _S3049 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3050 = v_coeffs_27 + int(1);
        float _S3051 = atomicAdd(&(_S3050->x), temp_212.x);
        float _S3052 = atomicAdd(&(_S3050->y), temp_212.y);
        float _S3053 = atomicAdd(&(_S3050->z), temp_212.z);
    }
    float3  temp_213 = make_float3 (-0.48860251903533936f * x_38) * _S3042;
    float _S3054 = dot_0(temp_213, temp_213);
    if((F32_isfinite((_S3054))))
    {
        _S3044 = _S3054 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3055 = v_coeffs_27 + int(2);
        float _S3056 = atomicAdd(&(_S3055->x), temp_213.x);
        float _S3057 = atomicAdd(&(_S3055->y), temp_213.y);
        float _S3058 = atomicAdd(&(_S3055->z), temp_213.z);
    }
    longlong _S3059 = _S2862 / bounds_stride_11;
    float2  mm0_135 = *(bounds_11 + int(_S3059));
    longlong _S3060 = _S2863 / bounds_stride_11;
    float2  mm1_135 = *(bounds_11 + int(_S3060));
    longlong _S3061 = _S2864 / bounds_stride_11;
    float2  * _S3062 = bounds_11 + int(_S3061);
    float _S3063 = mm0_135.x;
    float _S3064 = mm1_135.x;
    float _S3065 = (*_S3062).x;
    float _S3066 = -0.48860251903533936f * dot_0(make_float3 (_S3063 + (mm0_135.y - _S3063) * (float(*_S2870) * 0.00392156885936856f), _S3064 + (mm1_135.y - _S3064) * (float(*_S2872) * 0.00392156885936856f), _S3065 + ((*_S3062).y - _S3065) * (float(*_S2874) * 0.00392156885936856f)), _S3042);
    longlong _S3067 = _S2834 / bounds_stride_11;
    float2  mm0_136 = *(bounds_11 + int(_S3067));
    longlong _S3068 = _S2835 / bounds_stride_11;
    float2  mm1_136 = *(bounds_11 + int(_S3068));
    longlong _S3069 = _S2836 / bounds_stride_11;
    float2  * _S3070 = bounds_11 + int(_S3069);
    float _S3071 = mm0_136.x;
    float _S3072 = mm1_136.x;
    float _S3073 = (*_S3070).x;
    float _S3074 = -0.48860251903533936f * dot_0(make_float3 (_S3071 + (mm0_136.y - _S3071) * (float(*_S2842) * 0.00392156885936856f), _S3072 + (mm1_136.y - _S3072) * (float(*_S2844) * 0.00392156885936856f), _S3073 + ((*_S3070).y - _S3073) * (float(*_S2846) * 0.00392156885936856f)), _S3042);
    longlong _S3075 = _S2848 / bounds_stride_11;
    float2  mm0_137 = *(bounds_11 + int(_S3075));
    longlong _S3076 = _S2849 / bounds_stride_11;
    float2  mm1_137 = *(bounds_11 + int(_S3076));
    longlong _S3077 = _S2850 / bounds_stride_11;
    float2  * _S3078 = bounds_11 + int(_S3077);
    float _S3079 = mm0_137.x;
    float _S3080 = mm1_137.x;
    float _S3081 = (*_S3078).x;
    float _S3082 = 0.48860251903533936f * dot_0(make_float3 (_S3079 + (mm0_137.y - _S3079) * (float(*_S2856) * 0.00392156885936856f), _S3080 + (mm1_137.y - _S3080) * (float(*_S2858) * 0.00392156885936856f), _S3081 + ((*_S3078).y - _S3081) * (float(*_S2860) * 0.00392156885936856f)), _S3042);
    float3  temp_214 = make_float3 (pSH4_20) * _S3042;
    float _S3083 = dot_0(temp_214, temp_214);
    if((F32_isfinite((_S3083))))
    {
        _S3044 = _S3083 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3084 = v_coeffs_27 + int(3);
        float _S3085 = atomicAdd(&(_S3084->x), temp_214.x);
        float _S3086 = atomicAdd(&(_S3084->y), temp_214.y);
        float _S3087 = atomicAdd(&(_S3084->z), temp_214.z);
    }
    float3  temp_215 = make_float3 (pSH5_20) * _S3042;
    float _S3088 = dot_0(temp_215, temp_215);
    if((F32_isfinite((_S3088))))
    {
        _S3044 = _S3088 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3089 = v_coeffs_27 + int(4);
        float _S3090 = atomicAdd(&(_S3089->x), temp_215.x);
        float _S3091 = atomicAdd(&(_S3089->y), temp_215.y);
        float _S3092 = atomicAdd(&(_S3089->z), temp_215.z);
    }
    float3  temp_216 = make_float3 (pSH6_23) * _S3042;
    float _S3093 = dot_0(temp_216, temp_216);
    if((F32_isfinite((_S3093))))
    {
        _S3044 = _S3093 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3094 = v_coeffs_27 + int(5);
        float _S3095 = atomicAdd(&(_S3094->x), temp_216.x);
        float _S3096 = atomicAdd(&(_S3094->y), temp_216.y);
        float _S3097 = atomicAdd(&(_S3094->z), temp_216.z);
    }
    float3  temp_217 = make_float3 (pSH7_20) * _S3042;
    float _S3098 = dot_0(temp_217, temp_217);
    if((F32_isfinite((_S3098))))
    {
        _S3044 = _S3098 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3099 = v_coeffs_27 + int(6);
        float _S3100 = atomicAdd(&(_S3099->x), temp_217.x);
        float _S3101 = atomicAdd(&(_S3099->y), temp_217.y);
        float _S3102 = atomicAdd(&(_S3099->z), temp_217.z);
    }
    float3  temp_218 = make_float3 (pSH8_20) * _S3042;
    float _S3103 = dot_0(temp_218, temp_218);
    if((F32_isfinite((_S3103))))
    {
        _S3044 = _S3103 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3104 = v_coeffs_27 + int(7);
        float _S3105 = atomicAdd(&(_S3104->x), temp_218.x);
        float _S3106 = atomicAdd(&(_S3104->y), temp_218.y);
        float _S3107 = atomicAdd(&(_S3104->z), temp_218.z);
    }
    float fC1_y_9 = -2.0f * y_35;
    float fS1_x_9 = 2.0f * y_35;
    float pSH6_z_11 = 1.89234936237335205f * z_35;
    float pSH7_z_9 = -1.09254848957061768f * x_38;
    float pSH5_z_9 = -1.09254848957061768f * y_35;
    float pSH8_x_15 = 0.54627424478530884f * _S2875;
    float pSH8_y_9 = 0.54627424478530884f * fC1_y_9;
    float pSH4_x_9 = 0.54627424478530884f * fS1_x_9;
    longlong _S3108 = _S2876 / bounds_stride_11;
    float2  mm0_138 = *(bounds_11 + int(_S3108));
    longlong _S3109 = _S2877 / bounds_stride_11;
    float2  mm1_138 = *(bounds_11 + int(_S3109));
    longlong _S3110 = _S2878 / bounds_stride_11;
    float2  * _S3111 = bounds_11 + int(_S3110);
    float _S3112 = mm0_138.x;
    float _S3113 = mm1_138.x;
    float _S3114 = (*_S3111).x;
    float3  _S3115 = make_float3 (pSH4_x_9) * make_float3 (_S3112 + (mm0_138.y - _S3112) * (float(*_S2884) * 0.00392156885936856f), _S3113 + (mm1_138.y - _S3113) * (float(*_S2886) * 0.00392156885936856f), _S3114 + ((*_S3111).y - _S3114) * (float(*_S2888) * 0.00392156885936856f));
    longlong _S3116 = _S2932 / bounds_stride_11;
    float2  mm0_139 = *(bounds_11 + int(_S3116));
    longlong _S3117 = _S2933 / bounds_stride_11;
    float2  mm1_139 = *(bounds_11 + int(_S3117));
    longlong _S3118 = _S2934 / bounds_stride_11;
    float2  * _S3119 = bounds_11 + int(_S3118);
    float _S3120 = mm0_139.x;
    float _S3121 = mm1_139.x;
    float _S3122 = (*_S3119).x;
    float3  _S3123 = _S3115 + make_float3 (pSH8_x_15) * make_float3 (_S3120 + (mm0_139.y - _S3120) * (float(*_S2940) * 0.00392156885936856f), _S3121 + (mm1_139.y - _S3121) * (float(*_S2942) * 0.00392156885936856f), _S3122 + ((*_S3119).y - _S3122) * (float(*_S2944) * 0.00392156885936856f));
    longlong _S3124 = _S2918 / bounds_stride_11;
    float2  mm0_140 = *(bounds_11 + int(_S3124));
    longlong _S3125 = _S2919 / bounds_stride_11;
    float2  mm1_140 = *(bounds_11 + int(_S3125));
    longlong _S3126 = _S2920 / bounds_stride_11;
    float2  * _S3127 = bounds_11 + int(_S3126);
    float _S3128 = mm0_140.x;
    float _S3129 = mm1_140.x;
    float _S3130 = (*_S3127).x;
    float v_x_28 = _S3066 + dot_0(_S3042, _S3123 + make_float3 (fTmp0B_27) * make_float3 (_S3128 + (mm0_140.y - _S3128) * (float(*_S2926) * 0.00392156885936856f), _S3129 + (mm1_140.y - _S3129) * (float(*_S2928) * 0.00392156885936856f), _S3130 + ((*_S3127).y - _S3130) * (float(*_S2930) * 0.00392156885936856f)));
    longlong _S3131 = _S2876 / bounds_stride_11;
    float2  mm0_141 = *(bounds_11 + int(_S3131));
    longlong _S3132 = _S2877 / bounds_stride_11;
    float2  mm1_141 = *(bounds_11 + int(_S3132));
    longlong _S3133 = _S2878 / bounds_stride_11;
    float2  * _S3134 = bounds_11 + int(_S3133);
    float _S3135 = mm0_141.x;
    float _S3136 = mm1_141.x;
    float _S3137 = (*_S3134).x;
    float3  _S3138 = make_float3 (pSH8_x_15) * make_float3 (_S3135 + (mm0_141.y - _S3135) * (float(*_S2884) * 0.00392156885936856f), _S3136 + (mm1_141.y - _S3136) * (float(*_S2886) * 0.00392156885936856f), _S3137 + ((*_S3134).y - _S3137) * (float(*_S2888) * 0.00392156885936856f));
    longlong _S3139 = _S2932 / bounds_stride_11;
    float2  mm0_142 = *(bounds_11 + int(_S3139));
    longlong _S3140 = _S2933 / bounds_stride_11;
    float2  mm1_142 = *(bounds_11 + int(_S3140));
    longlong _S3141 = _S2934 / bounds_stride_11;
    float2  * _S3142 = bounds_11 + int(_S3141);
    float _S3143 = mm0_142.x;
    float _S3144 = mm1_142.x;
    float _S3145 = (*_S3142).x;
    float3  _S3146 = _S3138 + make_float3 (pSH8_y_9) * make_float3 (_S3143 + (mm0_142.y - _S3143) * (float(*_S2940) * 0.00392156885936856f), _S3144 + (mm1_142.y - _S3144) * (float(*_S2942) * 0.00392156885936856f), _S3145 + ((*_S3142).y - _S3145) * (float(*_S2944) * 0.00392156885936856f));
    longlong _S3147 = _S2890 / bounds_stride_11;
    float2  mm0_143 = *(bounds_11 + int(_S3147));
    longlong _S3148 = _S2891 / bounds_stride_11;
    float2  mm1_143 = *(bounds_11 + int(_S3148));
    longlong _S3149 = _S2892 / bounds_stride_11;
    float2  * _S3150 = bounds_11 + int(_S3149);
    float _S3151 = mm0_143.x;
    float _S3152 = mm1_143.x;
    float _S3153 = (*_S3150).x;
    float v_y_28 = _S3074 + dot_0(_S3042, _S3146 + make_float3 (fTmp0B_27) * make_float3 (_S3151 + (mm0_143.y - _S3151) * (float(*_S2898) * 0.00392156885936856f), _S3152 + (mm1_143.y - _S3152) * (float(*_S2900) * 0.00392156885936856f), _S3153 + ((*_S3150).y - _S3153) * (float(*_S2902) * 0.00392156885936856f)));
    longlong _S3154 = _S2904 / bounds_stride_11;
    float2  mm0_144 = *(bounds_11 + int(_S3154));
    longlong _S3155 = _S2905 / bounds_stride_11;
    float2  mm1_144 = *(bounds_11 + int(_S3155));
    longlong _S3156 = _S2906 / bounds_stride_11;
    float2  * _S3157 = bounds_11 + int(_S3156);
    float _S3158 = mm0_144.x;
    float _S3159 = mm1_144.x;
    float _S3160 = (*_S3157).x;
    float3  _S3161 = make_float3 (pSH6_z_11) * make_float3 (_S3158 + (mm0_144.y - _S3158) * (float(*_S2912) * 0.00392156885936856f), _S3159 + (mm1_144.y - _S3159) * (float(*_S2914) * 0.00392156885936856f), _S3160 + ((*_S3157).y - _S3160) * (float(*_S2916) * 0.00392156885936856f));
    longlong _S3162 = _S2918 / bounds_stride_11;
    float2  mm0_145 = *(bounds_11 + int(_S3162));
    longlong _S3163 = _S2919 / bounds_stride_11;
    float2  mm1_145 = *(bounds_11 + int(_S3163));
    longlong _S3164 = _S2920 / bounds_stride_11;
    float2  * _S3165 = bounds_11 + int(_S3164);
    float _S3166 = mm0_145.x;
    float _S3167 = mm1_145.x;
    float _S3168 = (*_S3165).x;
    float3  _S3169 = _S3161 + make_float3 (pSH7_z_9) * make_float3 (_S3166 + (mm0_145.y - _S3166) * (float(*_S2926) * 0.00392156885936856f), _S3167 + (mm1_145.y - _S3167) * (float(*_S2928) * 0.00392156885936856f), _S3168 + ((*_S3165).y - _S3168) * (float(*_S2930) * 0.00392156885936856f));
    longlong _S3170 = _S2890 / bounds_stride_11;
    float2  mm0_146 = *(bounds_11 + int(_S3170));
    longlong _S3171 = _S2891 / bounds_stride_11;
    float2  mm1_146 = *(bounds_11 + int(_S3171));
    longlong _S3172 = _S2892 / bounds_stride_11;
    float2  * _S3173 = bounds_11 + int(_S3172);
    float _S3174 = mm0_146.x;
    float _S3175 = mm1_146.x;
    float _S3176 = (*_S3173).x;
    float v_z_25 = _S3082 + dot_0(_S3042, _S3169 + make_float3 (pSH5_z_9) * make_float3 (_S3174 + (mm0_146.y - _S3174) * (float(*_S2898) * 0.00392156885936856f), _S3175 + (mm1_146.y - _S3175) * (float(*_S2900) * 0.00392156885936856f), _S3176 + ((*_S3173).y - _S3176) * (float(*_S2902) * 0.00392156885936856f)));
    float3  temp_219 = make_float3 (pSH9_12) * _S3042;
    float _S3177 = dot_0(temp_219, temp_219);
    if((F32_isfinite((_S3177))))
    {
        _S3044 = _S3177 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3178 = v_coeffs_27 + int(8);
        float _S3179 = atomicAdd(&(_S3178->x), temp_219.x);
        float _S3180 = atomicAdd(&(_S3178->y), temp_219.y);
        float _S3181 = atomicAdd(&(_S3178->z), temp_219.z);
    }
    float3  temp_220 = make_float3 (pSH10_12) * _S3042;
    float _S3182 = dot_0(temp_220, temp_220);
    if((F32_isfinite((_S3182))))
    {
        _S3044 = _S3182 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3183 = v_coeffs_27 + int(9);
        float _S3184 = atomicAdd(&(_S3183->x), temp_220.x);
        float _S3185 = atomicAdd(&(_S3183->y), temp_220.y);
        float _S3186 = atomicAdd(&(_S3183->z), temp_220.z);
    }
    float3  temp_221 = make_float3 (pSH11_12) * _S3042;
    float _S3187 = dot_0(temp_221, temp_221);
    if((F32_isfinite((_S3187))))
    {
        _S3044 = _S3187 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3188 = v_coeffs_27 + int(10);
        float _S3189 = atomicAdd(&(_S3188->x), temp_221.x);
        float _S3190 = atomicAdd(&(_S3188->y), temp_221.y);
        float _S3191 = atomicAdd(&(_S3188->z), temp_221.z);
    }
    float3  temp_222 = make_float3 (pSH12_15) * _S3042;
    float _S3192 = dot_0(temp_222, temp_222);
    if((F32_isfinite((_S3192))))
    {
        _S3044 = _S3192 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3193 = v_coeffs_27 + int(11);
        float _S3194 = atomicAdd(&(_S3193->x), temp_222.x);
        float _S3195 = atomicAdd(&(_S3193->y), temp_222.y);
        float _S3196 = atomicAdd(&(_S3193->z), temp_222.z);
    }
    float3  temp_223 = make_float3 (pSH13_12) * _S3042;
    float _S3197 = dot_0(temp_223, temp_223);
    if((F32_isfinite((_S3197))))
    {
        _S3044 = _S3197 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3198 = v_coeffs_27 + int(12);
        float _S3199 = atomicAdd(&(_S3198->x), temp_223.x);
        float _S3200 = atomicAdd(&(_S3198->y), temp_223.y);
        float _S3201 = atomicAdd(&(_S3198->z), temp_223.z);
    }
    float3  temp_224 = make_float3 (pSH14_12) * _S3042;
    float _S3202 = dot_0(temp_224, temp_224);
    if((F32_isfinite((_S3202))))
    {
        _S3044 = _S3202 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3203 = v_coeffs_27 + int(13);
        float _S3204 = atomicAdd(&(_S3203->x), temp_224.x);
        float _S3205 = atomicAdd(&(_S3203->y), temp_224.y);
        float _S3206 = atomicAdd(&(_S3203->z), temp_224.z);
    }
    float3  temp_225 = make_float3 (pSH15_12) * _S3042;
    float _S3207 = dot_0(temp_225, temp_225);
    if((F32_isfinite((_S3207))))
    {
        _S3044 = _S3207 != 0.0f;
    }
    else
    {
        _S3044 = false;
    }
    if(_S3044)
    {
        float3  * _S3208 = v_coeffs_27 + int(14);
        float _S3209 = atomicAdd(&(_S3208->x), temp_225.x);
        float _S3210 = atomicAdd(&(_S3208->y), temp_225.y);
        float _S3211 = atomicAdd(&(_S3208->z), temp_225.z);
    }
    float fTmp0C_z_9 = -4.57045793533325195f * z_35;
    float _S3212 = x_38 * _S2875;
    float _S3213 = y_35 * _S2875;
    float pSH12_z_7 = 5.59764480590820312f * z2_17 - 1.11952900886535645f;
    float pSH13_z_5 = fTmp0C_z_9 * x_38;
    float pSH11_z_5 = fTmp0C_z_9 * y_35;
    float pSH14_x_9 = fTmp1B_17 * _S2875;
    float pSH14_y_5 = fTmp1B_17 * fC1_y_9;
    float pSH14_z_5 = 1.44530570507049561f * fC1_17;
    float pSH10_x_5 = fTmp1B_17 * fS1_x_9;
    float pSH10_z_5 = 1.44530570507049561f * fS1_17;
    float pSH15_x_5 = -0.59004360437393188f * (fC1_17 + _S3212 - y_35 * fS1_x_9);
    float pSH15_y_5 = -0.59004360437393188f * (x_38 * fC1_y_9 - fS1_17 - _S3213);
    float pSH9_x_5 = -0.59004360437393188f * (fS1_17 + x_38 * fS1_x_9 + _S3213);
    float pSH9_y_5 = -0.59004360437393188f * (_S3212 + fC1_17 + y_35 * fC1_y_9);
    longlong _S3214 = _S2945 / bounds_stride_11;
    float2  mm0_147 = *(bounds_11 + int(_S3214));
    longlong _S3215 = _S2946 / bounds_stride_11;
    float2  mm1_147 = *(bounds_11 + int(_S3215));
    longlong _S3216 = _S2947 / bounds_stride_11;
    float2  * _S3217 = bounds_11 + int(_S3216);
    float _S3218 = mm0_147.x;
    float _S3219 = mm1_147.x;
    float _S3220 = (*_S3217).x;
    float3  _S3221 = make_float3 (pSH9_x_5) * make_float3 (_S3218 + (mm0_147.y - _S3218) * (float(*_S2953) * 0.00392156885936856f), _S3219 + (mm1_147.y - _S3219) * (float(*_S2955) * 0.00392156885936856f), _S3220 + ((*_S3217).y - _S3220) * (float(*_S2957) * 0.00392156885936856f));
    longlong _S3222 = _S3029 / bounds_stride_11;
    float2  mm0_148 = *(bounds_11 + int(_S3222));
    longlong _S3223 = _S3030 / bounds_stride_11;
    float2  mm1_148 = *(bounds_11 + int(_S3223));
    longlong _S3224 = _S3031 / bounds_stride_11;
    float2  * _S3225 = bounds_11 + int(_S3224);
    float _S3226 = mm0_148.x;
    float _S3227 = mm1_148.x;
    float _S3228 = (*_S3225).x;
    float3  _S3229 = _S3221 + make_float3 (pSH15_x_5) * make_float3 (_S3226 + (mm0_148.y - _S3226) * (float(*_S3037) * 0.00392156885936856f), _S3227 + (mm1_148.y - _S3227) * (float(*_S3039) * 0.00392156885936856f), _S3228 + ((*_S3225).y - _S3228) * (float(*_S3041) * 0.00392156885936856f));
    longlong _S3230 = _S2959 / bounds_stride_11;
    float2  mm0_149 = *(bounds_11 + int(_S3230));
    longlong _S3231 = _S2960 / bounds_stride_11;
    float2  mm1_149 = *(bounds_11 + int(_S3231));
    longlong _S3232 = _S2961 / bounds_stride_11;
    float2  * _S3233 = bounds_11 + int(_S3232);
    float _S3234 = mm0_149.x;
    float _S3235 = mm1_149.x;
    float _S3236 = (*_S3233).x;
    float3  _S3237 = _S3229 + make_float3 (pSH10_x_5) * make_float3 (_S3234 + (mm0_149.y - _S3234) * (float(*_S2967) * 0.00392156885936856f), _S3235 + (mm1_149.y - _S3235) * (float(*_S2969) * 0.00392156885936856f), _S3236 + ((*_S3233).y - _S3236) * (float(*_S2971) * 0.00392156885936856f));
    longlong _S3238 = _S3015 / bounds_stride_11;
    float2  mm0_150 = *(bounds_11 + int(_S3238));
    longlong _S3239 = _S3016 / bounds_stride_11;
    float2  mm1_150 = *(bounds_11 + int(_S3239));
    longlong _S3240 = _S3017 / bounds_stride_11;
    float2  * _S3241 = bounds_11 + int(_S3240);
    float _S3242 = mm0_150.x;
    float _S3243 = mm1_150.x;
    float _S3244 = (*_S3241).x;
    float3  _S3245 = _S3237 + make_float3 (pSH14_x_9) * make_float3 (_S3242 + (mm0_150.y - _S3242) * (float(*_S3023) * 0.00392156885936856f), _S3243 + (mm1_150.y - _S3243) * (float(*_S3025) * 0.00392156885936856f), _S3244 + ((*_S3241).y - _S3244) * (float(*_S3027) * 0.00392156885936856f));
    longlong _S3246 = _S3001 / bounds_stride_11;
    float2  mm0_151 = *(bounds_11 + int(_S3246));
    longlong _S3247 = _S3002 / bounds_stride_11;
    float2  mm1_151 = *(bounds_11 + int(_S3247));
    longlong _S3248 = _S3003 / bounds_stride_11;
    float2  * _S3249 = bounds_11 + int(_S3248);
    float _S3250 = mm0_151.x;
    float _S3251 = mm1_151.x;
    float _S3252 = (*_S3249).x;
    float v_x_29 = v_x_28 + dot_0(_S3042, _S3245 + make_float3 (fTmp0C_17) * make_float3 (_S3250 + (mm0_151.y - _S3250) * (float(*_S3009) * 0.00392156885936856f), _S3251 + (mm1_151.y - _S3251) * (float(*_S3011) * 0.00392156885936856f), _S3252 + ((*_S3249).y - _S3252) * (float(*_S3013) * 0.00392156885936856f)));
    longlong _S3253 = _S2945 / bounds_stride_11;
    float2  mm0_152 = *(bounds_11 + int(_S3253));
    longlong _S3254 = _S2946 / bounds_stride_11;
    float2  mm1_152 = *(bounds_11 + int(_S3254));
    longlong _S3255 = _S2947 / bounds_stride_11;
    float2  * _S3256 = bounds_11 + int(_S3255);
    float _S3257 = mm0_152.x;
    float _S3258 = mm1_152.x;
    float _S3259 = (*_S3256).x;
    float3  _S3260 = make_float3 (pSH9_y_5) * make_float3 (_S3257 + (mm0_152.y - _S3257) * (float(*_S2953) * 0.00392156885936856f), _S3258 + (mm1_152.y - _S3258) * (float(*_S2955) * 0.00392156885936856f), _S3259 + ((*_S3256).y - _S3259) * (float(*_S2957) * 0.00392156885936856f));
    longlong _S3261 = _S3029 / bounds_stride_11;
    float2  mm0_153 = *(bounds_11 + int(_S3261));
    longlong _S3262 = _S3030 / bounds_stride_11;
    float2  mm1_153 = *(bounds_11 + int(_S3262));
    longlong _S3263 = _S3031 / bounds_stride_11;
    float2  * _S3264 = bounds_11 + int(_S3263);
    float _S3265 = mm0_153.x;
    float _S3266 = mm1_153.x;
    float _S3267 = (*_S3264).x;
    float3  _S3268 = _S3260 + make_float3 (pSH15_y_5) * make_float3 (_S3265 + (mm0_153.y - _S3265) * (float(*_S3037) * 0.00392156885936856f), _S3266 + (mm1_153.y - _S3266) * (float(*_S3039) * 0.00392156885936856f), _S3267 + ((*_S3264).y - _S3267) * (float(*_S3041) * 0.00392156885936856f));
    longlong _S3269 = _S2959 / bounds_stride_11;
    float2  mm0_154 = *(bounds_11 + int(_S3269));
    longlong _S3270 = _S2960 / bounds_stride_11;
    float2  mm1_154 = *(bounds_11 + int(_S3270));
    longlong _S3271 = _S2961 / bounds_stride_11;
    float2  * _S3272 = bounds_11 + int(_S3271);
    float _S3273 = mm0_154.x;
    float _S3274 = mm1_154.x;
    float _S3275 = (*_S3272).x;
    float3  _S3276 = _S3268 + make_float3 (pSH14_x_9) * make_float3 (_S3273 + (mm0_154.y - _S3273) * (float(*_S2967) * 0.00392156885936856f), _S3274 + (mm1_154.y - _S3274) * (float(*_S2969) * 0.00392156885936856f), _S3275 + ((*_S3272).y - _S3275) * (float(*_S2971) * 0.00392156885936856f));
    longlong _S3277 = _S3015 / bounds_stride_11;
    float2  mm0_155 = *(bounds_11 + int(_S3277));
    longlong _S3278 = _S3016 / bounds_stride_11;
    float2  mm1_155 = *(bounds_11 + int(_S3278));
    longlong _S3279 = _S3017 / bounds_stride_11;
    float2  * _S3280 = bounds_11 + int(_S3279);
    float _S3281 = mm0_155.x;
    float _S3282 = mm1_155.x;
    float _S3283 = (*_S3280).x;
    float3  _S3284 = _S3276 + make_float3 (pSH14_y_5) * make_float3 (_S3281 + (mm0_155.y - _S3281) * (float(*_S3023) * 0.00392156885936856f), _S3282 + (mm1_155.y - _S3282) * (float(*_S3025) * 0.00392156885936856f), _S3283 + ((*_S3280).y - _S3283) * (float(*_S3027) * 0.00392156885936856f));
    longlong _S3285 = _S2973 / bounds_stride_11;
    float2  mm0_156 = *(bounds_11 + int(_S3285));
    longlong _S3286 = _S2974 / bounds_stride_11;
    float2  mm1_156 = *(bounds_11 + int(_S3286));
    longlong _S3287 = _S2975 / bounds_stride_11;
    float2  * _S3288 = bounds_11 + int(_S3287);
    float _S3289 = mm0_156.x;
    float _S3290 = mm1_156.x;
    float _S3291 = (*_S3288).x;
    float v_y_29 = v_y_28 + dot_0(_S3042, _S3284 + make_float3 (fTmp0C_17) * make_float3 (_S3289 + (mm0_156.y - _S3289) * (float(*_S2981) * 0.00392156885936856f), _S3290 + (mm1_156.y - _S3290) * (float(*_S2983) * 0.00392156885936856f), _S3291 + ((*_S3288).y - _S3291) * (float(*_S2985) * 0.00392156885936856f)));
    longlong _S3292 = _S2987 / bounds_stride_11;
    float2  mm0_157 = *(bounds_11 + int(_S3292));
    longlong _S3293 = _S2988 / bounds_stride_11;
    float2  mm1_157 = *(bounds_11 + int(_S3293));
    longlong _S3294 = _S2989 / bounds_stride_11;
    float2  * _S3295 = bounds_11 + int(_S3294);
    float _S3296 = mm0_157.x;
    float _S3297 = mm1_157.x;
    float _S3298 = (*_S3295).x;
    float3  _S3299 = make_float3 (pSH12_z_7) * make_float3 (_S3296 + (mm0_157.y - _S3296) * (float(*_S2995) * 0.00392156885936856f), _S3297 + (mm1_157.y - _S3297) * (float(*_S2997) * 0.00392156885936856f), _S3298 + ((*_S3295).y - _S3298) * (float(*_S2999) * 0.00392156885936856f));
    longlong _S3300 = _S3001 / bounds_stride_11;
    float2  mm0_158 = *(bounds_11 + int(_S3300));
    longlong _S3301 = _S3002 / bounds_stride_11;
    float2  mm1_158 = *(bounds_11 + int(_S3301));
    longlong _S3302 = _S3003 / bounds_stride_11;
    float2  * _S3303 = bounds_11 + int(_S3302);
    float _S3304 = mm0_158.x;
    float _S3305 = mm1_158.x;
    float _S3306 = (*_S3303).x;
    float3  _S3307 = _S3299 + make_float3 (pSH13_z_5) * make_float3 (_S3304 + (mm0_158.y - _S3304) * (float(*_S3009) * 0.00392156885936856f), _S3305 + (mm1_158.y - _S3305) * (float(*_S3011) * 0.00392156885936856f), _S3306 + ((*_S3303).y - _S3306) * (float(*_S3013) * 0.00392156885936856f));
    longlong _S3308 = _S2973 / bounds_stride_11;
    float2  mm0_159 = *(bounds_11 + int(_S3308));
    longlong _S3309 = _S2974 / bounds_stride_11;
    float2  mm1_159 = *(bounds_11 + int(_S3309));
    longlong _S3310 = _S2975 / bounds_stride_11;
    float2  * _S3311 = bounds_11 + int(_S3310);
    float _S3312 = mm0_159.x;
    float _S3313 = mm1_159.x;
    float _S3314 = (*_S3311).x;
    float3  _S3315 = _S3307 + make_float3 (pSH11_z_5) * make_float3 (_S3312 + (mm0_159.y - _S3312) * (float(*_S2981) * 0.00392156885936856f), _S3313 + (mm1_159.y - _S3313) * (float(*_S2983) * 0.00392156885936856f), _S3314 + ((*_S3311).y - _S3314) * (float(*_S2985) * 0.00392156885936856f));
    longlong _S3316 = _S3015 / bounds_stride_11;
    float2  mm0_160 = *(bounds_11 + int(_S3316));
    longlong _S3317 = _S3016 / bounds_stride_11;
    float2  mm1_160 = *(bounds_11 + int(_S3317));
    longlong _S3318 = _S3017 / bounds_stride_11;
    float2  * _S3319 = bounds_11 + int(_S3318);
    float _S3320 = mm0_160.x;
    float _S3321 = mm1_160.x;
    float _S3322 = (*_S3319).x;
    float3  _S3323 = _S3315 + make_float3 (pSH14_z_5) * make_float3 (_S3320 + (mm0_160.y - _S3320) * (float(*_S3023) * 0.00392156885936856f), _S3321 + (mm1_160.y - _S3321) * (float(*_S3025) * 0.00392156885936856f), _S3322 + ((*_S3319).y - _S3322) * (float(*_S3027) * 0.00392156885936856f));
    longlong _S3324 = _S2959 / bounds_stride_11;
    float2  mm0_161 = *(bounds_11 + int(_S3324));
    longlong _S3325 = _S2960 / bounds_stride_11;
    float2  mm1_161 = *(bounds_11 + int(_S3325));
    longlong _S3326 = _S2961 / bounds_stride_11;
    float2  * _S3327 = bounds_11 + int(_S3326);
    float _S3328 = mm0_161.x;
    float _S3329 = mm1_161.x;
    float _S3330 = (*_S3327).x;
    float3  dir_n_21 = make_float3 (x_38, y_35, z_35);
    float3  v_dir_n_37 = make_float3 (v_x_29, v_y_29, v_z_25 + dot_0(_S3042, _S3323 + make_float3 (pSH10_z_5) * make_float3 (_S3328 + (mm0_161.y - _S3328) * (float(*_S2967) * 0.00392156885936856f), _S3329 + (mm1_161.y - _S3329) * (float(*_S2969) * 0.00392156885936856f), _S3330 + ((*_S3327).y - _S3330) * (float(*_S2971) * 0.00392156885936856f))));
    float3  v_viewdir_65 = v_viewdir_64 + (v_dir_n_37 - make_float3 (dot_0(v_dir_n_37, dir_n_21)) * dir_n_21) * make_float3 (inv_norm_36);
    Matrix<float, 3, 3>  _S3331 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S3332;
    (&_S3332)->primal_0 = _S2828;
    (&_S3332)->differential_0 = _S3331;
    float3  _S3333 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S3334;
    (&_S3334)->primal_0 = t_41;
    (&_S3334)->differential_0 = _S3333;
    s_bwd_prop_mul_0(&_S3332, &_S3334, v_viewdir_65);
    Matrix<float, 3, 3>  _S3335 = transpose_0(_S3332.differential_0);
    *v_mean_27 = *v_mean_27 + v_viewdir_65;
    *v_R_27 = *v_R_27 + _S3335;
    *v_t_27 = *v_t_27 + _S3334.differential_0;
    return;
}

inline __device__ float3  sh4_to_color_q8(float3  mean_42, Matrix<float, 3, 3>  R_42, float3  t_42, float3  coeff_dc_47, uchar * packed_12, float2  * bounds_12, longlong base_12, longlong bounds_stride_12, longlong pair_pitch_12)
{
    float3  _S3336 = mean_42 + mul_0(transpose_0(R_42), t_42);
    float3  colors_36 = make_float3 (0.282094806432724f) * coeff_dc_47;
    float _S3337 = _S3336.x;
    float _S3338 = _S3336.y;
    float _S3339 = _S3336.z;
    float inv_norm_37 = (F32_rsqrt((_S3337 * _S3337 + _S3338 * _S3338 + _S3339 * _S3339)));
    float x_39 = _S3337 * inv_norm_37;
    float y_36 = _S3338 * inv_norm_37;
    float z_36 = _S3339 * inv_norm_37;
    float _S3340 = - y_36;
    int pair_9 = int((I64_min((pair_pitch_12), (1LL))));
    longlong pitch_9 = pair_pitch_12 + longlong(int(1) - pair_9);
    longlong _S3341 = base_12 + longlong(int(0) >> pair_9) * pitch_9 + longlong(int(0) & pair_9);
    longlong _S3342 = base_12 + longlong(int(1) >> pair_9) * pitch_9 + longlong(int(1) & pair_9);
    longlong _S3343 = base_12 + longlong(int(2) >> pair_9) * pitch_9 + longlong(int(2) & pair_9);
    longlong _S3344 = _S3341 / bounds_stride_12;
    float2  mm0_162 = *(bounds_12 + int(_S3344));
    longlong _S3345 = _S3342 / bounds_stride_12;
    float2  mm1_162 = *(bounds_12 + int(_S3345));
    longlong _S3346 = _S3343 / bounds_stride_12;
    float2  * _S3347 = bounds_12 + int(_S3346);
    float _S3348 = mm0_162.x;
    float _S3349 = mm1_162.x;
    float _S3350 = (*_S3347).x;
    float3  _S3351 = make_float3 (_S3340) * make_float3 (_S3348 + (mm0_162.y - _S3348) * (float(*(packed_12 + _S3341)) * 0.00392156885936856f), _S3349 + (mm1_162.y - _S3349) * (float(*(packed_12 + _S3342)) * 0.00392156885936856f), _S3350 + ((*_S3347).y - _S3350) * (float(*(packed_12 + _S3343)) * 0.00392156885936856f));
    longlong _S3352 = base_12 + longlong(int(3) >> pair_9) * pitch_9 + longlong(int(3) & pair_9);
    longlong _S3353 = base_12 + longlong(int(4) >> pair_9) * pitch_9 + longlong(int(4) & pair_9);
    longlong _S3354 = base_12 + longlong(int(5) >> pair_9) * pitch_9 + longlong(int(5) & pair_9);
    longlong _S3355 = _S3352 / bounds_stride_12;
    float2  mm0_163 = *(bounds_12 + int(_S3355));
    longlong _S3356 = _S3353 / bounds_stride_12;
    float2  mm1_163 = *(bounds_12 + int(_S3356));
    longlong _S3357 = _S3354 / bounds_stride_12;
    float2  * _S3358 = bounds_12 + int(_S3357);
    float _S3359 = mm0_163.x;
    float _S3360 = mm1_163.x;
    float _S3361 = (*_S3358).x;
    float3  _S3362 = _S3351 + make_float3 (z_36) * make_float3 (_S3359 + (mm0_163.y - _S3359) * (float(*(packed_12 + _S3352)) * 0.00392156885936856f), _S3360 + (mm1_163.y - _S3360) * (float(*(packed_12 + _S3353)) * 0.00392156885936856f), _S3361 + ((*_S3358).y - _S3361) * (float(*(packed_12 + _S3354)) * 0.00392156885936856f));
    longlong _S3363 = base_12 + longlong(int(6) >> pair_9) * pitch_9 + longlong(int(6) & pair_9);
    longlong _S3364 = base_12 + longlong(int(7) >> pair_9) * pitch_9 + longlong(int(7) & pair_9);
    longlong _S3365 = base_12 + longlong(int(8) >> pair_9) * pitch_9 + longlong(int(8) & pair_9);
    longlong _S3366 = _S3363 / bounds_stride_12;
    float2  mm0_164 = *(bounds_12 + int(_S3366));
    longlong _S3367 = _S3364 / bounds_stride_12;
    float2  mm1_164 = *(bounds_12 + int(_S3367));
    longlong _S3368 = _S3365 / bounds_stride_12;
    float2  * _S3369 = bounds_12 + int(_S3368);
    float _S3370 = mm0_164.x;
    float _S3371 = mm1_164.x;
    float _S3372 = (*_S3369).x;
    float3  colors_37 = colors_36 + make_float3 (0.48860251903533936f) * (_S3362 - make_float3 (x_39) * make_float3 (_S3370 + (mm0_164.y - _S3370) * (float(*(packed_12 + _S3363)) * 0.00392156885936856f), _S3371 + (mm1_164.y - _S3371) * (float(*(packed_12 + _S3364)) * 0.00392156885936856f), _S3372 + ((*_S3369).y - _S3372) * (float(*(packed_12 + _S3365)) * 0.00392156885936856f)));
    float z2_18 = z_36 * z_36;
    float fTmp0B_28 = -1.09254848957061768f * z_36;
    float fC1_18 = x_39 * x_39 - y_36 * y_36;
    float fS1_18 = 2.0f * x_39 * y_36;
    float pSH6_24 = 0.94617468118667603f * z2_18 - 0.31539157032966614f;
    float pSH7_21 = fTmp0B_28 * x_39;
    float pSH5_21 = fTmp0B_28 * y_36;
    float pSH8_21 = 0.54627424478530884f * fC1_18;
    float pSH4_21 = 0.54627424478530884f * fS1_18;
    longlong _S3373 = base_12 + longlong(int(9) >> pair_9) * pitch_9 + longlong(int(9) & pair_9);
    longlong _S3374 = base_12 + longlong(int(10) >> pair_9) * pitch_9 + longlong(int(10) & pair_9);
    longlong _S3375 = base_12 + longlong(int(11) >> pair_9) * pitch_9 + longlong(int(11) & pair_9);
    longlong _S3376 = _S3373 / bounds_stride_12;
    float2  mm0_165 = *(bounds_12 + int(_S3376));
    longlong _S3377 = _S3374 / bounds_stride_12;
    float2  mm1_165 = *(bounds_12 + int(_S3377));
    longlong _S3378 = _S3375 / bounds_stride_12;
    float2  * _S3379 = bounds_12 + int(_S3378);
    float _S3380 = mm0_165.x;
    float _S3381 = mm1_165.x;
    float _S3382 = (*_S3379).x;
    float3  _S3383 = make_float3 (pSH4_21) * make_float3 (_S3380 + (mm0_165.y - _S3380) * (float(*(packed_12 + _S3373)) * 0.00392156885936856f), _S3381 + (mm1_165.y - _S3381) * (float(*(packed_12 + _S3374)) * 0.00392156885936856f), _S3382 + ((*_S3379).y - _S3382) * (float(*(packed_12 + _S3375)) * 0.00392156885936856f));
    longlong _S3384 = base_12 + longlong(int(12) >> pair_9) * pitch_9 + longlong(int(12) & pair_9);
    longlong _S3385 = base_12 + longlong(int(13) >> pair_9) * pitch_9 + longlong(int(13) & pair_9);
    longlong _S3386 = base_12 + longlong(int(14) >> pair_9) * pitch_9 + longlong(int(14) & pair_9);
    longlong _S3387 = _S3384 / bounds_stride_12;
    float2  mm0_166 = *(bounds_12 + int(_S3387));
    longlong _S3388 = _S3385 / bounds_stride_12;
    float2  mm1_166 = *(bounds_12 + int(_S3388));
    longlong _S3389 = _S3386 / bounds_stride_12;
    float2  * _S3390 = bounds_12 + int(_S3389);
    float _S3391 = mm0_166.x;
    float _S3392 = mm1_166.x;
    float _S3393 = (*_S3390).x;
    float3  _S3394 = _S3383 + make_float3 (pSH5_21) * make_float3 (_S3391 + (mm0_166.y - _S3391) * (float(*(packed_12 + _S3384)) * 0.00392156885936856f), _S3392 + (mm1_166.y - _S3392) * (float(*(packed_12 + _S3385)) * 0.00392156885936856f), _S3393 + ((*_S3390).y - _S3393) * (float(*(packed_12 + _S3386)) * 0.00392156885936856f));
    longlong _S3395 = base_12 + longlong(int(15) >> pair_9) * pitch_9 + longlong(int(15) & pair_9);
    longlong _S3396 = base_12 + longlong(int(16) >> pair_9) * pitch_9 + longlong(int(16) & pair_9);
    longlong _S3397 = base_12 + longlong(int(17) >> pair_9) * pitch_9 + longlong(int(17) & pair_9);
    longlong _S3398 = _S3395 / bounds_stride_12;
    float2  mm0_167 = *(bounds_12 + int(_S3398));
    longlong _S3399 = _S3396 / bounds_stride_12;
    float2  mm1_167 = *(bounds_12 + int(_S3399));
    longlong _S3400 = _S3397 / bounds_stride_12;
    float2  * _S3401 = bounds_12 + int(_S3400);
    float _S3402 = mm0_167.x;
    float _S3403 = mm1_167.x;
    float _S3404 = (*_S3401).x;
    float3  _S3405 = _S3394 + make_float3 (pSH6_24) * make_float3 (_S3402 + (mm0_167.y - _S3402) * (float(*(packed_12 + _S3395)) * 0.00392156885936856f), _S3403 + (mm1_167.y - _S3403) * (float(*(packed_12 + _S3396)) * 0.00392156885936856f), _S3404 + ((*_S3401).y - _S3404) * (float(*(packed_12 + _S3397)) * 0.00392156885936856f));
    longlong _S3406 = base_12 + longlong(int(18) >> pair_9) * pitch_9 + longlong(int(18) & pair_9);
    longlong _S3407 = base_12 + longlong(int(19) >> pair_9) * pitch_9 + longlong(int(19) & pair_9);
    longlong _S3408 = base_12 + longlong(int(20) >> pair_9) * pitch_9 + longlong(int(20) & pair_9);
    longlong _S3409 = _S3406 / bounds_stride_12;
    float2  mm0_168 = *(bounds_12 + int(_S3409));
    longlong _S3410 = _S3407 / bounds_stride_12;
    float2  mm1_168 = *(bounds_12 + int(_S3410));
    longlong _S3411 = _S3408 / bounds_stride_12;
    float2  * _S3412 = bounds_12 + int(_S3411);
    float _S3413 = mm0_168.x;
    float _S3414 = mm1_168.x;
    float _S3415 = (*_S3412).x;
    float3  _S3416 = _S3405 + make_float3 (pSH7_21) * make_float3 (_S3413 + (mm0_168.y - _S3413) * (float(*(packed_12 + _S3406)) * 0.00392156885936856f), _S3414 + (mm1_168.y - _S3414) * (float(*(packed_12 + _S3407)) * 0.00392156885936856f), _S3415 + ((*_S3412).y - _S3415) * (float(*(packed_12 + _S3408)) * 0.00392156885936856f));
    longlong _S3417 = base_12 + longlong(int(21) >> pair_9) * pitch_9 + longlong(int(21) & pair_9);
    longlong _S3418 = base_12 + longlong(int(22) >> pair_9) * pitch_9 + longlong(int(22) & pair_9);
    longlong _S3419 = base_12 + longlong(int(23) >> pair_9) * pitch_9 + longlong(int(23) & pair_9);
    longlong _S3420 = _S3417 / bounds_stride_12;
    float2  mm0_169 = *(bounds_12 + int(_S3420));
    longlong _S3421 = _S3418 / bounds_stride_12;
    float2  mm1_169 = *(bounds_12 + int(_S3421));
    longlong _S3422 = _S3419 / bounds_stride_12;
    float2  * _S3423 = bounds_12 + int(_S3422);
    float _S3424 = mm0_169.x;
    float _S3425 = mm1_169.x;
    float _S3426 = (*_S3423).x;
    float3  colors_38 = colors_37 + (_S3416 + make_float3 (pSH8_21) * make_float3 (_S3424 + (mm0_169.y - _S3424) * (float(*(packed_12 + _S3417)) * 0.00392156885936856f), _S3425 + (mm1_169.y - _S3425) * (float(*(packed_12 + _S3418)) * 0.00392156885936856f), _S3426 + ((*_S3423).y - _S3426) * (float(*(packed_12 + _S3419)) * 0.00392156885936856f)));
    float fTmp0C_18 = -2.28522896766662598f * z2_18 + 0.4570457935333252f;
    float fTmp1B_18 = 1.44530570507049561f * z_36;
    float fC2_8 = x_39 * fC1_18 - y_36 * fS1_18;
    float fS2_8 = x_39 * fS1_18 + y_36 * fC1_18;
    float pSH12_16 = z_36 * (1.86588168144226074f * z2_18 - 1.11952900886535645f);
    float pSH13_13 = fTmp0C_18 * x_39;
    float pSH11_13 = fTmp0C_18 * y_36;
    float pSH14_13 = fTmp1B_18 * fC1_18;
    float pSH10_13 = fTmp1B_18 * fS1_18;
    float pSH15_13 = -0.59004360437393188f * fC2_8;
    float pSH9_13 = -0.59004360437393188f * fS2_8;
    longlong _S3427 = base_12 + longlong(int(24) >> pair_9) * pitch_9 + longlong(int(24) & pair_9);
    longlong _S3428 = base_12 + longlong(int(25) >> pair_9) * pitch_9 + longlong(int(25) & pair_9);
    longlong _S3429 = base_12 + longlong(int(26) >> pair_9) * pitch_9 + longlong(int(26) & pair_9);
    longlong _S3430 = _S3427 / bounds_stride_12;
    float2  mm0_170 = *(bounds_12 + int(_S3430));
    longlong _S3431 = _S3428 / bounds_stride_12;
    float2  mm1_170 = *(bounds_12 + int(_S3431));
    longlong _S3432 = _S3429 / bounds_stride_12;
    float2  * _S3433 = bounds_12 + int(_S3432);
    float _S3434 = mm0_170.x;
    float _S3435 = mm1_170.x;
    float _S3436 = (*_S3433).x;
    float3  _S3437 = make_float3 (pSH9_13) * make_float3 (_S3434 + (mm0_170.y - _S3434) * (float(*(packed_12 + _S3427)) * 0.00392156885936856f), _S3435 + (mm1_170.y - _S3435) * (float(*(packed_12 + _S3428)) * 0.00392156885936856f), _S3436 + ((*_S3433).y - _S3436) * (float(*(packed_12 + _S3429)) * 0.00392156885936856f));
    longlong _S3438 = base_12 + longlong(int(27) >> pair_9) * pitch_9 + longlong(int(27) & pair_9);
    longlong _S3439 = base_12 + longlong(int(28) >> pair_9) * pitch_9 + longlong(int(28) & pair_9);
    longlong _S3440 = base_12 + longlong(int(29) >> pair_9) * pitch_9 + longlong(int(29) & pair_9);
    longlong _S3441 = _S3438 / bounds_stride_12;
    float2  mm0_171 = *(bounds_12 + int(_S3441));
    longlong _S3442 = _S3439 / bounds_stride_12;
    float2  mm1_171 = *(bounds_12 + int(_S3442));
    longlong _S3443 = _S3440 / bounds_stride_12;
    float2  * _S3444 = bounds_12 + int(_S3443);
    float _S3445 = mm0_171.x;
    float _S3446 = mm1_171.x;
    float _S3447 = (*_S3444).x;
    float3  _S3448 = _S3437 + make_float3 (pSH10_13) * make_float3 (_S3445 + (mm0_171.y - _S3445) * (float(*(packed_12 + _S3438)) * 0.00392156885936856f), _S3446 + (mm1_171.y - _S3446) * (float(*(packed_12 + _S3439)) * 0.00392156885936856f), _S3447 + ((*_S3444).y - _S3447) * (float(*(packed_12 + _S3440)) * 0.00392156885936856f));
    longlong _S3449 = base_12 + longlong(int(30) >> pair_9) * pitch_9 + longlong(int(30) & pair_9);
    longlong _S3450 = base_12 + longlong(int(31) >> pair_9) * pitch_9 + longlong(int(31) & pair_9);
    longlong _S3451 = base_12 + longlong(int(32) >> pair_9) * pitch_9 + longlong(int(32) & pair_9);
    longlong _S3452 = _S3449 / bounds_stride_12;
    float2  mm0_172 = *(bounds_12 + int(_S3452));
    longlong _S3453 = _S3450 / bounds_stride_12;
    float2  mm1_172 = *(bounds_12 + int(_S3453));
    longlong _S3454 = _S3451 / bounds_stride_12;
    float2  * _S3455 = bounds_12 + int(_S3454);
    float _S3456 = mm0_172.x;
    float _S3457 = mm1_172.x;
    float _S3458 = (*_S3455).x;
    float3  _S3459 = _S3448 + make_float3 (pSH11_13) * make_float3 (_S3456 + (mm0_172.y - _S3456) * (float(*(packed_12 + _S3449)) * 0.00392156885936856f), _S3457 + (mm1_172.y - _S3457) * (float(*(packed_12 + _S3450)) * 0.00392156885936856f), _S3458 + ((*_S3455).y - _S3458) * (float(*(packed_12 + _S3451)) * 0.00392156885936856f));
    longlong _S3460 = base_12 + longlong(int(33) >> pair_9) * pitch_9 + longlong(int(33) & pair_9);
    longlong _S3461 = base_12 + longlong(int(34) >> pair_9) * pitch_9 + longlong(int(34) & pair_9);
    longlong _S3462 = base_12 + longlong(int(35) >> pair_9) * pitch_9 + longlong(int(35) & pair_9);
    longlong _S3463 = _S3460 / bounds_stride_12;
    float2  mm0_173 = *(bounds_12 + int(_S3463));
    longlong _S3464 = _S3461 / bounds_stride_12;
    float2  mm1_173 = *(bounds_12 + int(_S3464));
    longlong _S3465 = _S3462 / bounds_stride_12;
    float2  * _S3466 = bounds_12 + int(_S3465);
    float _S3467 = mm0_173.x;
    float _S3468 = mm1_173.x;
    float _S3469 = (*_S3466).x;
    float3  _S3470 = _S3459 + make_float3 (pSH12_16) * make_float3 (_S3467 + (mm0_173.y - _S3467) * (float(*(packed_12 + _S3460)) * 0.00392156885936856f), _S3468 + (mm1_173.y - _S3468) * (float(*(packed_12 + _S3461)) * 0.00392156885936856f), _S3469 + ((*_S3466).y - _S3469) * (float(*(packed_12 + _S3462)) * 0.00392156885936856f));
    longlong _S3471 = base_12 + longlong(int(36) >> pair_9) * pitch_9 + longlong(int(36) & pair_9);
    longlong _S3472 = base_12 + longlong(int(37) >> pair_9) * pitch_9 + longlong(int(37) & pair_9);
    longlong _S3473 = base_12 + longlong(int(38) >> pair_9) * pitch_9 + longlong(int(38) & pair_9);
    longlong _S3474 = _S3471 / bounds_stride_12;
    float2  mm0_174 = *(bounds_12 + int(_S3474));
    longlong _S3475 = _S3472 / bounds_stride_12;
    float2  mm1_174 = *(bounds_12 + int(_S3475));
    longlong _S3476 = _S3473 / bounds_stride_12;
    float2  * _S3477 = bounds_12 + int(_S3476);
    float _S3478 = mm0_174.x;
    float _S3479 = mm1_174.x;
    float _S3480 = (*_S3477).x;
    float3  _S3481 = _S3470 + make_float3 (pSH13_13) * make_float3 (_S3478 + (mm0_174.y - _S3478) * (float(*(packed_12 + _S3471)) * 0.00392156885936856f), _S3479 + (mm1_174.y - _S3479) * (float(*(packed_12 + _S3472)) * 0.00392156885936856f), _S3480 + ((*_S3477).y - _S3480) * (float(*(packed_12 + _S3473)) * 0.00392156885936856f));
    longlong _S3482 = base_12 + longlong(int(39) >> pair_9) * pitch_9 + longlong(int(39) & pair_9);
    longlong _S3483 = base_12 + longlong(int(40) >> pair_9) * pitch_9 + longlong(int(40) & pair_9);
    longlong _S3484 = base_12 + longlong(int(41) >> pair_9) * pitch_9 + longlong(int(41) & pair_9);
    longlong _S3485 = _S3482 / bounds_stride_12;
    float2  mm0_175 = *(bounds_12 + int(_S3485));
    longlong _S3486 = _S3483 / bounds_stride_12;
    float2  mm1_175 = *(bounds_12 + int(_S3486));
    longlong _S3487 = _S3484 / bounds_stride_12;
    float2  * _S3488 = bounds_12 + int(_S3487);
    float _S3489 = mm0_175.x;
    float _S3490 = mm1_175.x;
    float _S3491 = (*_S3488).x;
    float3  _S3492 = _S3481 + make_float3 (pSH14_13) * make_float3 (_S3489 + (mm0_175.y - _S3489) * (float(*(packed_12 + _S3482)) * 0.00392156885936856f), _S3490 + (mm1_175.y - _S3490) * (float(*(packed_12 + _S3483)) * 0.00392156885936856f), _S3491 + ((*_S3488).y - _S3491) * (float(*(packed_12 + _S3484)) * 0.00392156885936856f));
    longlong _S3493 = base_12 + longlong(int(42) >> pair_9) * pitch_9 + longlong(int(42) & pair_9);
    longlong _S3494 = base_12 + longlong(int(43) >> pair_9) * pitch_9 + longlong(int(43) & pair_9);
    longlong _S3495 = base_12 + longlong(int(44) >> pair_9) * pitch_9 + longlong(int(44) & pair_9);
    longlong _S3496 = _S3493 / bounds_stride_12;
    float2  mm0_176 = *(bounds_12 + int(_S3496));
    longlong _S3497 = _S3494 / bounds_stride_12;
    float2  mm1_176 = *(bounds_12 + int(_S3497));
    longlong _S3498 = _S3495 / bounds_stride_12;
    float2  * _S3499 = bounds_12 + int(_S3498);
    float _S3500 = mm0_176.x;
    float _S3501 = mm1_176.x;
    float _S3502 = (*_S3499).x;
    float3  colors_39 = colors_38 + (_S3492 + make_float3 (pSH15_13) * make_float3 (_S3500 + (mm0_176.y - _S3500) * (float(*(packed_12 + _S3493)) * 0.00392156885936856f), _S3501 + (mm1_176.y - _S3501) * (float(*(packed_12 + _S3494)) * 0.00392156885936856f), _S3502 + ((*_S3499).y - _S3502) * (float(*(packed_12 + _S3495)) * 0.00392156885936856f)));
    float fTmp0D_8 = z_36 * (-4.68332576751708984f * z2_18 + 2.00713968276977539f);
    float fTmp1C_8 = 3.31161141395568848f * z2_18 - 0.47308734059333801f;
    float fTmp2B_8 = -1.77013075351715088f * z_36;
    float pSH20_7 = 1.9843134880065918f * z_36 * pSH12_16 - 1.00623059272766113f * pSH6_24;
    float pSH21_5 = fTmp0D_8 * x_39;
    float pSH19_5 = fTmp0D_8 * y_36;
    float pSH22_5 = fTmp1C_8 * fC1_18;
    float pSH18_5 = fTmp1C_8 * fS1_18;
    float pSH23_5 = fTmp2B_8 * fC2_8;
    float pSH17_5 = fTmp2B_8 * fS2_8;
    float pSH24_5 = 0.62583571672439575f * (x_39 * fC2_8 - y_36 * fS2_8);
    float pSH16_5 = 0.62583571672439575f * (x_39 * fS2_8 + y_36 * fC2_8);
    longlong _S3503 = base_12 + longlong(int(45) >> pair_9) * pitch_9 + longlong(int(45) & pair_9);
    longlong _S3504 = base_12 + longlong(int(46) >> pair_9) * pitch_9 + longlong(int(46) & pair_9);
    longlong _S3505 = base_12 + longlong(int(47) >> pair_9) * pitch_9 + longlong(int(47) & pair_9);
    longlong _S3506 = _S3503 / bounds_stride_12;
    float2  mm0_177 = *(bounds_12 + int(_S3506));
    longlong _S3507 = _S3504 / bounds_stride_12;
    float2  mm1_177 = *(bounds_12 + int(_S3507));
    longlong _S3508 = _S3505 / bounds_stride_12;
    float2  * _S3509 = bounds_12 + int(_S3508);
    float _S3510 = mm0_177.x;
    float _S3511 = mm1_177.x;
    float _S3512 = (*_S3509).x;
    float3  _S3513 = make_float3 (pSH16_5) * make_float3 (_S3510 + (mm0_177.y - _S3510) * (float(*(packed_12 + _S3503)) * 0.00392156885936856f), _S3511 + (mm1_177.y - _S3511) * (float(*(packed_12 + _S3504)) * 0.00392156885936856f), _S3512 + ((*_S3509).y - _S3512) * (float(*(packed_12 + _S3505)) * 0.00392156885936856f));
    longlong _S3514 = base_12 + longlong(int(48) >> pair_9) * pitch_9 + longlong(int(48) & pair_9);
    longlong _S3515 = base_12 + longlong(int(49) >> pair_9) * pitch_9 + longlong(int(49) & pair_9);
    longlong _S3516 = base_12 + longlong(int(50) >> pair_9) * pitch_9 + longlong(int(50) & pair_9);
    longlong _S3517 = _S3514 / bounds_stride_12;
    float2  mm0_178 = *(bounds_12 + int(_S3517));
    longlong _S3518 = _S3515 / bounds_stride_12;
    float2  mm1_178 = *(bounds_12 + int(_S3518));
    longlong _S3519 = _S3516 / bounds_stride_12;
    float2  * _S3520 = bounds_12 + int(_S3519);
    float _S3521 = mm0_178.x;
    float _S3522 = mm1_178.x;
    float _S3523 = (*_S3520).x;
    float3  _S3524 = _S3513 + make_float3 (pSH17_5) * make_float3 (_S3521 + (mm0_178.y - _S3521) * (float(*(packed_12 + _S3514)) * 0.00392156885936856f), _S3522 + (mm1_178.y - _S3522) * (float(*(packed_12 + _S3515)) * 0.00392156885936856f), _S3523 + ((*_S3520).y - _S3523) * (float(*(packed_12 + _S3516)) * 0.00392156885936856f));
    longlong _S3525 = base_12 + longlong(int(51) >> pair_9) * pitch_9 + longlong(int(51) & pair_9);
    longlong _S3526 = base_12 + longlong(int(52) >> pair_9) * pitch_9 + longlong(int(52) & pair_9);
    longlong _S3527 = base_12 + longlong(int(53) >> pair_9) * pitch_9 + longlong(int(53) & pair_9);
    longlong _S3528 = _S3525 / bounds_stride_12;
    float2  mm0_179 = *(bounds_12 + int(_S3528));
    longlong _S3529 = _S3526 / bounds_stride_12;
    float2  mm1_179 = *(bounds_12 + int(_S3529));
    longlong _S3530 = _S3527 / bounds_stride_12;
    float2  * _S3531 = bounds_12 + int(_S3530);
    float _S3532 = mm0_179.x;
    float _S3533 = mm1_179.x;
    float _S3534 = (*_S3531).x;
    float3  _S3535 = _S3524 + make_float3 (pSH18_5) * make_float3 (_S3532 + (mm0_179.y - _S3532) * (float(*(packed_12 + _S3525)) * 0.00392156885936856f), _S3533 + (mm1_179.y - _S3533) * (float(*(packed_12 + _S3526)) * 0.00392156885936856f), _S3534 + ((*_S3531).y - _S3534) * (float(*(packed_12 + _S3527)) * 0.00392156885936856f));
    longlong _S3536 = base_12 + longlong(int(54) >> pair_9) * pitch_9 + longlong(int(54) & pair_9);
    longlong _S3537 = base_12 + longlong(int(55) >> pair_9) * pitch_9 + longlong(int(55) & pair_9);
    longlong _S3538 = base_12 + longlong(int(56) >> pair_9) * pitch_9 + longlong(int(56) & pair_9);
    longlong _S3539 = _S3536 / bounds_stride_12;
    float2  mm0_180 = *(bounds_12 + int(_S3539));
    longlong _S3540 = _S3537 / bounds_stride_12;
    float2  mm1_180 = *(bounds_12 + int(_S3540));
    longlong _S3541 = _S3538 / bounds_stride_12;
    float2  * _S3542 = bounds_12 + int(_S3541);
    float _S3543 = mm0_180.x;
    float _S3544 = mm1_180.x;
    float _S3545 = (*_S3542).x;
    float3  _S3546 = _S3535 + make_float3 (pSH19_5) * make_float3 (_S3543 + (mm0_180.y - _S3543) * (float(*(packed_12 + _S3536)) * 0.00392156885936856f), _S3544 + (mm1_180.y - _S3544) * (float(*(packed_12 + _S3537)) * 0.00392156885936856f), _S3545 + ((*_S3542).y - _S3545) * (float(*(packed_12 + _S3538)) * 0.00392156885936856f));
    longlong _S3547 = base_12 + longlong(int(57) >> pair_9) * pitch_9 + longlong(int(57) & pair_9);
    longlong _S3548 = base_12 + longlong(int(58) >> pair_9) * pitch_9 + longlong(int(58) & pair_9);
    longlong _S3549 = base_12 + longlong(int(59) >> pair_9) * pitch_9 + longlong(int(59) & pair_9);
    longlong _S3550 = _S3547 / bounds_stride_12;
    float2  mm0_181 = *(bounds_12 + int(_S3550));
    longlong _S3551 = _S3548 / bounds_stride_12;
    float2  mm1_181 = *(bounds_12 + int(_S3551));
    longlong _S3552 = _S3549 / bounds_stride_12;
    float2  * _S3553 = bounds_12 + int(_S3552);
    float _S3554 = mm0_181.x;
    float _S3555 = mm1_181.x;
    float _S3556 = (*_S3553).x;
    float3  _S3557 = _S3546 + make_float3 (pSH20_7) * make_float3 (_S3554 + (mm0_181.y - _S3554) * (float(*(packed_12 + _S3547)) * 0.00392156885936856f), _S3555 + (mm1_181.y - _S3555) * (float(*(packed_12 + _S3548)) * 0.00392156885936856f), _S3556 + ((*_S3553).y - _S3556) * (float(*(packed_12 + _S3549)) * 0.00392156885936856f));
    longlong _S3558 = base_12 + longlong(int(60) >> pair_9) * pitch_9 + longlong(int(60) & pair_9);
    longlong _S3559 = base_12 + longlong(int(61) >> pair_9) * pitch_9 + longlong(int(61) & pair_9);
    longlong _S3560 = base_12 + longlong(int(62) >> pair_9) * pitch_9 + longlong(int(62) & pair_9);
    longlong _S3561 = _S3558 / bounds_stride_12;
    float2  mm0_182 = *(bounds_12 + int(_S3561));
    longlong _S3562 = _S3559 / bounds_stride_12;
    float2  mm1_182 = *(bounds_12 + int(_S3562));
    longlong _S3563 = _S3560 / bounds_stride_12;
    float2  * _S3564 = bounds_12 + int(_S3563);
    float _S3565 = mm0_182.x;
    float _S3566 = mm1_182.x;
    float _S3567 = (*_S3564).x;
    float3  _S3568 = _S3557 + make_float3 (pSH21_5) * make_float3 (_S3565 + (mm0_182.y - _S3565) * (float(*(packed_12 + _S3558)) * 0.00392156885936856f), _S3566 + (mm1_182.y - _S3566) * (float(*(packed_12 + _S3559)) * 0.00392156885936856f), _S3567 + ((*_S3564).y - _S3567) * (float(*(packed_12 + _S3560)) * 0.00392156885936856f));
    longlong _S3569 = base_12 + longlong(int(63) >> pair_9) * pitch_9 + longlong(int(63) & pair_9);
    longlong _S3570 = base_12 + longlong(int(64) >> pair_9) * pitch_9 + longlong(int(64) & pair_9);
    longlong _S3571 = base_12 + longlong(int(65) >> pair_9) * pitch_9 + longlong(int(65) & pair_9);
    longlong _S3572 = _S3569 / bounds_stride_12;
    float2  mm0_183 = *(bounds_12 + int(_S3572));
    longlong _S3573 = _S3570 / bounds_stride_12;
    float2  mm1_183 = *(bounds_12 + int(_S3573));
    longlong _S3574 = _S3571 / bounds_stride_12;
    float2  * _S3575 = bounds_12 + int(_S3574);
    float _S3576 = mm0_183.x;
    float _S3577 = mm1_183.x;
    float _S3578 = (*_S3575).x;
    float3  _S3579 = _S3568 + make_float3 (pSH22_5) * make_float3 (_S3576 + (mm0_183.y - _S3576) * (float(*(packed_12 + _S3569)) * 0.00392156885936856f), _S3577 + (mm1_183.y - _S3577) * (float(*(packed_12 + _S3570)) * 0.00392156885936856f), _S3578 + ((*_S3575).y - _S3578) * (float(*(packed_12 + _S3571)) * 0.00392156885936856f));
    longlong _S3580 = base_12 + longlong(int(66) >> pair_9) * pitch_9 + longlong(int(66) & pair_9);
    longlong _S3581 = base_12 + longlong(int(67) >> pair_9) * pitch_9 + longlong(int(67) & pair_9);
    longlong _S3582 = base_12 + longlong(int(68) >> pair_9) * pitch_9 + longlong(int(68) & pair_9);
    longlong _S3583 = _S3580 / bounds_stride_12;
    float2  mm0_184 = *(bounds_12 + int(_S3583));
    longlong _S3584 = _S3581 / bounds_stride_12;
    float2  mm1_184 = *(bounds_12 + int(_S3584));
    longlong _S3585 = _S3582 / bounds_stride_12;
    float2  * _S3586 = bounds_12 + int(_S3585);
    float _S3587 = mm0_184.x;
    float _S3588 = mm1_184.x;
    float _S3589 = (*_S3586).x;
    float3  _S3590 = _S3579 + make_float3 (pSH23_5) * make_float3 (_S3587 + (mm0_184.y - _S3587) * (float(*(packed_12 + _S3580)) * 0.00392156885936856f), _S3588 + (mm1_184.y - _S3588) * (float(*(packed_12 + _S3581)) * 0.00392156885936856f), _S3589 + ((*_S3586).y - _S3589) * (float(*(packed_12 + _S3582)) * 0.00392156885936856f));
    longlong _S3591 = base_12 + longlong(int(69) >> pair_9) * pitch_9 + longlong(int(69) & pair_9);
    longlong _S3592 = base_12 + longlong(int(70) >> pair_9) * pitch_9 + longlong(int(70) & pair_9);
    longlong _S3593 = base_12 + longlong(int(71) >> pair_9) * pitch_9 + longlong(int(71) & pair_9);
    longlong _S3594 = _S3591 / bounds_stride_12;
    float2  mm0_185 = *(bounds_12 + int(_S3594));
    longlong _S3595 = _S3592 / bounds_stride_12;
    float2  mm1_185 = *(bounds_12 + int(_S3595));
    longlong _S3596 = _S3593 / bounds_stride_12;
    float2  * _S3597 = bounds_12 + int(_S3596);
    float _S3598 = mm0_185.x;
    float _S3599 = mm1_185.x;
    float _S3600 = (*_S3597).x;
    return max_0(colors_39 + (_S3590 + make_float3 (pSH24_5) * make_float3 (_S3598 + (mm0_185.y - _S3598) * (float(*(packed_12 + _S3591)) * 0.00392156885936856f), _S3599 + (mm1_185.y - _S3599) * (float(*(packed_12 + _S3592)) * 0.00392156885936856f), _S3600 + ((*_S3597).y - _S3600) * (float(*(packed_12 + _S3593)) * 0.00392156885936856f))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh4_to_color_q8_vjp_inplace(float3  mean_43, Matrix<float, 3, 3>  R_43, float3  t_43, float3  coeff_dc_48, uchar * packed_13, float2  * bounds_13, longlong base_13, longlong bounds_stride_13, longlong pair_pitch_13, float3  v_colors_29, float3  * v_coeff_dc_28, float3  * v_coeffs_28, float3  * v_mean_28, Matrix<float, 3, 3>  * v_R_28, float3  * v_t_28)
{
    Matrix<float, 3, 3>  _S3601 = transpose_0(R_43);
    float3  _S3602 = mean_43 + mul_0(_S3601, t_43);
    float3  colors_40 = make_float3 (0.282094806432724f) * coeff_dc_48;
    float _S3603 = _S3602.x;
    float _S3604 = _S3602.y;
    float _S3605 = _S3602.z;
    float inv_norm_38 = (F32_rsqrt((_S3603 * _S3603 + _S3604 * _S3604 + _S3605 * _S3605)));
    float x_40 = _S3603 * inv_norm_38;
    float y_37 = _S3604 * inv_norm_38;
    float z_37 = _S3605 * inv_norm_38;
    float _S3606 = - y_37;
    int pair_10 = int((I64_min((pair_pitch_13), (1LL))));
    longlong pitch_10 = pair_pitch_13 + longlong(int(1) - pair_10);
    longlong _S3607 = base_13 + longlong(int(0) >> pair_10) * pitch_10 + longlong(int(0) & pair_10);
    longlong _S3608 = base_13 + longlong(int(1) >> pair_10) * pitch_10 + longlong(int(1) & pair_10);
    longlong _S3609 = base_13 + longlong(int(2) >> pair_10) * pitch_10 + longlong(int(2) & pair_10);
    longlong _S3610 = _S3607 / bounds_stride_13;
    float2  mm0_186 = *(bounds_13 + int(_S3610));
    longlong _S3611 = _S3608 / bounds_stride_13;
    float2  mm1_186 = *(bounds_13 + int(_S3611));
    longlong _S3612 = _S3609 / bounds_stride_13;
    float2  * _S3613 = bounds_13 + int(_S3612);
    float _S3614 = mm0_186.x;
    uchar * _S3615 = packed_13 + _S3607;
    float _S3616 = mm1_186.x;
    uchar * _S3617 = packed_13 + _S3608;
    float _S3618 = (*_S3613).x;
    uchar * _S3619 = packed_13 + _S3609;
    float3  _S3620 = make_float3 (_S3606) * make_float3 (_S3614 + (mm0_186.y - _S3614) * (float(*_S3615) * 0.00392156885936856f), _S3616 + (mm1_186.y - _S3616) * (float(*_S3617) * 0.00392156885936856f), _S3618 + ((*_S3613).y - _S3618) * (float(*_S3619) * 0.00392156885936856f));
    longlong _S3621 = base_13 + longlong(int(3) >> pair_10) * pitch_10 + longlong(int(3) & pair_10);
    longlong _S3622 = base_13 + longlong(int(4) >> pair_10) * pitch_10 + longlong(int(4) & pair_10);
    longlong _S3623 = base_13 + longlong(int(5) >> pair_10) * pitch_10 + longlong(int(5) & pair_10);
    longlong _S3624 = _S3621 / bounds_stride_13;
    float2  mm0_187 = *(bounds_13 + int(_S3624));
    longlong _S3625 = _S3622 / bounds_stride_13;
    float2  mm1_187 = *(bounds_13 + int(_S3625));
    longlong _S3626 = _S3623 / bounds_stride_13;
    float2  * _S3627 = bounds_13 + int(_S3626);
    float _S3628 = mm0_187.x;
    uchar * _S3629 = packed_13 + _S3621;
    float _S3630 = mm1_187.x;
    uchar * _S3631 = packed_13 + _S3622;
    float _S3632 = (*_S3627).x;
    uchar * _S3633 = packed_13 + _S3623;
    float3  _S3634 = _S3620 + make_float3 (z_37) * make_float3 (_S3628 + (mm0_187.y - _S3628) * (float(*_S3629) * 0.00392156885936856f), _S3630 + (mm1_187.y - _S3630) * (float(*_S3631) * 0.00392156885936856f), _S3632 + ((*_S3627).y - _S3632) * (float(*_S3633) * 0.00392156885936856f));
    longlong _S3635 = base_13 + longlong(int(6) >> pair_10) * pitch_10 + longlong(int(6) & pair_10);
    longlong _S3636 = base_13 + longlong(int(7) >> pair_10) * pitch_10 + longlong(int(7) & pair_10);
    longlong _S3637 = base_13 + longlong(int(8) >> pair_10) * pitch_10 + longlong(int(8) & pair_10);
    longlong _S3638 = _S3635 / bounds_stride_13;
    float2  mm0_188 = *(bounds_13 + int(_S3638));
    longlong _S3639 = _S3636 / bounds_stride_13;
    float2  mm1_188 = *(bounds_13 + int(_S3639));
    longlong _S3640 = _S3637 / bounds_stride_13;
    float2  * _S3641 = bounds_13 + int(_S3640);
    float _S3642 = mm0_188.x;
    uchar * _S3643 = packed_13 + _S3635;
    float _S3644 = mm1_188.x;
    uchar * _S3645 = packed_13 + _S3636;
    float _S3646 = (*_S3641).x;
    uchar * _S3647 = packed_13 + _S3637;
    float3  colors_41 = colors_40 + make_float3 (0.48860251903533936f) * (_S3634 - make_float3 (x_40) * make_float3 (_S3642 + (mm0_188.y - _S3642) * (float(*_S3643) * 0.00392156885936856f), _S3644 + (mm1_188.y - _S3644) * (float(*_S3645) * 0.00392156885936856f), _S3646 + ((*_S3641).y - _S3646) * (float(*_S3647) * 0.00392156885936856f)));
    float z2_19 = z_37 * z_37;
    float fTmp0B_29 = -1.09254848957061768f * z_37;
    float fC1_19 = x_40 * x_40 - y_37 * y_37;
    float _S3648 = 2.0f * x_40;
    float fS1_19 = _S3648 * y_37;
    float pSH6_25 = 0.94617468118667603f * z2_19 - 0.31539157032966614f;
    float pSH7_22 = fTmp0B_29 * x_40;
    float pSH5_22 = fTmp0B_29 * y_37;
    float pSH8_22 = 0.54627424478530884f * fC1_19;
    float pSH4_22 = 0.54627424478530884f * fS1_19;
    longlong _S3649 = base_13 + longlong(int(9) >> pair_10) * pitch_10 + longlong(int(9) & pair_10);
    longlong _S3650 = base_13 + longlong(int(10) >> pair_10) * pitch_10 + longlong(int(10) & pair_10);
    longlong _S3651 = base_13 + longlong(int(11) >> pair_10) * pitch_10 + longlong(int(11) & pair_10);
    longlong _S3652 = _S3649 / bounds_stride_13;
    float2  mm0_189 = *(bounds_13 + int(_S3652));
    longlong _S3653 = _S3650 / bounds_stride_13;
    float2  mm1_189 = *(bounds_13 + int(_S3653));
    longlong _S3654 = _S3651 / bounds_stride_13;
    float2  * _S3655 = bounds_13 + int(_S3654);
    float _S3656 = mm0_189.x;
    uchar * _S3657 = packed_13 + _S3649;
    float _S3658 = mm1_189.x;
    uchar * _S3659 = packed_13 + _S3650;
    float _S3660 = (*_S3655).x;
    uchar * _S3661 = packed_13 + _S3651;
    float3  _S3662 = make_float3 (pSH4_22) * make_float3 (_S3656 + (mm0_189.y - _S3656) * (float(*_S3657) * 0.00392156885936856f), _S3658 + (mm1_189.y - _S3658) * (float(*_S3659) * 0.00392156885936856f), _S3660 + ((*_S3655).y - _S3660) * (float(*_S3661) * 0.00392156885936856f));
    longlong _S3663 = base_13 + longlong(int(12) >> pair_10) * pitch_10 + longlong(int(12) & pair_10);
    longlong _S3664 = base_13 + longlong(int(13) >> pair_10) * pitch_10 + longlong(int(13) & pair_10);
    longlong _S3665 = base_13 + longlong(int(14) >> pair_10) * pitch_10 + longlong(int(14) & pair_10);
    longlong _S3666 = _S3663 / bounds_stride_13;
    float2  mm0_190 = *(bounds_13 + int(_S3666));
    longlong _S3667 = _S3664 / bounds_stride_13;
    float2  mm1_190 = *(bounds_13 + int(_S3667));
    longlong _S3668 = _S3665 / bounds_stride_13;
    float2  * _S3669 = bounds_13 + int(_S3668);
    float _S3670 = mm0_190.x;
    uchar * _S3671 = packed_13 + _S3663;
    float _S3672 = mm1_190.x;
    uchar * _S3673 = packed_13 + _S3664;
    float _S3674 = (*_S3669).x;
    uchar * _S3675 = packed_13 + _S3665;
    float3  _S3676 = _S3662 + make_float3 (pSH5_22) * make_float3 (_S3670 + (mm0_190.y - _S3670) * (float(*_S3671) * 0.00392156885936856f), _S3672 + (mm1_190.y - _S3672) * (float(*_S3673) * 0.00392156885936856f), _S3674 + ((*_S3669).y - _S3674) * (float(*_S3675) * 0.00392156885936856f));
    longlong _S3677 = base_13 + longlong(int(15) >> pair_10) * pitch_10 + longlong(int(15) & pair_10);
    longlong _S3678 = base_13 + longlong(int(16) >> pair_10) * pitch_10 + longlong(int(16) & pair_10);
    longlong _S3679 = base_13 + longlong(int(17) >> pair_10) * pitch_10 + longlong(int(17) & pair_10);
    longlong _S3680 = _S3677 / bounds_stride_13;
    float2  mm0_191 = *(bounds_13 + int(_S3680));
    longlong _S3681 = _S3678 / bounds_stride_13;
    float2  mm1_191 = *(bounds_13 + int(_S3681));
    longlong _S3682 = _S3679 / bounds_stride_13;
    float2  * _S3683 = bounds_13 + int(_S3682);
    float _S3684 = mm0_191.x;
    uchar * _S3685 = packed_13 + _S3677;
    float _S3686 = mm1_191.x;
    uchar * _S3687 = packed_13 + _S3678;
    float _S3688 = (*_S3683).x;
    uchar * _S3689 = packed_13 + _S3679;
    float3  _S3690 = _S3676 + make_float3 (pSH6_25) * make_float3 (_S3684 + (mm0_191.y - _S3684) * (float(*_S3685) * 0.00392156885936856f), _S3686 + (mm1_191.y - _S3686) * (float(*_S3687) * 0.00392156885936856f), _S3688 + ((*_S3683).y - _S3688) * (float(*_S3689) * 0.00392156885936856f));
    longlong _S3691 = base_13 + longlong(int(18) >> pair_10) * pitch_10 + longlong(int(18) & pair_10);
    longlong _S3692 = base_13 + longlong(int(19) >> pair_10) * pitch_10 + longlong(int(19) & pair_10);
    longlong _S3693 = base_13 + longlong(int(20) >> pair_10) * pitch_10 + longlong(int(20) & pair_10);
    longlong _S3694 = _S3691 / bounds_stride_13;
    float2  mm0_192 = *(bounds_13 + int(_S3694));
    longlong _S3695 = _S3692 / bounds_stride_13;
    float2  mm1_192 = *(bounds_13 + int(_S3695));
    longlong _S3696 = _S3693 / bounds_stride_13;
    float2  * _S3697 = bounds_13 + int(_S3696);
    float _S3698 = mm0_192.x;
    uchar * _S3699 = packed_13 + _S3691;
    float _S3700 = mm1_192.x;
    uchar * _S3701 = packed_13 + _S3692;
    float _S3702 = (*_S3697).x;
    uchar * _S3703 = packed_13 + _S3693;
    float3  _S3704 = _S3690 + make_float3 (pSH7_22) * make_float3 (_S3698 + (mm0_192.y - _S3698) * (float(*_S3699) * 0.00392156885936856f), _S3700 + (mm1_192.y - _S3700) * (float(*_S3701) * 0.00392156885936856f), _S3702 + ((*_S3697).y - _S3702) * (float(*_S3703) * 0.00392156885936856f));
    longlong _S3705 = base_13 + longlong(int(21) >> pair_10) * pitch_10 + longlong(int(21) & pair_10);
    longlong _S3706 = base_13 + longlong(int(22) >> pair_10) * pitch_10 + longlong(int(22) & pair_10);
    longlong _S3707 = base_13 + longlong(int(23) >> pair_10) * pitch_10 + longlong(int(23) & pair_10);
    longlong _S3708 = _S3705 / bounds_stride_13;
    float2  mm0_193 = *(bounds_13 + int(_S3708));
    longlong _S3709 = _S3706 / bounds_stride_13;
    float2  mm1_193 = *(bounds_13 + int(_S3709));
    longlong _S3710 = _S3707 / bounds_stride_13;
    float2  * _S3711 = bounds_13 + int(_S3710);
    float _S3712 = mm0_193.x;
    uchar * _S3713 = packed_13 + _S3705;
    float _S3714 = mm1_193.x;
    uchar * _S3715 = packed_13 + _S3706;
    float _S3716 = (*_S3711).x;
    uchar * _S3717 = packed_13 + _S3707;
    float3  colors_42 = colors_41 + (_S3704 + make_float3 (pSH8_22) * make_float3 (_S3712 + (mm0_193.y - _S3712) * (float(*_S3713) * 0.00392156885936856f), _S3714 + (mm1_193.y - _S3714) * (float(*_S3715) * 0.00392156885936856f), _S3716 + ((*_S3711).y - _S3716) * (float(*_S3717) * 0.00392156885936856f)));
    float fTmp0C_19 = -2.28522896766662598f * z2_19 + 0.4570457935333252f;
    float fTmp1B_19 = 1.44530570507049561f * z_37;
    float fC2_9 = x_40 * fC1_19 - y_37 * fS1_19;
    float fS2_9 = x_40 * fS1_19 + y_37 * fC1_19;
    float pSH12_17 = z_37 * (1.86588168144226074f * z2_19 - 1.11952900886535645f);
    float pSH13_14 = fTmp0C_19 * x_40;
    float pSH11_14 = fTmp0C_19 * y_37;
    float pSH14_14 = fTmp1B_19 * fC1_19;
    float pSH10_14 = fTmp1B_19 * fS1_19;
    float pSH15_14 = -0.59004360437393188f * fC2_9;
    float pSH9_14 = -0.59004360437393188f * fS2_9;
    longlong _S3718 = base_13 + longlong(int(24) >> pair_10) * pitch_10 + longlong(int(24) & pair_10);
    longlong _S3719 = base_13 + longlong(int(25) >> pair_10) * pitch_10 + longlong(int(25) & pair_10);
    longlong _S3720 = base_13 + longlong(int(26) >> pair_10) * pitch_10 + longlong(int(26) & pair_10);
    longlong _S3721 = _S3718 / bounds_stride_13;
    float2  mm0_194 = *(bounds_13 + int(_S3721));
    longlong _S3722 = _S3719 / bounds_stride_13;
    float2  mm1_194 = *(bounds_13 + int(_S3722));
    longlong _S3723 = _S3720 / bounds_stride_13;
    float2  * _S3724 = bounds_13 + int(_S3723);
    float _S3725 = mm0_194.x;
    uchar * _S3726 = packed_13 + _S3718;
    float _S3727 = mm1_194.x;
    uchar * _S3728 = packed_13 + _S3719;
    float _S3729 = (*_S3724).x;
    uchar * _S3730 = packed_13 + _S3720;
    float3  _S3731 = make_float3 (pSH9_14) * make_float3 (_S3725 + (mm0_194.y - _S3725) * (float(*_S3726) * 0.00392156885936856f), _S3727 + (mm1_194.y - _S3727) * (float(*_S3728) * 0.00392156885936856f), _S3729 + ((*_S3724).y - _S3729) * (float(*_S3730) * 0.00392156885936856f));
    longlong _S3732 = base_13 + longlong(int(27) >> pair_10) * pitch_10 + longlong(int(27) & pair_10);
    longlong _S3733 = base_13 + longlong(int(28) >> pair_10) * pitch_10 + longlong(int(28) & pair_10);
    longlong _S3734 = base_13 + longlong(int(29) >> pair_10) * pitch_10 + longlong(int(29) & pair_10);
    longlong _S3735 = _S3732 / bounds_stride_13;
    float2  mm0_195 = *(bounds_13 + int(_S3735));
    longlong _S3736 = _S3733 / bounds_stride_13;
    float2  mm1_195 = *(bounds_13 + int(_S3736));
    longlong _S3737 = _S3734 / bounds_stride_13;
    float2  * _S3738 = bounds_13 + int(_S3737);
    float _S3739 = mm0_195.x;
    uchar * _S3740 = packed_13 + _S3732;
    float _S3741 = mm1_195.x;
    uchar * _S3742 = packed_13 + _S3733;
    float _S3743 = (*_S3738).x;
    uchar * _S3744 = packed_13 + _S3734;
    float3  _S3745 = _S3731 + make_float3 (pSH10_14) * make_float3 (_S3739 + (mm0_195.y - _S3739) * (float(*_S3740) * 0.00392156885936856f), _S3741 + (mm1_195.y - _S3741) * (float(*_S3742) * 0.00392156885936856f), _S3743 + ((*_S3738).y - _S3743) * (float(*_S3744) * 0.00392156885936856f));
    longlong _S3746 = base_13 + longlong(int(30) >> pair_10) * pitch_10 + longlong(int(30) & pair_10);
    longlong _S3747 = base_13 + longlong(int(31) >> pair_10) * pitch_10 + longlong(int(31) & pair_10);
    longlong _S3748 = base_13 + longlong(int(32) >> pair_10) * pitch_10 + longlong(int(32) & pair_10);
    longlong _S3749 = _S3746 / bounds_stride_13;
    float2  mm0_196 = *(bounds_13 + int(_S3749));
    longlong _S3750 = _S3747 / bounds_stride_13;
    float2  mm1_196 = *(bounds_13 + int(_S3750));
    longlong _S3751 = _S3748 / bounds_stride_13;
    float2  * _S3752 = bounds_13 + int(_S3751);
    float _S3753 = mm0_196.x;
    uchar * _S3754 = packed_13 + _S3746;
    float _S3755 = mm1_196.x;
    uchar * _S3756 = packed_13 + _S3747;
    float _S3757 = (*_S3752).x;
    uchar * _S3758 = packed_13 + _S3748;
    float3  _S3759 = _S3745 + make_float3 (pSH11_14) * make_float3 (_S3753 + (mm0_196.y - _S3753) * (float(*_S3754) * 0.00392156885936856f), _S3755 + (mm1_196.y - _S3755) * (float(*_S3756) * 0.00392156885936856f), _S3757 + ((*_S3752).y - _S3757) * (float(*_S3758) * 0.00392156885936856f));
    longlong _S3760 = base_13 + longlong(int(33) >> pair_10) * pitch_10 + longlong(int(33) & pair_10);
    longlong _S3761 = base_13 + longlong(int(34) >> pair_10) * pitch_10 + longlong(int(34) & pair_10);
    longlong _S3762 = base_13 + longlong(int(35) >> pair_10) * pitch_10 + longlong(int(35) & pair_10);
    longlong _S3763 = _S3760 / bounds_stride_13;
    float2  mm0_197 = *(bounds_13 + int(_S3763));
    longlong _S3764 = _S3761 / bounds_stride_13;
    float2  mm1_197 = *(bounds_13 + int(_S3764));
    longlong _S3765 = _S3762 / bounds_stride_13;
    float2  * _S3766 = bounds_13 + int(_S3765);
    float _S3767 = mm0_197.x;
    uchar * _S3768 = packed_13 + _S3760;
    float _S3769 = mm1_197.x;
    uchar * _S3770 = packed_13 + _S3761;
    float _S3771 = (*_S3766).x;
    uchar * _S3772 = packed_13 + _S3762;
    float3  _S3773 = _S3759 + make_float3 (pSH12_17) * make_float3 (_S3767 + (mm0_197.y - _S3767) * (float(*_S3768) * 0.00392156885936856f), _S3769 + (mm1_197.y - _S3769) * (float(*_S3770) * 0.00392156885936856f), _S3771 + ((*_S3766).y - _S3771) * (float(*_S3772) * 0.00392156885936856f));
    longlong _S3774 = base_13 + longlong(int(36) >> pair_10) * pitch_10 + longlong(int(36) & pair_10);
    longlong _S3775 = base_13 + longlong(int(37) >> pair_10) * pitch_10 + longlong(int(37) & pair_10);
    longlong _S3776 = base_13 + longlong(int(38) >> pair_10) * pitch_10 + longlong(int(38) & pair_10);
    longlong _S3777 = _S3774 / bounds_stride_13;
    float2  mm0_198 = *(bounds_13 + int(_S3777));
    longlong _S3778 = _S3775 / bounds_stride_13;
    float2  mm1_198 = *(bounds_13 + int(_S3778));
    longlong _S3779 = _S3776 / bounds_stride_13;
    float2  * _S3780 = bounds_13 + int(_S3779);
    float _S3781 = mm0_198.x;
    uchar * _S3782 = packed_13 + _S3774;
    float _S3783 = mm1_198.x;
    uchar * _S3784 = packed_13 + _S3775;
    float _S3785 = (*_S3780).x;
    uchar * _S3786 = packed_13 + _S3776;
    float3  _S3787 = _S3773 + make_float3 (pSH13_14) * make_float3 (_S3781 + (mm0_198.y - _S3781) * (float(*_S3782) * 0.00392156885936856f), _S3783 + (mm1_198.y - _S3783) * (float(*_S3784) * 0.00392156885936856f), _S3785 + ((*_S3780).y - _S3785) * (float(*_S3786) * 0.00392156885936856f));
    longlong _S3788 = base_13 + longlong(int(39) >> pair_10) * pitch_10 + longlong(int(39) & pair_10);
    longlong _S3789 = base_13 + longlong(int(40) >> pair_10) * pitch_10 + longlong(int(40) & pair_10);
    longlong _S3790 = base_13 + longlong(int(41) >> pair_10) * pitch_10 + longlong(int(41) & pair_10);
    longlong _S3791 = _S3788 / bounds_stride_13;
    float2  mm0_199 = *(bounds_13 + int(_S3791));
    longlong _S3792 = _S3789 / bounds_stride_13;
    float2  mm1_199 = *(bounds_13 + int(_S3792));
    longlong _S3793 = _S3790 / bounds_stride_13;
    float2  * _S3794 = bounds_13 + int(_S3793);
    float _S3795 = mm0_199.x;
    uchar * _S3796 = packed_13 + _S3788;
    float _S3797 = mm1_199.x;
    uchar * _S3798 = packed_13 + _S3789;
    float _S3799 = (*_S3794).x;
    uchar * _S3800 = packed_13 + _S3790;
    float3  _S3801 = _S3787 + make_float3 (pSH14_14) * make_float3 (_S3795 + (mm0_199.y - _S3795) * (float(*_S3796) * 0.00392156885936856f), _S3797 + (mm1_199.y - _S3797) * (float(*_S3798) * 0.00392156885936856f), _S3799 + ((*_S3794).y - _S3799) * (float(*_S3800) * 0.00392156885936856f));
    longlong _S3802 = base_13 + longlong(int(42) >> pair_10) * pitch_10 + longlong(int(42) & pair_10);
    longlong _S3803 = base_13 + longlong(int(43) >> pair_10) * pitch_10 + longlong(int(43) & pair_10);
    longlong _S3804 = base_13 + longlong(int(44) >> pair_10) * pitch_10 + longlong(int(44) & pair_10);
    longlong _S3805 = _S3802 / bounds_stride_13;
    float2  mm0_200 = *(bounds_13 + int(_S3805));
    longlong _S3806 = _S3803 / bounds_stride_13;
    float2  mm1_200 = *(bounds_13 + int(_S3806));
    longlong _S3807 = _S3804 / bounds_stride_13;
    float2  * _S3808 = bounds_13 + int(_S3807);
    float _S3809 = mm0_200.x;
    uchar * _S3810 = packed_13 + _S3802;
    float _S3811 = mm1_200.x;
    uchar * _S3812 = packed_13 + _S3803;
    float _S3813 = (*_S3808).x;
    uchar * _S3814 = packed_13 + _S3804;
    float3  colors_43 = colors_42 + (_S3801 + make_float3 (pSH15_14) * make_float3 (_S3809 + (mm0_200.y - _S3809) * (float(*_S3810) * 0.00392156885936856f), _S3811 + (mm1_200.y - _S3811) * (float(*_S3812) * 0.00392156885936856f), _S3813 + ((*_S3808).y - _S3813) * (float(*_S3814) * 0.00392156885936856f)));
    float fTmp0D_9 = z_37 * (-4.68332576751708984f * z2_19 + 2.00713968276977539f);
    float fTmp1C_9 = 3.31161141395568848f * z2_19 - 0.47308734059333801f;
    float fTmp2B_9 = -1.77013075351715088f * z_37;
    float _S3815 = 1.9843134880065918f * z_37 * pSH12_17;
    float pSH20_8 = _S3815 - 1.00623059272766113f * pSH6_25;
    float pSH21_6 = fTmp0D_9 * x_40;
    float pSH19_6 = fTmp0D_9 * y_37;
    float pSH22_6 = fTmp1C_9 * fC1_19;
    float pSH18_6 = fTmp1C_9 * fS1_19;
    float pSH23_6 = fTmp2B_9 * fC2_9;
    float pSH17_6 = fTmp2B_9 * fS2_9;
    float pSH24_6 = 0.62583571672439575f * (x_40 * fC2_9 - y_37 * fS2_9);
    float pSH16_6 = 0.62583571672439575f * (x_40 * fS2_9 + y_37 * fC2_9);
    longlong _S3816 = base_13 + longlong(int(45) >> pair_10) * pitch_10 + longlong(int(45) & pair_10);
    longlong _S3817 = base_13 + longlong(int(46) >> pair_10) * pitch_10 + longlong(int(46) & pair_10);
    longlong _S3818 = base_13 + longlong(int(47) >> pair_10) * pitch_10 + longlong(int(47) & pair_10);
    longlong _S3819 = _S3816 / bounds_stride_13;
    float2  mm0_201 = *(bounds_13 + int(_S3819));
    longlong _S3820 = _S3817 / bounds_stride_13;
    float2  mm1_201 = *(bounds_13 + int(_S3820));
    longlong _S3821 = _S3818 / bounds_stride_13;
    float2  * _S3822 = bounds_13 + int(_S3821);
    float _S3823 = mm0_201.x;
    uchar * _S3824 = packed_13 + _S3816;
    float _S3825 = mm1_201.x;
    uchar * _S3826 = packed_13 + _S3817;
    float _S3827 = (*_S3822).x;
    uchar * _S3828 = packed_13 + _S3818;
    float3  _S3829 = make_float3 (pSH16_6) * make_float3 (_S3823 + (mm0_201.y - _S3823) * (float(*_S3824) * 0.00392156885936856f), _S3825 + (mm1_201.y - _S3825) * (float(*_S3826) * 0.00392156885936856f), _S3827 + ((*_S3822).y - _S3827) * (float(*_S3828) * 0.00392156885936856f));
    longlong _S3830 = base_13 + longlong(int(48) >> pair_10) * pitch_10 + longlong(int(48) & pair_10);
    longlong _S3831 = base_13 + longlong(int(49) >> pair_10) * pitch_10 + longlong(int(49) & pair_10);
    longlong _S3832 = base_13 + longlong(int(50) >> pair_10) * pitch_10 + longlong(int(50) & pair_10);
    longlong _S3833 = _S3830 / bounds_stride_13;
    float2  mm0_202 = *(bounds_13 + int(_S3833));
    longlong _S3834 = _S3831 / bounds_stride_13;
    float2  mm1_202 = *(bounds_13 + int(_S3834));
    longlong _S3835 = _S3832 / bounds_stride_13;
    float2  * _S3836 = bounds_13 + int(_S3835);
    float _S3837 = mm0_202.x;
    uchar * _S3838 = packed_13 + _S3830;
    float _S3839 = mm1_202.x;
    uchar * _S3840 = packed_13 + _S3831;
    float _S3841 = (*_S3836).x;
    uchar * _S3842 = packed_13 + _S3832;
    float3  _S3843 = _S3829 + make_float3 (pSH17_6) * make_float3 (_S3837 + (mm0_202.y - _S3837) * (float(*_S3838) * 0.00392156885936856f), _S3839 + (mm1_202.y - _S3839) * (float(*_S3840) * 0.00392156885936856f), _S3841 + ((*_S3836).y - _S3841) * (float(*_S3842) * 0.00392156885936856f));
    longlong _S3844 = base_13 + longlong(int(51) >> pair_10) * pitch_10 + longlong(int(51) & pair_10);
    longlong _S3845 = base_13 + longlong(int(52) >> pair_10) * pitch_10 + longlong(int(52) & pair_10);
    longlong _S3846 = base_13 + longlong(int(53) >> pair_10) * pitch_10 + longlong(int(53) & pair_10);
    longlong _S3847 = _S3844 / bounds_stride_13;
    float2  mm0_203 = *(bounds_13 + int(_S3847));
    longlong _S3848 = _S3845 / bounds_stride_13;
    float2  mm1_203 = *(bounds_13 + int(_S3848));
    longlong _S3849 = _S3846 / bounds_stride_13;
    float2  * _S3850 = bounds_13 + int(_S3849);
    float _S3851 = mm0_203.x;
    uchar * _S3852 = packed_13 + _S3844;
    float _S3853 = mm1_203.x;
    uchar * _S3854 = packed_13 + _S3845;
    float _S3855 = (*_S3850).x;
    uchar * _S3856 = packed_13 + _S3846;
    float3  _S3857 = _S3843 + make_float3 (pSH18_6) * make_float3 (_S3851 + (mm0_203.y - _S3851) * (float(*_S3852) * 0.00392156885936856f), _S3853 + (mm1_203.y - _S3853) * (float(*_S3854) * 0.00392156885936856f), _S3855 + ((*_S3850).y - _S3855) * (float(*_S3856) * 0.00392156885936856f));
    longlong _S3858 = base_13 + longlong(int(54) >> pair_10) * pitch_10 + longlong(int(54) & pair_10);
    longlong _S3859 = base_13 + longlong(int(55) >> pair_10) * pitch_10 + longlong(int(55) & pair_10);
    longlong _S3860 = base_13 + longlong(int(56) >> pair_10) * pitch_10 + longlong(int(56) & pair_10);
    longlong _S3861 = _S3858 / bounds_stride_13;
    float2  mm0_204 = *(bounds_13 + int(_S3861));
    longlong _S3862 = _S3859 / bounds_stride_13;
    float2  mm1_204 = *(bounds_13 + int(_S3862));
    longlong _S3863 = _S3860 / bounds_stride_13;
    float2  * _S3864 = bounds_13 + int(_S3863);
    float _S3865 = mm0_204.x;
    uchar * _S3866 = packed_13 + _S3858;
    float _S3867 = mm1_204.x;
    uchar * _S3868 = packed_13 + _S3859;
    float _S3869 = (*_S3864).x;
    uchar * _S3870 = packed_13 + _S3860;
    float3  _S3871 = _S3857 + make_float3 (pSH19_6) * make_float3 (_S3865 + (mm0_204.y - _S3865) * (float(*_S3866) * 0.00392156885936856f), _S3867 + (mm1_204.y - _S3867) * (float(*_S3868) * 0.00392156885936856f), _S3869 + ((*_S3864).y - _S3869) * (float(*_S3870) * 0.00392156885936856f));
    longlong _S3872 = base_13 + longlong(int(57) >> pair_10) * pitch_10 + longlong(int(57) & pair_10);
    longlong _S3873 = base_13 + longlong(int(58) >> pair_10) * pitch_10 + longlong(int(58) & pair_10);
    longlong _S3874 = base_13 + longlong(int(59) >> pair_10) * pitch_10 + longlong(int(59) & pair_10);
    longlong _S3875 = _S3872 / bounds_stride_13;
    float2  mm0_205 = *(bounds_13 + int(_S3875));
    longlong _S3876 = _S3873 / bounds_stride_13;
    float2  mm1_205 = *(bounds_13 + int(_S3876));
    longlong _S3877 = _S3874 / bounds_stride_13;
    float2  * _S3878 = bounds_13 + int(_S3877);
    float _S3879 = mm0_205.x;
    uchar * _S3880 = packed_13 + _S3872;
    float _S3881 = mm1_205.x;
    uchar * _S3882 = packed_13 + _S3873;
    float _S3883 = (*_S3878).x;
    uchar * _S3884 = packed_13 + _S3874;
    float3  _S3885 = _S3871 + make_float3 (pSH20_8) * make_float3 (_S3879 + (mm0_205.y - _S3879) * (float(*_S3880) * 0.00392156885936856f), _S3881 + (mm1_205.y - _S3881) * (float(*_S3882) * 0.00392156885936856f), _S3883 + ((*_S3878).y - _S3883) * (float(*_S3884) * 0.00392156885936856f));
    longlong _S3886 = base_13 + longlong(int(60) >> pair_10) * pitch_10 + longlong(int(60) & pair_10);
    longlong _S3887 = base_13 + longlong(int(61) >> pair_10) * pitch_10 + longlong(int(61) & pair_10);
    longlong _S3888 = base_13 + longlong(int(62) >> pair_10) * pitch_10 + longlong(int(62) & pair_10);
    longlong _S3889 = _S3886 / bounds_stride_13;
    float2  mm0_206 = *(bounds_13 + int(_S3889));
    longlong _S3890 = _S3887 / bounds_stride_13;
    float2  mm1_206 = *(bounds_13 + int(_S3890));
    longlong _S3891 = _S3888 / bounds_stride_13;
    float2  * _S3892 = bounds_13 + int(_S3891);
    float _S3893 = mm0_206.x;
    uchar * _S3894 = packed_13 + _S3886;
    float _S3895 = mm1_206.x;
    uchar * _S3896 = packed_13 + _S3887;
    float _S3897 = (*_S3892).x;
    uchar * _S3898 = packed_13 + _S3888;
    float3  _S3899 = _S3885 + make_float3 (pSH21_6) * make_float3 (_S3893 + (mm0_206.y - _S3893) * (float(*_S3894) * 0.00392156885936856f), _S3895 + (mm1_206.y - _S3895) * (float(*_S3896) * 0.00392156885936856f), _S3897 + ((*_S3892).y - _S3897) * (float(*_S3898) * 0.00392156885936856f));
    longlong _S3900 = base_13 + longlong(int(63) >> pair_10) * pitch_10 + longlong(int(63) & pair_10);
    longlong _S3901 = base_13 + longlong(int(64) >> pair_10) * pitch_10 + longlong(int(64) & pair_10);
    longlong _S3902 = base_13 + longlong(int(65) >> pair_10) * pitch_10 + longlong(int(65) & pair_10);
    longlong _S3903 = _S3900 / bounds_stride_13;
    float2  mm0_207 = *(bounds_13 + int(_S3903));
    longlong _S3904 = _S3901 / bounds_stride_13;
    float2  mm1_207 = *(bounds_13 + int(_S3904));
    longlong _S3905 = _S3902 / bounds_stride_13;
    float2  * _S3906 = bounds_13 + int(_S3905);
    float _S3907 = mm0_207.x;
    uchar * _S3908 = packed_13 + _S3900;
    float _S3909 = mm1_207.x;
    uchar * _S3910 = packed_13 + _S3901;
    float _S3911 = (*_S3906).x;
    uchar * _S3912 = packed_13 + _S3902;
    float3  _S3913 = _S3899 + make_float3 (pSH22_6) * make_float3 (_S3907 + (mm0_207.y - _S3907) * (float(*_S3908) * 0.00392156885936856f), _S3909 + (mm1_207.y - _S3909) * (float(*_S3910) * 0.00392156885936856f), _S3911 + ((*_S3906).y - _S3911) * (float(*_S3912) * 0.00392156885936856f));
    longlong _S3914 = base_13 + longlong(int(66) >> pair_10) * pitch_10 + longlong(int(66) & pair_10);
    longlong _S3915 = base_13 + longlong(int(67) >> pair_10) * pitch_10 + longlong(int(67) & pair_10);
    longlong _S3916 = base_13 + longlong(int(68) >> pair_10) * pitch_10 + longlong(int(68) & pair_10);
    longlong _S3917 = _S3914 / bounds_stride_13;
    float2  mm0_208 = *(bounds_13 + int(_S3917));
    longlong _S3918 = _S3915 / bounds_stride_13;
    float2  mm1_208 = *(bounds_13 + int(_S3918));
    longlong _S3919 = _S3916 / bounds_stride_13;
    float2  * _S3920 = bounds_13 + int(_S3919);
    float _S3921 = mm0_208.x;
    uchar * _S3922 = packed_13 + _S3914;
    float _S3923 = mm1_208.x;
    uchar * _S3924 = packed_13 + _S3915;
    float _S3925 = (*_S3920).x;
    uchar * _S3926 = packed_13 + _S3916;
    float3  _S3927 = _S3913 + make_float3 (pSH23_6) * make_float3 (_S3921 + (mm0_208.y - _S3921) * (float(*_S3922) * 0.00392156885936856f), _S3923 + (mm1_208.y - _S3923) * (float(*_S3924) * 0.00392156885936856f), _S3925 + ((*_S3920).y - _S3925) * (float(*_S3926) * 0.00392156885936856f));
    longlong _S3928 = base_13 + longlong(int(69) >> pair_10) * pitch_10 + longlong(int(69) & pair_10);
    longlong _S3929 = base_13 + longlong(int(70) >> pair_10) * pitch_10 + longlong(int(70) & pair_10);
    longlong _S3930 = base_13 + longlong(int(71) >> pair_10) * pitch_10 + longlong(int(71) & pair_10);
    longlong _S3931 = _S3928 / bounds_stride_13;
    float2  mm0_209 = *(bounds_13 + int(_S3931));
    longlong _S3932 = _S3929 / bounds_stride_13;
    float2  mm1_209 = *(bounds_13 + int(_S3932));
    longlong _S3933 = _S3930 / bounds_stride_13;
    float2  * _S3934 = bounds_13 + int(_S3933);
    float _S3935 = mm0_209.x;
    uchar * _S3936 = packed_13 + _S3928;
    float _S3937 = mm1_209.x;
    uchar * _S3938 = packed_13 + _S3929;
    float _S3939 = (*_S3934).x;
    uchar * _S3940 = packed_13 + _S3930;
    float3  colors_44 = colors_43 + (_S3927 + make_float3 (pSH24_6) * make_float3 (_S3935 + (mm0_209.y - _S3935) * (float(*_S3936) * 0.00392156885936856f), _S3937 + (mm1_209.y - _S3937) * (float(*_S3938) * 0.00392156885936856f), _S3939 + ((*_S3934).y - _S3939) * (float(*_S3940) * 0.00392156885936856f)));
    float3  _S3941 = v_colors_29 * make_float3 (float((colors_44.x) >= -0.5f), float((colors_44.y) >= -0.5f), float((colors_44.z) >= -0.5f));
    float3  v_viewdir_66 = {};
    *v_coeff_dc_28 = *v_coeff_dc_28 + make_float3 (0.282094806432724f) * _S3941;
    float3  * _S3942 = v_coeffs_28 + int(0);
    *_S3942 = *_S3942 + make_float3 (-0.48860251903533936f * y_37) * _S3941;
    float3  * _S3943 = v_coeffs_28 + int(1);
    *_S3943 = *_S3943 + make_float3 (0.48860251903533936f * z_37) * _S3941;
    float3  * _S3944 = v_coeffs_28 + int(2);
    *_S3944 = *_S3944 + make_float3 (-0.48860251903533936f * x_40) * _S3941;
    longlong _S3945 = _S3635 / bounds_stride_13;
    float2  mm0_210 = *(bounds_13 + int(_S3945));
    longlong _S3946 = _S3636 / bounds_stride_13;
    float2  mm1_210 = *(bounds_13 + int(_S3946));
    longlong _S3947 = _S3637 / bounds_stride_13;
    float2  * _S3948 = bounds_13 + int(_S3947);
    float _S3949 = mm0_210.x;
    float _S3950 = mm1_210.x;
    float _S3951 = (*_S3948).x;
    float _S3952 = -0.48860251903533936f * dot_0(make_float3 (_S3949 + (mm0_210.y - _S3949) * (float(*_S3643) * 0.00392156885936856f), _S3950 + (mm1_210.y - _S3950) * (float(*_S3645) * 0.00392156885936856f), _S3951 + ((*_S3948).y - _S3951) * (float(*_S3647) * 0.00392156885936856f)), _S3941);
    longlong _S3953 = _S3607 / bounds_stride_13;
    float2  mm0_211 = *(bounds_13 + int(_S3953));
    longlong _S3954 = _S3608 / bounds_stride_13;
    float2  mm1_211 = *(bounds_13 + int(_S3954));
    longlong _S3955 = _S3609 / bounds_stride_13;
    float2  * _S3956 = bounds_13 + int(_S3955);
    float _S3957 = mm0_211.x;
    float _S3958 = mm1_211.x;
    float _S3959 = (*_S3956).x;
    float _S3960 = -0.48860251903533936f * dot_0(make_float3 (_S3957 + (mm0_211.y - _S3957) * (float(*_S3615) * 0.00392156885936856f), _S3958 + (mm1_211.y - _S3958) * (float(*_S3617) * 0.00392156885936856f), _S3959 + ((*_S3956).y - _S3959) * (float(*_S3619) * 0.00392156885936856f)), _S3941);
    longlong _S3961 = _S3621 / bounds_stride_13;
    float2  mm0_212 = *(bounds_13 + int(_S3961));
    longlong _S3962 = _S3622 / bounds_stride_13;
    float2  mm1_212 = *(bounds_13 + int(_S3962));
    longlong _S3963 = _S3623 / bounds_stride_13;
    float2  * _S3964 = bounds_13 + int(_S3963);
    float _S3965 = mm0_212.x;
    float _S3966 = mm1_212.x;
    float _S3967 = (*_S3964).x;
    float _S3968 = 0.48860251903533936f * dot_0(make_float3 (_S3965 + (mm0_212.y - _S3965) * (float(*_S3629) * 0.00392156885936856f), _S3966 + (mm1_212.y - _S3966) * (float(*_S3631) * 0.00392156885936856f), _S3967 + ((*_S3964).y - _S3967) * (float(*_S3633) * 0.00392156885936856f)), _S3941);
    float3  * _S3969 = v_coeffs_28 + int(3);
    *_S3969 = *_S3969 + make_float3 (pSH4_22) * _S3941;
    float3  * _S3970 = v_coeffs_28 + int(4);
    *_S3970 = *_S3970 + make_float3 (pSH5_22) * _S3941;
    float3  * _S3971 = v_coeffs_28 + int(5);
    *_S3971 = *_S3971 + make_float3 (pSH6_25) * _S3941;
    float3  * _S3972 = v_coeffs_28 + int(6);
    *_S3972 = *_S3972 + make_float3 (pSH7_22) * _S3941;
    float3  * _S3973 = v_coeffs_28 + int(7);
    *_S3973 = *_S3973 + make_float3 (pSH8_22) * _S3941;
    float fC1_y_10 = -2.0f * y_37;
    float fS1_x_10 = 2.0f * y_37;
    float pSH6_z_12 = 1.89234936237335205f * z_37;
    float pSH7_z_10 = -1.09254848957061768f * x_40;
    float pSH5_z_10 = -1.09254848957061768f * y_37;
    float pSH8_x_16 = 0.54627424478530884f * _S3648;
    float pSH8_y_10 = 0.54627424478530884f * fC1_y_10;
    float pSH4_x_10 = 0.54627424478530884f * fS1_x_10;
    longlong _S3974 = _S3649 / bounds_stride_13;
    float2  mm0_213 = *(bounds_13 + int(_S3974));
    longlong _S3975 = _S3650 / bounds_stride_13;
    float2  mm1_213 = *(bounds_13 + int(_S3975));
    longlong _S3976 = _S3651 / bounds_stride_13;
    float2  * _S3977 = bounds_13 + int(_S3976);
    float _S3978 = mm0_213.x;
    float _S3979 = mm1_213.x;
    float _S3980 = (*_S3977).x;
    float3  _S3981 = make_float3 (pSH4_x_10) * make_float3 (_S3978 + (mm0_213.y - _S3978) * (float(*_S3657) * 0.00392156885936856f), _S3979 + (mm1_213.y - _S3979) * (float(*_S3659) * 0.00392156885936856f), _S3980 + ((*_S3977).y - _S3980) * (float(*_S3661) * 0.00392156885936856f));
    longlong _S3982 = _S3705 / bounds_stride_13;
    float2  mm0_214 = *(bounds_13 + int(_S3982));
    longlong _S3983 = _S3706 / bounds_stride_13;
    float2  mm1_214 = *(bounds_13 + int(_S3983));
    longlong _S3984 = _S3707 / bounds_stride_13;
    float2  * _S3985 = bounds_13 + int(_S3984);
    float _S3986 = mm0_214.x;
    float _S3987 = mm1_214.x;
    float _S3988 = (*_S3985).x;
    float3  _S3989 = _S3981 + make_float3 (pSH8_x_16) * make_float3 (_S3986 + (mm0_214.y - _S3986) * (float(*_S3713) * 0.00392156885936856f), _S3987 + (mm1_214.y - _S3987) * (float(*_S3715) * 0.00392156885936856f), _S3988 + ((*_S3985).y - _S3988) * (float(*_S3717) * 0.00392156885936856f));
    longlong _S3990 = _S3691 / bounds_stride_13;
    float2  mm0_215 = *(bounds_13 + int(_S3990));
    longlong _S3991 = _S3692 / bounds_stride_13;
    float2  mm1_215 = *(bounds_13 + int(_S3991));
    longlong _S3992 = _S3693 / bounds_stride_13;
    float2  * _S3993 = bounds_13 + int(_S3992);
    float _S3994 = mm0_215.x;
    float _S3995 = mm1_215.x;
    float _S3996 = (*_S3993).x;
    float v_x_30 = _S3952 + dot_0(_S3941, _S3989 + make_float3 (fTmp0B_29) * make_float3 (_S3994 + (mm0_215.y - _S3994) * (float(*_S3699) * 0.00392156885936856f), _S3995 + (mm1_215.y - _S3995) * (float(*_S3701) * 0.00392156885936856f), _S3996 + ((*_S3993).y - _S3996) * (float(*_S3703) * 0.00392156885936856f)));
    longlong _S3997 = _S3649 / bounds_stride_13;
    float2  mm0_216 = *(bounds_13 + int(_S3997));
    longlong _S3998 = _S3650 / bounds_stride_13;
    float2  mm1_216 = *(bounds_13 + int(_S3998));
    longlong _S3999 = _S3651 / bounds_stride_13;
    float2  * _S4000 = bounds_13 + int(_S3999);
    float _S4001 = mm0_216.x;
    float _S4002 = mm1_216.x;
    float _S4003 = (*_S4000).x;
    float3  _S4004 = make_float3 (pSH8_x_16) * make_float3 (_S4001 + (mm0_216.y - _S4001) * (float(*_S3657) * 0.00392156885936856f), _S4002 + (mm1_216.y - _S4002) * (float(*_S3659) * 0.00392156885936856f), _S4003 + ((*_S4000).y - _S4003) * (float(*_S3661) * 0.00392156885936856f));
    longlong _S4005 = _S3705 / bounds_stride_13;
    float2  mm0_217 = *(bounds_13 + int(_S4005));
    longlong _S4006 = _S3706 / bounds_stride_13;
    float2  mm1_217 = *(bounds_13 + int(_S4006));
    longlong _S4007 = _S3707 / bounds_stride_13;
    float2  * _S4008 = bounds_13 + int(_S4007);
    float _S4009 = mm0_217.x;
    float _S4010 = mm1_217.x;
    float _S4011 = (*_S4008).x;
    float3  _S4012 = _S4004 + make_float3 (pSH8_y_10) * make_float3 (_S4009 + (mm0_217.y - _S4009) * (float(*_S3713) * 0.00392156885936856f), _S4010 + (mm1_217.y - _S4010) * (float(*_S3715) * 0.00392156885936856f), _S4011 + ((*_S4008).y - _S4011) * (float(*_S3717) * 0.00392156885936856f));
    longlong _S4013 = _S3663 / bounds_stride_13;
    float2  mm0_218 = *(bounds_13 + int(_S4013));
    longlong _S4014 = _S3664 / bounds_stride_13;
    float2  mm1_218 = *(bounds_13 + int(_S4014));
    longlong _S4015 = _S3665 / bounds_stride_13;
    float2  * _S4016 = bounds_13 + int(_S4015);
    float _S4017 = mm0_218.x;
    float _S4018 = mm1_218.x;
    float _S4019 = (*_S4016).x;
    float v_y_30 = _S3960 + dot_0(_S3941, _S4012 + make_float3 (fTmp0B_29) * make_float3 (_S4017 + (mm0_218.y - _S4017) * (float(*_S3671) * 0.00392156885936856f), _S4018 + (mm1_218.y - _S4018) * (float(*_S3673) * 0.00392156885936856f), _S4019 + ((*_S4016).y - _S4019) * (float(*_S3675) * 0.00392156885936856f)));
    longlong _S4020 = _S3677 / bounds_stride_13;
    float2  mm0_219 = *(bounds_13 + int(_S4020));
    longlong _S4021 = _S3678 / bounds_stride_13;
    float2  mm1_219 = *(bounds_13 + int(_S4021));
    longlong _S4022 = _S3679 / bounds_stride_13;
    float2  * _S4023 = bounds_13 + int(_S4022);
    float _S4024 = mm0_219.x;
    float _S4025 = mm1_219.x;
    float _S4026 = (*_S4023).x;
    float3  _S4027 = make_float3 (pSH6_z_12) * make_float3 (_S4024 + (mm0_219.y - _S4024) * (float(*_S3685) * 0.00392156885936856f), _S4025 + (mm1_219.y - _S4025) * (float(*_S3687) * 0.00392156885936856f), _S4026 + ((*_S4023).y - _S4026) * (float(*_S3689) * 0.00392156885936856f));
    longlong _S4028 = _S3691 / bounds_stride_13;
    float2  mm0_220 = *(bounds_13 + int(_S4028));
    longlong _S4029 = _S3692 / bounds_stride_13;
    float2  mm1_220 = *(bounds_13 + int(_S4029));
    longlong _S4030 = _S3693 / bounds_stride_13;
    float2  * _S4031 = bounds_13 + int(_S4030);
    float _S4032 = mm0_220.x;
    float _S4033 = mm1_220.x;
    float _S4034 = (*_S4031).x;
    float3  _S4035 = _S4027 + make_float3 (pSH7_z_10) * make_float3 (_S4032 + (mm0_220.y - _S4032) * (float(*_S3699) * 0.00392156885936856f), _S4033 + (mm1_220.y - _S4033) * (float(*_S3701) * 0.00392156885936856f), _S4034 + ((*_S4031).y - _S4034) * (float(*_S3703) * 0.00392156885936856f));
    longlong _S4036 = _S3663 / bounds_stride_13;
    float2  mm0_221 = *(bounds_13 + int(_S4036));
    longlong _S4037 = _S3664 / bounds_stride_13;
    float2  mm1_221 = *(bounds_13 + int(_S4037));
    longlong _S4038 = _S3665 / bounds_stride_13;
    float2  * _S4039 = bounds_13 + int(_S4038);
    float _S4040 = mm0_221.x;
    float _S4041 = mm1_221.x;
    float _S4042 = (*_S4039).x;
    float v_z_26 = _S3968 + dot_0(_S3941, _S4035 + make_float3 (pSH5_z_10) * make_float3 (_S4040 + (mm0_221.y - _S4040) * (float(*_S3671) * 0.00392156885936856f), _S4041 + (mm1_221.y - _S4041) * (float(*_S3673) * 0.00392156885936856f), _S4042 + ((*_S4039).y - _S4042) * (float(*_S3675) * 0.00392156885936856f)));
    float3  * _S4043 = v_coeffs_28 + int(8);
    *_S4043 = *_S4043 + make_float3 (pSH9_14) * _S3941;
    float3  * _S4044 = v_coeffs_28 + int(9);
    *_S4044 = *_S4044 + make_float3 (pSH10_14) * _S3941;
    float3  * _S4045 = v_coeffs_28 + int(10);
    *_S4045 = *_S4045 + make_float3 (pSH11_14) * _S3941;
    float3  * _S4046 = v_coeffs_28 + int(11);
    *_S4046 = *_S4046 + make_float3 (pSH12_17) * _S3941;
    float3  * _S4047 = v_coeffs_28 + int(12);
    *_S4047 = *_S4047 + make_float3 (pSH13_14) * _S3941;
    float3  * _S4048 = v_coeffs_28 + int(13);
    *_S4048 = *_S4048 + make_float3 (pSH14_14) * _S3941;
    float3  * _S4049 = v_coeffs_28 + int(14);
    *_S4049 = *_S4049 + make_float3 (pSH15_14) * _S3941;
    float fTmp0C_z_10 = -4.57045793533325195f * z_37;
    float _S4050 = x_40 * _S3648;
    float fC2_x_4 = fC1_19 + _S4050 - y_37 * fS1_x_10;
    float _S4051 = y_37 * _S3648;
    float fC2_y_4 = x_40 * fC1_y_10 - fS1_19 - _S4051;
    float fS2_x_4 = fS1_19 + x_40 * fS1_x_10 + _S4051;
    float fS2_y_4 = _S4050 + fC1_19 + y_37 * fC1_y_10;
    float pSH12_z_8 = 5.59764480590820312f * z2_19 - 1.11952900886535645f;
    float pSH13_z_6 = fTmp0C_z_10 * x_40;
    float pSH11_z_6 = fTmp0C_z_10 * y_37;
    float pSH14_x_10 = fTmp1B_19 * _S3648;
    float pSH14_y_6 = fTmp1B_19 * fC1_y_10;
    float pSH14_z_6 = 1.44530570507049561f * fC1_19;
    float pSH10_x_6 = fTmp1B_19 * fS1_x_10;
    float pSH10_z_6 = 1.44530570507049561f * fS1_19;
    float pSH15_x_6 = -0.59004360437393188f * fC2_x_4;
    float pSH15_y_6 = -0.59004360437393188f * fC2_y_4;
    float pSH9_x_6 = -0.59004360437393188f * fS2_x_4;
    float pSH9_y_6 = -0.59004360437393188f * fS2_y_4;
    longlong _S4052 = _S3718 / bounds_stride_13;
    float2  mm0_222 = *(bounds_13 + int(_S4052));
    longlong _S4053 = _S3719 / bounds_stride_13;
    float2  mm1_222 = *(bounds_13 + int(_S4053));
    longlong _S4054 = _S3720 / bounds_stride_13;
    float2  * _S4055 = bounds_13 + int(_S4054);
    float _S4056 = mm0_222.x;
    float _S4057 = mm1_222.x;
    float _S4058 = (*_S4055).x;
    float3  _S4059 = make_float3 (pSH9_x_6) * make_float3 (_S4056 + (mm0_222.y - _S4056) * (float(*_S3726) * 0.00392156885936856f), _S4057 + (mm1_222.y - _S4057) * (float(*_S3728) * 0.00392156885936856f), _S4058 + ((*_S4055).y - _S4058) * (float(*_S3730) * 0.00392156885936856f));
    longlong _S4060 = _S3802 / bounds_stride_13;
    float2  mm0_223 = *(bounds_13 + int(_S4060));
    longlong _S4061 = _S3803 / bounds_stride_13;
    float2  mm1_223 = *(bounds_13 + int(_S4061));
    longlong _S4062 = _S3804 / bounds_stride_13;
    float2  * _S4063 = bounds_13 + int(_S4062);
    float _S4064 = mm0_223.x;
    float _S4065 = mm1_223.x;
    float _S4066 = (*_S4063).x;
    float3  _S4067 = _S4059 + make_float3 (pSH15_x_6) * make_float3 (_S4064 + (mm0_223.y - _S4064) * (float(*_S3810) * 0.00392156885936856f), _S4065 + (mm1_223.y - _S4065) * (float(*_S3812) * 0.00392156885936856f), _S4066 + ((*_S4063).y - _S4066) * (float(*_S3814) * 0.00392156885936856f));
    longlong _S4068 = _S3732 / bounds_stride_13;
    float2  mm0_224 = *(bounds_13 + int(_S4068));
    longlong _S4069 = _S3733 / bounds_stride_13;
    float2  mm1_224 = *(bounds_13 + int(_S4069));
    longlong _S4070 = _S3734 / bounds_stride_13;
    float2  * _S4071 = bounds_13 + int(_S4070);
    float _S4072 = mm0_224.x;
    float _S4073 = mm1_224.x;
    float _S4074 = (*_S4071).x;
    float3  _S4075 = _S4067 + make_float3 (pSH10_x_6) * make_float3 (_S4072 + (mm0_224.y - _S4072) * (float(*_S3740) * 0.00392156885936856f), _S4073 + (mm1_224.y - _S4073) * (float(*_S3742) * 0.00392156885936856f), _S4074 + ((*_S4071).y - _S4074) * (float(*_S3744) * 0.00392156885936856f));
    longlong _S4076 = _S3788 / bounds_stride_13;
    float2  mm0_225 = *(bounds_13 + int(_S4076));
    longlong _S4077 = _S3789 / bounds_stride_13;
    float2  mm1_225 = *(bounds_13 + int(_S4077));
    longlong _S4078 = _S3790 / bounds_stride_13;
    float2  * _S4079 = bounds_13 + int(_S4078);
    float _S4080 = mm0_225.x;
    float _S4081 = mm1_225.x;
    float _S4082 = (*_S4079).x;
    float3  _S4083 = _S4075 + make_float3 (pSH14_x_10) * make_float3 (_S4080 + (mm0_225.y - _S4080) * (float(*_S3796) * 0.00392156885936856f), _S4081 + (mm1_225.y - _S4081) * (float(*_S3798) * 0.00392156885936856f), _S4082 + ((*_S4079).y - _S4082) * (float(*_S3800) * 0.00392156885936856f));
    longlong _S4084 = _S3774 / bounds_stride_13;
    float2  mm0_226 = *(bounds_13 + int(_S4084));
    longlong _S4085 = _S3775 / bounds_stride_13;
    float2  mm1_226 = *(bounds_13 + int(_S4085));
    longlong _S4086 = _S3776 / bounds_stride_13;
    float2  * _S4087 = bounds_13 + int(_S4086);
    float _S4088 = mm0_226.x;
    float _S4089 = mm1_226.x;
    float _S4090 = (*_S4087).x;
    float v_x_31 = v_x_30 + dot_0(_S3941, _S4083 + make_float3 (fTmp0C_19) * make_float3 (_S4088 + (mm0_226.y - _S4088) * (float(*_S3782) * 0.00392156885936856f), _S4089 + (mm1_226.y - _S4089) * (float(*_S3784) * 0.00392156885936856f), _S4090 + ((*_S4087).y - _S4090) * (float(*_S3786) * 0.00392156885936856f)));
    longlong _S4091 = _S3718 / bounds_stride_13;
    float2  mm0_227 = *(bounds_13 + int(_S4091));
    longlong _S4092 = _S3719 / bounds_stride_13;
    float2  mm1_227 = *(bounds_13 + int(_S4092));
    longlong _S4093 = _S3720 / bounds_stride_13;
    float2  * _S4094 = bounds_13 + int(_S4093);
    float _S4095 = mm0_227.x;
    float _S4096 = mm1_227.x;
    float _S4097 = (*_S4094).x;
    float3  _S4098 = make_float3 (pSH9_y_6) * make_float3 (_S4095 + (mm0_227.y - _S4095) * (float(*_S3726) * 0.00392156885936856f), _S4096 + (mm1_227.y - _S4096) * (float(*_S3728) * 0.00392156885936856f), _S4097 + ((*_S4094).y - _S4097) * (float(*_S3730) * 0.00392156885936856f));
    longlong _S4099 = _S3802 / bounds_stride_13;
    float2  mm0_228 = *(bounds_13 + int(_S4099));
    longlong _S4100 = _S3803 / bounds_stride_13;
    float2  mm1_228 = *(bounds_13 + int(_S4100));
    longlong _S4101 = _S3804 / bounds_stride_13;
    float2  * _S4102 = bounds_13 + int(_S4101);
    float _S4103 = mm0_228.x;
    float _S4104 = mm1_228.x;
    float _S4105 = (*_S4102).x;
    float3  _S4106 = _S4098 + make_float3 (pSH15_y_6) * make_float3 (_S4103 + (mm0_228.y - _S4103) * (float(*_S3810) * 0.00392156885936856f), _S4104 + (mm1_228.y - _S4104) * (float(*_S3812) * 0.00392156885936856f), _S4105 + ((*_S4102).y - _S4105) * (float(*_S3814) * 0.00392156885936856f));
    longlong _S4107 = _S3732 / bounds_stride_13;
    float2  mm0_229 = *(bounds_13 + int(_S4107));
    longlong _S4108 = _S3733 / bounds_stride_13;
    float2  mm1_229 = *(bounds_13 + int(_S4108));
    longlong _S4109 = _S3734 / bounds_stride_13;
    float2  * _S4110 = bounds_13 + int(_S4109);
    float _S4111 = mm0_229.x;
    float _S4112 = mm1_229.x;
    float _S4113 = (*_S4110).x;
    float3  _S4114 = _S4106 + make_float3 (pSH14_x_10) * make_float3 (_S4111 + (mm0_229.y - _S4111) * (float(*_S3740) * 0.00392156885936856f), _S4112 + (mm1_229.y - _S4112) * (float(*_S3742) * 0.00392156885936856f), _S4113 + ((*_S4110).y - _S4113) * (float(*_S3744) * 0.00392156885936856f));
    longlong _S4115 = _S3788 / bounds_stride_13;
    float2  mm0_230 = *(bounds_13 + int(_S4115));
    longlong _S4116 = _S3789 / bounds_stride_13;
    float2  mm1_230 = *(bounds_13 + int(_S4116));
    longlong _S4117 = _S3790 / bounds_stride_13;
    float2  * _S4118 = bounds_13 + int(_S4117);
    float _S4119 = mm0_230.x;
    float _S4120 = mm1_230.x;
    float _S4121 = (*_S4118).x;
    float3  _S4122 = _S4114 + make_float3 (pSH14_y_6) * make_float3 (_S4119 + (mm0_230.y - _S4119) * (float(*_S3796) * 0.00392156885936856f), _S4120 + (mm1_230.y - _S4120) * (float(*_S3798) * 0.00392156885936856f), _S4121 + ((*_S4118).y - _S4121) * (float(*_S3800) * 0.00392156885936856f));
    longlong _S4123 = _S3746 / bounds_stride_13;
    float2  mm0_231 = *(bounds_13 + int(_S4123));
    longlong _S4124 = _S3747 / bounds_stride_13;
    float2  mm1_231 = *(bounds_13 + int(_S4124));
    longlong _S4125 = _S3748 / bounds_stride_13;
    float2  * _S4126 = bounds_13 + int(_S4125);
    float _S4127 = mm0_231.x;
    float _S4128 = mm1_231.x;
    float _S4129 = (*_S4126).x;
    float v_y_31 = v_y_30 + dot_0(_S3941, _S4122 + make_float3 (fTmp0C_19) * make_float3 (_S4127 + (mm0_231.y - _S4127) * (float(*_S3754) * 0.00392156885936856f), _S4128 + (mm1_231.y - _S4128) * (float(*_S3756) * 0.00392156885936856f), _S4129 + ((*_S4126).y - _S4129) * (float(*_S3758) * 0.00392156885936856f)));
    longlong _S4130 = _S3760 / bounds_stride_13;
    float2  mm0_232 = *(bounds_13 + int(_S4130));
    longlong _S4131 = _S3761 / bounds_stride_13;
    float2  mm1_232 = *(bounds_13 + int(_S4131));
    longlong _S4132 = _S3762 / bounds_stride_13;
    float2  * _S4133 = bounds_13 + int(_S4132);
    float _S4134 = mm0_232.x;
    float _S4135 = mm1_232.x;
    float _S4136 = (*_S4133).x;
    float3  _S4137 = make_float3 (pSH12_z_8) * make_float3 (_S4134 + (mm0_232.y - _S4134) * (float(*_S3768) * 0.00392156885936856f), _S4135 + (mm1_232.y - _S4135) * (float(*_S3770) * 0.00392156885936856f), _S4136 + ((*_S4133).y - _S4136) * (float(*_S3772) * 0.00392156885936856f));
    longlong _S4138 = _S3774 / bounds_stride_13;
    float2  mm0_233 = *(bounds_13 + int(_S4138));
    longlong _S4139 = _S3775 / bounds_stride_13;
    float2  mm1_233 = *(bounds_13 + int(_S4139));
    longlong _S4140 = _S3776 / bounds_stride_13;
    float2  * _S4141 = bounds_13 + int(_S4140);
    float _S4142 = mm0_233.x;
    float _S4143 = mm1_233.x;
    float _S4144 = (*_S4141).x;
    float3  _S4145 = _S4137 + make_float3 (pSH13_z_6) * make_float3 (_S4142 + (mm0_233.y - _S4142) * (float(*_S3782) * 0.00392156885936856f), _S4143 + (mm1_233.y - _S4143) * (float(*_S3784) * 0.00392156885936856f), _S4144 + ((*_S4141).y - _S4144) * (float(*_S3786) * 0.00392156885936856f));
    longlong _S4146 = _S3746 / bounds_stride_13;
    float2  mm0_234 = *(bounds_13 + int(_S4146));
    longlong _S4147 = _S3747 / bounds_stride_13;
    float2  mm1_234 = *(bounds_13 + int(_S4147));
    longlong _S4148 = _S3748 / bounds_stride_13;
    float2  * _S4149 = bounds_13 + int(_S4148);
    float _S4150 = mm0_234.x;
    float _S4151 = mm1_234.x;
    float _S4152 = (*_S4149).x;
    float3  _S4153 = _S4145 + make_float3 (pSH11_z_6) * make_float3 (_S4150 + (mm0_234.y - _S4150) * (float(*_S3754) * 0.00392156885936856f), _S4151 + (mm1_234.y - _S4151) * (float(*_S3756) * 0.00392156885936856f), _S4152 + ((*_S4149).y - _S4152) * (float(*_S3758) * 0.00392156885936856f));
    longlong _S4154 = _S3788 / bounds_stride_13;
    float2  mm0_235 = *(bounds_13 + int(_S4154));
    longlong _S4155 = _S3789 / bounds_stride_13;
    float2  mm1_235 = *(bounds_13 + int(_S4155));
    longlong _S4156 = _S3790 / bounds_stride_13;
    float2  * _S4157 = bounds_13 + int(_S4156);
    float _S4158 = mm0_235.x;
    float _S4159 = mm1_235.x;
    float _S4160 = (*_S4157).x;
    float3  _S4161 = _S4153 + make_float3 (pSH14_z_6) * make_float3 (_S4158 + (mm0_235.y - _S4158) * (float(*_S3796) * 0.00392156885936856f), _S4159 + (mm1_235.y - _S4159) * (float(*_S3798) * 0.00392156885936856f), _S4160 + ((*_S4157).y - _S4160) * (float(*_S3800) * 0.00392156885936856f));
    longlong _S4162 = _S3732 / bounds_stride_13;
    float2  mm0_236 = *(bounds_13 + int(_S4162));
    longlong _S4163 = _S3733 / bounds_stride_13;
    float2  mm1_236 = *(bounds_13 + int(_S4163));
    longlong _S4164 = _S3734 / bounds_stride_13;
    float2  * _S4165 = bounds_13 + int(_S4164);
    float _S4166 = mm0_236.x;
    float _S4167 = mm1_236.x;
    float _S4168 = (*_S4165).x;
    float v_z_27 = v_z_26 + dot_0(_S3941, _S4161 + make_float3 (pSH10_z_6) * make_float3 (_S4166 + (mm0_236.y - _S4166) * (float(*_S3740) * 0.00392156885936856f), _S4167 + (mm1_236.y - _S4167) * (float(*_S3742) * 0.00392156885936856f), _S4168 + ((*_S4165).y - _S4168) * (float(*_S3744) * 0.00392156885936856f)));
    float pSH20_9 = _S3815 + -1.00623059272766113f * pSH6_25;
    float3  * _S4169 = v_coeffs_28 + int(15);
    *_S4169 = *_S4169 + make_float3 (pSH16_6) * _S3941;
    float3  * _S4170 = v_coeffs_28 + int(16);
    *_S4170 = *_S4170 + make_float3 (pSH17_6) * _S3941;
    float3  * _S4171 = v_coeffs_28 + int(17);
    *_S4171 = *_S4171 + make_float3 (pSH18_6) * _S3941;
    float3  * _S4172 = v_coeffs_28 + int(18);
    *_S4172 = *_S4172 + make_float3 (pSH19_6) * _S3941;
    float3  * _S4173 = v_coeffs_28 + int(19);
    *_S4173 = *_S4173 + make_float3 (pSH20_9) * _S3941;
    float3  * _S4174 = v_coeffs_28 + int(20);
    *_S4174 = *_S4174 + make_float3 (pSH21_6) * _S3941;
    float3  * _S4175 = v_coeffs_28 + int(21);
    *_S4175 = *_S4175 + make_float3 (pSH22_6) * _S3941;
    float3  * _S4176 = v_coeffs_28 + int(22);
    *_S4176 = *_S4176 + make_float3 (pSH23_6) * _S3941;
    float3  * _S4177 = v_coeffs_28 + int(23);
    *_S4177 = *_S4177 + make_float3 (pSH24_6) * _S3941;
    float fTmp0D_z_4 = -14.04997730255126953f * z2_19 + 2.00713968276977539f;
    float fTmp1C_z_4 = 6.62322282791137695f * z_37;
    float pSH20_z_2 = 1.9843134880065918f * (pSH12_17 + z_37 * pSH12_z_8) + -1.00623059272766113f * pSH6_z_12;
    float pSH21_z_2 = fTmp0D_z_4 * x_40;
    float pSH19_z_2 = fTmp0D_z_4 * y_37;
    float pSH22_x_4 = fTmp1C_9 * _S3648;
    float pSH22_y_2 = fTmp1C_9 * fC1_y_10;
    float pSH22_z_2 = fTmp1C_z_4 * fC1_19;
    float pSH18_x_2 = fTmp1C_9 * fS1_x_10;
    float pSH18_z_2 = fTmp1C_z_4 * fS1_19;
    float pSH23_x_2 = fTmp2B_9 * fC2_x_4;
    float pSH23_y_2 = fTmp2B_9 * fC2_y_4;
    float pSH23_z_2 = -1.77013075351715088f * fC2_9;
    float pSH17_x_2 = fTmp2B_9 * fS2_x_4;
    float pSH17_y_2 = fTmp2B_9 * fS2_y_4;
    float pSH17_z_2 = -1.77013075351715088f * fS2_9;
    float pSH24_x_2 = 0.62583571672439575f * (fC2_9 + x_40 * fC2_x_4 - y_37 * fS2_x_4);
    float pSH24_y_2 = 0.62583571672439575f * (x_40 * fC2_y_4 - fS2_9 - y_37 * fS2_y_4);
    float pSH16_x_2 = 0.62583571672439575f * (fS2_9 + y_37 * fC2_x_4 + x_40 * fS2_x_4);
    float pSH16_y_2 = 0.62583571672439575f * (x_40 * fS2_y_4 + fC2_9 + y_37 * fC2_y_4);
    longlong _S4178 = _S3816 / bounds_stride_13;
    float2  mm0_237 = *(bounds_13 + int(_S4178));
    longlong _S4179 = _S3817 / bounds_stride_13;
    float2  mm1_237 = *(bounds_13 + int(_S4179));
    longlong _S4180 = _S3818 / bounds_stride_13;
    float2  * _S4181 = bounds_13 + int(_S4180);
    float _S4182 = mm0_237.x;
    float _S4183 = mm1_237.x;
    float _S4184 = (*_S4181).x;
    float3  _S4185 = make_float3 (pSH16_x_2) * make_float3 (_S4182 + (mm0_237.y - _S4182) * (float(*_S3824) * 0.00392156885936856f), _S4183 + (mm1_237.y - _S4183) * (float(*_S3826) * 0.00392156885936856f), _S4184 + ((*_S4181).y - _S4184) * (float(*_S3828) * 0.00392156885936856f));
    longlong _S4186 = _S3928 / bounds_stride_13;
    float2  mm0_238 = *(bounds_13 + int(_S4186));
    longlong _S4187 = _S3929 / bounds_stride_13;
    float2  mm1_238 = *(bounds_13 + int(_S4187));
    longlong _S4188 = _S3930 / bounds_stride_13;
    float2  * _S4189 = bounds_13 + int(_S4188);
    float _S4190 = mm0_238.x;
    float _S4191 = mm1_238.x;
    float _S4192 = (*_S4189).x;
    float3  _S4193 = _S4185 + make_float3 (pSH24_x_2) * make_float3 (_S4190 + (mm0_238.y - _S4190) * (float(*_S3936) * 0.00392156885936856f), _S4191 + (mm1_238.y - _S4191) * (float(*_S3938) * 0.00392156885936856f), _S4192 + ((*_S4189).y - _S4192) * (float(*_S3940) * 0.00392156885936856f));
    longlong _S4194 = _S3830 / bounds_stride_13;
    float2  mm0_239 = *(bounds_13 + int(_S4194));
    longlong _S4195 = _S3831 / bounds_stride_13;
    float2  mm1_239 = *(bounds_13 + int(_S4195));
    longlong _S4196 = _S3832 / bounds_stride_13;
    float2  * _S4197 = bounds_13 + int(_S4196);
    float _S4198 = mm0_239.x;
    float _S4199 = mm1_239.x;
    float _S4200 = (*_S4197).x;
    float3  _S4201 = _S4193 + make_float3 (pSH17_x_2) * make_float3 (_S4198 + (mm0_239.y - _S4198) * (float(*_S3838) * 0.00392156885936856f), _S4199 + (mm1_239.y - _S4199) * (float(*_S3840) * 0.00392156885936856f), _S4200 + ((*_S4197).y - _S4200) * (float(*_S3842) * 0.00392156885936856f));
    longlong _S4202 = _S3914 / bounds_stride_13;
    float2  mm0_240 = *(bounds_13 + int(_S4202));
    longlong _S4203 = _S3915 / bounds_stride_13;
    float2  mm1_240 = *(bounds_13 + int(_S4203));
    longlong _S4204 = _S3916 / bounds_stride_13;
    float2  * _S4205 = bounds_13 + int(_S4204);
    float _S4206 = mm0_240.x;
    float _S4207 = mm1_240.x;
    float _S4208 = (*_S4205).x;
    float3  _S4209 = _S4201 + make_float3 (pSH23_x_2) * make_float3 (_S4206 + (mm0_240.y - _S4206) * (float(*_S3922) * 0.00392156885936856f), _S4207 + (mm1_240.y - _S4207) * (float(*_S3924) * 0.00392156885936856f), _S4208 + ((*_S4205).y - _S4208) * (float(*_S3926) * 0.00392156885936856f));
    longlong _S4210 = _S3844 / bounds_stride_13;
    float2  mm0_241 = *(bounds_13 + int(_S4210));
    longlong _S4211 = _S3845 / bounds_stride_13;
    float2  mm1_241 = *(bounds_13 + int(_S4211));
    longlong _S4212 = _S3846 / bounds_stride_13;
    float2  * _S4213 = bounds_13 + int(_S4212);
    float _S4214 = mm0_241.x;
    float _S4215 = mm1_241.x;
    float _S4216 = (*_S4213).x;
    float3  _S4217 = _S4209 + make_float3 (pSH18_x_2) * make_float3 (_S4214 + (mm0_241.y - _S4214) * (float(*_S3852) * 0.00392156885936856f), _S4215 + (mm1_241.y - _S4215) * (float(*_S3854) * 0.00392156885936856f), _S4216 + ((*_S4213).y - _S4216) * (float(*_S3856) * 0.00392156885936856f));
    longlong _S4218 = _S3900 / bounds_stride_13;
    float2  mm0_242 = *(bounds_13 + int(_S4218));
    longlong _S4219 = _S3901 / bounds_stride_13;
    float2  mm1_242 = *(bounds_13 + int(_S4219));
    longlong _S4220 = _S3902 / bounds_stride_13;
    float2  * _S4221 = bounds_13 + int(_S4220);
    float _S4222 = mm0_242.x;
    float _S4223 = mm1_242.x;
    float _S4224 = (*_S4221).x;
    float3  _S4225 = _S4217 + make_float3 (pSH22_x_4) * make_float3 (_S4222 + (mm0_242.y - _S4222) * (float(*_S3908) * 0.00392156885936856f), _S4223 + (mm1_242.y - _S4223) * (float(*_S3910) * 0.00392156885936856f), _S4224 + ((*_S4221).y - _S4224) * (float(*_S3912) * 0.00392156885936856f));
    longlong _S4226 = _S3886 / bounds_stride_13;
    float2  mm0_243 = *(bounds_13 + int(_S4226));
    longlong _S4227 = _S3887 / bounds_stride_13;
    float2  mm1_243 = *(bounds_13 + int(_S4227));
    longlong _S4228 = _S3888 / bounds_stride_13;
    float2  * _S4229 = bounds_13 + int(_S4228);
    float _S4230 = mm0_243.x;
    float _S4231 = mm1_243.x;
    float _S4232 = (*_S4229).x;
    float v_x_32 = v_x_31 + dot_0(_S3941, _S4225 + make_float3 (fTmp0D_9) * make_float3 (_S4230 + (mm0_243.y - _S4230) * (float(*_S3894) * 0.00392156885936856f), _S4231 + (mm1_243.y - _S4231) * (float(*_S3896) * 0.00392156885936856f), _S4232 + ((*_S4229).y - _S4232) * (float(*_S3898) * 0.00392156885936856f)));
    longlong _S4233 = _S3816 / bounds_stride_13;
    float2  mm0_244 = *(bounds_13 + int(_S4233));
    longlong _S4234 = _S3817 / bounds_stride_13;
    float2  mm1_244 = *(bounds_13 + int(_S4234));
    longlong _S4235 = _S3818 / bounds_stride_13;
    float2  * _S4236 = bounds_13 + int(_S4235);
    float _S4237 = mm0_244.x;
    float _S4238 = mm1_244.x;
    float _S4239 = (*_S4236).x;
    float3  _S4240 = make_float3 (pSH16_y_2) * make_float3 (_S4237 + (mm0_244.y - _S4237) * (float(*_S3824) * 0.00392156885936856f), _S4238 + (mm1_244.y - _S4238) * (float(*_S3826) * 0.00392156885936856f), _S4239 + ((*_S4236).y - _S4239) * (float(*_S3828) * 0.00392156885936856f));
    longlong _S4241 = _S3928 / bounds_stride_13;
    float2  mm0_245 = *(bounds_13 + int(_S4241));
    longlong _S4242 = _S3929 / bounds_stride_13;
    float2  mm1_245 = *(bounds_13 + int(_S4242));
    longlong _S4243 = _S3930 / bounds_stride_13;
    float2  * _S4244 = bounds_13 + int(_S4243);
    float _S4245 = mm0_245.x;
    float _S4246 = mm1_245.x;
    float _S4247 = (*_S4244).x;
    float3  _S4248 = _S4240 + make_float3 (pSH24_y_2) * make_float3 (_S4245 + (mm0_245.y - _S4245) * (float(*_S3936) * 0.00392156885936856f), _S4246 + (mm1_245.y - _S4246) * (float(*_S3938) * 0.00392156885936856f), _S4247 + ((*_S4244).y - _S4247) * (float(*_S3940) * 0.00392156885936856f));
    longlong _S4249 = _S3830 / bounds_stride_13;
    float2  mm0_246 = *(bounds_13 + int(_S4249));
    longlong _S4250 = _S3831 / bounds_stride_13;
    float2  mm1_246 = *(bounds_13 + int(_S4250));
    longlong _S4251 = _S3832 / bounds_stride_13;
    float2  * _S4252 = bounds_13 + int(_S4251);
    float _S4253 = mm0_246.x;
    float _S4254 = mm1_246.x;
    float _S4255 = (*_S4252).x;
    float3  _S4256 = _S4248 + make_float3 (pSH17_y_2) * make_float3 (_S4253 + (mm0_246.y - _S4253) * (float(*_S3838) * 0.00392156885936856f), _S4254 + (mm1_246.y - _S4254) * (float(*_S3840) * 0.00392156885936856f), _S4255 + ((*_S4252).y - _S4255) * (float(*_S3842) * 0.00392156885936856f));
    longlong _S4257 = _S3914 / bounds_stride_13;
    float2  mm0_247 = *(bounds_13 + int(_S4257));
    longlong _S4258 = _S3915 / bounds_stride_13;
    float2  mm1_247 = *(bounds_13 + int(_S4258));
    longlong _S4259 = _S3916 / bounds_stride_13;
    float2  * _S4260 = bounds_13 + int(_S4259);
    float _S4261 = mm0_247.x;
    float _S4262 = mm1_247.x;
    float _S4263 = (*_S4260).x;
    float3  _S4264 = _S4256 + make_float3 (pSH23_y_2) * make_float3 (_S4261 + (mm0_247.y - _S4261) * (float(*_S3922) * 0.00392156885936856f), _S4262 + (mm1_247.y - _S4262) * (float(*_S3924) * 0.00392156885936856f), _S4263 + ((*_S4260).y - _S4263) * (float(*_S3926) * 0.00392156885936856f));
    longlong _S4265 = _S3844 / bounds_stride_13;
    float2  mm0_248 = *(bounds_13 + int(_S4265));
    longlong _S4266 = _S3845 / bounds_stride_13;
    float2  mm1_248 = *(bounds_13 + int(_S4266));
    longlong _S4267 = _S3846 / bounds_stride_13;
    float2  * _S4268 = bounds_13 + int(_S4267);
    float _S4269 = mm0_248.x;
    float _S4270 = mm1_248.x;
    float _S4271 = (*_S4268).x;
    float3  _S4272 = _S4264 + make_float3 (pSH22_x_4) * make_float3 (_S4269 + (mm0_248.y - _S4269) * (float(*_S3852) * 0.00392156885936856f), _S4270 + (mm1_248.y - _S4270) * (float(*_S3854) * 0.00392156885936856f), _S4271 + ((*_S4268).y - _S4271) * (float(*_S3856) * 0.00392156885936856f));
    longlong _S4273 = _S3900 / bounds_stride_13;
    float2  mm0_249 = *(bounds_13 + int(_S4273));
    longlong _S4274 = _S3901 / bounds_stride_13;
    float2  mm1_249 = *(bounds_13 + int(_S4274));
    longlong _S4275 = _S3902 / bounds_stride_13;
    float2  * _S4276 = bounds_13 + int(_S4275);
    float _S4277 = mm0_249.x;
    float _S4278 = mm1_249.x;
    float _S4279 = (*_S4276).x;
    float3  _S4280 = _S4272 + make_float3 (pSH22_y_2) * make_float3 (_S4277 + (mm0_249.y - _S4277) * (float(*_S3908) * 0.00392156885936856f), _S4278 + (mm1_249.y - _S4278) * (float(*_S3910) * 0.00392156885936856f), _S4279 + ((*_S4276).y - _S4279) * (float(*_S3912) * 0.00392156885936856f));
    longlong _S4281 = _S3858 / bounds_stride_13;
    float2  mm0_250 = *(bounds_13 + int(_S4281));
    longlong _S4282 = _S3859 / bounds_stride_13;
    float2  mm1_250 = *(bounds_13 + int(_S4282));
    longlong _S4283 = _S3860 / bounds_stride_13;
    float2  * _S4284 = bounds_13 + int(_S4283);
    float _S4285 = mm0_250.x;
    float _S4286 = mm1_250.x;
    float _S4287 = (*_S4284).x;
    float v_y_32 = v_y_31 + dot_0(_S3941, _S4280 + make_float3 (fTmp0D_9) * make_float3 (_S4285 + (mm0_250.y - _S4285) * (float(*_S3866) * 0.00392156885936856f), _S4286 + (mm1_250.y - _S4286) * (float(*_S3868) * 0.00392156885936856f), _S4287 + ((*_S4284).y - _S4287) * (float(*_S3870) * 0.00392156885936856f)));
    longlong _S4288 = _S3872 / bounds_stride_13;
    float2  mm0_251 = *(bounds_13 + int(_S4288));
    longlong _S4289 = _S3873 / bounds_stride_13;
    float2  mm1_251 = *(bounds_13 + int(_S4289));
    longlong _S4290 = _S3874 / bounds_stride_13;
    float2  * _S4291 = bounds_13 + int(_S4290);
    float _S4292 = mm0_251.x;
    float _S4293 = mm1_251.x;
    float _S4294 = (*_S4291).x;
    float3  _S4295 = make_float3 (pSH20_z_2) * make_float3 (_S4292 + (mm0_251.y - _S4292) * (float(*_S3880) * 0.00392156885936856f), _S4293 + (mm1_251.y - _S4293) * (float(*_S3882) * 0.00392156885936856f), _S4294 + ((*_S4291).y - _S4294) * (float(*_S3884) * 0.00392156885936856f));
    longlong _S4296 = _S3886 / bounds_stride_13;
    float2  mm0_252 = *(bounds_13 + int(_S4296));
    longlong _S4297 = _S3887 / bounds_stride_13;
    float2  mm1_252 = *(bounds_13 + int(_S4297));
    longlong _S4298 = _S3888 / bounds_stride_13;
    float2  * _S4299 = bounds_13 + int(_S4298);
    float _S4300 = mm0_252.x;
    float _S4301 = mm1_252.x;
    float _S4302 = (*_S4299).x;
    float3  _S4303 = _S4295 + make_float3 (pSH21_z_2) * make_float3 (_S4300 + (mm0_252.y - _S4300) * (float(*_S3894) * 0.00392156885936856f), _S4301 + (mm1_252.y - _S4301) * (float(*_S3896) * 0.00392156885936856f), _S4302 + ((*_S4299).y - _S4302) * (float(*_S3898) * 0.00392156885936856f));
    longlong _S4304 = _S3858 / bounds_stride_13;
    float2  mm0_253 = *(bounds_13 + int(_S4304));
    longlong _S4305 = _S3859 / bounds_stride_13;
    float2  mm1_253 = *(bounds_13 + int(_S4305));
    longlong _S4306 = _S3860 / bounds_stride_13;
    float2  * _S4307 = bounds_13 + int(_S4306);
    float _S4308 = mm0_253.x;
    float _S4309 = mm1_253.x;
    float _S4310 = (*_S4307).x;
    float3  _S4311 = _S4303 + make_float3 (pSH19_z_2) * make_float3 (_S4308 + (mm0_253.y - _S4308) * (float(*_S3866) * 0.00392156885936856f), _S4309 + (mm1_253.y - _S4309) * (float(*_S3868) * 0.00392156885936856f), _S4310 + ((*_S4307).y - _S4310) * (float(*_S3870) * 0.00392156885936856f));
    longlong _S4312 = _S3900 / bounds_stride_13;
    float2  mm0_254 = *(bounds_13 + int(_S4312));
    longlong _S4313 = _S3901 / bounds_stride_13;
    float2  mm1_254 = *(bounds_13 + int(_S4313));
    longlong _S4314 = _S3902 / bounds_stride_13;
    float2  * _S4315 = bounds_13 + int(_S4314);
    float _S4316 = mm0_254.x;
    float _S4317 = mm1_254.x;
    float _S4318 = (*_S4315).x;
    float3  _S4319 = _S4311 + make_float3 (pSH22_z_2) * make_float3 (_S4316 + (mm0_254.y - _S4316) * (float(*_S3908) * 0.00392156885936856f), _S4317 + (mm1_254.y - _S4317) * (float(*_S3910) * 0.00392156885936856f), _S4318 + ((*_S4315).y - _S4318) * (float(*_S3912) * 0.00392156885936856f));
    longlong _S4320 = _S3844 / bounds_stride_13;
    float2  mm0_255 = *(bounds_13 + int(_S4320));
    longlong _S4321 = _S3845 / bounds_stride_13;
    float2  mm1_255 = *(bounds_13 + int(_S4321));
    longlong _S4322 = _S3846 / bounds_stride_13;
    float2  * _S4323 = bounds_13 + int(_S4322);
    float _S4324 = mm0_255.x;
    float _S4325 = mm1_255.x;
    float _S4326 = (*_S4323).x;
    float3  _S4327 = _S4319 + make_float3 (pSH18_z_2) * make_float3 (_S4324 + (mm0_255.y - _S4324) * (float(*_S3852) * 0.00392156885936856f), _S4325 + (mm1_255.y - _S4325) * (float(*_S3854) * 0.00392156885936856f), _S4326 + ((*_S4323).y - _S4326) * (float(*_S3856) * 0.00392156885936856f));
    longlong _S4328 = _S3914 / bounds_stride_13;
    float2  mm0_256 = *(bounds_13 + int(_S4328));
    longlong _S4329 = _S3915 / bounds_stride_13;
    float2  mm1_256 = *(bounds_13 + int(_S4329));
    longlong _S4330 = _S3916 / bounds_stride_13;
    float2  * _S4331 = bounds_13 + int(_S4330);
    float _S4332 = mm0_256.x;
    float _S4333 = mm1_256.x;
    float _S4334 = (*_S4331).x;
    float3  _S4335 = _S4327 + make_float3 (pSH23_z_2) * make_float3 (_S4332 + (mm0_256.y - _S4332) * (float(*_S3922) * 0.00392156885936856f), _S4333 + (mm1_256.y - _S4333) * (float(*_S3924) * 0.00392156885936856f), _S4334 + ((*_S4331).y - _S4334) * (float(*_S3926) * 0.00392156885936856f));
    longlong _S4336 = _S3830 / bounds_stride_13;
    float2  mm0_257 = *(bounds_13 + int(_S4336));
    longlong _S4337 = _S3831 / bounds_stride_13;
    float2  mm1_257 = *(bounds_13 + int(_S4337));
    longlong _S4338 = _S3832 / bounds_stride_13;
    float2  * _S4339 = bounds_13 + int(_S4338);
    float _S4340 = mm0_257.x;
    float _S4341 = mm1_257.x;
    float _S4342 = (*_S4339).x;
    float3  dir_n_22 = make_float3 (x_40, y_37, z_37);
    float3  v_dir_n_38 = make_float3 (v_x_32, v_y_32, v_z_27 + dot_0(_S3941, _S4335 + make_float3 (pSH17_z_2) * make_float3 (_S4340 + (mm0_257.y - _S4340) * (float(*_S3838) * 0.00392156885936856f), _S4341 + (mm1_257.y - _S4341) * (float(*_S3840) * 0.00392156885936856f), _S4342 + ((*_S4339).y - _S4342) * (float(*_S3842) * 0.00392156885936856f))));
    float3  v_viewdir_67 = v_viewdir_66 + (v_dir_n_38 - make_float3 (dot_0(v_dir_n_38, dir_n_22)) * dir_n_22) * make_float3 (inv_norm_38);
    Matrix<float, 3, 3>  _S4343 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S4344;
    (&_S4344)->primal_0 = _S3601;
    (&_S4344)->differential_0 = _S4343;
    float3  _S4345 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S4346;
    (&_S4346)->primal_0 = t_43;
    (&_S4346)->differential_0 = _S4345;
    s_bwd_prop_mul_0(&_S4344, &_S4346, v_viewdir_67);
    Matrix<float, 3, 3>  _S4347 = transpose_0(_S4344.differential_0);
    *v_mean_28 = *v_mean_28 + v_viewdir_67;
    *v_R_28 = *v_R_28 + _S4347;
    *v_t_28 = *v_t_28 + _S4346.differential_0;
    return;
}

inline __device__ void sh4_to_color_q8_vjp_atomic(float3  mean_44, Matrix<float, 3, 3>  R_44, float3  t_44, float3  coeff_dc_49, uchar * packed_14, float2  * bounds_14, longlong base_14, longlong bounds_stride_14, longlong pair_pitch_14, float3  v_colors_30, float3  * v_coeff_dc_29, float3  * v_coeffs_29, float3  * v_mean_29, Matrix<float, 3, 3>  * v_R_29, float3  * v_t_29)
{
    Matrix<float, 3, 3>  _S4348 = transpose_0(R_44);
    float3  _S4349 = mean_44 + mul_0(_S4348, t_44);
    float3  colors_45 = make_float3 (0.282094806432724f) * coeff_dc_49;
    float _S4350 = _S4349.x;
    float _S4351 = _S4349.y;
    float _S4352 = _S4349.z;
    float inv_norm_39 = (F32_rsqrt((_S4350 * _S4350 + _S4351 * _S4351 + _S4352 * _S4352)));
    float x_41 = _S4350 * inv_norm_39;
    float y_38 = _S4351 * inv_norm_39;
    float z_38 = _S4352 * inv_norm_39;
    float _S4353 = - y_38;
    int pair_11 = int((I64_min((pair_pitch_14), (1LL))));
    longlong pitch_11 = pair_pitch_14 + longlong(int(1) - pair_11);
    longlong _S4354 = base_14 + longlong(int(0) >> pair_11) * pitch_11 + longlong(int(0) & pair_11);
    longlong _S4355 = base_14 + longlong(int(1) >> pair_11) * pitch_11 + longlong(int(1) & pair_11);
    longlong _S4356 = base_14 + longlong(int(2) >> pair_11) * pitch_11 + longlong(int(2) & pair_11);
    longlong _S4357 = _S4354 / bounds_stride_14;
    float2  mm0_258 = *(bounds_14 + int(_S4357));
    longlong _S4358 = _S4355 / bounds_stride_14;
    float2  mm1_258 = *(bounds_14 + int(_S4358));
    longlong _S4359 = _S4356 / bounds_stride_14;
    float2  * _S4360 = bounds_14 + int(_S4359);
    float _S4361 = mm0_258.x;
    uchar * _S4362 = packed_14 + _S4354;
    float _S4363 = mm1_258.x;
    uchar * _S4364 = packed_14 + _S4355;
    float _S4365 = (*_S4360).x;
    uchar * _S4366 = packed_14 + _S4356;
    float3  _S4367 = make_float3 (_S4353) * make_float3 (_S4361 + (mm0_258.y - _S4361) * (float(*_S4362) * 0.00392156885936856f), _S4363 + (mm1_258.y - _S4363) * (float(*_S4364) * 0.00392156885936856f), _S4365 + ((*_S4360).y - _S4365) * (float(*_S4366) * 0.00392156885936856f));
    longlong _S4368 = base_14 + longlong(int(3) >> pair_11) * pitch_11 + longlong(int(3) & pair_11);
    longlong _S4369 = base_14 + longlong(int(4) >> pair_11) * pitch_11 + longlong(int(4) & pair_11);
    longlong _S4370 = base_14 + longlong(int(5) >> pair_11) * pitch_11 + longlong(int(5) & pair_11);
    longlong _S4371 = _S4368 / bounds_stride_14;
    float2  mm0_259 = *(bounds_14 + int(_S4371));
    longlong _S4372 = _S4369 / bounds_stride_14;
    float2  mm1_259 = *(bounds_14 + int(_S4372));
    longlong _S4373 = _S4370 / bounds_stride_14;
    float2  * _S4374 = bounds_14 + int(_S4373);
    float _S4375 = mm0_259.x;
    uchar * _S4376 = packed_14 + _S4368;
    float _S4377 = mm1_259.x;
    uchar * _S4378 = packed_14 + _S4369;
    float _S4379 = (*_S4374).x;
    uchar * _S4380 = packed_14 + _S4370;
    float3  _S4381 = _S4367 + make_float3 (z_38) * make_float3 (_S4375 + (mm0_259.y - _S4375) * (float(*_S4376) * 0.00392156885936856f), _S4377 + (mm1_259.y - _S4377) * (float(*_S4378) * 0.00392156885936856f), _S4379 + ((*_S4374).y - _S4379) * (float(*_S4380) * 0.00392156885936856f));
    longlong _S4382 = base_14 + longlong(int(6) >> pair_11) * pitch_11 + longlong(int(6) & pair_11);
    longlong _S4383 = base_14 + longlong(int(7) >> pair_11) * pitch_11 + longlong(int(7) & pair_11);
    longlong _S4384 = base_14 + longlong(int(8) >> pair_11) * pitch_11 + longlong(int(8) & pair_11);
    longlong _S4385 = _S4382 / bounds_stride_14;
    float2  mm0_260 = *(bounds_14 + int(_S4385));
    longlong _S4386 = _S4383 / bounds_stride_14;
    float2  mm1_260 = *(bounds_14 + int(_S4386));
    longlong _S4387 = _S4384 / bounds_stride_14;
    float2  * _S4388 = bounds_14 + int(_S4387);
    float _S4389 = mm0_260.x;
    uchar * _S4390 = packed_14 + _S4382;
    float _S4391 = mm1_260.x;
    uchar * _S4392 = packed_14 + _S4383;
    float _S4393 = (*_S4388).x;
    uchar * _S4394 = packed_14 + _S4384;
    float3  colors_46 = colors_45 + make_float3 (0.48860251903533936f) * (_S4381 - make_float3 (x_41) * make_float3 (_S4389 + (mm0_260.y - _S4389) * (float(*_S4390) * 0.00392156885936856f), _S4391 + (mm1_260.y - _S4391) * (float(*_S4392) * 0.00392156885936856f), _S4393 + ((*_S4388).y - _S4393) * (float(*_S4394) * 0.00392156885936856f)));
    float z2_20 = z_38 * z_38;
    float fTmp0B_30 = -1.09254848957061768f * z_38;
    float fC1_20 = x_41 * x_41 - y_38 * y_38;
    float _S4395 = 2.0f * x_41;
    float fS1_20 = _S4395 * y_38;
    float pSH6_26 = 0.94617468118667603f * z2_20 - 0.31539157032966614f;
    float pSH7_23 = fTmp0B_30 * x_41;
    float pSH5_23 = fTmp0B_30 * y_38;
    float pSH8_23 = 0.54627424478530884f * fC1_20;
    float pSH4_23 = 0.54627424478530884f * fS1_20;
    longlong _S4396 = base_14 + longlong(int(9) >> pair_11) * pitch_11 + longlong(int(9) & pair_11);
    longlong _S4397 = base_14 + longlong(int(10) >> pair_11) * pitch_11 + longlong(int(10) & pair_11);
    longlong _S4398 = base_14 + longlong(int(11) >> pair_11) * pitch_11 + longlong(int(11) & pair_11);
    longlong _S4399 = _S4396 / bounds_stride_14;
    float2  mm0_261 = *(bounds_14 + int(_S4399));
    longlong _S4400 = _S4397 / bounds_stride_14;
    float2  mm1_261 = *(bounds_14 + int(_S4400));
    longlong _S4401 = _S4398 / bounds_stride_14;
    float2  * _S4402 = bounds_14 + int(_S4401);
    float _S4403 = mm0_261.x;
    uchar * _S4404 = packed_14 + _S4396;
    float _S4405 = mm1_261.x;
    uchar * _S4406 = packed_14 + _S4397;
    float _S4407 = (*_S4402).x;
    uchar * _S4408 = packed_14 + _S4398;
    float3  _S4409 = make_float3 (pSH4_23) * make_float3 (_S4403 + (mm0_261.y - _S4403) * (float(*_S4404) * 0.00392156885936856f), _S4405 + (mm1_261.y - _S4405) * (float(*_S4406) * 0.00392156885936856f), _S4407 + ((*_S4402).y - _S4407) * (float(*_S4408) * 0.00392156885936856f));
    longlong _S4410 = base_14 + longlong(int(12) >> pair_11) * pitch_11 + longlong(int(12) & pair_11);
    longlong _S4411 = base_14 + longlong(int(13) >> pair_11) * pitch_11 + longlong(int(13) & pair_11);
    longlong _S4412 = base_14 + longlong(int(14) >> pair_11) * pitch_11 + longlong(int(14) & pair_11);
    longlong _S4413 = _S4410 / bounds_stride_14;
    float2  mm0_262 = *(bounds_14 + int(_S4413));
    longlong _S4414 = _S4411 / bounds_stride_14;
    float2  mm1_262 = *(bounds_14 + int(_S4414));
    longlong _S4415 = _S4412 / bounds_stride_14;
    float2  * _S4416 = bounds_14 + int(_S4415);
    float _S4417 = mm0_262.x;
    uchar * _S4418 = packed_14 + _S4410;
    float _S4419 = mm1_262.x;
    uchar * _S4420 = packed_14 + _S4411;
    float _S4421 = (*_S4416).x;
    uchar * _S4422 = packed_14 + _S4412;
    float3  _S4423 = _S4409 + make_float3 (pSH5_23) * make_float3 (_S4417 + (mm0_262.y - _S4417) * (float(*_S4418) * 0.00392156885936856f), _S4419 + (mm1_262.y - _S4419) * (float(*_S4420) * 0.00392156885936856f), _S4421 + ((*_S4416).y - _S4421) * (float(*_S4422) * 0.00392156885936856f));
    longlong _S4424 = base_14 + longlong(int(15) >> pair_11) * pitch_11 + longlong(int(15) & pair_11);
    longlong _S4425 = base_14 + longlong(int(16) >> pair_11) * pitch_11 + longlong(int(16) & pair_11);
    longlong _S4426 = base_14 + longlong(int(17) >> pair_11) * pitch_11 + longlong(int(17) & pair_11);
    longlong _S4427 = _S4424 / bounds_stride_14;
    float2  mm0_263 = *(bounds_14 + int(_S4427));
    longlong _S4428 = _S4425 / bounds_stride_14;
    float2  mm1_263 = *(bounds_14 + int(_S4428));
    longlong _S4429 = _S4426 / bounds_stride_14;
    float2  * _S4430 = bounds_14 + int(_S4429);
    float _S4431 = mm0_263.x;
    uchar * _S4432 = packed_14 + _S4424;
    float _S4433 = mm1_263.x;
    uchar * _S4434 = packed_14 + _S4425;
    float _S4435 = (*_S4430).x;
    uchar * _S4436 = packed_14 + _S4426;
    float3  _S4437 = _S4423 + make_float3 (pSH6_26) * make_float3 (_S4431 + (mm0_263.y - _S4431) * (float(*_S4432) * 0.00392156885936856f), _S4433 + (mm1_263.y - _S4433) * (float(*_S4434) * 0.00392156885936856f), _S4435 + ((*_S4430).y - _S4435) * (float(*_S4436) * 0.00392156885936856f));
    longlong _S4438 = base_14 + longlong(int(18) >> pair_11) * pitch_11 + longlong(int(18) & pair_11);
    longlong _S4439 = base_14 + longlong(int(19) >> pair_11) * pitch_11 + longlong(int(19) & pair_11);
    longlong _S4440 = base_14 + longlong(int(20) >> pair_11) * pitch_11 + longlong(int(20) & pair_11);
    longlong _S4441 = _S4438 / bounds_stride_14;
    float2  mm0_264 = *(bounds_14 + int(_S4441));
    longlong _S4442 = _S4439 / bounds_stride_14;
    float2  mm1_264 = *(bounds_14 + int(_S4442));
    longlong _S4443 = _S4440 / bounds_stride_14;
    float2  * _S4444 = bounds_14 + int(_S4443);
    float _S4445 = mm0_264.x;
    uchar * _S4446 = packed_14 + _S4438;
    float _S4447 = mm1_264.x;
    uchar * _S4448 = packed_14 + _S4439;
    float _S4449 = (*_S4444).x;
    uchar * _S4450 = packed_14 + _S4440;
    float3  _S4451 = _S4437 + make_float3 (pSH7_23) * make_float3 (_S4445 + (mm0_264.y - _S4445) * (float(*_S4446) * 0.00392156885936856f), _S4447 + (mm1_264.y - _S4447) * (float(*_S4448) * 0.00392156885936856f), _S4449 + ((*_S4444).y - _S4449) * (float(*_S4450) * 0.00392156885936856f));
    longlong _S4452 = base_14 + longlong(int(21) >> pair_11) * pitch_11 + longlong(int(21) & pair_11);
    longlong _S4453 = base_14 + longlong(int(22) >> pair_11) * pitch_11 + longlong(int(22) & pair_11);
    longlong _S4454 = base_14 + longlong(int(23) >> pair_11) * pitch_11 + longlong(int(23) & pair_11);
    longlong _S4455 = _S4452 / bounds_stride_14;
    float2  mm0_265 = *(bounds_14 + int(_S4455));
    longlong _S4456 = _S4453 / bounds_stride_14;
    float2  mm1_265 = *(bounds_14 + int(_S4456));
    longlong _S4457 = _S4454 / bounds_stride_14;
    float2  * _S4458 = bounds_14 + int(_S4457);
    float _S4459 = mm0_265.x;
    uchar * _S4460 = packed_14 + _S4452;
    float _S4461 = mm1_265.x;
    uchar * _S4462 = packed_14 + _S4453;
    float _S4463 = (*_S4458).x;
    uchar * _S4464 = packed_14 + _S4454;
    float3  colors_47 = colors_46 + (_S4451 + make_float3 (pSH8_23) * make_float3 (_S4459 + (mm0_265.y - _S4459) * (float(*_S4460) * 0.00392156885936856f), _S4461 + (mm1_265.y - _S4461) * (float(*_S4462) * 0.00392156885936856f), _S4463 + ((*_S4458).y - _S4463) * (float(*_S4464) * 0.00392156885936856f)));
    float fTmp0C_20 = -2.28522896766662598f * z2_20 + 0.4570457935333252f;
    float fTmp1B_20 = 1.44530570507049561f * z_38;
    float fC2_10 = x_41 * fC1_20 - y_38 * fS1_20;
    float fS2_10 = x_41 * fS1_20 + y_38 * fC1_20;
    float pSH12_18 = z_38 * (1.86588168144226074f * z2_20 - 1.11952900886535645f);
    float pSH13_15 = fTmp0C_20 * x_41;
    float pSH11_15 = fTmp0C_20 * y_38;
    float pSH14_15 = fTmp1B_20 * fC1_20;
    float pSH10_15 = fTmp1B_20 * fS1_20;
    float pSH15_15 = -0.59004360437393188f * fC2_10;
    float pSH9_15 = -0.59004360437393188f * fS2_10;
    longlong _S4465 = base_14 + longlong(int(24) >> pair_11) * pitch_11 + longlong(int(24) & pair_11);
    longlong _S4466 = base_14 + longlong(int(25) >> pair_11) * pitch_11 + longlong(int(25) & pair_11);
    longlong _S4467 = base_14 + longlong(int(26) >> pair_11) * pitch_11 + longlong(int(26) & pair_11);
    longlong _S4468 = _S4465 / bounds_stride_14;
    float2  mm0_266 = *(bounds_14 + int(_S4468));
    longlong _S4469 = _S4466 / bounds_stride_14;
    float2  mm1_266 = *(bounds_14 + int(_S4469));
    longlong _S4470 = _S4467 / bounds_stride_14;
    float2  * _S4471 = bounds_14 + int(_S4470);
    float _S4472 = mm0_266.x;
    uchar * _S4473 = packed_14 + _S4465;
    float _S4474 = mm1_266.x;
    uchar * _S4475 = packed_14 + _S4466;
    float _S4476 = (*_S4471).x;
    uchar * _S4477 = packed_14 + _S4467;
    float3  _S4478 = make_float3 (pSH9_15) * make_float3 (_S4472 + (mm0_266.y - _S4472) * (float(*_S4473) * 0.00392156885936856f), _S4474 + (mm1_266.y - _S4474) * (float(*_S4475) * 0.00392156885936856f), _S4476 + ((*_S4471).y - _S4476) * (float(*_S4477) * 0.00392156885936856f));
    longlong _S4479 = base_14 + longlong(int(27) >> pair_11) * pitch_11 + longlong(int(27) & pair_11);
    longlong _S4480 = base_14 + longlong(int(28) >> pair_11) * pitch_11 + longlong(int(28) & pair_11);
    longlong _S4481 = base_14 + longlong(int(29) >> pair_11) * pitch_11 + longlong(int(29) & pair_11);
    longlong _S4482 = _S4479 / bounds_stride_14;
    float2  mm0_267 = *(bounds_14 + int(_S4482));
    longlong _S4483 = _S4480 / bounds_stride_14;
    float2  mm1_267 = *(bounds_14 + int(_S4483));
    longlong _S4484 = _S4481 / bounds_stride_14;
    float2  * _S4485 = bounds_14 + int(_S4484);
    float _S4486 = mm0_267.x;
    uchar * _S4487 = packed_14 + _S4479;
    float _S4488 = mm1_267.x;
    uchar * _S4489 = packed_14 + _S4480;
    float _S4490 = (*_S4485).x;
    uchar * _S4491 = packed_14 + _S4481;
    float3  _S4492 = _S4478 + make_float3 (pSH10_15) * make_float3 (_S4486 + (mm0_267.y - _S4486) * (float(*_S4487) * 0.00392156885936856f), _S4488 + (mm1_267.y - _S4488) * (float(*_S4489) * 0.00392156885936856f), _S4490 + ((*_S4485).y - _S4490) * (float(*_S4491) * 0.00392156885936856f));
    longlong _S4493 = base_14 + longlong(int(30) >> pair_11) * pitch_11 + longlong(int(30) & pair_11);
    longlong _S4494 = base_14 + longlong(int(31) >> pair_11) * pitch_11 + longlong(int(31) & pair_11);
    longlong _S4495 = base_14 + longlong(int(32) >> pair_11) * pitch_11 + longlong(int(32) & pair_11);
    longlong _S4496 = _S4493 / bounds_stride_14;
    float2  mm0_268 = *(bounds_14 + int(_S4496));
    longlong _S4497 = _S4494 / bounds_stride_14;
    float2  mm1_268 = *(bounds_14 + int(_S4497));
    longlong _S4498 = _S4495 / bounds_stride_14;
    float2  * _S4499 = bounds_14 + int(_S4498);
    float _S4500 = mm0_268.x;
    uchar * _S4501 = packed_14 + _S4493;
    float _S4502 = mm1_268.x;
    uchar * _S4503 = packed_14 + _S4494;
    float _S4504 = (*_S4499).x;
    uchar * _S4505 = packed_14 + _S4495;
    float3  _S4506 = _S4492 + make_float3 (pSH11_15) * make_float3 (_S4500 + (mm0_268.y - _S4500) * (float(*_S4501) * 0.00392156885936856f), _S4502 + (mm1_268.y - _S4502) * (float(*_S4503) * 0.00392156885936856f), _S4504 + ((*_S4499).y - _S4504) * (float(*_S4505) * 0.00392156885936856f));
    longlong _S4507 = base_14 + longlong(int(33) >> pair_11) * pitch_11 + longlong(int(33) & pair_11);
    longlong _S4508 = base_14 + longlong(int(34) >> pair_11) * pitch_11 + longlong(int(34) & pair_11);
    longlong _S4509 = base_14 + longlong(int(35) >> pair_11) * pitch_11 + longlong(int(35) & pair_11);
    longlong _S4510 = _S4507 / bounds_stride_14;
    float2  mm0_269 = *(bounds_14 + int(_S4510));
    longlong _S4511 = _S4508 / bounds_stride_14;
    float2  mm1_269 = *(bounds_14 + int(_S4511));
    longlong _S4512 = _S4509 / bounds_stride_14;
    float2  * _S4513 = bounds_14 + int(_S4512);
    float _S4514 = mm0_269.x;
    uchar * _S4515 = packed_14 + _S4507;
    float _S4516 = mm1_269.x;
    uchar * _S4517 = packed_14 + _S4508;
    float _S4518 = (*_S4513).x;
    uchar * _S4519 = packed_14 + _S4509;
    float3  _S4520 = _S4506 + make_float3 (pSH12_18) * make_float3 (_S4514 + (mm0_269.y - _S4514) * (float(*_S4515) * 0.00392156885936856f), _S4516 + (mm1_269.y - _S4516) * (float(*_S4517) * 0.00392156885936856f), _S4518 + ((*_S4513).y - _S4518) * (float(*_S4519) * 0.00392156885936856f));
    longlong _S4521 = base_14 + longlong(int(36) >> pair_11) * pitch_11 + longlong(int(36) & pair_11);
    longlong _S4522 = base_14 + longlong(int(37) >> pair_11) * pitch_11 + longlong(int(37) & pair_11);
    longlong _S4523 = base_14 + longlong(int(38) >> pair_11) * pitch_11 + longlong(int(38) & pair_11);
    longlong _S4524 = _S4521 / bounds_stride_14;
    float2  mm0_270 = *(bounds_14 + int(_S4524));
    longlong _S4525 = _S4522 / bounds_stride_14;
    float2  mm1_270 = *(bounds_14 + int(_S4525));
    longlong _S4526 = _S4523 / bounds_stride_14;
    float2  * _S4527 = bounds_14 + int(_S4526);
    float _S4528 = mm0_270.x;
    uchar * _S4529 = packed_14 + _S4521;
    float _S4530 = mm1_270.x;
    uchar * _S4531 = packed_14 + _S4522;
    float _S4532 = (*_S4527).x;
    uchar * _S4533 = packed_14 + _S4523;
    float3  _S4534 = _S4520 + make_float3 (pSH13_15) * make_float3 (_S4528 + (mm0_270.y - _S4528) * (float(*_S4529) * 0.00392156885936856f), _S4530 + (mm1_270.y - _S4530) * (float(*_S4531) * 0.00392156885936856f), _S4532 + ((*_S4527).y - _S4532) * (float(*_S4533) * 0.00392156885936856f));
    longlong _S4535 = base_14 + longlong(int(39) >> pair_11) * pitch_11 + longlong(int(39) & pair_11);
    longlong _S4536 = base_14 + longlong(int(40) >> pair_11) * pitch_11 + longlong(int(40) & pair_11);
    longlong _S4537 = base_14 + longlong(int(41) >> pair_11) * pitch_11 + longlong(int(41) & pair_11);
    longlong _S4538 = _S4535 / bounds_stride_14;
    float2  mm0_271 = *(bounds_14 + int(_S4538));
    longlong _S4539 = _S4536 / bounds_stride_14;
    float2  mm1_271 = *(bounds_14 + int(_S4539));
    longlong _S4540 = _S4537 / bounds_stride_14;
    float2  * _S4541 = bounds_14 + int(_S4540);
    float _S4542 = mm0_271.x;
    uchar * _S4543 = packed_14 + _S4535;
    float _S4544 = mm1_271.x;
    uchar * _S4545 = packed_14 + _S4536;
    float _S4546 = (*_S4541).x;
    uchar * _S4547 = packed_14 + _S4537;
    float3  _S4548 = _S4534 + make_float3 (pSH14_15) * make_float3 (_S4542 + (mm0_271.y - _S4542) * (float(*_S4543) * 0.00392156885936856f), _S4544 + (mm1_271.y - _S4544) * (float(*_S4545) * 0.00392156885936856f), _S4546 + ((*_S4541).y - _S4546) * (float(*_S4547) * 0.00392156885936856f));
    longlong _S4549 = base_14 + longlong(int(42) >> pair_11) * pitch_11 + longlong(int(42) & pair_11);
    longlong _S4550 = base_14 + longlong(int(43) >> pair_11) * pitch_11 + longlong(int(43) & pair_11);
    longlong _S4551 = base_14 + longlong(int(44) >> pair_11) * pitch_11 + longlong(int(44) & pair_11);
    longlong _S4552 = _S4549 / bounds_stride_14;
    float2  mm0_272 = *(bounds_14 + int(_S4552));
    longlong _S4553 = _S4550 / bounds_stride_14;
    float2  mm1_272 = *(bounds_14 + int(_S4553));
    longlong _S4554 = _S4551 / bounds_stride_14;
    float2  * _S4555 = bounds_14 + int(_S4554);
    float _S4556 = mm0_272.x;
    uchar * _S4557 = packed_14 + _S4549;
    float _S4558 = mm1_272.x;
    uchar * _S4559 = packed_14 + _S4550;
    float _S4560 = (*_S4555).x;
    uchar * _S4561 = packed_14 + _S4551;
    float3  colors_48 = colors_47 + (_S4548 + make_float3 (pSH15_15) * make_float3 (_S4556 + (mm0_272.y - _S4556) * (float(*_S4557) * 0.00392156885936856f), _S4558 + (mm1_272.y - _S4558) * (float(*_S4559) * 0.00392156885936856f), _S4560 + ((*_S4555).y - _S4560) * (float(*_S4561) * 0.00392156885936856f)));
    float fTmp0D_10 = z_38 * (-4.68332576751708984f * z2_20 + 2.00713968276977539f);
    float fTmp1C_10 = 3.31161141395568848f * z2_20 - 0.47308734059333801f;
    float fTmp2B_10 = -1.77013075351715088f * z_38;
    float _S4562 = 1.9843134880065918f * z_38 * pSH12_18;
    float pSH20_10 = _S4562 - 1.00623059272766113f * pSH6_26;
    float pSH21_7 = fTmp0D_10 * x_41;
    float pSH19_7 = fTmp0D_10 * y_38;
    float pSH22_7 = fTmp1C_10 * fC1_20;
    float pSH18_7 = fTmp1C_10 * fS1_20;
    float pSH23_7 = fTmp2B_10 * fC2_10;
    float pSH17_7 = fTmp2B_10 * fS2_10;
    float pSH24_7 = 0.62583571672439575f * (x_41 * fC2_10 - y_38 * fS2_10);
    float pSH16_7 = 0.62583571672439575f * (x_41 * fS2_10 + y_38 * fC2_10);
    longlong _S4563 = base_14 + longlong(int(45) >> pair_11) * pitch_11 + longlong(int(45) & pair_11);
    longlong _S4564 = base_14 + longlong(int(46) >> pair_11) * pitch_11 + longlong(int(46) & pair_11);
    longlong _S4565 = base_14 + longlong(int(47) >> pair_11) * pitch_11 + longlong(int(47) & pair_11);
    longlong _S4566 = _S4563 / bounds_stride_14;
    float2  mm0_273 = *(bounds_14 + int(_S4566));
    longlong _S4567 = _S4564 / bounds_stride_14;
    float2  mm1_273 = *(bounds_14 + int(_S4567));
    longlong _S4568 = _S4565 / bounds_stride_14;
    float2  * _S4569 = bounds_14 + int(_S4568);
    float _S4570 = mm0_273.x;
    uchar * _S4571 = packed_14 + _S4563;
    float _S4572 = mm1_273.x;
    uchar * _S4573 = packed_14 + _S4564;
    float _S4574 = (*_S4569).x;
    uchar * _S4575 = packed_14 + _S4565;
    float3  _S4576 = make_float3 (pSH16_7) * make_float3 (_S4570 + (mm0_273.y - _S4570) * (float(*_S4571) * 0.00392156885936856f), _S4572 + (mm1_273.y - _S4572) * (float(*_S4573) * 0.00392156885936856f), _S4574 + ((*_S4569).y - _S4574) * (float(*_S4575) * 0.00392156885936856f));
    longlong _S4577 = base_14 + longlong(int(48) >> pair_11) * pitch_11 + longlong(int(48) & pair_11);
    longlong _S4578 = base_14 + longlong(int(49) >> pair_11) * pitch_11 + longlong(int(49) & pair_11);
    longlong _S4579 = base_14 + longlong(int(50) >> pair_11) * pitch_11 + longlong(int(50) & pair_11);
    longlong _S4580 = _S4577 / bounds_stride_14;
    float2  mm0_274 = *(bounds_14 + int(_S4580));
    longlong _S4581 = _S4578 / bounds_stride_14;
    float2  mm1_274 = *(bounds_14 + int(_S4581));
    longlong _S4582 = _S4579 / bounds_stride_14;
    float2  * _S4583 = bounds_14 + int(_S4582);
    float _S4584 = mm0_274.x;
    uchar * _S4585 = packed_14 + _S4577;
    float _S4586 = mm1_274.x;
    uchar * _S4587 = packed_14 + _S4578;
    float _S4588 = (*_S4583).x;
    uchar * _S4589 = packed_14 + _S4579;
    float3  _S4590 = _S4576 + make_float3 (pSH17_7) * make_float3 (_S4584 + (mm0_274.y - _S4584) * (float(*_S4585) * 0.00392156885936856f), _S4586 + (mm1_274.y - _S4586) * (float(*_S4587) * 0.00392156885936856f), _S4588 + ((*_S4583).y - _S4588) * (float(*_S4589) * 0.00392156885936856f));
    longlong _S4591 = base_14 + longlong(int(51) >> pair_11) * pitch_11 + longlong(int(51) & pair_11);
    longlong _S4592 = base_14 + longlong(int(52) >> pair_11) * pitch_11 + longlong(int(52) & pair_11);
    longlong _S4593 = base_14 + longlong(int(53) >> pair_11) * pitch_11 + longlong(int(53) & pair_11);
    longlong _S4594 = _S4591 / bounds_stride_14;
    float2  mm0_275 = *(bounds_14 + int(_S4594));
    longlong _S4595 = _S4592 / bounds_stride_14;
    float2  mm1_275 = *(bounds_14 + int(_S4595));
    longlong _S4596 = _S4593 / bounds_stride_14;
    float2  * _S4597 = bounds_14 + int(_S4596);
    float _S4598 = mm0_275.x;
    uchar * _S4599 = packed_14 + _S4591;
    float _S4600 = mm1_275.x;
    uchar * _S4601 = packed_14 + _S4592;
    float _S4602 = (*_S4597).x;
    uchar * _S4603 = packed_14 + _S4593;
    float3  _S4604 = _S4590 + make_float3 (pSH18_7) * make_float3 (_S4598 + (mm0_275.y - _S4598) * (float(*_S4599) * 0.00392156885936856f), _S4600 + (mm1_275.y - _S4600) * (float(*_S4601) * 0.00392156885936856f), _S4602 + ((*_S4597).y - _S4602) * (float(*_S4603) * 0.00392156885936856f));
    longlong _S4605 = base_14 + longlong(int(54) >> pair_11) * pitch_11 + longlong(int(54) & pair_11);
    longlong _S4606 = base_14 + longlong(int(55) >> pair_11) * pitch_11 + longlong(int(55) & pair_11);
    longlong _S4607 = base_14 + longlong(int(56) >> pair_11) * pitch_11 + longlong(int(56) & pair_11);
    longlong _S4608 = _S4605 / bounds_stride_14;
    float2  mm0_276 = *(bounds_14 + int(_S4608));
    longlong _S4609 = _S4606 / bounds_stride_14;
    float2  mm1_276 = *(bounds_14 + int(_S4609));
    longlong _S4610 = _S4607 / bounds_stride_14;
    float2  * _S4611 = bounds_14 + int(_S4610);
    float _S4612 = mm0_276.x;
    uchar * _S4613 = packed_14 + _S4605;
    float _S4614 = mm1_276.x;
    uchar * _S4615 = packed_14 + _S4606;
    float _S4616 = (*_S4611).x;
    uchar * _S4617 = packed_14 + _S4607;
    float3  _S4618 = _S4604 + make_float3 (pSH19_7) * make_float3 (_S4612 + (mm0_276.y - _S4612) * (float(*_S4613) * 0.00392156885936856f), _S4614 + (mm1_276.y - _S4614) * (float(*_S4615) * 0.00392156885936856f), _S4616 + ((*_S4611).y - _S4616) * (float(*_S4617) * 0.00392156885936856f));
    longlong _S4619 = base_14 + longlong(int(57) >> pair_11) * pitch_11 + longlong(int(57) & pair_11);
    longlong _S4620 = base_14 + longlong(int(58) >> pair_11) * pitch_11 + longlong(int(58) & pair_11);
    longlong _S4621 = base_14 + longlong(int(59) >> pair_11) * pitch_11 + longlong(int(59) & pair_11);
    longlong _S4622 = _S4619 / bounds_stride_14;
    float2  mm0_277 = *(bounds_14 + int(_S4622));
    longlong _S4623 = _S4620 / bounds_stride_14;
    float2  mm1_277 = *(bounds_14 + int(_S4623));
    longlong _S4624 = _S4621 / bounds_stride_14;
    float2  * _S4625 = bounds_14 + int(_S4624);
    float _S4626 = mm0_277.x;
    uchar * _S4627 = packed_14 + _S4619;
    float _S4628 = mm1_277.x;
    uchar * _S4629 = packed_14 + _S4620;
    float _S4630 = (*_S4625).x;
    uchar * _S4631 = packed_14 + _S4621;
    float3  _S4632 = _S4618 + make_float3 (pSH20_10) * make_float3 (_S4626 + (mm0_277.y - _S4626) * (float(*_S4627) * 0.00392156885936856f), _S4628 + (mm1_277.y - _S4628) * (float(*_S4629) * 0.00392156885936856f), _S4630 + ((*_S4625).y - _S4630) * (float(*_S4631) * 0.00392156885936856f));
    longlong _S4633 = base_14 + longlong(int(60) >> pair_11) * pitch_11 + longlong(int(60) & pair_11);
    longlong _S4634 = base_14 + longlong(int(61) >> pair_11) * pitch_11 + longlong(int(61) & pair_11);
    longlong _S4635 = base_14 + longlong(int(62) >> pair_11) * pitch_11 + longlong(int(62) & pair_11);
    longlong _S4636 = _S4633 / bounds_stride_14;
    float2  mm0_278 = *(bounds_14 + int(_S4636));
    longlong _S4637 = _S4634 / bounds_stride_14;
    float2  mm1_278 = *(bounds_14 + int(_S4637));
    longlong _S4638 = _S4635 / bounds_stride_14;
    float2  * _S4639 = bounds_14 + int(_S4638);
    float _S4640 = mm0_278.x;
    uchar * _S4641 = packed_14 + _S4633;
    float _S4642 = mm1_278.x;
    uchar * _S4643 = packed_14 + _S4634;
    float _S4644 = (*_S4639).x;
    uchar * _S4645 = packed_14 + _S4635;
    float3  _S4646 = _S4632 + make_float3 (pSH21_7) * make_float3 (_S4640 + (mm0_278.y - _S4640) * (float(*_S4641) * 0.00392156885936856f), _S4642 + (mm1_278.y - _S4642) * (float(*_S4643) * 0.00392156885936856f), _S4644 + ((*_S4639).y - _S4644) * (float(*_S4645) * 0.00392156885936856f));
    longlong _S4647 = base_14 + longlong(int(63) >> pair_11) * pitch_11 + longlong(int(63) & pair_11);
    longlong _S4648 = base_14 + longlong(int(64) >> pair_11) * pitch_11 + longlong(int(64) & pair_11);
    longlong _S4649 = base_14 + longlong(int(65) >> pair_11) * pitch_11 + longlong(int(65) & pair_11);
    longlong _S4650 = _S4647 / bounds_stride_14;
    float2  mm0_279 = *(bounds_14 + int(_S4650));
    longlong _S4651 = _S4648 / bounds_stride_14;
    float2  mm1_279 = *(bounds_14 + int(_S4651));
    longlong _S4652 = _S4649 / bounds_stride_14;
    float2  * _S4653 = bounds_14 + int(_S4652);
    float _S4654 = mm0_279.x;
    uchar * _S4655 = packed_14 + _S4647;
    float _S4656 = mm1_279.x;
    uchar * _S4657 = packed_14 + _S4648;
    float _S4658 = (*_S4653).x;
    uchar * _S4659 = packed_14 + _S4649;
    float3  _S4660 = _S4646 + make_float3 (pSH22_7) * make_float3 (_S4654 + (mm0_279.y - _S4654) * (float(*_S4655) * 0.00392156885936856f), _S4656 + (mm1_279.y - _S4656) * (float(*_S4657) * 0.00392156885936856f), _S4658 + ((*_S4653).y - _S4658) * (float(*_S4659) * 0.00392156885936856f));
    longlong _S4661 = base_14 + longlong(int(66) >> pair_11) * pitch_11 + longlong(int(66) & pair_11);
    longlong _S4662 = base_14 + longlong(int(67) >> pair_11) * pitch_11 + longlong(int(67) & pair_11);
    longlong _S4663 = base_14 + longlong(int(68) >> pair_11) * pitch_11 + longlong(int(68) & pair_11);
    longlong _S4664 = _S4661 / bounds_stride_14;
    float2  mm0_280 = *(bounds_14 + int(_S4664));
    longlong _S4665 = _S4662 / bounds_stride_14;
    float2  mm1_280 = *(bounds_14 + int(_S4665));
    longlong _S4666 = _S4663 / bounds_stride_14;
    float2  * _S4667 = bounds_14 + int(_S4666);
    float _S4668 = mm0_280.x;
    uchar * _S4669 = packed_14 + _S4661;
    float _S4670 = mm1_280.x;
    uchar * _S4671 = packed_14 + _S4662;
    float _S4672 = (*_S4667).x;
    uchar * _S4673 = packed_14 + _S4663;
    float3  _S4674 = _S4660 + make_float3 (pSH23_7) * make_float3 (_S4668 + (mm0_280.y - _S4668) * (float(*_S4669) * 0.00392156885936856f), _S4670 + (mm1_280.y - _S4670) * (float(*_S4671) * 0.00392156885936856f), _S4672 + ((*_S4667).y - _S4672) * (float(*_S4673) * 0.00392156885936856f));
    longlong _S4675 = base_14 + longlong(int(69) >> pair_11) * pitch_11 + longlong(int(69) & pair_11);
    longlong _S4676 = base_14 + longlong(int(70) >> pair_11) * pitch_11 + longlong(int(70) & pair_11);
    longlong _S4677 = base_14 + longlong(int(71) >> pair_11) * pitch_11 + longlong(int(71) & pair_11);
    longlong _S4678 = _S4675 / bounds_stride_14;
    float2  mm0_281 = *(bounds_14 + int(_S4678));
    longlong _S4679 = _S4676 / bounds_stride_14;
    float2  mm1_281 = *(bounds_14 + int(_S4679));
    longlong _S4680 = _S4677 / bounds_stride_14;
    float2  * _S4681 = bounds_14 + int(_S4680);
    float _S4682 = mm0_281.x;
    uchar * _S4683 = packed_14 + _S4675;
    float _S4684 = mm1_281.x;
    uchar * _S4685 = packed_14 + _S4676;
    float _S4686 = (*_S4681).x;
    uchar * _S4687 = packed_14 + _S4677;
    float3  colors_49 = colors_48 + (_S4674 + make_float3 (pSH24_7) * make_float3 (_S4682 + (mm0_281.y - _S4682) * (float(*_S4683) * 0.00392156885936856f), _S4684 + (mm1_281.y - _S4684) * (float(*_S4685) * 0.00392156885936856f), _S4686 + ((*_S4681).y - _S4686) * (float(*_S4687) * 0.00392156885936856f)));
    float3  _S4688 = v_colors_30 * make_float3 (float((colors_49.x) >= -0.5f), float((colors_49.y) >= -0.5f), float((colors_49.z) >= -0.5f));
    float3  v_viewdir_68 = {};
    *v_coeff_dc_29 = *v_coeff_dc_29 + make_float3 (0.282094806432724f) * _S4688;
    float3  temp_226 = make_float3 (-0.48860251903533936f * y_38) * _S4688;
    float _S4689 = dot_0(temp_226, temp_226);
    bool _S4690;
    if((F32_isfinite((_S4689))))
    {
        _S4690 = _S4689 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4691 = v_coeffs_29 + int(0);
        float _S4692 = atomicAdd(&(_S4691->x), temp_226.x);
        float _S4693 = atomicAdd(&(_S4691->y), temp_226.y);
        float _S4694 = atomicAdd(&(_S4691->z), temp_226.z);
    }
    float3  temp_227 = make_float3 (0.48860251903533936f * z_38) * _S4688;
    float _S4695 = dot_0(temp_227, temp_227);
    if((F32_isfinite((_S4695))))
    {
        _S4690 = _S4695 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4696 = v_coeffs_29 + int(1);
        float _S4697 = atomicAdd(&(_S4696->x), temp_227.x);
        float _S4698 = atomicAdd(&(_S4696->y), temp_227.y);
        float _S4699 = atomicAdd(&(_S4696->z), temp_227.z);
    }
    float3  temp_228 = make_float3 (-0.48860251903533936f * x_41) * _S4688;
    float _S4700 = dot_0(temp_228, temp_228);
    if((F32_isfinite((_S4700))))
    {
        _S4690 = _S4700 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4701 = v_coeffs_29 + int(2);
        float _S4702 = atomicAdd(&(_S4701->x), temp_228.x);
        float _S4703 = atomicAdd(&(_S4701->y), temp_228.y);
        float _S4704 = atomicAdd(&(_S4701->z), temp_228.z);
    }
    longlong _S4705 = _S4382 / bounds_stride_14;
    float2  mm0_282 = *(bounds_14 + int(_S4705));
    longlong _S4706 = _S4383 / bounds_stride_14;
    float2  mm1_282 = *(bounds_14 + int(_S4706));
    longlong _S4707 = _S4384 / bounds_stride_14;
    float2  * _S4708 = bounds_14 + int(_S4707);
    float _S4709 = mm0_282.x;
    float _S4710 = mm1_282.x;
    float _S4711 = (*_S4708).x;
    float _S4712 = -0.48860251903533936f * dot_0(make_float3 (_S4709 + (mm0_282.y - _S4709) * (float(*_S4390) * 0.00392156885936856f), _S4710 + (mm1_282.y - _S4710) * (float(*_S4392) * 0.00392156885936856f), _S4711 + ((*_S4708).y - _S4711) * (float(*_S4394) * 0.00392156885936856f)), _S4688);
    longlong _S4713 = _S4354 / bounds_stride_14;
    float2  mm0_283 = *(bounds_14 + int(_S4713));
    longlong _S4714 = _S4355 / bounds_stride_14;
    float2  mm1_283 = *(bounds_14 + int(_S4714));
    longlong _S4715 = _S4356 / bounds_stride_14;
    float2  * _S4716 = bounds_14 + int(_S4715);
    float _S4717 = mm0_283.x;
    float _S4718 = mm1_283.x;
    float _S4719 = (*_S4716).x;
    float _S4720 = -0.48860251903533936f * dot_0(make_float3 (_S4717 + (mm0_283.y - _S4717) * (float(*_S4362) * 0.00392156885936856f), _S4718 + (mm1_283.y - _S4718) * (float(*_S4364) * 0.00392156885936856f), _S4719 + ((*_S4716).y - _S4719) * (float(*_S4366) * 0.00392156885936856f)), _S4688);
    longlong _S4721 = _S4368 / bounds_stride_14;
    float2  mm0_284 = *(bounds_14 + int(_S4721));
    longlong _S4722 = _S4369 / bounds_stride_14;
    float2  mm1_284 = *(bounds_14 + int(_S4722));
    longlong _S4723 = _S4370 / bounds_stride_14;
    float2  * _S4724 = bounds_14 + int(_S4723);
    float _S4725 = mm0_284.x;
    float _S4726 = mm1_284.x;
    float _S4727 = (*_S4724).x;
    float _S4728 = 0.48860251903533936f * dot_0(make_float3 (_S4725 + (mm0_284.y - _S4725) * (float(*_S4376) * 0.00392156885936856f), _S4726 + (mm1_284.y - _S4726) * (float(*_S4378) * 0.00392156885936856f), _S4727 + ((*_S4724).y - _S4727) * (float(*_S4380) * 0.00392156885936856f)), _S4688);
    float3  temp_229 = make_float3 (pSH4_23) * _S4688;
    float _S4729 = dot_0(temp_229, temp_229);
    if((F32_isfinite((_S4729))))
    {
        _S4690 = _S4729 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4730 = v_coeffs_29 + int(3);
        float _S4731 = atomicAdd(&(_S4730->x), temp_229.x);
        float _S4732 = atomicAdd(&(_S4730->y), temp_229.y);
        float _S4733 = atomicAdd(&(_S4730->z), temp_229.z);
    }
    float3  temp_230 = make_float3 (pSH5_23) * _S4688;
    float _S4734 = dot_0(temp_230, temp_230);
    if((F32_isfinite((_S4734))))
    {
        _S4690 = _S4734 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4735 = v_coeffs_29 + int(4);
        float _S4736 = atomicAdd(&(_S4735->x), temp_230.x);
        float _S4737 = atomicAdd(&(_S4735->y), temp_230.y);
        float _S4738 = atomicAdd(&(_S4735->z), temp_230.z);
    }
    float3  temp_231 = make_float3 (pSH6_26) * _S4688;
    float _S4739 = dot_0(temp_231, temp_231);
    if((F32_isfinite((_S4739))))
    {
        _S4690 = _S4739 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4740 = v_coeffs_29 + int(5);
        float _S4741 = atomicAdd(&(_S4740->x), temp_231.x);
        float _S4742 = atomicAdd(&(_S4740->y), temp_231.y);
        float _S4743 = atomicAdd(&(_S4740->z), temp_231.z);
    }
    float3  temp_232 = make_float3 (pSH7_23) * _S4688;
    float _S4744 = dot_0(temp_232, temp_232);
    if((F32_isfinite((_S4744))))
    {
        _S4690 = _S4744 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4745 = v_coeffs_29 + int(6);
        float _S4746 = atomicAdd(&(_S4745->x), temp_232.x);
        float _S4747 = atomicAdd(&(_S4745->y), temp_232.y);
        float _S4748 = atomicAdd(&(_S4745->z), temp_232.z);
    }
    float3  temp_233 = make_float3 (pSH8_23) * _S4688;
    float _S4749 = dot_0(temp_233, temp_233);
    if((F32_isfinite((_S4749))))
    {
        _S4690 = _S4749 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4750 = v_coeffs_29 + int(7);
        float _S4751 = atomicAdd(&(_S4750->x), temp_233.x);
        float _S4752 = atomicAdd(&(_S4750->y), temp_233.y);
        float _S4753 = atomicAdd(&(_S4750->z), temp_233.z);
    }
    float fC1_y_11 = -2.0f * y_38;
    float fS1_x_11 = 2.0f * y_38;
    float pSH6_z_13 = 1.89234936237335205f * z_38;
    float pSH7_z_11 = -1.09254848957061768f * x_41;
    float pSH5_z_11 = -1.09254848957061768f * y_38;
    float pSH8_x_17 = 0.54627424478530884f * _S4395;
    float pSH8_y_11 = 0.54627424478530884f * fC1_y_11;
    float pSH4_x_11 = 0.54627424478530884f * fS1_x_11;
    longlong _S4754 = _S4396 / bounds_stride_14;
    float2  mm0_285 = *(bounds_14 + int(_S4754));
    longlong _S4755 = _S4397 / bounds_stride_14;
    float2  mm1_285 = *(bounds_14 + int(_S4755));
    longlong _S4756 = _S4398 / bounds_stride_14;
    float2  * _S4757 = bounds_14 + int(_S4756);
    float _S4758 = mm0_285.x;
    float _S4759 = mm1_285.x;
    float _S4760 = (*_S4757).x;
    float3  _S4761 = make_float3 (pSH4_x_11) * make_float3 (_S4758 + (mm0_285.y - _S4758) * (float(*_S4404) * 0.00392156885936856f), _S4759 + (mm1_285.y - _S4759) * (float(*_S4406) * 0.00392156885936856f), _S4760 + ((*_S4757).y - _S4760) * (float(*_S4408) * 0.00392156885936856f));
    longlong _S4762 = _S4452 / bounds_stride_14;
    float2  mm0_286 = *(bounds_14 + int(_S4762));
    longlong _S4763 = _S4453 / bounds_stride_14;
    float2  mm1_286 = *(bounds_14 + int(_S4763));
    longlong _S4764 = _S4454 / bounds_stride_14;
    float2  * _S4765 = bounds_14 + int(_S4764);
    float _S4766 = mm0_286.x;
    float _S4767 = mm1_286.x;
    float _S4768 = (*_S4765).x;
    float3  _S4769 = _S4761 + make_float3 (pSH8_x_17) * make_float3 (_S4766 + (mm0_286.y - _S4766) * (float(*_S4460) * 0.00392156885936856f), _S4767 + (mm1_286.y - _S4767) * (float(*_S4462) * 0.00392156885936856f), _S4768 + ((*_S4765).y - _S4768) * (float(*_S4464) * 0.00392156885936856f));
    longlong _S4770 = _S4438 / bounds_stride_14;
    float2  mm0_287 = *(bounds_14 + int(_S4770));
    longlong _S4771 = _S4439 / bounds_stride_14;
    float2  mm1_287 = *(bounds_14 + int(_S4771));
    longlong _S4772 = _S4440 / bounds_stride_14;
    float2  * _S4773 = bounds_14 + int(_S4772);
    float _S4774 = mm0_287.x;
    float _S4775 = mm1_287.x;
    float _S4776 = (*_S4773).x;
    float v_x_33 = _S4712 + dot_0(_S4688, _S4769 + make_float3 (fTmp0B_30) * make_float3 (_S4774 + (mm0_287.y - _S4774) * (float(*_S4446) * 0.00392156885936856f), _S4775 + (mm1_287.y - _S4775) * (float(*_S4448) * 0.00392156885936856f), _S4776 + ((*_S4773).y - _S4776) * (float(*_S4450) * 0.00392156885936856f)));
    longlong _S4777 = _S4396 / bounds_stride_14;
    float2  mm0_288 = *(bounds_14 + int(_S4777));
    longlong _S4778 = _S4397 / bounds_stride_14;
    float2  mm1_288 = *(bounds_14 + int(_S4778));
    longlong _S4779 = _S4398 / bounds_stride_14;
    float2  * _S4780 = bounds_14 + int(_S4779);
    float _S4781 = mm0_288.x;
    float _S4782 = mm1_288.x;
    float _S4783 = (*_S4780).x;
    float3  _S4784 = make_float3 (pSH8_x_17) * make_float3 (_S4781 + (mm0_288.y - _S4781) * (float(*_S4404) * 0.00392156885936856f), _S4782 + (mm1_288.y - _S4782) * (float(*_S4406) * 0.00392156885936856f), _S4783 + ((*_S4780).y - _S4783) * (float(*_S4408) * 0.00392156885936856f));
    longlong _S4785 = _S4452 / bounds_stride_14;
    float2  mm0_289 = *(bounds_14 + int(_S4785));
    longlong _S4786 = _S4453 / bounds_stride_14;
    float2  mm1_289 = *(bounds_14 + int(_S4786));
    longlong _S4787 = _S4454 / bounds_stride_14;
    float2  * _S4788 = bounds_14 + int(_S4787);
    float _S4789 = mm0_289.x;
    float _S4790 = mm1_289.x;
    float _S4791 = (*_S4788).x;
    float3  _S4792 = _S4784 + make_float3 (pSH8_y_11) * make_float3 (_S4789 + (mm0_289.y - _S4789) * (float(*_S4460) * 0.00392156885936856f), _S4790 + (mm1_289.y - _S4790) * (float(*_S4462) * 0.00392156885936856f), _S4791 + ((*_S4788).y - _S4791) * (float(*_S4464) * 0.00392156885936856f));
    longlong _S4793 = _S4410 / bounds_stride_14;
    float2  mm0_290 = *(bounds_14 + int(_S4793));
    longlong _S4794 = _S4411 / bounds_stride_14;
    float2  mm1_290 = *(bounds_14 + int(_S4794));
    longlong _S4795 = _S4412 / bounds_stride_14;
    float2  * _S4796 = bounds_14 + int(_S4795);
    float _S4797 = mm0_290.x;
    float _S4798 = mm1_290.x;
    float _S4799 = (*_S4796).x;
    float v_y_33 = _S4720 + dot_0(_S4688, _S4792 + make_float3 (fTmp0B_30) * make_float3 (_S4797 + (mm0_290.y - _S4797) * (float(*_S4418) * 0.00392156885936856f), _S4798 + (mm1_290.y - _S4798) * (float(*_S4420) * 0.00392156885936856f), _S4799 + ((*_S4796).y - _S4799) * (float(*_S4422) * 0.00392156885936856f)));
    longlong _S4800 = _S4424 / bounds_stride_14;
    float2  mm0_291 = *(bounds_14 + int(_S4800));
    longlong _S4801 = _S4425 / bounds_stride_14;
    float2  mm1_291 = *(bounds_14 + int(_S4801));
    longlong _S4802 = _S4426 / bounds_stride_14;
    float2  * _S4803 = bounds_14 + int(_S4802);
    float _S4804 = mm0_291.x;
    float _S4805 = mm1_291.x;
    float _S4806 = (*_S4803).x;
    float3  _S4807 = make_float3 (pSH6_z_13) * make_float3 (_S4804 + (mm0_291.y - _S4804) * (float(*_S4432) * 0.00392156885936856f), _S4805 + (mm1_291.y - _S4805) * (float(*_S4434) * 0.00392156885936856f), _S4806 + ((*_S4803).y - _S4806) * (float(*_S4436) * 0.00392156885936856f));
    longlong _S4808 = _S4438 / bounds_stride_14;
    float2  mm0_292 = *(bounds_14 + int(_S4808));
    longlong _S4809 = _S4439 / bounds_stride_14;
    float2  mm1_292 = *(bounds_14 + int(_S4809));
    longlong _S4810 = _S4440 / bounds_stride_14;
    float2  * _S4811 = bounds_14 + int(_S4810);
    float _S4812 = mm0_292.x;
    float _S4813 = mm1_292.x;
    float _S4814 = (*_S4811).x;
    float3  _S4815 = _S4807 + make_float3 (pSH7_z_11) * make_float3 (_S4812 + (mm0_292.y - _S4812) * (float(*_S4446) * 0.00392156885936856f), _S4813 + (mm1_292.y - _S4813) * (float(*_S4448) * 0.00392156885936856f), _S4814 + ((*_S4811).y - _S4814) * (float(*_S4450) * 0.00392156885936856f));
    longlong _S4816 = _S4410 / bounds_stride_14;
    float2  mm0_293 = *(bounds_14 + int(_S4816));
    longlong _S4817 = _S4411 / bounds_stride_14;
    float2  mm1_293 = *(bounds_14 + int(_S4817));
    longlong _S4818 = _S4412 / bounds_stride_14;
    float2  * _S4819 = bounds_14 + int(_S4818);
    float _S4820 = mm0_293.x;
    float _S4821 = mm1_293.x;
    float _S4822 = (*_S4819).x;
    float v_z_28 = _S4728 + dot_0(_S4688, _S4815 + make_float3 (pSH5_z_11) * make_float3 (_S4820 + (mm0_293.y - _S4820) * (float(*_S4418) * 0.00392156885936856f), _S4821 + (mm1_293.y - _S4821) * (float(*_S4420) * 0.00392156885936856f), _S4822 + ((*_S4819).y - _S4822) * (float(*_S4422) * 0.00392156885936856f)));
    float3  temp_234 = make_float3 (pSH9_15) * _S4688;
    float _S4823 = dot_0(temp_234, temp_234);
    if((F32_isfinite((_S4823))))
    {
        _S4690 = _S4823 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4824 = v_coeffs_29 + int(8);
        float _S4825 = atomicAdd(&(_S4824->x), temp_234.x);
        float _S4826 = atomicAdd(&(_S4824->y), temp_234.y);
        float _S4827 = atomicAdd(&(_S4824->z), temp_234.z);
    }
    float3  temp_235 = make_float3 (pSH10_15) * _S4688;
    float _S4828 = dot_0(temp_235, temp_235);
    if((F32_isfinite((_S4828))))
    {
        _S4690 = _S4828 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4829 = v_coeffs_29 + int(9);
        float _S4830 = atomicAdd(&(_S4829->x), temp_235.x);
        float _S4831 = atomicAdd(&(_S4829->y), temp_235.y);
        float _S4832 = atomicAdd(&(_S4829->z), temp_235.z);
    }
    float3  temp_236 = make_float3 (pSH11_15) * _S4688;
    float _S4833 = dot_0(temp_236, temp_236);
    if((F32_isfinite((_S4833))))
    {
        _S4690 = _S4833 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4834 = v_coeffs_29 + int(10);
        float _S4835 = atomicAdd(&(_S4834->x), temp_236.x);
        float _S4836 = atomicAdd(&(_S4834->y), temp_236.y);
        float _S4837 = atomicAdd(&(_S4834->z), temp_236.z);
    }
    float3  temp_237 = make_float3 (pSH12_18) * _S4688;
    float _S4838 = dot_0(temp_237, temp_237);
    if((F32_isfinite((_S4838))))
    {
        _S4690 = _S4838 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4839 = v_coeffs_29 + int(11);
        float _S4840 = atomicAdd(&(_S4839->x), temp_237.x);
        float _S4841 = atomicAdd(&(_S4839->y), temp_237.y);
        float _S4842 = atomicAdd(&(_S4839->z), temp_237.z);
    }
    float3  temp_238 = make_float3 (pSH13_15) * _S4688;
    float _S4843 = dot_0(temp_238, temp_238);
    if((F32_isfinite((_S4843))))
    {
        _S4690 = _S4843 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4844 = v_coeffs_29 + int(12);
        float _S4845 = atomicAdd(&(_S4844->x), temp_238.x);
        float _S4846 = atomicAdd(&(_S4844->y), temp_238.y);
        float _S4847 = atomicAdd(&(_S4844->z), temp_238.z);
    }
    float3  temp_239 = make_float3 (pSH14_15) * _S4688;
    float _S4848 = dot_0(temp_239, temp_239);
    if((F32_isfinite((_S4848))))
    {
        _S4690 = _S4848 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4849 = v_coeffs_29 + int(13);
        float _S4850 = atomicAdd(&(_S4849->x), temp_239.x);
        float _S4851 = atomicAdd(&(_S4849->y), temp_239.y);
        float _S4852 = atomicAdd(&(_S4849->z), temp_239.z);
    }
    float3  temp_240 = make_float3 (pSH15_15) * _S4688;
    float _S4853 = dot_0(temp_240, temp_240);
    if((F32_isfinite((_S4853))))
    {
        _S4690 = _S4853 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4854 = v_coeffs_29 + int(14);
        float _S4855 = atomicAdd(&(_S4854->x), temp_240.x);
        float _S4856 = atomicAdd(&(_S4854->y), temp_240.y);
        float _S4857 = atomicAdd(&(_S4854->z), temp_240.z);
    }
    float fTmp0C_z_11 = -4.57045793533325195f * z_38;
    float _S4858 = x_41 * _S4395;
    float fC2_x_5 = fC1_20 + _S4858 - y_38 * fS1_x_11;
    float _S4859 = y_38 * _S4395;
    float fC2_y_5 = x_41 * fC1_y_11 - fS1_20 - _S4859;
    float fS2_x_5 = fS1_20 + x_41 * fS1_x_11 + _S4859;
    float fS2_y_5 = _S4858 + fC1_20 + y_38 * fC1_y_11;
    float pSH12_z_9 = 5.59764480590820312f * z2_20 - 1.11952900886535645f;
    float pSH13_z_7 = fTmp0C_z_11 * x_41;
    float pSH11_z_7 = fTmp0C_z_11 * y_38;
    float pSH14_x_11 = fTmp1B_20 * _S4395;
    float pSH14_y_7 = fTmp1B_20 * fC1_y_11;
    float pSH14_z_7 = 1.44530570507049561f * fC1_20;
    float pSH10_x_7 = fTmp1B_20 * fS1_x_11;
    float pSH10_z_7 = 1.44530570507049561f * fS1_20;
    float pSH15_x_7 = -0.59004360437393188f * fC2_x_5;
    float pSH15_y_7 = -0.59004360437393188f * fC2_y_5;
    float pSH9_x_7 = -0.59004360437393188f * fS2_x_5;
    float pSH9_y_7 = -0.59004360437393188f * fS2_y_5;
    longlong _S4860 = _S4465 / bounds_stride_14;
    float2  mm0_294 = *(bounds_14 + int(_S4860));
    longlong _S4861 = _S4466 / bounds_stride_14;
    float2  mm1_294 = *(bounds_14 + int(_S4861));
    longlong _S4862 = _S4467 / bounds_stride_14;
    float2  * _S4863 = bounds_14 + int(_S4862);
    float _S4864 = mm0_294.x;
    float _S4865 = mm1_294.x;
    float _S4866 = (*_S4863).x;
    float3  _S4867 = make_float3 (pSH9_x_7) * make_float3 (_S4864 + (mm0_294.y - _S4864) * (float(*_S4473) * 0.00392156885936856f), _S4865 + (mm1_294.y - _S4865) * (float(*_S4475) * 0.00392156885936856f), _S4866 + ((*_S4863).y - _S4866) * (float(*_S4477) * 0.00392156885936856f));
    longlong _S4868 = _S4549 / bounds_stride_14;
    float2  mm0_295 = *(bounds_14 + int(_S4868));
    longlong _S4869 = _S4550 / bounds_stride_14;
    float2  mm1_295 = *(bounds_14 + int(_S4869));
    longlong _S4870 = _S4551 / bounds_stride_14;
    float2  * _S4871 = bounds_14 + int(_S4870);
    float _S4872 = mm0_295.x;
    float _S4873 = mm1_295.x;
    float _S4874 = (*_S4871).x;
    float3  _S4875 = _S4867 + make_float3 (pSH15_x_7) * make_float3 (_S4872 + (mm0_295.y - _S4872) * (float(*_S4557) * 0.00392156885936856f), _S4873 + (mm1_295.y - _S4873) * (float(*_S4559) * 0.00392156885936856f), _S4874 + ((*_S4871).y - _S4874) * (float(*_S4561) * 0.00392156885936856f));
    longlong _S4876 = _S4479 / bounds_stride_14;
    float2  mm0_296 = *(bounds_14 + int(_S4876));
    longlong _S4877 = _S4480 / bounds_stride_14;
    float2  mm1_296 = *(bounds_14 + int(_S4877));
    longlong _S4878 = _S4481 / bounds_stride_14;
    float2  * _S4879 = bounds_14 + int(_S4878);
    float _S4880 = mm0_296.x;
    float _S4881 = mm1_296.x;
    float _S4882 = (*_S4879).x;
    float3  _S4883 = _S4875 + make_float3 (pSH10_x_7) * make_float3 (_S4880 + (mm0_296.y - _S4880) * (float(*_S4487) * 0.00392156885936856f), _S4881 + (mm1_296.y - _S4881) * (float(*_S4489) * 0.00392156885936856f), _S4882 + ((*_S4879).y - _S4882) * (float(*_S4491) * 0.00392156885936856f));
    longlong _S4884 = _S4535 / bounds_stride_14;
    float2  mm0_297 = *(bounds_14 + int(_S4884));
    longlong _S4885 = _S4536 / bounds_stride_14;
    float2  mm1_297 = *(bounds_14 + int(_S4885));
    longlong _S4886 = _S4537 / bounds_stride_14;
    float2  * _S4887 = bounds_14 + int(_S4886);
    float _S4888 = mm0_297.x;
    float _S4889 = mm1_297.x;
    float _S4890 = (*_S4887).x;
    float3  _S4891 = _S4883 + make_float3 (pSH14_x_11) * make_float3 (_S4888 + (mm0_297.y - _S4888) * (float(*_S4543) * 0.00392156885936856f), _S4889 + (mm1_297.y - _S4889) * (float(*_S4545) * 0.00392156885936856f), _S4890 + ((*_S4887).y - _S4890) * (float(*_S4547) * 0.00392156885936856f));
    longlong _S4892 = _S4521 / bounds_stride_14;
    float2  mm0_298 = *(bounds_14 + int(_S4892));
    longlong _S4893 = _S4522 / bounds_stride_14;
    float2  mm1_298 = *(bounds_14 + int(_S4893));
    longlong _S4894 = _S4523 / bounds_stride_14;
    float2  * _S4895 = bounds_14 + int(_S4894);
    float _S4896 = mm0_298.x;
    float _S4897 = mm1_298.x;
    float _S4898 = (*_S4895).x;
    float v_x_34 = v_x_33 + dot_0(_S4688, _S4891 + make_float3 (fTmp0C_20) * make_float3 (_S4896 + (mm0_298.y - _S4896) * (float(*_S4529) * 0.00392156885936856f), _S4897 + (mm1_298.y - _S4897) * (float(*_S4531) * 0.00392156885936856f), _S4898 + ((*_S4895).y - _S4898) * (float(*_S4533) * 0.00392156885936856f)));
    longlong _S4899 = _S4465 / bounds_stride_14;
    float2  mm0_299 = *(bounds_14 + int(_S4899));
    longlong _S4900 = _S4466 / bounds_stride_14;
    float2  mm1_299 = *(bounds_14 + int(_S4900));
    longlong _S4901 = _S4467 / bounds_stride_14;
    float2  * _S4902 = bounds_14 + int(_S4901);
    float _S4903 = mm0_299.x;
    float _S4904 = mm1_299.x;
    float _S4905 = (*_S4902).x;
    float3  _S4906 = make_float3 (pSH9_y_7) * make_float3 (_S4903 + (mm0_299.y - _S4903) * (float(*_S4473) * 0.00392156885936856f), _S4904 + (mm1_299.y - _S4904) * (float(*_S4475) * 0.00392156885936856f), _S4905 + ((*_S4902).y - _S4905) * (float(*_S4477) * 0.00392156885936856f));
    longlong _S4907 = _S4549 / bounds_stride_14;
    float2  mm0_300 = *(bounds_14 + int(_S4907));
    longlong _S4908 = _S4550 / bounds_stride_14;
    float2  mm1_300 = *(bounds_14 + int(_S4908));
    longlong _S4909 = _S4551 / bounds_stride_14;
    float2  * _S4910 = bounds_14 + int(_S4909);
    float _S4911 = mm0_300.x;
    float _S4912 = mm1_300.x;
    float _S4913 = (*_S4910).x;
    float3  _S4914 = _S4906 + make_float3 (pSH15_y_7) * make_float3 (_S4911 + (mm0_300.y - _S4911) * (float(*_S4557) * 0.00392156885936856f), _S4912 + (mm1_300.y - _S4912) * (float(*_S4559) * 0.00392156885936856f), _S4913 + ((*_S4910).y - _S4913) * (float(*_S4561) * 0.00392156885936856f));
    longlong _S4915 = _S4479 / bounds_stride_14;
    float2  mm0_301 = *(bounds_14 + int(_S4915));
    longlong _S4916 = _S4480 / bounds_stride_14;
    float2  mm1_301 = *(bounds_14 + int(_S4916));
    longlong _S4917 = _S4481 / bounds_stride_14;
    float2  * _S4918 = bounds_14 + int(_S4917);
    float _S4919 = mm0_301.x;
    float _S4920 = mm1_301.x;
    float _S4921 = (*_S4918).x;
    float3  _S4922 = _S4914 + make_float3 (pSH14_x_11) * make_float3 (_S4919 + (mm0_301.y - _S4919) * (float(*_S4487) * 0.00392156885936856f), _S4920 + (mm1_301.y - _S4920) * (float(*_S4489) * 0.00392156885936856f), _S4921 + ((*_S4918).y - _S4921) * (float(*_S4491) * 0.00392156885936856f));
    longlong _S4923 = _S4535 / bounds_stride_14;
    float2  mm0_302 = *(bounds_14 + int(_S4923));
    longlong _S4924 = _S4536 / bounds_stride_14;
    float2  mm1_302 = *(bounds_14 + int(_S4924));
    longlong _S4925 = _S4537 / bounds_stride_14;
    float2  * _S4926 = bounds_14 + int(_S4925);
    float _S4927 = mm0_302.x;
    float _S4928 = mm1_302.x;
    float _S4929 = (*_S4926).x;
    float3  _S4930 = _S4922 + make_float3 (pSH14_y_7) * make_float3 (_S4927 + (mm0_302.y - _S4927) * (float(*_S4543) * 0.00392156885936856f), _S4928 + (mm1_302.y - _S4928) * (float(*_S4545) * 0.00392156885936856f), _S4929 + ((*_S4926).y - _S4929) * (float(*_S4547) * 0.00392156885936856f));
    longlong _S4931 = _S4493 / bounds_stride_14;
    float2  mm0_303 = *(bounds_14 + int(_S4931));
    longlong _S4932 = _S4494 / bounds_stride_14;
    float2  mm1_303 = *(bounds_14 + int(_S4932));
    longlong _S4933 = _S4495 / bounds_stride_14;
    float2  * _S4934 = bounds_14 + int(_S4933);
    float _S4935 = mm0_303.x;
    float _S4936 = mm1_303.x;
    float _S4937 = (*_S4934).x;
    float v_y_34 = v_y_33 + dot_0(_S4688, _S4930 + make_float3 (fTmp0C_20) * make_float3 (_S4935 + (mm0_303.y - _S4935) * (float(*_S4501) * 0.00392156885936856f), _S4936 + (mm1_303.y - _S4936) * (float(*_S4503) * 0.00392156885936856f), _S4937 + ((*_S4934).y - _S4937) * (float(*_S4505) * 0.00392156885936856f)));
    longlong _S4938 = _S4507 / bounds_stride_14;
    float2  mm0_304 = *(bounds_14 + int(_S4938));
    longlong _S4939 = _S4508 / bounds_stride_14;
    float2  mm1_304 = *(bounds_14 + int(_S4939));
    longlong _S4940 = _S4509 / bounds_stride_14;
    float2  * _S4941 = bounds_14 + int(_S4940);
    float _S4942 = mm0_304.x;
    float _S4943 = mm1_304.x;
    float _S4944 = (*_S4941).x;
    float3  _S4945 = make_float3 (pSH12_z_9) * make_float3 (_S4942 + (mm0_304.y - _S4942) * (float(*_S4515) * 0.00392156885936856f), _S4943 + (mm1_304.y - _S4943) * (float(*_S4517) * 0.00392156885936856f), _S4944 + ((*_S4941).y - _S4944) * (float(*_S4519) * 0.00392156885936856f));
    longlong _S4946 = _S4521 / bounds_stride_14;
    float2  mm0_305 = *(bounds_14 + int(_S4946));
    longlong _S4947 = _S4522 / bounds_stride_14;
    float2  mm1_305 = *(bounds_14 + int(_S4947));
    longlong _S4948 = _S4523 / bounds_stride_14;
    float2  * _S4949 = bounds_14 + int(_S4948);
    float _S4950 = mm0_305.x;
    float _S4951 = mm1_305.x;
    float _S4952 = (*_S4949).x;
    float3  _S4953 = _S4945 + make_float3 (pSH13_z_7) * make_float3 (_S4950 + (mm0_305.y - _S4950) * (float(*_S4529) * 0.00392156885936856f), _S4951 + (mm1_305.y - _S4951) * (float(*_S4531) * 0.00392156885936856f), _S4952 + ((*_S4949).y - _S4952) * (float(*_S4533) * 0.00392156885936856f));
    longlong _S4954 = _S4493 / bounds_stride_14;
    float2  mm0_306 = *(bounds_14 + int(_S4954));
    longlong _S4955 = _S4494 / bounds_stride_14;
    float2  mm1_306 = *(bounds_14 + int(_S4955));
    longlong _S4956 = _S4495 / bounds_stride_14;
    float2  * _S4957 = bounds_14 + int(_S4956);
    float _S4958 = mm0_306.x;
    float _S4959 = mm1_306.x;
    float _S4960 = (*_S4957).x;
    float3  _S4961 = _S4953 + make_float3 (pSH11_z_7) * make_float3 (_S4958 + (mm0_306.y - _S4958) * (float(*_S4501) * 0.00392156885936856f), _S4959 + (mm1_306.y - _S4959) * (float(*_S4503) * 0.00392156885936856f), _S4960 + ((*_S4957).y - _S4960) * (float(*_S4505) * 0.00392156885936856f));
    longlong _S4962 = _S4535 / bounds_stride_14;
    float2  mm0_307 = *(bounds_14 + int(_S4962));
    longlong _S4963 = _S4536 / bounds_stride_14;
    float2  mm1_307 = *(bounds_14 + int(_S4963));
    longlong _S4964 = _S4537 / bounds_stride_14;
    float2  * _S4965 = bounds_14 + int(_S4964);
    float _S4966 = mm0_307.x;
    float _S4967 = mm1_307.x;
    float _S4968 = (*_S4965).x;
    float3  _S4969 = _S4961 + make_float3 (pSH14_z_7) * make_float3 (_S4966 + (mm0_307.y - _S4966) * (float(*_S4543) * 0.00392156885936856f), _S4967 + (mm1_307.y - _S4967) * (float(*_S4545) * 0.00392156885936856f), _S4968 + ((*_S4965).y - _S4968) * (float(*_S4547) * 0.00392156885936856f));
    longlong _S4970 = _S4479 / bounds_stride_14;
    float2  mm0_308 = *(bounds_14 + int(_S4970));
    longlong _S4971 = _S4480 / bounds_stride_14;
    float2  mm1_308 = *(bounds_14 + int(_S4971));
    longlong _S4972 = _S4481 / bounds_stride_14;
    float2  * _S4973 = bounds_14 + int(_S4972);
    float _S4974 = mm0_308.x;
    float _S4975 = mm1_308.x;
    float _S4976 = (*_S4973).x;
    float v_z_29 = v_z_28 + dot_0(_S4688, _S4969 + make_float3 (pSH10_z_7) * make_float3 (_S4974 + (mm0_308.y - _S4974) * (float(*_S4487) * 0.00392156885936856f), _S4975 + (mm1_308.y - _S4975) * (float(*_S4489) * 0.00392156885936856f), _S4976 + ((*_S4973).y - _S4976) * (float(*_S4491) * 0.00392156885936856f)));
    float pSH20_11 = _S4562 + -1.00623059272766113f * pSH6_26;
    float3  temp_241 = make_float3 (pSH16_7) * _S4688;
    float _S4977 = dot_0(temp_241, temp_241);
    if((F32_isfinite((_S4977))))
    {
        _S4690 = _S4977 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4978 = v_coeffs_29 + int(15);
        float _S4979 = atomicAdd(&(_S4978->x), temp_241.x);
        float _S4980 = atomicAdd(&(_S4978->y), temp_241.y);
        float _S4981 = atomicAdd(&(_S4978->z), temp_241.z);
    }
    float3  temp_242 = make_float3 (pSH17_7) * _S4688;
    float _S4982 = dot_0(temp_242, temp_242);
    if((F32_isfinite((_S4982))))
    {
        _S4690 = _S4982 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4983 = v_coeffs_29 + int(16);
        float _S4984 = atomicAdd(&(_S4983->x), temp_242.x);
        float _S4985 = atomicAdd(&(_S4983->y), temp_242.y);
        float _S4986 = atomicAdd(&(_S4983->z), temp_242.z);
    }
    float3  temp_243 = make_float3 (pSH18_7) * _S4688;
    float _S4987 = dot_0(temp_243, temp_243);
    if((F32_isfinite((_S4987))))
    {
        _S4690 = _S4987 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4988 = v_coeffs_29 + int(17);
        float _S4989 = atomicAdd(&(_S4988->x), temp_243.x);
        float _S4990 = atomicAdd(&(_S4988->y), temp_243.y);
        float _S4991 = atomicAdd(&(_S4988->z), temp_243.z);
    }
    float3  temp_244 = make_float3 (pSH19_7) * _S4688;
    float _S4992 = dot_0(temp_244, temp_244);
    if((F32_isfinite((_S4992))))
    {
        _S4690 = _S4992 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4993 = v_coeffs_29 + int(18);
        float _S4994 = atomicAdd(&(_S4993->x), temp_244.x);
        float _S4995 = atomicAdd(&(_S4993->y), temp_244.y);
        float _S4996 = atomicAdd(&(_S4993->z), temp_244.z);
    }
    float3  temp_245 = make_float3 (pSH20_11) * _S4688;
    float _S4997 = dot_0(temp_245, temp_245);
    if((F32_isfinite((_S4997))))
    {
        _S4690 = _S4997 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S4998 = v_coeffs_29 + int(19);
        float _S4999 = atomicAdd(&(_S4998->x), temp_245.x);
        float _S5000 = atomicAdd(&(_S4998->y), temp_245.y);
        float _S5001 = atomicAdd(&(_S4998->z), temp_245.z);
    }
    float3  temp_246 = make_float3 (pSH21_7) * _S4688;
    float _S5002 = dot_0(temp_246, temp_246);
    if((F32_isfinite((_S5002))))
    {
        _S4690 = _S5002 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S5003 = v_coeffs_29 + int(20);
        float _S5004 = atomicAdd(&(_S5003->x), temp_246.x);
        float _S5005 = atomicAdd(&(_S5003->y), temp_246.y);
        float _S5006 = atomicAdd(&(_S5003->z), temp_246.z);
    }
    float3  temp_247 = make_float3 (pSH22_7) * _S4688;
    float _S5007 = dot_0(temp_247, temp_247);
    if((F32_isfinite((_S5007))))
    {
        _S4690 = _S5007 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S5008 = v_coeffs_29 + int(21);
        float _S5009 = atomicAdd(&(_S5008->x), temp_247.x);
        float _S5010 = atomicAdd(&(_S5008->y), temp_247.y);
        float _S5011 = atomicAdd(&(_S5008->z), temp_247.z);
    }
    float3  temp_248 = make_float3 (pSH23_7) * _S4688;
    float _S5012 = dot_0(temp_248, temp_248);
    if((F32_isfinite((_S5012))))
    {
        _S4690 = _S5012 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S5013 = v_coeffs_29 + int(22);
        float _S5014 = atomicAdd(&(_S5013->x), temp_248.x);
        float _S5015 = atomicAdd(&(_S5013->y), temp_248.y);
        float _S5016 = atomicAdd(&(_S5013->z), temp_248.z);
    }
    float3  temp_249 = make_float3 (pSH24_7) * _S4688;
    float _S5017 = dot_0(temp_249, temp_249);
    if((F32_isfinite((_S5017))))
    {
        _S4690 = _S5017 != 0.0f;
    }
    else
    {
        _S4690 = false;
    }
    if(_S4690)
    {
        float3  * _S5018 = v_coeffs_29 + int(23);
        float _S5019 = atomicAdd(&(_S5018->x), temp_249.x);
        float _S5020 = atomicAdd(&(_S5018->y), temp_249.y);
        float _S5021 = atomicAdd(&(_S5018->z), temp_249.z);
    }
    float fTmp0D_z_5 = -14.04997730255126953f * z2_20 + 2.00713968276977539f;
    float fTmp1C_z_5 = 6.62322282791137695f * z_38;
    float pSH20_z_3 = 1.9843134880065918f * (pSH12_18 + z_38 * pSH12_z_9) + -1.00623059272766113f * pSH6_z_13;
    float pSH21_z_3 = fTmp0D_z_5 * x_41;
    float pSH19_z_3 = fTmp0D_z_5 * y_38;
    float pSH22_x_5 = fTmp1C_10 * _S4395;
    float pSH22_y_3 = fTmp1C_10 * fC1_y_11;
    float pSH22_z_3 = fTmp1C_z_5 * fC1_20;
    float pSH18_x_3 = fTmp1C_10 * fS1_x_11;
    float pSH18_z_3 = fTmp1C_z_5 * fS1_20;
    float pSH23_x_3 = fTmp2B_10 * fC2_x_5;
    float pSH23_y_3 = fTmp2B_10 * fC2_y_5;
    float pSH23_z_3 = -1.77013075351715088f * fC2_10;
    float pSH17_x_3 = fTmp2B_10 * fS2_x_5;
    float pSH17_y_3 = fTmp2B_10 * fS2_y_5;
    float pSH17_z_3 = -1.77013075351715088f * fS2_10;
    float pSH24_x_3 = 0.62583571672439575f * (fC2_10 + x_41 * fC2_x_5 - y_38 * fS2_x_5);
    float pSH24_y_3 = 0.62583571672439575f * (x_41 * fC2_y_5 - fS2_10 - y_38 * fS2_y_5);
    float pSH16_x_3 = 0.62583571672439575f * (fS2_10 + y_38 * fC2_x_5 + x_41 * fS2_x_5);
    float pSH16_y_3 = 0.62583571672439575f * (x_41 * fS2_y_5 + fC2_10 + y_38 * fC2_y_5);
    longlong _S5022 = _S4563 / bounds_stride_14;
    float2  mm0_309 = *(bounds_14 + int(_S5022));
    longlong _S5023 = _S4564 / bounds_stride_14;
    float2  mm1_309 = *(bounds_14 + int(_S5023));
    longlong _S5024 = _S4565 / bounds_stride_14;
    float2  * _S5025 = bounds_14 + int(_S5024);
    float _S5026 = mm0_309.x;
    float _S5027 = mm1_309.x;
    float _S5028 = (*_S5025).x;
    float3  _S5029 = make_float3 (pSH16_x_3) * make_float3 (_S5026 + (mm0_309.y - _S5026) * (float(*_S4571) * 0.00392156885936856f), _S5027 + (mm1_309.y - _S5027) * (float(*_S4573) * 0.00392156885936856f), _S5028 + ((*_S5025).y - _S5028) * (float(*_S4575) * 0.00392156885936856f));
    longlong _S5030 = _S4675 / bounds_stride_14;
    float2  mm0_310 = *(bounds_14 + int(_S5030));
    longlong _S5031 = _S4676 / bounds_stride_14;
    float2  mm1_310 = *(bounds_14 + int(_S5031));
    longlong _S5032 = _S4677 / bounds_stride_14;
    float2  * _S5033 = bounds_14 + int(_S5032);
    float _S5034 = mm0_310.x;
    float _S5035 = mm1_310.x;
    float _S5036 = (*_S5033).x;
    float3  _S5037 = _S5029 + make_float3 (pSH24_x_3) * make_float3 (_S5034 + (mm0_310.y - _S5034) * (float(*_S4683) * 0.00392156885936856f), _S5035 + (mm1_310.y - _S5035) * (float(*_S4685) * 0.00392156885936856f), _S5036 + ((*_S5033).y - _S5036) * (float(*_S4687) * 0.00392156885936856f));
    longlong _S5038 = _S4577 / bounds_stride_14;
    float2  mm0_311 = *(bounds_14 + int(_S5038));
    longlong _S5039 = _S4578 / bounds_stride_14;
    float2  mm1_311 = *(bounds_14 + int(_S5039));
    longlong _S5040 = _S4579 / bounds_stride_14;
    float2  * _S5041 = bounds_14 + int(_S5040);
    float _S5042 = mm0_311.x;
    float _S5043 = mm1_311.x;
    float _S5044 = (*_S5041).x;
    float3  _S5045 = _S5037 + make_float3 (pSH17_x_3) * make_float3 (_S5042 + (mm0_311.y - _S5042) * (float(*_S4585) * 0.00392156885936856f), _S5043 + (mm1_311.y - _S5043) * (float(*_S4587) * 0.00392156885936856f), _S5044 + ((*_S5041).y - _S5044) * (float(*_S4589) * 0.00392156885936856f));
    longlong _S5046 = _S4661 / bounds_stride_14;
    float2  mm0_312 = *(bounds_14 + int(_S5046));
    longlong _S5047 = _S4662 / bounds_stride_14;
    float2  mm1_312 = *(bounds_14 + int(_S5047));
    longlong _S5048 = _S4663 / bounds_stride_14;
    float2  * _S5049 = bounds_14 + int(_S5048);
    float _S5050 = mm0_312.x;
    float _S5051 = mm1_312.x;
    float _S5052 = (*_S5049).x;
    float3  _S5053 = _S5045 + make_float3 (pSH23_x_3) * make_float3 (_S5050 + (mm0_312.y - _S5050) * (float(*_S4669) * 0.00392156885936856f), _S5051 + (mm1_312.y - _S5051) * (float(*_S4671) * 0.00392156885936856f), _S5052 + ((*_S5049).y - _S5052) * (float(*_S4673) * 0.00392156885936856f));
    longlong _S5054 = _S4591 / bounds_stride_14;
    float2  mm0_313 = *(bounds_14 + int(_S5054));
    longlong _S5055 = _S4592 / bounds_stride_14;
    float2  mm1_313 = *(bounds_14 + int(_S5055));
    longlong _S5056 = _S4593 / bounds_stride_14;
    float2  * _S5057 = bounds_14 + int(_S5056);
    float _S5058 = mm0_313.x;
    float _S5059 = mm1_313.x;
    float _S5060 = (*_S5057).x;
    float3  _S5061 = _S5053 + make_float3 (pSH18_x_3) * make_float3 (_S5058 + (mm0_313.y - _S5058) * (float(*_S4599) * 0.00392156885936856f), _S5059 + (mm1_313.y - _S5059) * (float(*_S4601) * 0.00392156885936856f), _S5060 + ((*_S5057).y - _S5060) * (float(*_S4603) * 0.00392156885936856f));
    longlong _S5062 = _S4647 / bounds_stride_14;
    float2  mm0_314 = *(bounds_14 + int(_S5062));
    longlong _S5063 = _S4648 / bounds_stride_14;
    float2  mm1_314 = *(bounds_14 + int(_S5063));
    longlong _S5064 = _S4649 / bounds_stride_14;
    float2  * _S5065 = bounds_14 + int(_S5064);
    float _S5066 = mm0_314.x;
    float _S5067 = mm1_314.x;
    float _S5068 = (*_S5065).x;
    float3  _S5069 = _S5061 + make_float3 (pSH22_x_5) * make_float3 (_S5066 + (mm0_314.y - _S5066) * (float(*_S4655) * 0.00392156885936856f), _S5067 + (mm1_314.y - _S5067) * (float(*_S4657) * 0.00392156885936856f), _S5068 + ((*_S5065).y - _S5068) * (float(*_S4659) * 0.00392156885936856f));
    longlong _S5070 = _S4633 / bounds_stride_14;
    float2  mm0_315 = *(bounds_14 + int(_S5070));
    longlong _S5071 = _S4634 / bounds_stride_14;
    float2  mm1_315 = *(bounds_14 + int(_S5071));
    longlong _S5072 = _S4635 / bounds_stride_14;
    float2  * _S5073 = bounds_14 + int(_S5072);
    float _S5074 = mm0_315.x;
    float _S5075 = mm1_315.x;
    float _S5076 = (*_S5073).x;
    float v_x_35 = v_x_34 + dot_0(_S4688, _S5069 + make_float3 (fTmp0D_10) * make_float3 (_S5074 + (mm0_315.y - _S5074) * (float(*_S4641) * 0.00392156885936856f), _S5075 + (mm1_315.y - _S5075) * (float(*_S4643) * 0.00392156885936856f), _S5076 + ((*_S5073).y - _S5076) * (float(*_S4645) * 0.00392156885936856f)));
    longlong _S5077 = _S4563 / bounds_stride_14;
    float2  mm0_316 = *(bounds_14 + int(_S5077));
    longlong _S5078 = _S4564 / bounds_stride_14;
    float2  mm1_316 = *(bounds_14 + int(_S5078));
    longlong _S5079 = _S4565 / bounds_stride_14;
    float2  * _S5080 = bounds_14 + int(_S5079);
    float _S5081 = mm0_316.x;
    float _S5082 = mm1_316.x;
    float _S5083 = (*_S5080).x;
    float3  _S5084 = make_float3 (pSH16_y_3) * make_float3 (_S5081 + (mm0_316.y - _S5081) * (float(*_S4571) * 0.00392156885936856f), _S5082 + (mm1_316.y - _S5082) * (float(*_S4573) * 0.00392156885936856f), _S5083 + ((*_S5080).y - _S5083) * (float(*_S4575) * 0.00392156885936856f));
    longlong _S5085 = _S4675 / bounds_stride_14;
    float2  mm0_317 = *(bounds_14 + int(_S5085));
    longlong _S5086 = _S4676 / bounds_stride_14;
    float2  mm1_317 = *(bounds_14 + int(_S5086));
    longlong _S5087 = _S4677 / bounds_stride_14;
    float2  * _S5088 = bounds_14 + int(_S5087);
    float _S5089 = mm0_317.x;
    float _S5090 = mm1_317.x;
    float _S5091 = (*_S5088).x;
    float3  _S5092 = _S5084 + make_float3 (pSH24_y_3) * make_float3 (_S5089 + (mm0_317.y - _S5089) * (float(*_S4683) * 0.00392156885936856f), _S5090 + (mm1_317.y - _S5090) * (float(*_S4685) * 0.00392156885936856f), _S5091 + ((*_S5088).y - _S5091) * (float(*_S4687) * 0.00392156885936856f));
    longlong _S5093 = _S4577 / bounds_stride_14;
    float2  mm0_318 = *(bounds_14 + int(_S5093));
    longlong _S5094 = _S4578 / bounds_stride_14;
    float2  mm1_318 = *(bounds_14 + int(_S5094));
    longlong _S5095 = _S4579 / bounds_stride_14;
    float2  * _S5096 = bounds_14 + int(_S5095);
    float _S5097 = mm0_318.x;
    float _S5098 = mm1_318.x;
    float _S5099 = (*_S5096).x;
    float3  _S5100 = _S5092 + make_float3 (pSH17_y_3) * make_float3 (_S5097 + (mm0_318.y - _S5097) * (float(*_S4585) * 0.00392156885936856f), _S5098 + (mm1_318.y - _S5098) * (float(*_S4587) * 0.00392156885936856f), _S5099 + ((*_S5096).y - _S5099) * (float(*_S4589) * 0.00392156885936856f));
    longlong _S5101 = _S4661 / bounds_stride_14;
    float2  mm0_319 = *(bounds_14 + int(_S5101));
    longlong _S5102 = _S4662 / bounds_stride_14;
    float2  mm1_319 = *(bounds_14 + int(_S5102));
    longlong _S5103 = _S4663 / bounds_stride_14;
    float2  * _S5104 = bounds_14 + int(_S5103);
    float _S5105 = mm0_319.x;
    float _S5106 = mm1_319.x;
    float _S5107 = (*_S5104).x;
    float3  _S5108 = _S5100 + make_float3 (pSH23_y_3) * make_float3 (_S5105 + (mm0_319.y - _S5105) * (float(*_S4669) * 0.00392156885936856f), _S5106 + (mm1_319.y - _S5106) * (float(*_S4671) * 0.00392156885936856f), _S5107 + ((*_S5104).y - _S5107) * (float(*_S4673) * 0.00392156885936856f));
    longlong _S5109 = _S4591 / bounds_stride_14;
    float2  mm0_320 = *(bounds_14 + int(_S5109));
    longlong _S5110 = _S4592 / bounds_stride_14;
    float2  mm1_320 = *(bounds_14 + int(_S5110));
    longlong _S5111 = _S4593 / bounds_stride_14;
    float2  * _S5112 = bounds_14 + int(_S5111);
    float _S5113 = mm0_320.x;
    float _S5114 = mm1_320.x;
    float _S5115 = (*_S5112).x;
    float3  _S5116 = _S5108 + make_float3 (pSH22_x_5) * make_float3 (_S5113 + (mm0_320.y - _S5113) * (float(*_S4599) * 0.00392156885936856f), _S5114 + (mm1_320.y - _S5114) * (float(*_S4601) * 0.00392156885936856f), _S5115 + ((*_S5112).y - _S5115) * (float(*_S4603) * 0.00392156885936856f));
    longlong _S5117 = _S4647 / bounds_stride_14;
    float2  mm0_321 = *(bounds_14 + int(_S5117));
    longlong _S5118 = _S4648 / bounds_stride_14;
    float2  mm1_321 = *(bounds_14 + int(_S5118));
    longlong _S5119 = _S4649 / bounds_stride_14;
    float2  * _S5120 = bounds_14 + int(_S5119);
    float _S5121 = mm0_321.x;
    float _S5122 = mm1_321.x;
    float _S5123 = (*_S5120).x;
    float3  _S5124 = _S5116 + make_float3 (pSH22_y_3) * make_float3 (_S5121 + (mm0_321.y - _S5121) * (float(*_S4655) * 0.00392156885936856f), _S5122 + (mm1_321.y - _S5122) * (float(*_S4657) * 0.00392156885936856f), _S5123 + ((*_S5120).y - _S5123) * (float(*_S4659) * 0.00392156885936856f));
    longlong _S5125 = _S4605 / bounds_stride_14;
    float2  mm0_322 = *(bounds_14 + int(_S5125));
    longlong _S5126 = _S4606 / bounds_stride_14;
    float2  mm1_322 = *(bounds_14 + int(_S5126));
    longlong _S5127 = _S4607 / bounds_stride_14;
    float2  * _S5128 = bounds_14 + int(_S5127);
    float _S5129 = mm0_322.x;
    float _S5130 = mm1_322.x;
    float _S5131 = (*_S5128).x;
    float v_y_35 = v_y_34 + dot_0(_S4688, _S5124 + make_float3 (fTmp0D_10) * make_float3 (_S5129 + (mm0_322.y - _S5129) * (float(*_S4613) * 0.00392156885936856f), _S5130 + (mm1_322.y - _S5130) * (float(*_S4615) * 0.00392156885936856f), _S5131 + ((*_S5128).y - _S5131) * (float(*_S4617) * 0.00392156885936856f)));
    longlong _S5132 = _S4619 / bounds_stride_14;
    float2  mm0_323 = *(bounds_14 + int(_S5132));
    longlong _S5133 = _S4620 / bounds_stride_14;
    float2  mm1_323 = *(bounds_14 + int(_S5133));
    longlong _S5134 = _S4621 / bounds_stride_14;
    float2  * _S5135 = bounds_14 + int(_S5134);
    float _S5136 = mm0_323.x;
    float _S5137 = mm1_323.x;
    float _S5138 = (*_S5135).x;
    float3  _S5139 = make_float3 (pSH20_z_3) * make_float3 (_S5136 + (mm0_323.y - _S5136) * (float(*_S4627) * 0.00392156885936856f), _S5137 + (mm1_323.y - _S5137) * (float(*_S4629) * 0.00392156885936856f), _S5138 + ((*_S5135).y - _S5138) * (float(*_S4631) * 0.00392156885936856f));
    longlong _S5140 = _S4633 / bounds_stride_14;
    float2  mm0_324 = *(bounds_14 + int(_S5140));
    longlong _S5141 = _S4634 / bounds_stride_14;
    float2  mm1_324 = *(bounds_14 + int(_S5141));
    longlong _S5142 = _S4635 / bounds_stride_14;
    float2  * _S5143 = bounds_14 + int(_S5142);
    float _S5144 = mm0_324.x;
    float _S5145 = mm1_324.x;
    float _S5146 = (*_S5143).x;
    float3  _S5147 = _S5139 + make_float3 (pSH21_z_3) * make_float3 (_S5144 + (mm0_324.y - _S5144) * (float(*_S4641) * 0.00392156885936856f), _S5145 + (mm1_324.y - _S5145) * (float(*_S4643) * 0.00392156885936856f), _S5146 + ((*_S5143).y - _S5146) * (float(*_S4645) * 0.00392156885936856f));
    longlong _S5148 = _S4605 / bounds_stride_14;
    float2  mm0_325 = *(bounds_14 + int(_S5148));
    longlong _S5149 = _S4606 / bounds_stride_14;
    float2  mm1_325 = *(bounds_14 + int(_S5149));
    longlong _S5150 = _S4607 / bounds_stride_14;
    float2  * _S5151 = bounds_14 + int(_S5150);
    float _S5152 = mm0_325.x;
    float _S5153 = mm1_325.x;
    float _S5154 = (*_S5151).x;
    float3  _S5155 = _S5147 + make_float3 (pSH19_z_3) * make_float3 (_S5152 + (mm0_325.y - _S5152) * (float(*_S4613) * 0.00392156885936856f), _S5153 + (mm1_325.y - _S5153) * (float(*_S4615) * 0.00392156885936856f), _S5154 + ((*_S5151).y - _S5154) * (float(*_S4617) * 0.00392156885936856f));
    longlong _S5156 = _S4647 / bounds_stride_14;
    float2  mm0_326 = *(bounds_14 + int(_S5156));
    longlong _S5157 = _S4648 / bounds_stride_14;
    float2  mm1_326 = *(bounds_14 + int(_S5157));
    longlong _S5158 = _S4649 / bounds_stride_14;
    float2  * _S5159 = bounds_14 + int(_S5158);
    float _S5160 = mm0_326.x;
    float _S5161 = mm1_326.x;
    float _S5162 = (*_S5159).x;
    float3  _S5163 = _S5155 + make_float3 (pSH22_z_3) * make_float3 (_S5160 + (mm0_326.y - _S5160) * (float(*_S4655) * 0.00392156885936856f), _S5161 + (mm1_326.y - _S5161) * (float(*_S4657) * 0.00392156885936856f), _S5162 + ((*_S5159).y - _S5162) * (float(*_S4659) * 0.00392156885936856f));
    longlong _S5164 = _S4591 / bounds_stride_14;
    float2  mm0_327 = *(bounds_14 + int(_S5164));
    longlong _S5165 = _S4592 / bounds_stride_14;
    float2  mm1_327 = *(bounds_14 + int(_S5165));
    longlong _S5166 = _S4593 / bounds_stride_14;
    float2  * _S5167 = bounds_14 + int(_S5166);
    float _S5168 = mm0_327.x;
    float _S5169 = mm1_327.x;
    float _S5170 = (*_S5167).x;
    float3  _S5171 = _S5163 + make_float3 (pSH18_z_3) * make_float3 (_S5168 + (mm0_327.y - _S5168) * (float(*_S4599) * 0.00392156885936856f), _S5169 + (mm1_327.y - _S5169) * (float(*_S4601) * 0.00392156885936856f), _S5170 + ((*_S5167).y - _S5170) * (float(*_S4603) * 0.00392156885936856f));
    longlong _S5172 = _S4661 / bounds_stride_14;
    float2  mm0_328 = *(bounds_14 + int(_S5172));
    longlong _S5173 = _S4662 / bounds_stride_14;
    float2  mm1_328 = *(bounds_14 + int(_S5173));
    longlong _S5174 = _S4663 / bounds_stride_14;
    float2  * _S5175 = bounds_14 + int(_S5174);
    float _S5176 = mm0_328.x;
    float _S5177 = mm1_328.x;
    float _S5178 = (*_S5175).x;
    float3  _S5179 = _S5171 + make_float3 (pSH23_z_3) * make_float3 (_S5176 + (mm0_328.y - _S5176) * (float(*_S4669) * 0.00392156885936856f), _S5177 + (mm1_328.y - _S5177) * (float(*_S4671) * 0.00392156885936856f), _S5178 + ((*_S5175).y - _S5178) * (float(*_S4673) * 0.00392156885936856f));
    longlong _S5180 = _S4577 / bounds_stride_14;
    float2  mm0_329 = *(bounds_14 + int(_S5180));
    longlong _S5181 = _S4578 / bounds_stride_14;
    float2  mm1_329 = *(bounds_14 + int(_S5181));
    longlong _S5182 = _S4579 / bounds_stride_14;
    float2  * _S5183 = bounds_14 + int(_S5182);
    float _S5184 = mm0_329.x;
    float _S5185 = mm1_329.x;
    float _S5186 = (*_S5183).x;
    float3  dir_n_23 = make_float3 (x_41, y_38, z_38);
    float3  v_dir_n_39 = make_float3 (v_x_35, v_y_35, v_z_29 + dot_0(_S4688, _S5179 + make_float3 (pSH17_z_3) * make_float3 (_S5184 + (mm0_329.y - _S5184) * (float(*_S4585) * 0.00392156885936856f), _S5185 + (mm1_329.y - _S5185) * (float(*_S4587) * 0.00392156885936856f), _S5186 + ((*_S5183).y - _S5186) * (float(*_S4589) * 0.00392156885936856f))));
    float3  v_viewdir_69 = v_viewdir_68 + (v_dir_n_39 - make_float3 (dot_0(v_dir_n_39, dir_n_23)) * dir_n_23) * make_float3 (inv_norm_39);
    Matrix<float, 3, 3>  _S5187 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S5188;
    (&_S5188)->primal_0 = _S4348;
    (&_S5188)->differential_0 = _S5187;
    float3  _S5189 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S5190;
    (&_S5190)->primal_0 = t_44;
    (&_S5190)->differential_0 = _S5189;
    s_bwd_prop_mul_0(&_S5188, &_S5190, v_viewdir_69);
    Matrix<float, 3, 3>  _S5191 = transpose_0(_S5188.differential_0);
    *v_mean_29 = *v_mean_29 + v_viewdir_69;
    *v_R_29 = *v_R_29 + _S5191;
    *v_t_29 = *v_t_29 + _S5190.differential_0;
    return;
}

inline __device__ float3  sh0_to_color_q16(float3  mean_45, Matrix<float, 3, 3>  R_45, float3  t_45, float3  coeff_dc_50, ushort * packed_15, float2  * bounds_15, longlong base_15, longlong bounds_stride_15, longlong pair_pitch_15)
{
    return max_0(make_float3 (0.282094806432724f) * coeff_dc_50 + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh0_to_color_q16_vjp_inplace(float3  mean_46, Matrix<float, 3, 3>  R_46, float3  t_46, float3  coeff_dc_51, ushort * packed_16, float2  * bounds_16, longlong base_16, longlong bounds_stride_16, longlong pair_pitch_16, float3  v_colors_31, float3  * v_coeff_dc_30, float3  * v_coeffs_30, float3  * v_mean_30, Matrix<float, 3, 3>  * v_R_30, float3  * v_t_30)
{
    float3  colors_50 = make_float3 (0.282094806432724f) * coeff_dc_51;
    *v_coeff_dc_30 = *v_coeff_dc_30 + make_float3 (0.282094806432724f) * (v_colors_31 * make_float3 (float((colors_50.x) >= -0.5f), float((colors_50.y) >= -0.5f), float((colors_50.z) >= -0.5f)));
    float3  v_viewdir_70 = {};
    Matrix<float, 3, 3>  _S5192 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S5193;
    (&_S5193)->primal_0 = transpose_0(R_46);
    (&_S5193)->differential_0 = _S5192;
    float3  _S5194 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S5195;
    (&_S5195)->primal_0 = t_46;
    (&_S5195)->differential_0 = _S5194;
    s_bwd_prop_mul_0(&_S5193, &_S5195, v_viewdir_70);
    Matrix<float, 3, 3>  _S5196 = transpose_0(_S5193.differential_0);
    *v_mean_30 = *v_mean_30 + v_viewdir_70;
    *v_R_30 = *v_R_30 + _S5196;
    *v_t_30 = *v_t_30 + _S5195.differential_0;
    return;
}

inline __device__ void sh0_to_color_q16_vjp_atomic(float3  mean_47, Matrix<float, 3, 3>  R_47, float3  t_47, float3  coeff_dc_52, ushort * packed_17, float2  * bounds_17, longlong base_17, longlong bounds_stride_17, longlong pair_pitch_17, float3  v_colors_32, float3  * v_coeff_dc_31, float3  * v_coeffs_31, float3  * v_mean_31, Matrix<float, 3, 3>  * v_R_31, float3  * v_t_31)
{
    float3  colors_51 = make_float3 (0.282094806432724f) * coeff_dc_52;
    *v_coeff_dc_31 = *v_coeff_dc_31 + make_float3 (0.282094806432724f) * (v_colors_32 * make_float3 (float((colors_51.x) >= -0.5f), float((colors_51.y) >= -0.5f), float((colors_51.z) >= -0.5f)));
    float3  v_viewdir_71 = {};
    Matrix<float, 3, 3>  _S5197 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S5198;
    (&_S5198)->primal_0 = transpose_0(R_47);
    (&_S5198)->differential_0 = _S5197;
    float3  _S5199 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S5200;
    (&_S5200)->primal_0 = t_47;
    (&_S5200)->differential_0 = _S5199;
    s_bwd_prop_mul_0(&_S5198, &_S5200, v_viewdir_71);
    Matrix<float, 3, 3>  _S5201 = transpose_0(_S5198.differential_0);
    *v_mean_31 = *v_mean_31 + v_viewdir_71;
    *v_R_31 = *v_R_31 + _S5201;
    *v_t_31 = *v_t_31 + _S5200.differential_0;
    return;
}

inline __device__ float3  sh1_to_color_q16(float3  mean_48, Matrix<float, 3, 3>  R_48, float3  t_48, float3  coeff_dc_53, ushort * packed_18, float2  * bounds_18, longlong base_18, longlong bounds_stride_18, longlong pair_pitch_18)
{
    float3  _S5202 = mean_48 + mul_0(transpose_0(R_48), t_48);
    float3  colors_52 = make_float3 (0.282094806432724f) * coeff_dc_53;
    float _S5203 = _S5202.x;
    float _S5204 = _S5202.y;
    float _S5205 = _S5202.z;
    float inv_norm_40 = (F32_rsqrt((_S5203 * _S5203 + _S5204 * _S5204 + _S5205 * _S5205)));
    float x_42 = _S5203 * inv_norm_40;
    float z_39 = _S5205 * inv_norm_40;
    float _S5206 = - (_S5204 * inv_norm_40);
    int pair_12 = int((I64_min((pair_pitch_18), (1LL))));
    longlong pitch_12 = pair_pitch_18 + longlong(int(1) - pair_12);
    longlong _S5207 = base_18 + longlong(int(0) >> pair_12) * pitch_12 + longlong(int(0) & pair_12);
    longlong _S5208 = base_18 + longlong(int(1) >> pair_12) * pitch_12 + longlong(int(1) & pair_12);
    longlong _S5209 = base_18 + longlong(int(2) >> pair_12) * pitch_12 + longlong(int(2) & pair_12);
    longlong _S5210 = _S5207 / bounds_stride_18;
    float2  mm0_330 = *(bounds_18 + int(_S5210));
    longlong _S5211 = _S5208 / bounds_stride_18;
    float2  mm1_330 = *(bounds_18 + int(_S5211));
    longlong _S5212 = _S5209 / bounds_stride_18;
    float2  * _S5213 = bounds_18 + int(_S5212);
    float _S5214 = mm0_330.x;
    float _S5215 = mm1_330.x;
    float _S5216 = (*_S5213).x;
    float3  _S5217 = make_float3 (_S5206) * make_float3 (_S5214 + (mm0_330.y - _S5214) * (float(*(packed_18 + _S5207)) * 0.00001525902189314f), _S5215 + (mm1_330.y - _S5215) * (float(*(packed_18 + _S5208)) * 0.00001525902189314f), _S5216 + ((*_S5213).y - _S5216) * (float(*(packed_18 + _S5209)) * 0.00001525902189314f));
    longlong _S5218 = base_18 + longlong(int(3) >> pair_12) * pitch_12 + longlong(int(3) & pair_12);
    longlong _S5219 = base_18 + longlong(int(4) >> pair_12) * pitch_12 + longlong(int(4) & pair_12);
    longlong _S5220 = base_18 + longlong(int(5) >> pair_12) * pitch_12 + longlong(int(5) & pair_12);
    longlong _S5221 = _S5218 / bounds_stride_18;
    float2  mm0_331 = *(bounds_18 + int(_S5221));
    longlong _S5222 = _S5219 / bounds_stride_18;
    float2  mm1_331 = *(bounds_18 + int(_S5222));
    longlong _S5223 = _S5220 / bounds_stride_18;
    float2  * _S5224 = bounds_18 + int(_S5223);
    float _S5225 = mm0_331.x;
    float _S5226 = mm1_331.x;
    float _S5227 = (*_S5224).x;
    float3  _S5228 = _S5217 + make_float3 (z_39) * make_float3 (_S5225 + (mm0_331.y - _S5225) * (float(*(packed_18 + _S5218)) * 0.00001525902189314f), _S5226 + (mm1_331.y - _S5226) * (float(*(packed_18 + _S5219)) * 0.00001525902189314f), _S5227 + ((*_S5224).y - _S5227) * (float(*(packed_18 + _S5220)) * 0.00001525902189314f));
    longlong _S5229 = base_18 + longlong(int(6) >> pair_12) * pitch_12 + longlong(int(6) & pair_12);
    longlong _S5230 = base_18 + longlong(int(7) >> pair_12) * pitch_12 + longlong(int(7) & pair_12);
    longlong _S5231 = base_18 + longlong(int(8) >> pair_12) * pitch_12 + longlong(int(8) & pair_12);
    longlong _S5232 = _S5229 / bounds_stride_18;
    float2  mm0_332 = *(bounds_18 + int(_S5232));
    longlong _S5233 = _S5230 / bounds_stride_18;
    float2  mm1_332 = *(bounds_18 + int(_S5233));
    longlong _S5234 = _S5231 / bounds_stride_18;
    float2  * _S5235 = bounds_18 + int(_S5234);
    float _S5236 = mm0_332.x;
    float _S5237 = mm1_332.x;
    float _S5238 = (*_S5235).x;
    return max_0(colors_52 + make_float3 (0.48860251903533936f) * (_S5228 - make_float3 (x_42) * make_float3 (_S5236 + (mm0_332.y - _S5236) * (float(*(packed_18 + _S5229)) * 0.00001525902189314f), _S5237 + (mm1_332.y - _S5237) * (float(*(packed_18 + _S5230)) * 0.00001525902189314f), _S5238 + ((*_S5235).y - _S5238) * (float(*(packed_18 + _S5231)) * 0.00001525902189314f))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh1_to_color_q16_vjp_inplace(float3  mean_49, Matrix<float, 3, 3>  R_49, float3  t_49, float3  coeff_dc_54, ushort * packed_19, float2  * bounds_19, longlong base_19, longlong bounds_stride_19, longlong pair_pitch_19, float3  v_colors_33, float3  * v_coeff_dc_32, float3  * v_coeffs_32, float3  * v_mean_32, Matrix<float, 3, 3>  * v_R_32, float3  * v_t_32)
{
    Matrix<float, 3, 3>  _S5239 = transpose_0(R_49);
    float3  _S5240 = mean_49 + mul_0(_S5239, t_49);
    float3  colors_53 = make_float3 (0.282094806432724f) * coeff_dc_54;
    float _S5241 = _S5240.x;
    float _S5242 = _S5240.y;
    float _S5243 = _S5240.z;
    float inv_norm_41 = (F32_rsqrt((_S5241 * _S5241 + _S5242 * _S5242 + _S5243 * _S5243)));
    float x_43 = _S5241 * inv_norm_41;
    float y_39 = _S5242 * inv_norm_41;
    float z_40 = _S5243 * inv_norm_41;
    float _S5244 = - y_39;
    int pair_13 = int((I64_min((pair_pitch_19), (1LL))));
    longlong pitch_13 = pair_pitch_19 + longlong(int(1) - pair_13);
    longlong _S5245 = base_19 + longlong(int(0) >> pair_13) * pitch_13 + longlong(int(0) & pair_13);
    longlong _S5246 = base_19 + longlong(int(1) >> pair_13) * pitch_13 + longlong(int(1) & pair_13);
    longlong _S5247 = base_19 + longlong(int(2) >> pair_13) * pitch_13 + longlong(int(2) & pair_13);
    longlong _S5248 = _S5245 / bounds_stride_19;
    float2  mm0_333 = *(bounds_19 + int(_S5248));
    longlong _S5249 = _S5246 / bounds_stride_19;
    float2  mm1_333 = *(bounds_19 + int(_S5249));
    longlong _S5250 = _S5247 / bounds_stride_19;
    float2  * _S5251 = bounds_19 + int(_S5250);
    float _S5252 = mm0_333.x;
    ushort * _S5253 = packed_19 + _S5245;
    float _S5254 = mm1_333.x;
    ushort * _S5255 = packed_19 + _S5246;
    float _S5256 = (*_S5251).x;
    ushort * _S5257 = packed_19 + _S5247;
    float3  _S5258 = make_float3 (_S5244) * make_float3 (_S5252 + (mm0_333.y - _S5252) * (float(*_S5253) * 0.00001525902189314f), _S5254 + (mm1_333.y - _S5254) * (float(*_S5255) * 0.00001525902189314f), _S5256 + ((*_S5251).y - _S5256) * (float(*_S5257) * 0.00001525902189314f));
    longlong _S5259 = base_19 + longlong(int(3) >> pair_13) * pitch_13 + longlong(int(3) & pair_13);
    longlong _S5260 = base_19 + longlong(int(4) >> pair_13) * pitch_13 + longlong(int(4) & pair_13);
    longlong _S5261 = base_19 + longlong(int(5) >> pair_13) * pitch_13 + longlong(int(5) & pair_13);
    longlong _S5262 = _S5259 / bounds_stride_19;
    float2  mm0_334 = *(bounds_19 + int(_S5262));
    longlong _S5263 = _S5260 / bounds_stride_19;
    float2  mm1_334 = *(bounds_19 + int(_S5263));
    longlong _S5264 = _S5261 / bounds_stride_19;
    float2  * _S5265 = bounds_19 + int(_S5264);
    float _S5266 = mm0_334.x;
    ushort * _S5267 = packed_19 + _S5259;
    float _S5268 = mm1_334.x;
    ushort * _S5269 = packed_19 + _S5260;
    float _S5270 = (*_S5265).x;
    ushort * _S5271 = packed_19 + _S5261;
    float3  _S5272 = _S5258 + make_float3 (z_40) * make_float3 (_S5266 + (mm0_334.y - _S5266) * (float(*_S5267) * 0.00001525902189314f), _S5268 + (mm1_334.y - _S5268) * (float(*_S5269) * 0.00001525902189314f), _S5270 + ((*_S5265).y - _S5270) * (float(*_S5271) * 0.00001525902189314f));
    longlong _S5273 = base_19 + longlong(int(6) >> pair_13) * pitch_13 + longlong(int(6) & pair_13);
    longlong _S5274 = base_19 + longlong(int(7) >> pair_13) * pitch_13 + longlong(int(7) & pair_13);
    longlong _S5275 = base_19 + longlong(int(8) >> pair_13) * pitch_13 + longlong(int(8) & pair_13);
    longlong _S5276 = _S5273 / bounds_stride_19;
    float2  mm0_335 = *(bounds_19 + int(_S5276));
    longlong _S5277 = _S5274 / bounds_stride_19;
    float2  mm1_335 = *(bounds_19 + int(_S5277));
    longlong _S5278 = _S5275 / bounds_stride_19;
    float2  * _S5279 = bounds_19 + int(_S5278);
    float _S5280 = mm0_335.x;
    ushort * _S5281 = packed_19 + _S5273;
    float _S5282 = mm1_335.x;
    ushort * _S5283 = packed_19 + _S5274;
    float _S5284 = (*_S5279).x;
    ushort * _S5285 = packed_19 + _S5275;
    float3  colors_54 = colors_53 + make_float3 (0.48860251903533936f) * (_S5272 - make_float3 (x_43) * make_float3 (_S5280 + (mm0_335.y - _S5280) * (float(*_S5281) * 0.00001525902189314f), _S5282 + (mm1_335.y - _S5282) * (float(*_S5283) * 0.00001525902189314f), _S5284 + ((*_S5279).y - _S5284) * (float(*_S5285) * 0.00001525902189314f)));
    float3  _S5286 = v_colors_33 * make_float3 (float((colors_54.x) >= -0.5f), float((colors_54.y) >= -0.5f), float((colors_54.z) >= -0.5f));
    float3  v_viewdir_72 = {};
    *v_coeff_dc_32 = *v_coeff_dc_32 + make_float3 (0.282094806432724f) * _S5286;
    float3  * _S5287 = v_coeffs_32 + int(0);
    *_S5287 = *_S5287 + make_float3 (-0.48860251903533936f * y_39) * _S5286;
    float3  * _S5288 = v_coeffs_32 + int(1);
    *_S5288 = *_S5288 + make_float3 (0.48860251903533936f * z_40) * _S5286;
    float3  * _S5289 = v_coeffs_32 + int(2);
    *_S5289 = *_S5289 + make_float3 (-0.48860251903533936f * x_43) * _S5286;
    longlong _S5290 = _S5273 / bounds_stride_19;
    float2  mm0_336 = *(bounds_19 + int(_S5290));
    longlong _S5291 = _S5274 / bounds_stride_19;
    float2  mm1_336 = *(bounds_19 + int(_S5291));
    longlong _S5292 = _S5275 / bounds_stride_19;
    float2  * _S5293 = bounds_19 + int(_S5292);
    float _S5294 = mm0_336.x;
    float _S5295 = mm1_336.x;
    float _S5296 = (*_S5293).x;
    float _S5297 = -0.48860251903533936f * dot_0(make_float3 (_S5294 + (mm0_336.y - _S5294) * (float(*_S5281) * 0.00001525902189314f), _S5295 + (mm1_336.y - _S5295) * (float(*_S5283) * 0.00001525902189314f), _S5296 + ((*_S5293).y - _S5296) * (float(*_S5285) * 0.00001525902189314f)), _S5286);
    longlong _S5298 = _S5245 / bounds_stride_19;
    float2  mm0_337 = *(bounds_19 + int(_S5298));
    longlong _S5299 = _S5246 / bounds_stride_19;
    float2  mm1_337 = *(bounds_19 + int(_S5299));
    longlong _S5300 = _S5247 / bounds_stride_19;
    float2  * _S5301 = bounds_19 + int(_S5300);
    float _S5302 = mm0_337.x;
    float _S5303 = mm1_337.x;
    float _S5304 = (*_S5301).x;
    float _S5305 = -0.48860251903533936f * dot_0(make_float3 (_S5302 + (mm0_337.y - _S5302) * (float(*_S5253) * 0.00001525902189314f), _S5303 + (mm1_337.y - _S5303) * (float(*_S5255) * 0.00001525902189314f), _S5304 + ((*_S5301).y - _S5304) * (float(*_S5257) * 0.00001525902189314f)), _S5286);
    longlong _S5306 = _S5259 / bounds_stride_19;
    float2  mm0_338 = *(bounds_19 + int(_S5306));
    longlong _S5307 = _S5260 / bounds_stride_19;
    float2  mm1_338 = *(bounds_19 + int(_S5307));
    longlong _S5308 = _S5261 / bounds_stride_19;
    float2  * _S5309 = bounds_19 + int(_S5308);
    float _S5310 = mm0_338.x;
    float _S5311 = mm1_338.x;
    float _S5312 = (*_S5309).x;
    float3  dir_n_24 = make_float3 (x_43, y_39, z_40);
    float3  v_dir_n_40 = make_float3 (_S5297, _S5305, 0.48860251903533936f * dot_0(make_float3 (_S5310 + (mm0_338.y - _S5310) * (float(*_S5267) * 0.00001525902189314f), _S5311 + (mm1_338.y - _S5311) * (float(*_S5269) * 0.00001525902189314f), _S5312 + ((*_S5309).y - _S5312) * (float(*_S5271) * 0.00001525902189314f)), _S5286));
    float3  v_viewdir_73 = v_viewdir_72 + (v_dir_n_40 - make_float3 (dot_0(v_dir_n_40, dir_n_24)) * dir_n_24) * make_float3 (inv_norm_41);
    Matrix<float, 3, 3>  _S5313 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S5314;
    (&_S5314)->primal_0 = _S5239;
    (&_S5314)->differential_0 = _S5313;
    float3  _S5315 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S5316;
    (&_S5316)->primal_0 = t_49;
    (&_S5316)->differential_0 = _S5315;
    s_bwd_prop_mul_0(&_S5314, &_S5316, v_viewdir_73);
    Matrix<float, 3, 3>  _S5317 = transpose_0(_S5314.differential_0);
    *v_mean_32 = *v_mean_32 + v_viewdir_73;
    *v_R_32 = *v_R_32 + _S5317;
    *v_t_32 = *v_t_32 + _S5316.differential_0;
    return;
}

inline __device__ void sh1_to_color_q16_vjp_atomic(float3  mean_50, Matrix<float, 3, 3>  R_50, float3  t_50, float3  coeff_dc_55, ushort * packed_20, float2  * bounds_20, longlong base_20, longlong bounds_stride_20, longlong pair_pitch_20, float3  v_colors_34, float3  * v_coeff_dc_33, float3  * v_coeffs_33, float3  * v_mean_33, Matrix<float, 3, 3>  * v_R_33, float3  * v_t_33)
{
    Matrix<float, 3, 3>  _S5318 = transpose_0(R_50);
    float3  _S5319 = mean_50 + mul_0(_S5318, t_50);
    float3  colors_55 = make_float3 (0.282094806432724f) * coeff_dc_55;
    float _S5320 = _S5319.x;
    float _S5321 = _S5319.y;
    float _S5322 = _S5319.z;
    float inv_norm_42 = (F32_rsqrt((_S5320 * _S5320 + _S5321 * _S5321 + _S5322 * _S5322)));
    float x_44 = _S5320 * inv_norm_42;
    float y_40 = _S5321 * inv_norm_42;
    float z_41 = _S5322 * inv_norm_42;
    float _S5323 = - y_40;
    int pair_14 = int((I64_min((pair_pitch_20), (1LL))));
    longlong pitch_14 = pair_pitch_20 + longlong(int(1) - pair_14);
    longlong _S5324 = base_20 + longlong(int(0) >> pair_14) * pitch_14 + longlong(int(0) & pair_14);
    longlong _S5325 = base_20 + longlong(int(1) >> pair_14) * pitch_14 + longlong(int(1) & pair_14);
    longlong _S5326 = base_20 + longlong(int(2) >> pair_14) * pitch_14 + longlong(int(2) & pair_14);
    longlong _S5327 = _S5324 / bounds_stride_20;
    float2  mm0_339 = *(bounds_20 + int(_S5327));
    longlong _S5328 = _S5325 / bounds_stride_20;
    float2  mm1_339 = *(bounds_20 + int(_S5328));
    longlong _S5329 = _S5326 / bounds_stride_20;
    float2  * _S5330 = bounds_20 + int(_S5329);
    float _S5331 = mm0_339.x;
    ushort * _S5332 = packed_20 + _S5324;
    float _S5333 = mm1_339.x;
    ushort * _S5334 = packed_20 + _S5325;
    float _S5335 = (*_S5330).x;
    ushort * _S5336 = packed_20 + _S5326;
    float3  _S5337 = make_float3 (_S5323) * make_float3 (_S5331 + (mm0_339.y - _S5331) * (float(*_S5332) * 0.00001525902189314f), _S5333 + (mm1_339.y - _S5333) * (float(*_S5334) * 0.00001525902189314f), _S5335 + ((*_S5330).y - _S5335) * (float(*_S5336) * 0.00001525902189314f));
    longlong _S5338 = base_20 + longlong(int(3) >> pair_14) * pitch_14 + longlong(int(3) & pair_14);
    longlong _S5339 = base_20 + longlong(int(4) >> pair_14) * pitch_14 + longlong(int(4) & pair_14);
    longlong _S5340 = base_20 + longlong(int(5) >> pair_14) * pitch_14 + longlong(int(5) & pair_14);
    longlong _S5341 = _S5338 / bounds_stride_20;
    float2  mm0_340 = *(bounds_20 + int(_S5341));
    longlong _S5342 = _S5339 / bounds_stride_20;
    float2  mm1_340 = *(bounds_20 + int(_S5342));
    longlong _S5343 = _S5340 / bounds_stride_20;
    float2  * _S5344 = bounds_20 + int(_S5343);
    float _S5345 = mm0_340.x;
    ushort * _S5346 = packed_20 + _S5338;
    float _S5347 = mm1_340.x;
    ushort * _S5348 = packed_20 + _S5339;
    float _S5349 = (*_S5344).x;
    ushort * _S5350 = packed_20 + _S5340;
    float3  _S5351 = _S5337 + make_float3 (z_41) * make_float3 (_S5345 + (mm0_340.y - _S5345) * (float(*_S5346) * 0.00001525902189314f), _S5347 + (mm1_340.y - _S5347) * (float(*_S5348) * 0.00001525902189314f), _S5349 + ((*_S5344).y - _S5349) * (float(*_S5350) * 0.00001525902189314f));
    longlong _S5352 = base_20 + longlong(int(6) >> pair_14) * pitch_14 + longlong(int(6) & pair_14);
    longlong _S5353 = base_20 + longlong(int(7) >> pair_14) * pitch_14 + longlong(int(7) & pair_14);
    longlong _S5354 = base_20 + longlong(int(8) >> pair_14) * pitch_14 + longlong(int(8) & pair_14);
    longlong _S5355 = _S5352 / bounds_stride_20;
    float2  mm0_341 = *(bounds_20 + int(_S5355));
    longlong _S5356 = _S5353 / bounds_stride_20;
    float2  mm1_341 = *(bounds_20 + int(_S5356));
    longlong _S5357 = _S5354 / bounds_stride_20;
    float2  * _S5358 = bounds_20 + int(_S5357);
    float _S5359 = mm0_341.x;
    ushort * _S5360 = packed_20 + _S5352;
    float _S5361 = mm1_341.x;
    ushort * _S5362 = packed_20 + _S5353;
    float _S5363 = (*_S5358).x;
    ushort * _S5364 = packed_20 + _S5354;
    float3  colors_56 = colors_55 + make_float3 (0.48860251903533936f) * (_S5351 - make_float3 (x_44) * make_float3 (_S5359 + (mm0_341.y - _S5359) * (float(*_S5360) * 0.00001525902189314f), _S5361 + (mm1_341.y - _S5361) * (float(*_S5362) * 0.00001525902189314f), _S5363 + ((*_S5358).y - _S5363) * (float(*_S5364) * 0.00001525902189314f)));
    float3  _S5365 = v_colors_34 * make_float3 (float((colors_56.x) >= -0.5f), float((colors_56.y) >= -0.5f), float((colors_56.z) >= -0.5f));
    float3  v_viewdir_74 = {};
    *v_coeff_dc_33 = *v_coeff_dc_33 + make_float3 (0.282094806432724f) * _S5365;
    float3  temp_250 = make_float3 (-0.48860251903533936f * y_40) * _S5365;
    float _S5366 = dot_0(temp_250, temp_250);
    bool _S5367;
    if((F32_isfinite((_S5366))))
    {
        _S5367 = _S5366 != 0.0f;
    }
    else
    {
        _S5367 = false;
    }
    if(_S5367)
    {
        float3  * _S5368 = v_coeffs_33 + int(0);
        float _S5369 = atomicAdd(&(_S5368->x), temp_250.x);
        float _S5370 = atomicAdd(&(_S5368->y), temp_250.y);
        float _S5371 = atomicAdd(&(_S5368->z), temp_250.z);
    }
    float3  temp_251 = make_float3 (0.48860251903533936f * z_41) * _S5365;
    float _S5372 = dot_0(temp_251, temp_251);
    if((F32_isfinite((_S5372))))
    {
        _S5367 = _S5372 != 0.0f;
    }
    else
    {
        _S5367 = false;
    }
    if(_S5367)
    {
        float3  * _S5373 = v_coeffs_33 + int(1);
        float _S5374 = atomicAdd(&(_S5373->x), temp_251.x);
        float _S5375 = atomicAdd(&(_S5373->y), temp_251.y);
        float _S5376 = atomicAdd(&(_S5373->z), temp_251.z);
    }
    float3  temp_252 = make_float3 (-0.48860251903533936f * x_44) * _S5365;
    float _S5377 = dot_0(temp_252, temp_252);
    if((F32_isfinite((_S5377))))
    {
        _S5367 = _S5377 != 0.0f;
    }
    else
    {
        _S5367 = false;
    }
    if(_S5367)
    {
        float3  * _S5378 = v_coeffs_33 + int(2);
        float _S5379 = atomicAdd(&(_S5378->x), temp_252.x);
        float _S5380 = atomicAdd(&(_S5378->y), temp_252.y);
        float _S5381 = atomicAdd(&(_S5378->z), temp_252.z);
    }
    longlong _S5382 = _S5352 / bounds_stride_20;
    float2  mm0_342 = *(bounds_20 + int(_S5382));
    longlong _S5383 = _S5353 / bounds_stride_20;
    float2  mm1_342 = *(bounds_20 + int(_S5383));
    longlong _S5384 = _S5354 / bounds_stride_20;
    float2  * _S5385 = bounds_20 + int(_S5384);
    float _S5386 = mm0_342.x;
    float _S5387 = mm1_342.x;
    float _S5388 = (*_S5385).x;
    float _S5389 = -0.48860251903533936f * dot_0(make_float3 (_S5386 + (mm0_342.y - _S5386) * (float(*_S5360) * 0.00001525902189314f), _S5387 + (mm1_342.y - _S5387) * (float(*_S5362) * 0.00001525902189314f), _S5388 + ((*_S5385).y - _S5388) * (float(*_S5364) * 0.00001525902189314f)), _S5365);
    longlong _S5390 = _S5324 / bounds_stride_20;
    float2  mm0_343 = *(bounds_20 + int(_S5390));
    longlong _S5391 = _S5325 / bounds_stride_20;
    float2  mm1_343 = *(bounds_20 + int(_S5391));
    longlong _S5392 = _S5326 / bounds_stride_20;
    float2  * _S5393 = bounds_20 + int(_S5392);
    float _S5394 = mm0_343.x;
    float _S5395 = mm1_343.x;
    float _S5396 = (*_S5393).x;
    float _S5397 = -0.48860251903533936f * dot_0(make_float3 (_S5394 + (mm0_343.y - _S5394) * (float(*_S5332) * 0.00001525902189314f), _S5395 + (mm1_343.y - _S5395) * (float(*_S5334) * 0.00001525902189314f), _S5396 + ((*_S5393).y - _S5396) * (float(*_S5336) * 0.00001525902189314f)), _S5365);
    longlong _S5398 = _S5338 / bounds_stride_20;
    float2  mm0_344 = *(bounds_20 + int(_S5398));
    longlong _S5399 = _S5339 / bounds_stride_20;
    float2  mm1_344 = *(bounds_20 + int(_S5399));
    longlong _S5400 = _S5340 / bounds_stride_20;
    float2  * _S5401 = bounds_20 + int(_S5400);
    float _S5402 = mm0_344.x;
    float _S5403 = mm1_344.x;
    float _S5404 = (*_S5401).x;
    float3  dir_n_25 = make_float3 (x_44, y_40, z_41);
    float3  v_dir_n_41 = make_float3 (_S5389, _S5397, 0.48860251903533936f * dot_0(make_float3 (_S5402 + (mm0_344.y - _S5402) * (float(*_S5346) * 0.00001525902189314f), _S5403 + (mm1_344.y - _S5403) * (float(*_S5348) * 0.00001525902189314f), _S5404 + ((*_S5401).y - _S5404) * (float(*_S5350) * 0.00001525902189314f)), _S5365));
    float3  v_viewdir_75 = v_viewdir_74 + (v_dir_n_41 - make_float3 (dot_0(v_dir_n_41, dir_n_25)) * dir_n_25) * make_float3 (inv_norm_42);
    Matrix<float, 3, 3>  _S5405 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S5406;
    (&_S5406)->primal_0 = _S5318;
    (&_S5406)->differential_0 = _S5405;
    float3  _S5407 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S5408;
    (&_S5408)->primal_0 = t_50;
    (&_S5408)->differential_0 = _S5407;
    s_bwd_prop_mul_0(&_S5406, &_S5408, v_viewdir_75);
    Matrix<float, 3, 3>  _S5409 = transpose_0(_S5406.differential_0);
    *v_mean_33 = *v_mean_33 + v_viewdir_75;
    *v_R_33 = *v_R_33 + _S5409;
    *v_t_33 = *v_t_33 + _S5408.differential_0;
    return;
}

inline __device__ float3  sh2_to_color_q16(float3  mean_51, Matrix<float, 3, 3>  R_51, float3  t_51, float3  coeff_dc_56, ushort * packed_21, float2  * bounds_21, longlong base_21, longlong bounds_stride_21, longlong pair_pitch_21)
{
    float3  _S5410 = mean_51 + mul_0(transpose_0(R_51), t_51);
    float3  colors_57 = make_float3 (0.282094806432724f) * coeff_dc_56;
    float _S5411 = _S5410.x;
    float _S5412 = _S5410.y;
    float _S5413 = _S5410.z;
    float inv_norm_43 = (F32_rsqrt((_S5411 * _S5411 + _S5412 * _S5412 + _S5413 * _S5413)));
    float x_45 = _S5411 * inv_norm_43;
    float y_41 = _S5412 * inv_norm_43;
    float z_42 = _S5413 * inv_norm_43;
    float _S5414 = - y_41;
    int pair_15 = int((I64_min((pair_pitch_21), (1LL))));
    longlong pitch_15 = pair_pitch_21 + longlong(int(1) - pair_15);
    longlong _S5415 = base_21 + longlong(int(0) >> pair_15) * pitch_15 + longlong(int(0) & pair_15);
    longlong _S5416 = base_21 + longlong(int(1) >> pair_15) * pitch_15 + longlong(int(1) & pair_15);
    longlong _S5417 = base_21 + longlong(int(2) >> pair_15) * pitch_15 + longlong(int(2) & pair_15);
    longlong _S5418 = _S5415 / bounds_stride_21;
    float2  mm0_345 = *(bounds_21 + int(_S5418));
    longlong _S5419 = _S5416 / bounds_stride_21;
    float2  mm1_345 = *(bounds_21 + int(_S5419));
    longlong _S5420 = _S5417 / bounds_stride_21;
    float2  * _S5421 = bounds_21 + int(_S5420);
    float _S5422 = mm0_345.x;
    float _S5423 = mm1_345.x;
    float _S5424 = (*_S5421).x;
    float3  _S5425 = make_float3 (_S5414) * make_float3 (_S5422 + (mm0_345.y - _S5422) * (float(*(packed_21 + _S5415)) * 0.00001525902189314f), _S5423 + (mm1_345.y - _S5423) * (float(*(packed_21 + _S5416)) * 0.00001525902189314f), _S5424 + ((*_S5421).y - _S5424) * (float(*(packed_21 + _S5417)) * 0.00001525902189314f));
    longlong _S5426 = base_21 + longlong(int(3) >> pair_15) * pitch_15 + longlong(int(3) & pair_15);
    longlong _S5427 = base_21 + longlong(int(4) >> pair_15) * pitch_15 + longlong(int(4) & pair_15);
    longlong _S5428 = base_21 + longlong(int(5) >> pair_15) * pitch_15 + longlong(int(5) & pair_15);
    longlong _S5429 = _S5426 / bounds_stride_21;
    float2  mm0_346 = *(bounds_21 + int(_S5429));
    longlong _S5430 = _S5427 / bounds_stride_21;
    float2  mm1_346 = *(bounds_21 + int(_S5430));
    longlong _S5431 = _S5428 / bounds_stride_21;
    float2  * _S5432 = bounds_21 + int(_S5431);
    float _S5433 = mm0_346.x;
    float _S5434 = mm1_346.x;
    float _S5435 = (*_S5432).x;
    float3  _S5436 = _S5425 + make_float3 (z_42) * make_float3 (_S5433 + (mm0_346.y - _S5433) * (float(*(packed_21 + _S5426)) * 0.00001525902189314f), _S5434 + (mm1_346.y - _S5434) * (float(*(packed_21 + _S5427)) * 0.00001525902189314f), _S5435 + ((*_S5432).y - _S5435) * (float(*(packed_21 + _S5428)) * 0.00001525902189314f));
    longlong _S5437 = base_21 + longlong(int(6) >> pair_15) * pitch_15 + longlong(int(6) & pair_15);
    longlong _S5438 = base_21 + longlong(int(7) >> pair_15) * pitch_15 + longlong(int(7) & pair_15);
    longlong _S5439 = base_21 + longlong(int(8) >> pair_15) * pitch_15 + longlong(int(8) & pair_15);
    longlong _S5440 = _S5437 / bounds_stride_21;
    float2  mm0_347 = *(bounds_21 + int(_S5440));
    longlong _S5441 = _S5438 / bounds_stride_21;
    float2  mm1_347 = *(bounds_21 + int(_S5441));
    longlong _S5442 = _S5439 / bounds_stride_21;
    float2  * _S5443 = bounds_21 + int(_S5442);
    float _S5444 = mm0_347.x;
    float _S5445 = mm1_347.x;
    float _S5446 = (*_S5443).x;
    float3  colors_58 = colors_57 + make_float3 (0.48860251903533936f) * (_S5436 - make_float3 (x_45) * make_float3 (_S5444 + (mm0_347.y - _S5444) * (float(*(packed_21 + _S5437)) * 0.00001525902189314f), _S5445 + (mm1_347.y - _S5445) * (float(*(packed_21 + _S5438)) * 0.00001525902189314f), _S5446 + ((*_S5443).y - _S5446) * (float(*(packed_21 + _S5439)) * 0.00001525902189314f)));
    float fTmp0B_31 = -1.09254848957061768f * z_42;
    float pSH6_27 = 0.94617468118667603f * (z_42 * z_42) - 0.31539157032966614f;
    float pSH7_24 = fTmp0B_31 * x_45;
    float pSH5_24 = fTmp0B_31 * y_41;
    float pSH8_24 = 0.54627424478530884f * (x_45 * x_45 - y_41 * y_41);
    float pSH4_24 = 0.54627424478530884f * (2.0f * x_45 * y_41);
    longlong _S5447 = base_21 + longlong(int(9) >> pair_15) * pitch_15 + longlong(int(9) & pair_15);
    longlong _S5448 = base_21 + longlong(int(10) >> pair_15) * pitch_15 + longlong(int(10) & pair_15);
    longlong _S5449 = base_21 + longlong(int(11) >> pair_15) * pitch_15 + longlong(int(11) & pair_15);
    longlong _S5450 = _S5447 / bounds_stride_21;
    float2  mm0_348 = *(bounds_21 + int(_S5450));
    longlong _S5451 = _S5448 / bounds_stride_21;
    float2  mm1_348 = *(bounds_21 + int(_S5451));
    longlong _S5452 = _S5449 / bounds_stride_21;
    float2  * _S5453 = bounds_21 + int(_S5452);
    float _S5454 = mm0_348.x;
    float _S5455 = mm1_348.x;
    float _S5456 = (*_S5453).x;
    float3  _S5457 = make_float3 (pSH4_24) * make_float3 (_S5454 + (mm0_348.y - _S5454) * (float(*(packed_21 + _S5447)) * 0.00001525902189314f), _S5455 + (mm1_348.y - _S5455) * (float(*(packed_21 + _S5448)) * 0.00001525902189314f), _S5456 + ((*_S5453).y - _S5456) * (float(*(packed_21 + _S5449)) * 0.00001525902189314f));
    longlong _S5458 = base_21 + longlong(int(12) >> pair_15) * pitch_15 + longlong(int(12) & pair_15);
    longlong _S5459 = base_21 + longlong(int(13) >> pair_15) * pitch_15 + longlong(int(13) & pair_15);
    longlong _S5460 = base_21 + longlong(int(14) >> pair_15) * pitch_15 + longlong(int(14) & pair_15);
    longlong _S5461 = _S5458 / bounds_stride_21;
    float2  mm0_349 = *(bounds_21 + int(_S5461));
    longlong _S5462 = _S5459 / bounds_stride_21;
    float2  mm1_349 = *(bounds_21 + int(_S5462));
    longlong _S5463 = _S5460 / bounds_stride_21;
    float2  * _S5464 = bounds_21 + int(_S5463);
    float _S5465 = mm0_349.x;
    float _S5466 = mm1_349.x;
    float _S5467 = (*_S5464).x;
    float3  _S5468 = _S5457 + make_float3 (pSH5_24) * make_float3 (_S5465 + (mm0_349.y - _S5465) * (float(*(packed_21 + _S5458)) * 0.00001525902189314f), _S5466 + (mm1_349.y - _S5466) * (float(*(packed_21 + _S5459)) * 0.00001525902189314f), _S5467 + ((*_S5464).y - _S5467) * (float(*(packed_21 + _S5460)) * 0.00001525902189314f));
    longlong _S5469 = base_21 + longlong(int(15) >> pair_15) * pitch_15 + longlong(int(15) & pair_15);
    longlong _S5470 = base_21 + longlong(int(16) >> pair_15) * pitch_15 + longlong(int(16) & pair_15);
    longlong _S5471 = base_21 + longlong(int(17) >> pair_15) * pitch_15 + longlong(int(17) & pair_15);
    longlong _S5472 = _S5469 / bounds_stride_21;
    float2  mm0_350 = *(bounds_21 + int(_S5472));
    longlong _S5473 = _S5470 / bounds_stride_21;
    float2  mm1_350 = *(bounds_21 + int(_S5473));
    longlong _S5474 = _S5471 / bounds_stride_21;
    float2  * _S5475 = bounds_21 + int(_S5474);
    float _S5476 = mm0_350.x;
    float _S5477 = mm1_350.x;
    float _S5478 = (*_S5475).x;
    float3  _S5479 = _S5468 + make_float3 (pSH6_27) * make_float3 (_S5476 + (mm0_350.y - _S5476) * (float(*(packed_21 + _S5469)) * 0.00001525902189314f), _S5477 + (mm1_350.y - _S5477) * (float(*(packed_21 + _S5470)) * 0.00001525902189314f), _S5478 + ((*_S5475).y - _S5478) * (float(*(packed_21 + _S5471)) * 0.00001525902189314f));
    longlong _S5480 = base_21 + longlong(int(18) >> pair_15) * pitch_15 + longlong(int(18) & pair_15);
    longlong _S5481 = base_21 + longlong(int(19) >> pair_15) * pitch_15 + longlong(int(19) & pair_15);
    longlong _S5482 = base_21 + longlong(int(20) >> pair_15) * pitch_15 + longlong(int(20) & pair_15);
    longlong _S5483 = _S5480 / bounds_stride_21;
    float2  mm0_351 = *(bounds_21 + int(_S5483));
    longlong _S5484 = _S5481 / bounds_stride_21;
    float2  mm1_351 = *(bounds_21 + int(_S5484));
    longlong _S5485 = _S5482 / bounds_stride_21;
    float2  * _S5486 = bounds_21 + int(_S5485);
    float _S5487 = mm0_351.x;
    float _S5488 = mm1_351.x;
    float _S5489 = (*_S5486).x;
    float3  _S5490 = _S5479 + make_float3 (pSH7_24) * make_float3 (_S5487 + (mm0_351.y - _S5487) * (float(*(packed_21 + _S5480)) * 0.00001525902189314f), _S5488 + (mm1_351.y - _S5488) * (float(*(packed_21 + _S5481)) * 0.00001525902189314f), _S5489 + ((*_S5486).y - _S5489) * (float(*(packed_21 + _S5482)) * 0.00001525902189314f));
    longlong _S5491 = base_21 + longlong(int(21) >> pair_15) * pitch_15 + longlong(int(21) & pair_15);
    longlong _S5492 = base_21 + longlong(int(22) >> pair_15) * pitch_15 + longlong(int(22) & pair_15);
    longlong _S5493 = base_21 + longlong(int(23) >> pair_15) * pitch_15 + longlong(int(23) & pair_15);
    longlong _S5494 = _S5491 / bounds_stride_21;
    float2  mm0_352 = *(bounds_21 + int(_S5494));
    longlong _S5495 = _S5492 / bounds_stride_21;
    float2  mm1_352 = *(bounds_21 + int(_S5495));
    longlong _S5496 = _S5493 / bounds_stride_21;
    float2  * _S5497 = bounds_21 + int(_S5496);
    float _S5498 = mm0_352.x;
    float _S5499 = mm1_352.x;
    float _S5500 = (*_S5497).x;
    return max_0(colors_58 + (_S5490 + make_float3 (pSH8_24) * make_float3 (_S5498 + (mm0_352.y - _S5498) * (float(*(packed_21 + _S5491)) * 0.00001525902189314f), _S5499 + (mm1_352.y - _S5499) * (float(*(packed_21 + _S5492)) * 0.00001525902189314f), _S5500 + ((*_S5497).y - _S5500) * (float(*(packed_21 + _S5493)) * 0.00001525902189314f))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh2_to_color_q16_vjp_inplace(float3  mean_52, Matrix<float, 3, 3>  R_52, float3  t_52, float3  coeff_dc_57, ushort * packed_22, float2  * bounds_22, longlong base_22, longlong bounds_stride_22, longlong pair_pitch_22, float3  v_colors_35, float3  * v_coeff_dc_34, float3  * v_coeffs_34, float3  * v_mean_34, Matrix<float, 3, 3>  * v_R_34, float3  * v_t_34)
{
    Matrix<float, 3, 3>  _S5501 = transpose_0(R_52);
    float3  _S5502 = mean_52 + mul_0(_S5501, t_52);
    float3  colors_59 = make_float3 (0.282094806432724f) * coeff_dc_57;
    float _S5503 = _S5502.x;
    float _S5504 = _S5502.y;
    float _S5505 = _S5502.z;
    float inv_norm_44 = (F32_rsqrt((_S5503 * _S5503 + _S5504 * _S5504 + _S5505 * _S5505)));
    float x_46 = _S5503 * inv_norm_44;
    float y_42 = _S5504 * inv_norm_44;
    float z_43 = _S5505 * inv_norm_44;
    float _S5506 = - y_42;
    int pair_16 = int((I64_min((pair_pitch_22), (1LL))));
    longlong pitch_16 = pair_pitch_22 + longlong(int(1) - pair_16);
    longlong _S5507 = base_22 + longlong(int(0) >> pair_16) * pitch_16 + longlong(int(0) & pair_16);
    longlong _S5508 = base_22 + longlong(int(1) >> pair_16) * pitch_16 + longlong(int(1) & pair_16);
    longlong _S5509 = base_22 + longlong(int(2) >> pair_16) * pitch_16 + longlong(int(2) & pair_16);
    longlong _S5510 = _S5507 / bounds_stride_22;
    float2  mm0_353 = *(bounds_22 + int(_S5510));
    longlong _S5511 = _S5508 / bounds_stride_22;
    float2  mm1_353 = *(bounds_22 + int(_S5511));
    longlong _S5512 = _S5509 / bounds_stride_22;
    float2  * _S5513 = bounds_22 + int(_S5512);
    float _S5514 = mm0_353.x;
    ushort * _S5515 = packed_22 + _S5507;
    float _S5516 = mm1_353.x;
    ushort * _S5517 = packed_22 + _S5508;
    float _S5518 = (*_S5513).x;
    ushort * _S5519 = packed_22 + _S5509;
    float3  _S5520 = make_float3 (_S5506) * make_float3 (_S5514 + (mm0_353.y - _S5514) * (float(*_S5515) * 0.00001525902189314f), _S5516 + (mm1_353.y - _S5516) * (float(*_S5517) * 0.00001525902189314f), _S5518 + ((*_S5513).y - _S5518) * (float(*_S5519) * 0.00001525902189314f));
    longlong _S5521 = base_22 + longlong(int(3) >> pair_16) * pitch_16 + longlong(int(3) & pair_16);
    longlong _S5522 = base_22 + longlong(int(4) >> pair_16) * pitch_16 + longlong(int(4) & pair_16);
    longlong _S5523 = base_22 + longlong(int(5) >> pair_16) * pitch_16 + longlong(int(5) & pair_16);
    longlong _S5524 = _S5521 / bounds_stride_22;
    float2  mm0_354 = *(bounds_22 + int(_S5524));
    longlong _S5525 = _S5522 / bounds_stride_22;
    float2  mm1_354 = *(bounds_22 + int(_S5525));
    longlong _S5526 = _S5523 / bounds_stride_22;
    float2  * _S5527 = bounds_22 + int(_S5526);
    float _S5528 = mm0_354.x;
    ushort * _S5529 = packed_22 + _S5521;
    float _S5530 = mm1_354.x;
    ushort * _S5531 = packed_22 + _S5522;
    float _S5532 = (*_S5527).x;
    ushort * _S5533 = packed_22 + _S5523;
    float3  _S5534 = _S5520 + make_float3 (z_43) * make_float3 (_S5528 + (mm0_354.y - _S5528) * (float(*_S5529) * 0.00001525902189314f), _S5530 + (mm1_354.y - _S5530) * (float(*_S5531) * 0.00001525902189314f), _S5532 + ((*_S5527).y - _S5532) * (float(*_S5533) * 0.00001525902189314f));
    longlong _S5535 = base_22 + longlong(int(6) >> pair_16) * pitch_16 + longlong(int(6) & pair_16);
    longlong _S5536 = base_22 + longlong(int(7) >> pair_16) * pitch_16 + longlong(int(7) & pair_16);
    longlong _S5537 = base_22 + longlong(int(8) >> pair_16) * pitch_16 + longlong(int(8) & pair_16);
    longlong _S5538 = _S5535 / bounds_stride_22;
    float2  mm0_355 = *(bounds_22 + int(_S5538));
    longlong _S5539 = _S5536 / bounds_stride_22;
    float2  mm1_355 = *(bounds_22 + int(_S5539));
    longlong _S5540 = _S5537 / bounds_stride_22;
    float2  * _S5541 = bounds_22 + int(_S5540);
    float _S5542 = mm0_355.x;
    ushort * _S5543 = packed_22 + _S5535;
    float _S5544 = mm1_355.x;
    ushort * _S5545 = packed_22 + _S5536;
    float _S5546 = (*_S5541).x;
    ushort * _S5547 = packed_22 + _S5537;
    float3  colors_60 = colors_59 + make_float3 (0.48860251903533936f) * (_S5534 - make_float3 (x_46) * make_float3 (_S5542 + (mm0_355.y - _S5542) * (float(*_S5543) * 0.00001525902189314f), _S5544 + (mm1_355.y - _S5544) * (float(*_S5545) * 0.00001525902189314f), _S5546 + ((*_S5541).y - _S5546) * (float(*_S5547) * 0.00001525902189314f)));
    float fTmp0B_32 = -1.09254848957061768f * z_43;
    float _S5548 = 2.0f * x_46;
    float pSH6_28 = 0.94617468118667603f * (z_43 * z_43) - 0.31539157032966614f;
    float pSH7_25 = fTmp0B_32 * x_46;
    float pSH5_25 = fTmp0B_32 * y_42;
    float pSH8_25 = 0.54627424478530884f * (x_46 * x_46 - y_42 * y_42);
    float pSH4_25 = 0.54627424478530884f * (_S5548 * y_42);
    longlong _S5549 = base_22 + longlong(int(9) >> pair_16) * pitch_16 + longlong(int(9) & pair_16);
    longlong _S5550 = base_22 + longlong(int(10) >> pair_16) * pitch_16 + longlong(int(10) & pair_16);
    longlong _S5551 = base_22 + longlong(int(11) >> pair_16) * pitch_16 + longlong(int(11) & pair_16);
    longlong _S5552 = _S5549 / bounds_stride_22;
    float2  mm0_356 = *(bounds_22 + int(_S5552));
    longlong _S5553 = _S5550 / bounds_stride_22;
    float2  mm1_356 = *(bounds_22 + int(_S5553));
    longlong _S5554 = _S5551 / bounds_stride_22;
    float2  * _S5555 = bounds_22 + int(_S5554);
    float _S5556 = mm0_356.x;
    ushort * _S5557 = packed_22 + _S5549;
    float _S5558 = mm1_356.x;
    ushort * _S5559 = packed_22 + _S5550;
    float _S5560 = (*_S5555).x;
    ushort * _S5561 = packed_22 + _S5551;
    float3  _S5562 = make_float3 (pSH4_25) * make_float3 (_S5556 + (mm0_356.y - _S5556) * (float(*_S5557) * 0.00001525902189314f), _S5558 + (mm1_356.y - _S5558) * (float(*_S5559) * 0.00001525902189314f), _S5560 + ((*_S5555).y - _S5560) * (float(*_S5561) * 0.00001525902189314f));
    longlong _S5563 = base_22 + longlong(int(12) >> pair_16) * pitch_16 + longlong(int(12) & pair_16);
    longlong _S5564 = base_22 + longlong(int(13) >> pair_16) * pitch_16 + longlong(int(13) & pair_16);
    longlong _S5565 = base_22 + longlong(int(14) >> pair_16) * pitch_16 + longlong(int(14) & pair_16);
    longlong _S5566 = _S5563 / bounds_stride_22;
    float2  mm0_357 = *(bounds_22 + int(_S5566));
    longlong _S5567 = _S5564 / bounds_stride_22;
    float2  mm1_357 = *(bounds_22 + int(_S5567));
    longlong _S5568 = _S5565 / bounds_stride_22;
    float2  * _S5569 = bounds_22 + int(_S5568);
    float _S5570 = mm0_357.x;
    ushort * _S5571 = packed_22 + _S5563;
    float _S5572 = mm1_357.x;
    ushort * _S5573 = packed_22 + _S5564;
    float _S5574 = (*_S5569).x;
    ushort * _S5575 = packed_22 + _S5565;
    float3  _S5576 = _S5562 + make_float3 (pSH5_25) * make_float3 (_S5570 + (mm0_357.y - _S5570) * (float(*_S5571) * 0.00001525902189314f), _S5572 + (mm1_357.y - _S5572) * (float(*_S5573) * 0.00001525902189314f), _S5574 + ((*_S5569).y - _S5574) * (float(*_S5575) * 0.00001525902189314f));
    longlong _S5577 = base_22 + longlong(int(15) >> pair_16) * pitch_16 + longlong(int(15) & pair_16);
    longlong _S5578 = base_22 + longlong(int(16) >> pair_16) * pitch_16 + longlong(int(16) & pair_16);
    longlong _S5579 = base_22 + longlong(int(17) >> pair_16) * pitch_16 + longlong(int(17) & pair_16);
    longlong _S5580 = _S5577 / bounds_stride_22;
    float2  mm0_358 = *(bounds_22 + int(_S5580));
    longlong _S5581 = _S5578 / bounds_stride_22;
    float2  mm1_358 = *(bounds_22 + int(_S5581));
    longlong _S5582 = _S5579 / bounds_stride_22;
    float2  * _S5583 = bounds_22 + int(_S5582);
    float _S5584 = mm0_358.x;
    ushort * _S5585 = packed_22 + _S5577;
    float _S5586 = mm1_358.x;
    ushort * _S5587 = packed_22 + _S5578;
    float _S5588 = (*_S5583).x;
    ushort * _S5589 = packed_22 + _S5579;
    float3  _S5590 = _S5576 + make_float3 (pSH6_28) * make_float3 (_S5584 + (mm0_358.y - _S5584) * (float(*_S5585) * 0.00001525902189314f), _S5586 + (mm1_358.y - _S5586) * (float(*_S5587) * 0.00001525902189314f), _S5588 + ((*_S5583).y - _S5588) * (float(*_S5589) * 0.00001525902189314f));
    longlong _S5591 = base_22 + longlong(int(18) >> pair_16) * pitch_16 + longlong(int(18) & pair_16);
    longlong _S5592 = base_22 + longlong(int(19) >> pair_16) * pitch_16 + longlong(int(19) & pair_16);
    longlong _S5593 = base_22 + longlong(int(20) >> pair_16) * pitch_16 + longlong(int(20) & pair_16);
    longlong _S5594 = _S5591 / bounds_stride_22;
    float2  mm0_359 = *(bounds_22 + int(_S5594));
    longlong _S5595 = _S5592 / bounds_stride_22;
    float2  mm1_359 = *(bounds_22 + int(_S5595));
    longlong _S5596 = _S5593 / bounds_stride_22;
    float2  * _S5597 = bounds_22 + int(_S5596);
    float _S5598 = mm0_359.x;
    ushort * _S5599 = packed_22 + _S5591;
    float _S5600 = mm1_359.x;
    ushort * _S5601 = packed_22 + _S5592;
    float _S5602 = (*_S5597).x;
    ushort * _S5603 = packed_22 + _S5593;
    float3  _S5604 = _S5590 + make_float3 (pSH7_25) * make_float3 (_S5598 + (mm0_359.y - _S5598) * (float(*_S5599) * 0.00001525902189314f), _S5600 + (mm1_359.y - _S5600) * (float(*_S5601) * 0.00001525902189314f), _S5602 + ((*_S5597).y - _S5602) * (float(*_S5603) * 0.00001525902189314f));
    longlong _S5605 = base_22 + longlong(int(21) >> pair_16) * pitch_16 + longlong(int(21) & pair_16);
    longlong _S5606 = base_22 + longlong(int(22) >> pair_16) * pitch_16 + longlong(int(22) & pair_16);
    longlong _S5607 = base_22 + longlong(int(23) >> pair_16) * pitch_16 + longlong(int(23) & pair_16);
    longlong _S5608 = _S5605 / bounds_stride_22;
    float2  mm0_360 = *(bounds_22 + int(_S5608));
    longlong _S5609 = _S5606 / bounds_stride_22;
    float2  mm1_360 = *(bounds_22 + int(_S5609));
    longlong _S5610 = _S5607 / bounds_stride_22;
    float2  * _S5611 = bounds_22 + int(_S5610);
    float _S5612 = mm0_360.x;
    ushort * _S5613 = packed_22 + _S5605;
    float _S5614 = mm1_360.x;
    ushort * _S5615 = packed_22 + _S5606;
    float _S5616 = (*_S5611).x;
    ushort * _S5617 = packed_22 + _S5607;
    float3  colors_61 = colors_60 + (_S5604 + make_float3 (pSH8_25) * make_float3 (_S5612 + (mm0_360.y - _S5612) * (float(*_S5613) * 0.00001525902189314f), _S5614 + (mm1_360.y - _S5614) * (float(*_S5615) * 0.00001525902189314f), _S5616 + ((*_S5611).y - _S5616) * (float(*_S5617) * 0.00001525902189314f)));
    float3  _S5618 = v_colors_35 * make_float3 (float((colors_61.x) >= -0.5f), float((colors_61.y) >= -0.5f), float((colors_61.z) >= -0.5f));
    *v_coeff_dc_34 = *v_coeff_dc_34 + make_float3 (0.282094806432724f) * _S5618;
    float3  v_viewdir_76 = {};
    float3  * _S5619 = v_coeffs_34 + int(0);
    *_S5619 = *_S5619 + make_float3 (-0.48860251903533936f * y_42) * _S5618;
    float3  * _S5620 = v_coeffs_34 + int(1);
    *_S5620 = *_S5620 + make_float3 (0.48860251903533936f * z_43) * _S5618;
    float3  * _S5621 = v_coeffs_34 + int(2);
    *_S5621 = *_S5621 + make_float3 (-0.48860251903533936f * x_46) * _S5618;
    longlong _S5622 = _S5535 / bounds_stride_22;
    float2  mm0_361 = *(bounds_22 + int(_S5622));
    longlong _S5623 = _S5536 / bounds_stride_22;
    float2  mm1_361 = *(bounds_22 + int(_S5623));
    longlong _S5624 = _S5537 / bounds_stride_22;
    float2  * _S5625 = bounds_22 + int(_S5624);
    float _S5626 = mm0_361.x;
    float _S5627 = mm1_361.x;
    float _S5628 = (*_S5625).x;
    float _S5629 = -0.48860251903533936f * dot_0(make_float3 (_S5626 + (mm0_361.y - _S5626) * (float(*_S5543) * 0.00001525902189314f), _S5627 + (mm1_361.y - _S5627) * (float(*_S5545) * 0.00001525902189314f), _S5628 + ((*_S5625).y - _S5628) * (float(*_S5547) * 0.00001525902189314f)), _S5618);
    longlong _S5630 = _S5507 / bounds_stride_22;
    float2  mm0_362 = *(bounds_22 + int(_S5630));
    longlong _S5631 = _S5508 / bounds_stride_22;
    float2  mm1_362 = *(bounds_22 + int(_S5631));
    longlong _S5632 = _S5509 / bounds_stride_22;
    float2  * _S5633 = bounds_22 + int(_S5632);
    float _S5634 = mm0_362.x;
    float _S5635 = mm1_362.x;
    float _S5636 = (*_S5633).x;
    float _S5637 = -0.48860251903533936f * dot_0(make_float3 (_S5634 + (mm0_362.y - _S5634) * (float(*_S5515) * 0.00001525902189314f), _S5635 + (mm1_362.y - _S5635) * (float(*_S5517) * 0.00001525902189314f), _S5636 + ((*_S5633).y - _S5636) * (float(*_S5519) * 0.00001525902189314f)), _S5618);
    longlong _S5638 = _S5521 / bounds_stride_22;
    float2  mm0_363 = *(bounds_22 + int(_S5638));
    longlong _S5639 = _S5522 / bounds_stride_22;
    float2  mm1_363 = *(bounds_22 + int(_S5639));
    longlong _S5640 = _S5523 / bounds_stride_22;
    float2  * _S5641 = bounds_22 + int(_S5640);
    float _S5642 = mm0_363.x;
    float _S5643 = mm1_363.x;
    float _S5644 = (*_S5641).x;
    float _S5645 = 0.48860251903533936f * dot_0(make_float3 (_S5642 + (mm0_363.y - _S5642) * (float(*_S5529) * 0.00001525902189314f), _S5643 + (mm1_363.y - _S5643) * (float(*_S5531) * 0.00001525902189314f), _S5644 + ((*_S5641).y - _S5644) * (float(*_S5533) * 0.00001525902189314f)), _S5618);
    float3  * _S5646 = v_coeffs_34 + int(3);
    *_S5646 = *_S5646 + make_float3 (pSH4_25) * _S5618;
    float3  * _S5647 = v_coeffs_34 + int(4);
    *_S5647 = *_S5647 + make_float3 (pSH5_25) * _S5618;
    float3  * _S5648 = v_coeffs_34 + int(5);
    *_S5648 = *_S5648 + make_float3 (pSH6_28) * _S5618;
    float3  * _S5649 = v_coeffs_34 + int(6);
    *_S5649 = *_S5649 + make_float3 (pSH7_25) * _S5618;
    float3  * _S5650 = v_coeffs_34 + int(7);
    *_S5650 = *_S5650 + make_float3 (pSH8_25) * _S5618;
    float pSH6_z_14 = 1.89234936237335205f * z_43;
    float pSH7_z_12 = -1.09254848957061768f * x_46;
    float pSH5_z_12 = -1.09254848957061768f * y_42;
    float pSH8_x_18 = 0.54627424478530884f * _S5548;
    float pSH8_y_12 = 0.54627424478530884f * (-2.0f * y_42);
    float pSH4_x_12 = 0.54627424478530884f * (2.0f * y_42);
    longlong _S5651 = _S5549 / bounds_stride_22;
    float2  mm0_364 = *(bounds_22 + int(_S5651));
    longlong _S5652 = _S5550 / bounds_stride_22;
    float2  mm1_364 = *(bounds_22 + int(_S5652));
    longlong _S5653 = _S5551 / bounds_stride_22;
    float2  * _S5654 = bounds_22 + int(_S5653);
    float _S5655 = mm0_364.x;
    float _S5656 = mm1_364.x;
    float _S5657 = (*_S5654).x;
    float3  _S5658 = make_float3 (pSH4_x_12) * make_float3 (_S5655 + (mm0_364.y - _S5655) * (float(*_S5557) * 0.00001525902189314f), _S5656 + (mm1_364.y - _S5656) * (float(*_S5559) * 0.00001525902189314f), _S5657 + ((*_S5654).y - _S5657) * (float(*_S5561) * 0.00001525902189314f));
    longlong _S5659 = _S5605 / bounds_stride_22;
    float2  mm0_365 = *(bounds_22 + int(_S5659));
    longlong _S5660 = _S5606 / bounds_stride_22;
    float2  mm1_365 = *(bounds_22 + int(_S5660));
    longlong _S5661 = _S5607 / bounds_stride_22;
    float2  * _S5662 = bounds_22 + int(_S5661);
    float _S5663 = mm0_365.x;
    float _S5664 = mm1_365.x;
    float _S5665 = (*_S5662).x;
    float3  _S5666 = _S5658 + make_float3 (pSH8_x_18) * make_float3 (_S5663 + (mm0_365.y - _S5663) * (float(*_S5613) * 0.00001525902189314f), _S5664 + (mm1_365.y - _S5664) * (float(*_S5615) * 0.00001525902189314f), _S5665 + ((*_S5662).y - _S5665) * (float(*_S5617) * 0.00001525902189314f));
    longlong _S5667 = _S5591 / bounds_stride_22;
    float2  mm0_366 = *(bounds_22 + int(_S5667));
    longlong _S5668 = _S5592 / bounds_stride_22;
    float2  mm1_366 = *(bounds_22 + int(_S5668));
    longlong _S5669 = _S5593 / bounds_stride_22;
    float2  * _S5670 = bounds_22 + int(_S5669);
    float _S5671 = mm0_366.x;
    float _S5672 = mm1_366.x;
    float _S5673 = (*_S5670).x;
    float v_x_36 = _S5629 + dot_0(_S5618, _S5666 + make_float3 (fTmp0B_32) * make_float3 (_S5671 + (mm0_366.y - _S5671) * (float(*_S5599) * 0.00001525902189314f), _S5672 + (mm1_366.y - _S5672) * (float(*_S5601) * 0.00001525902189314f), _S5673 + ((*_S5670).y - _S5673) * (float(*_S5603) * 0.00001525902189314f)));
    longlong _S5674 = _S5549 / bounds_stride_22;
    float2  mm0_367 = *(bounds_22 + int(_S5674));
    longlong _S5675 = _S5550 / bounds_stride_22;
    float2  mm1_367 = *(bounds_22 + int(_S5675));
    longlong _S5676 = _S5551 / bounds_stride_22;
    float2  * _S5677 = bounds_22 + int(_S5676);
    float _S5678 = mm0_367.x;
    float _S5679 = mm1_367.x;
    float _S5680 = (*_S5677).x;
    float3  _S5681 = make_float3 (pSH8_x_18) * make_float3 (_S5678 + (mm0_367.y - _S5678) * (float(*_S5557) * 0.00001525902189314f), _S5679 + (mm1_367.y - _S5679) * (float(*_S5559) * 0.00001525902189314f), _S5680 + ((*_S5677).y - _S5680) * (float(*_S5561) * 0.00001525902189314f));
    longlong _S5682 = _S5605 / bounds_stride_22;
    float2  mm0_368 = *(bounds_22 + int(_S5682));
    longlong _S5683 = _S5606 / bounds_stride_22;
    float2  mm1_368 = *(bounds_22 + int(_S5683));
    longlong _S5684 = _S5607 / bounds_stride_22;
    float2  * _S5685 = bounds_22 + int(_S5684);
    float _S5686 = mm0_368.x;
    float _S5687 = mm1_368.x;
    float _S5688 = (*_S5685).x;
    float3  _S5689 = _S5681 + make_float3 (pSH8_y_12) * make_float3 (_S5686 + (mm0_368.y - _S5686) * (float(*_S5613) * 0.00001525902189314f), _S5687 + (mm1_368.y - _S5687) * (float(*_S5615) * 0.00001525902189314f), _S5688 + ((*_S5685).y - _S5688) * (float(*_S5617) * 0.00001525902189314f));
    longlong _S5690 = _S5563 / bounds_stride_22;
    float2  mm0_369 = *(bounds_22 + int(_S5690));
    longlong _S5691 = _S5564 / bounds_stride_22;
    float2  mm1_369 = *(bounds_22 + int(_S5691));
    longlong _S5692 = _S5565 / bounds_stride_22;
    float2  * _S5693 = bounds_22 + int(_S5692);
    float _S5694 = mm0_369.x;
    float _S5695 = mm1_369.x;
    float _S5696 = (*_S5693).x;
    float v_y_36 = _S5637 + dot_0(_S5618, _S5689 + make_float3 (fTmp0B_32) * make_float3 (_S5694 + (mm0_369.y - _S5694) * (float(*_S5571) * 0.00001525902189314f), _S5695 + (mm1_369.y - _S5695) * (float(*_S5573) * 0.00001525902189314f), _S5696 + ((*_S5693).y - _S5696) * (float(*_S5575) * 0.00001525902189314f)));
    longlong _S5697 = _S5577 / bounds_stride_22;
    float2  mm0_370 = *(bounds_22 + int(_S5697));
    longlong _S5698 = _S5578 / bounds_stride_22;
    float2  mm1_370 = *(bounds_22 + int(_S5698));
    longlong _S5699 = _S5579 / bounds_stride_22;
    float2  * _S5700 = bounds_22 + int(_S5699);
    float _S5701 = mm0_370.x;
    float _S5702 = mm1_370.x;
    float _S5703 = (*_S5700).x;
    float3  _S5704 = make_float3 (pSH6_z_14) * make_float3 (_S5701 + (mm0_370.y - _S5701) * (float(*_S5585) * 0.00001525902189314f), _S5702 + (mm1_370.y - _S5702) * (float(*_S5587) * 0.00001525902189314f), _S5703 + ((*_S5700).y - _S5703) * (float(*_S5589) * 0.00001525902189314f));
    longlong _S5705 = _S5591 / bounds_stride_22;
    float2  mm0_371 = *(bounds_22 + int(_S5705));
    longlong _S5706 = _S5592 / bounds_stride_22;
    float2  mm1_371 = *(bounds_22 + int(_S5706));
    longlong _S5707 = _S5593 / bounds_stride_22;
    float2  * _S5708 = bounds_22 + int(_S5707);
    float _S5709 = mm0_371.x;
    float _S5710 = mm1_371.x;
    float _S5711 = (*_S5708).x;
    float3  _S5712 = _S5704 + make_float3 (pSH7_z_12) * make_float3 (_S5709 + (mm0_371.y - _S5709) * (float(*_S5599) * 0.00001525902189314f), _S5710 + (mm1_371.y - _S5710) * (float(*_S5601) * 0.00001525902189314f), _S5711 + ((*_S5708).y - _S5711) * (float(*_S5603) * 0.00001525902189314f));
    longlong _S5713 = _S5563 / bounds_stride_22;
    float2  mm0_372 = *(bounds_22 + int(_S5713));
    longlong _S5714 = _S5564 / bounds_stride_22;
    float2  mm1_372 = *(bounds_22 + int(_S5714));
    longlong _S5715 = _S5565 / bounds_stride_22;
    float2  * _S5716 = bounds_22 + int(_S5715);
    float _S5717 = mm0_372.x;
    float _S5718 = mm1_372.x;
    float _S5719 = (*_S5716).x;
    float3  dir_n_26 = make_float3 (x_46, y_42, z_43);
    float3  v_dir_n_42 = make_float3 (v_x_36, v_y_36, _S5645 + dot_0(_S5618, _S5712 + make_float3 (pSH5_z_12) * make_float3 (_S5717 + (mm0_372.y - _S5717) * (float(*_S5571) * 0.00001525902189314f), _S5718 + (mm1_372.y - _S5718) * (float(*_S5573) * 0.00001525902189314f), _S5719 + ((*_S5716).y - _S5719) * (float(*_S5575) * 0.00001525902189314f))));
    float3  v_viewdir_77 = v_viewdir_76 + (v_dir_n_42 - make_float3 (dot_0(v_dir_n_42, dir_n_26)) * dir_n_26) * make_float3 (inv_norm_44);
    Matrix<float, 3, 3>  _S5720 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S5721;
    (&_S5721)->primal_0 = _S5501;
    (&_S5721)->differential_0 = _S5720;
    float3  _S5722 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S5723;
    (&_S5723)->primal_0 = t_52;
    (&_S5723)->differential_0 = _S5722;
    s_bwd_prop_mul_0(&_S5721, &_S5723, v_viewdir_77);
    Matrix<float, 3, 3>  _S5724 = transpose_0(_S5721.differential_0);
    *v_mean_34 = *v_mean_34 + v_viewdir_77;
    *v_R_34 = *v_R_34 + _S5724;
    *v_t_34 = *v_t_34 + _S5723.differential_0;
    return;
}

inline __device__ void sh2_to_color_q16_vjp_atomic(float3  mean_53, Matrix<float, 3, 3>  R_53, float3  t_53, float3  coeff_dc_58, ushort * packed_23, float2  * bounds_23, longlong base_23, longlong bounds_stride_23, longlong pair_pitch_23, float3  v_colors_36, float3  * v_coeff_dc_35, float3  * v_coeffs_35, float3  * v_mean_35, Matrix<float, 3, 3>  * v_R_35, float3  * v_t_35)
{
    Matrix<float, 3, 3>  _S5725 = transpose_0(R_53);
    float3  _S5726 = mean_53 + mul_0(_S5725, t_53);
    float3  colors_62 = make_float3 (0.282094806432724f) * coeff_dc_58;
    float _S5727 = _S5726.x;
    float _S5728 = _S5726.y;
    float _S5729 = _S5726.z;
    float inv_norm_45 = (F32_rsqrt((_S5727 * _S5727 + _S5728 * _S5728 + _S5729 * _S5729)));
    float x_47 = _S5727 * inv_norm_45;
    float y_43 = _S5728 * inv_norm_45;
    float z_44 = _S5729 * inv_norm_45;
    float _S5730 = - y_43;
    int pair_17 = int((I64_min((pair_pitch_23), (1LL))));
    longlong pitch_17 = pair_pitch_23 + longlong(int(1) - pair_17);
    longlong _S5731 = base_23 + longlong(int(0) >> pair_17) * pitch_17 + longlong(int(0) & pair_17);
    longlong _S5732 = base_23 + longlong(int(1) >> pair_17) * pitch_17 + longlong(int(1) & pair_17);
    longlong _S5733 = base_23 + longlong(int(2) >> pair_17) * pitch_17 + longlong(int(2) & pair_17);
    longlong _S5734 = _S5731 / bounds_stride_23;
    float2  mm0_373 = *(bounds_23 + int(_S5734));
    longlong _S5735 = _S5732 / bounds_stride_23;
    float2  mm1_373 = *(bounds_23 + int(_S5735));
    longlong _S5736 = _S5733 / bounds_stride_23;
    float2  * _S5737 = bounds_23 + int(_S5736);
    float _S5738 = mm0_373.x;
    ushort * _S5739 = packed_23 + _S5731;
    float _S5740 = mm1_373.x;
    ushort * _S5741 = packed_23 + _S5732;
    float _S5742 = (*_S5737).x;
    ushort * _S5743 = packed_23 + _S5733;
    float3  _S5744 = make_float3 (_S5730) * make_float3 (_S5738 + (mm0_373.y - _S5738) * (float(*_S5739) * 0.00001525902189314f), _S5740 + (mm1_373.y - _S5740) * (float(*_S5741) * 0.00001525902189314f), _S5742 + ((*_S5737).y - _S5742) * (float(*_S5743) * 0.00001525902189314f));
    longlong _S5745 = base_23 + longlong(int(3) >> pair_17) * pitch_17 + longlong(int(3) & pair_17);
    longlong _S5746 = base_23 + longlong(int(4) >> pair_17) * pitch_17 + longlong(int(4) & pair_17);
    longlong _S5747 = base_23 + longlong(int(5) >> pair_17) * pitch_17 + longlong(int(5) & pair_17);
    longlong _S5748 = _S5745 / bounds_stride_23;
    float2  mm0_374 = *(bounds_23 + int(_S5748));
    longlong _S5749 = _S5746 / bounds_stride_23;
    float2  mm1_374 = *(bounds_23 + int(_S5749));
    longlong _S5750 = _S5747 / bounds_stride_23;
    float2  * _S5751 = bounds_23 + int(_S5750);
    float _S5752 = mm0_374.x;
    ushort * _S5753 = packed_23 + _S5745;
    float _S5754 = mm1_374.x;
    ushort * _S5755 = packed_23 + _S5746;
    float _S5756 = (*_S5751).x;
    ushort * _S5757 = packed_23 + _S5747;
    float3  _S5758 = _S5744 + make_float3 (z_44) * make_float3 (_S5752 + (mm0_374.y - _S5752) * (float(*_S5753) * 0.00001525902189314f), _S5754 + (mm1_374.y - _S5754) * (float(*_S5755) * 0.00001525902189314f), _S5756 + ((*_S5751).y - _S5756) * (float(*_S5757) * 0.00001525902189314f));
    longlong _S5759 = base_23 + longlong(int(6) >> pair_17) * pitch_17 + longlong(int(6) & pair_17);
    longlong _S5760 = base_23 + longlong(int(7) >> pair_17) * pitch_17 + longlong(int(7) & pair_17);
    longlong _S5761 = base_23 + longlong(int(8) >> pair_17) * pitch_17 + longlong(int(8) & pair_17);
    longlong _S5762 = _S5759 / bounds_stride_23;
    float2  mm0_375 = *(bounds_23 + int(_S5762));
    longlong _S5763 = _S5760 / bounds_stride_23;
    float2  mm1_375 = *(bounds_23 + int(_S5763));
    longlong _S5764 = _S5761 / bounds_stride_23;
    float2  * _S5765 = bounds_23 + int(_S5764);
    float _S5766 = mm0_375.x;
    ushort * _S5767 = packed_23 + _S5759;
    float _S5768 = mm1_375.x;
    ushort * _S5769 = packed_23 + _S5760;
    float _S5770 = (*_S5765).x;
    ushort * _S5771 = packed_23 + _S5761;
    float3  colors_63 = colors_62 + make_float3 (0.48860251903533936f) * (_S5758 - make_float3 (x_47) * make_float3 (_S5766 + (mm0_375.y - _S5766) * (float(*_S5767) * 0.00001525902189314f), _S5768 + (mm1_375.y - _S5768) * (float(*_S5769) * 0.00001525902189314f), _S5770 + ((*_S5765).y - _S5770) * (float(*_S5771) * 0.00001525902189314f)));
    float fTmp0B_33 = -1.09254848957061768f * z_44;
    float _S5772 = 2.0f * x_47;
    float pSH6_29 = 0.94617468118667603f * (z_44 * z_44) - 0.31539157032966614f;
    float pSH7_26 = fTmp0B_33 * x_47;
    float pSH5_26 = fTmp0B_33 * y_43;
    float pSH8_26 = 0.54627424478530884f * (x_47 * x_47 - y_43 * y_43);
    float pSH4_26 = 0.54627424478530884f * (_S5772 * y_43);
    longlong _S5773 = base_23 + longlong(int(9) >> pair_17) * pitch_17 + longlong(int(9) & pair_17);
    longlong _S5774 = base_23 + longlong(int(10) >> pair_17) * pitch_17 + longlong(int(10) & pair_17);
    longlong _S5775 = base_23 + longlong(int(11) >> pair_17) * pitch_17 + longlong(int(11) & pair_17);
    longlong _S5776 = _S5773 / bounds_stride_23;
    float2  mm0_376 = *(bounds_23 + int(_S5776));
    longlong _S5777 = _S5774 / bounds_stride_23;
    float2  mm1_376 = *(bounds_23 + int(_S5777));
    longlong _S5778 = _S5775 / bounds_stride_23;
    float2  * _S5779 = bounds_23 + int(_S5778);
    float _S5780 = mm0_376.x;
    ushort * _S5781 = packed_23 + _S5773;
    float _S5782 = mm1_376.x;
    ushort * _S5783 = packed_23 + _S5774;
    float _S5784 = (*_S5779).x;
    ushort * _S5785 = packed_23 + _S5775;
    float3  _S5786 = make_float3 (pSH4_26) * make_float3 (_S5780 + (mm0_376.y - _S5780) * (float(*_S5781) * 0.00001525902189314f), _S5782 + (mm1_376.y - _S5782) * (float(*_S5783) * 0.00001525902189314f), _S5784 + ((*_S5779).y - _S5784) * (float(*_S5785) * 0.00001525902189314f));
    longlong _S5787 = base_23 + longlong(int(12) >> pair_17) * pitch_17 + longlong(int(12) & pair_17);
    longlong _S5788 = base_23 + longlong(int(13) >> pair_17) * pitch_17 + longlong(int(13) & pair_17);
    longlong _S5789 = base_23 + longlong(int(14) >> pair_17) * pitch_17 + longlong(int(14) & pair_17);
    longlong _S5790 = _S5787 / bounds_stride_23;
    float2  mm0_377 = *(bounds_23 + int(_S5790));
    longlong _S5791 = _S5788 / bounds_stride_23;
    float2  mm1_377 = *(bounds_23 + int(_S5791));
    longlong _S5792 = _S5789 / bounds_stride_23;
    float2  * _S5793 = bounds_23 + int(_S5792);
    float _S5794 = mm0_377.x;
    ushort * _S5795 = packed_23 + _S5787;
    float _S5796 = mm1_377.x;
    ushort * _S5797 = packed_23 + _S5788;
    float _S5798 = (*_S5793).x;
    ushort * _S5799 = packed_23 + _S5789;
    float3  _S5800 = _S5786 + make_float3 (pSH5_26) * make_float3 (_S5794 + (mm0_377.y - _S5794) * (float(*_S5795) * 0.00001525902189314f), _S5796 + (mm1_377.y - _S5796) * (float(*_S5797) * 0.00001525902189314f), _S5798 + ((*_S5793).y - _S5798) * (float(*_S5799) * 0.00001525902189314f));
    longlong _S5801 = base_23 + longlong(int(15) >> pair_17) * pitch_17 + longlong(int(15) & pair_17);
    longlong _S5802 = base_23 + longlong(int(16) >> pair_17) * pitch_17 + longlong(int(16) & pair_17);
    longlong _S5803 = base_23 + longlong(int(17) >> pair_17) * pitch_17 + longlong(int(17) & pair_17);
    longlong _S5804 = _S5801 / bounds_stride_23;
    float2  mm0_378 = *(bounds_23 + int(_S5804));
    longlong _S5805 = _S5802 / bounds_stride_23;
    float2  mm1_378 = *(bounds_23 + int(_S5805));
    longlong _S5806 = _S5803 / bounds_stride_23;
    float2  * _S5807 = bounds_23 + int(_S5806);
    float _S5808 = mm0_378.x;
    ushort * _S5809 = packed_23 + _S5801;
    float _S5810 = mm1_378.x;
    ushort * _S5811 = packed_23 + _S5802;
    float _S5812 = (*_S5807).x;
    ushort * _S5813 = packed_23 + _S5803;
    float3  _S5814 = _S5800 + make_float3 (pSH6_29) * make_float3 (_S5808 + (mm0_378.y - _S5808) * (float(*_S5809) * 0.00001525902189314f), _S5810 + (mm1_378.y - _S5810) * (float(*_S5811) * 0.00001525902189314f), _S5812 + ((*_S5807).y - _S5812) * (float(*_S5813) * 0.00001525902189314f));
    longlong _S5815 = base_23 + longlong(int(18) >> pair_17) * pitch_17 + longlong(int(18) & pair_17);
    longlong _S5816 = base_23 + longlong(int(19) >> pair_17) * pitch_17 + longlong(int(19) & pair_17);
    longlong _S5817 = base_23 + longlong(int(20) >> pair_17) * pitch_17 + longlong(int(20) & pair_17);
    longlong _S5818 = _S5815 / bounds_stride_23;
    float2  mm0_379 = *(bounds_23 + int(_S5818));
    longlong _S5819 = _S5816 / bounds_stride_23;
    float2  mm1_379 = *(bounds_23 + int(_S5819));
    longlong _S5820 = _S5817 / bounds_stride_23;
    float2  * _S5821 = bounds_23 + int(_S5820);
    float _S5822 = mm0_379.x;
    ushort * _S5823 = packed_23 + _S5815;
    float _S5824 = mm1_379.x;
    ushort * _S5825 = packed_23 + _S5816;
    float _S5826 = (*_S5821).x;
    ushort * _S5827 = packed_23 + _S5817;
    float3  _S5828 = _S5814 + make_float3 (pSH7_26) * make_float3 (_S5822 + (mm0_379.y - _S5822) * (float(*_S5823) * 0.00001525902189314f), _S5824 + (mm1_379.y - _S5824) * (float(*_S5825) * 0.00001525902189314f), _S5826 + ((*_S5821).y - _S5826) * (float(*_S5827) * 0.00001525902189314f));
    longlong _S5829 = base_23 + longlong(int(21) >> pair_17) * pitch_17 + longlong(int(21) & pair_17);
    longlong _S5830 = base_23 + longlong(int(22) >> pair_17) * pitch_17 + longlong(int(22) & pair_17);
    longlong _S5831 = base_23 + longlong(int(23) >> pair_17) * pitch_17 + longlong(int(23) & pair_17);
    longlong _S5832 = _S5829 / bounds_stride_23;
    float2  mm0_380 = *(bounds_23 + int(_S5832));
    longlong _S5833 = _S5830 / bounds_stride_23;
    float2  mm1_380 = *(bounds_23 + int(_S5833));
    longlong _S5834 = _S5831 / bounds_stride_23;
    float2  * _S5835 = bounds_23 + int(_S5834);
    float _S5836 = mm0_380.x;
    ushort * _S5837 = packed_23 + _S5829;
    float _S5838 = mm1_380.x;
    ushort * _S5839 = packed_23 + _S5830;
    float _S5840 = (*_S5835).x;
    ushort * _S5841 = packed_23 + _S5831;
    float3  colors_64 = colors_63 + (_S5828 + make_float3 (pSH8_26) * make_float3 (_S5836 + (mm0_380.y - _S5836) * (float(*_S5837) * 0.00001525902189314f), _S5838 + (mm1_380.y - _S5838) * (float(*_S5839) * 0.00001525902189314f), _S5840 + ((*_S5835).y - _S5840) * (float(*_S5841) * 0.00001525902189314f)));
    float3  _S5842 = v_colors_36 * make_float3 (float((colors_64.x) >= -0.5f), float((colors_64.y) >= -0.5f), float((colors_64.z) >= -0.5f));
    *v_coeff_dc_35 = *v_coeff_dc_35 + make_float3 (0.282094806432724f) * _S5842;
    float3  v_viewdir_78 = {};
    float3  temp_253 = make_float3 (-0.48860251903533936f * y_43) * _S5842;
    float _S5843 = dot_0(temp_253, temp_253);
    bool _S5844;
    if((F32_isfinite((_S5843))))
    {
        _S5844 = _S5843 != 0.0f;
    }
    else
    {
        _S5844 = false;
    }
    if(_S5844)
    {
        float3  * _S5845 = v_coeffs_35 + int(0);
        float _S5846 = atomicAdd(&(_S5845->x), temp_253.x);
        float _S5847 = atomicAdd(&(_S5845->y), temp_253.y);
        float _S5848 = atomicAdd(&(_S5845->z), temp_253.z);
    }
    float3  temp_254 = make_float3 (0.48860251903533936f * z_44) * _S5842;
    float _S5849 = dot_0(temp_254, temp_254);
    if((F32_isfinite((_S5849))))
    {
        _S5844 = _S5849 != 0.0f;
    }
    else
    {
        _S5844 = false;
    }
    if(_S5844)
    {
        float3  * _S5850 = v_coeffs_35 + int(1);
        float _S5851 = atomicAdd(&(_S5850->x), temp_254.x);
        float _S5852 = atomicAdd(&(_S5850->y), temp_254.y);
        float _S5853 = atomicAdd(&(_S5850->z), temp_254.z);
    }
    float3  temp_255 = make_float3 (-0.48860251903533936f * x_47) * _S5842;
    float _S5854 = dot_0(temp_255, temp_255);
    if((F32_isfinite((_S5854))))
    {
        _S5844 = _S5854 != 0.0f;
    }
    else
    {
        _S5844 = false;
    }
    if(_S5844)
    {
        float3  * _S5855 = v_coeffs_35 + int(2);
        float _S5856 = atomicAdd(&(_S5855->x), temp_255.x);
        float _S5857 = atomicAdd(&(_S5855->y), temp_255.y);
        float _S5858 = atomicAdd(&(_S5855->z), temp_255.z);
    }
    longlong _S5859 = _S5759 / bounds_stride_23;
    float2  mm0_381 = *(bounds_23 + int(_S5859));
    longlong _S5860 = _S5760 / bounds_stride_23;
    float2  mm1_381 = *(bounds_23 + int(_S5860));
    longlong _S5861 = _S5761 / bounds_stride_23;
    float2  * _S5862 = bounds_23 + int(_S5861);
    float _S5863 = mm0_381.x;
    float _S5864 = mm1_381.x;
    float _S5865 = (*_S5862).x;
    float _S5866 = -0.48860251903533936f * dot_0(make_float3 (_S5863 + (mm0_381.y - _S5863) * (float(*_S5767) * 0.00001525902189314f), _S5864 + (mm1_381.y - _S5864) * (float(*_S5769) * 0.00001525902189314f), _S5865 + ((*_S5862).y - _S5865) * (float(*_S5771) * 0.00001525902189314f)), _S5842);
    longlong _S5867 = _S5731 / bounds_stride_23;
    float2  mm0_382 = *(bounds_23 + int(_S5867));
    longlong _S5868 = _S5732 / bounds_stride_23;
    float2  mm1_382 = *(bounds_23 + int(_S5868));
    longlong _S5869 = _S5733 / bounds_stride_23;
    float2  * _S5870 = bounds_23 + int(_S5869);
    float _S5871 = mm0_382.x;
    float _S5872 = mm1_382.x;
    float _S5873 = (*_S5870).x;
    float _S5874 = -0.48860251903533936f * dot_0(make_float3 (_S5871 + (mm0_382.y - _S5871) * (float(*_S5739) * 0.00001525902189314f), _S5872 + (mm1_382.y - _S5872) * (float(*_S5741) * 0.00001525902189314f), _S5873 + ((*_S5870).y - _S5873) * (float(*_S5743) * 0.00001525902189314f)), _S5842);
    longlong _S5875 = _S5745 / bounds_stride_23;
    float2  mm0_383 = *(bounds_23 + int(_S5875));
    longlong _S5876 = _S5746 / bounds_stride_23;
    float2  mm1_383 = *(bounds_23 + int(_S5876));
    longlong _S5877 = _S5747 / bounds_stride_23;
    float2  * _S5878 = bounds_23 + int(_S5877);
    float _S5879 = mm0_383.x;
    float _S5880 = mm1_383.x;
    float _S5881 = (*_S5878).x;
    float _S5882 = 0.48860251903533936f * dot_0(make_float3 (_S5879 + (mm0_383.y - _S5879) * (float(*_S5753) * 0.00001525902189314f), _S5880 + (mm1_383.y - _S5880) * (float(*_S5755) * 0.00001525902189314f), _S5881 + ((*_S5878).y - _S5881) * (float(*_S5757) * 0.00001525902189314f)), _S5842);
    float3  temp_256 = make_float3 (pSH4_26) * _S5842;
    float _S5883 = dot_0(temp_256, temp_256);
    if((F32_isfinite((_S5883))))
    {
        _S5844 = _S5883 != 0.0f;
    }
    else
    {
        _S5844 = false;
    }
    if(_S5844)
    {
        float3  * _S5884 = v_coeffs_35 + int(3);
        float _S5885 = atomicAdd(&(_S5884->x), temp_256.x);
        float _S5886 = atomicAdd(&(_S5884->y), temp_256.y);
        float _S5887 = atomicAdd(&(_S5884->z), temp_256.z);
    }
    float3  temp_257 = make_float3 (pSH5_26) * _S5842;
    float _S5888 = dot_0(temp_257, temp_257);
    if((F32_isfinite((_S5888))))
    {
        _S5844 = _S5888 != 0.0f;
    }
    else
    {
        _S5844 = false;
    }
    if(_S5844)
    {
        float3  * _S5889 = v_coeffs_35 + int(4);
        float _S5890 = atomicAdd(&(_S5889->x), temp_257.x);
        float _S5891 = atomicAdd(&(_S5889->y), temp_257.y);
        float _S5892 = atomicAdd(&(_S5889->z), temp_257.z);
    }
    float3  temp_258 = make_float3 (pSH6_29) * _S5842;
    float _S5893 = dot_0(temp_258, temp_258);
    if((F32_isfinite((_S5893))))
    {
        _S5844 = _S5893 != 0.0f;
    }
    else
    {
        _S5844 = false;
    }
    if(_S5844)
    {
        float3  * _S5894 = v_coeffs_35 + int(5);
        float _S5895 = atomicAdd(&(_S5894->x), temp_258.x);
        float _S5896 = atomicAdd(&(_S5894->y), temp_258.y);
        float _S5897 = atomicAdd(&(_S5894->z), temp_258.z);
    }
    float3  temp_259 = make_float3 (pSH7_26) * _S5842;
    float _S5898 = dot_0(temp_259, temp_259);
    if((F32_isfinite((_S5898))))
    {
        _S5844 = _S5898 != 0.0f;
    }
    else
    {
        _S5844 = false;
    }
    if(_S5844)
    {
        float3  * _S5899 = v_coeffs_35 + int(6);
        float _S5900 = atomicAdd(&(_S5899->x), temp_259.x);
        float _S5901 = atomicAdd(&(_S5899->y), temp_259.y);
        float _S5902 = atomicAdd(&(_S5899->z), temp_259.z);
    }
    float3  temp_260 = make_float3 (pSH8_26) * _S5842;
    float _S5903 = dot_0(temp_260, temp_260);
    if((F32_isfinite((_S5903))))
    {
        _S5844 = _S5903 != 0.0f;
    }
    else
    {
        _S5844 = false;
    }
    if(_S5844)
    {
        float3  * _S5904 = v_coeffs_35 + int(7);
        float _S5905 = atomicAdd(&(_S5904->x), temp_260.x);
        float _S5906 = atomicAdd(&(_S5904->y), temp_260.y);
        float _S5907 = atomicAdd(&(_S5904->z), temp_260.z);
    }
    float pSH6_z_15 = 1.89234936237335205f * z_44;
    float pSH7_z_13 = -1.09254848957061768f * x_47;
    float pSH5_z_13 = -1.09254848957061768f * y_43;
    float pSH8_x_19 = 0.54627424478530884f * _S5772;
    float pSH8_y_13 = 0.54627424478530884f * (-2.0f * y_43);
    float pSH4_x_13 = 0.54627424478530884f * (2.0f * y_43);
    longlong _S5908 = _S5773 / bounds_stride_23;
    float2  mm0_384 = *(bounds_23 + int(_S5908));
    longlong _S5909 = _S5774 / bounds_stride_23;
    float2  mm1_384 = *(bounds_23 + int(_S5909));
    longlong _S5910 = _S5775 / bounds_stride_23;
    float2  * _S5911 = bounds_23 + int(_S5910);
    float _S5912 = mm0_384.x;
    float _S5913 = mm1_384.x;
    float _S5914 = (*_S5911).x;
    float3  _S5915 = make_float3 (pSH4_x_13) * make_float3 (_S5912 + (mm0_384.y - _S5912) * (float(*_S5781) * 0.00001525902189314f), _S5913 + (mm1_384.y - _S5913) * (float(*_S5783) * 0.00001525902189314f), _S5914 + ((*_S5911).y - _S5914) * (float(*_S5785) * 0.00001525902189314f));
    longlong _S5916 = _S5829 / bounds_stride_23;
    float2  mm0_385 = *(bounds_23 + int(_S5916));
    longlong _S5917 = _S5830 / bounds_stride_23;
    float2  mm1_385 = *(bounds_23 + int(_S5917));
    longlong _S5918 = _S5831 / bounds_stride_23;
    float2  * _S5919 = bounds_23 + int(_S5918);
    float _S5920 = mm0_385.x;
    float _S5921 = mm1_385.x;
    float _S5922 = (*_S5919).x;
    float3  _S5923 = _S5915 + make_float3 (pSH8_x_19) * make_float3 (_S5920 + (mm0_385.y - _S5920) * (float(*_S5837) * 0.00001525902189314f), _S5921 + (mm1_385.y - _S5921) * (float(*_S5839) * 0.00001525902189314f), _S5922 + ((*_S5919).y - _S5922) * (float(*_S5841) * 0.00001525902189314f));
    longlong _S5924 = _S5815 / bounds_stride_23;
    float2  mm0_386 = *(bounds_23 + int(_S5924));
    longlong _S5925 = _S5816 / bounds_stride_23;
    float2  mm1_386 = *(bounds_23 + int(_S5925));
    longlong _S5926 = _S5817 / bounds_stride_23;
    float2  * _S5927 = bounds_23 + int(_S5926);
    float _S5928 = mm0_386.x;
    float _S5929 = mm1_386.x;
    float _S5930 = (*_S5927).x;
    float v_x_37 = _S5866 + dot_0(_S5842, _S5923 + make_float3 (fTmp0B_33) * make_float3 (_S5928 + (mm0_386.y - _S5928) * (float(*_S5823) * 0.00001525902189314f), _S5929 + (mm1_386.y - _S5929) * (float(*_S5825) * 0.00001525902189314f), _S5930 + ((*_S5927).y - _S5930) * (float(*_S5827) * 0.00001525902189314f)));
    longlong _S5931 = _S5773 / bounds_stride_23;
    float2  mm0_387 = *(bounds_23 + int(_S5931));
    longlong _S5932 = _S5774 / bounds_stride_23;
    float2  mm1_387 = *(bounds_23 + int(_S5932));
    longlong _S5933 = _S5775 / bounds_stride_23;
    float2  * _S5934 = bounds_23 + int(_S5933);
    float _S5935 = mm0_387.x;
    float _S5936 = mm1_387.x;
    float _S5937 = (*_S5934).x;
    float3  _S5938 = make_float3 (pSH8_x_19) * make_float3 (_S5935 + (mm0_387.y - _S5935) * (float(*_S5781) * 0.00001525902189314f), _S5936 + (mm1_387.y - _S5936) * (float(*_S5783) * 0.00001525902189314f), _S5937 + ((*_S5934).y - _S5937) * (float(*_S5785) * 0.00001525902189314f));
    longlong _S5939 = _S5829 / bounds_stride_23;
    float2  mm0_388 = *(bounds_23 + int(_S5939));
    longlong _S5940 = _S5830 / bounds_stride_23;
    float2  mm1_388 = *(bounds_23 + int(_S5940));
    longlong _S5941 = _S5831 / bounds_stride_23;
    float2  * _S5942 = bounds_23 + int(_S5941);
    float _S5943 = mm0_388.x;
    float _S5944 = mm1_388.x;
    float _S5945 = (*_S5942).x;
    float3  _S5946 = _S5938 + make_float3 (pSH8_y_13) * make_float3 (_S5943 + (mm0_388.y - _S5943) * (float(*_S5837) * 0.00001525902189314f), _S5944 + (mm1_388.y - _S5944) * (float(*_S5839) * 0.00001525902189314f), _S5945 + ((*_S5942).y - _S5945) * (float(*_S5841) * 0.00001525902189314f));
    longlong _S5947 = _S5787 / bounds_stride_23;
    float2  mm0_389 = *(bounds_23 + int(_S5947));
    longlong _S5948 = _S5788 / bounds_stride_23;
    float2  mm1_389 = *(bounds_23 + int(_S5948));
    longlong _S5949 = _S5789 / bounds_stride_23;
    float2  * _S5950 = bounds_23 + int(_S5949);
    float _S5951 = mm0_389.x;
    float _S5952 = mm1_389.x;
    float _S5953 = (*_S5950).x;
    float v_y_37 = _S5874 + dot_0(_S5842, _S5946 + make_float3 (fTmp0B_33) * make_float3 (_S5951 + (mm0_389.y - _S5951) * (float(*_S5795) * 0.00001525902189314f), _S5952 + (mm1_389.y - _S5952) * (float(*_S5797) * 0.00001525902189314f), _S5953 + ((*_S5950).y - _S5953) * (float(*_S5799) * 0.00001525902189314f)));
    longlong _S5954 = _S5801 / bounds_stride_23;
    float2  mm0_390 = *(bounds_23 + int(_S5954));
    longlong _S5955 = _S5802 / bounds_stride_23;
    float2  mm1_390 = *(bounds_23 + int(_S5955));
    longlong _S5956 = _S5803 / bounds_stride_23;
    float2  * _S5957 = bounds_23 + int(_S5956);
    float _S5958 = mm0_390.x;
    float _S5959 = mm1_390.x;
    float _S5960 = (*_S5957).x;
    float3  _S5961 = make_float3 (pSH6_z_15) * make_float3 (_S5958 + (mm0_390.y - _S5958) * (float(*_S5809) * 0.00001525902189314f), _S5959 + (mm1_390.y - _S5959) * (float(*_S5811) * 0.00001525902189314f), _S5960 + ((*_S5957).y - _S5960) * (float(*_S5813) * 0.00001525902189314f));
    longlong _S5962 = _S5815 / bounds_stride_23;
    float2  mm0_391 = *(bounds_23 + int(_S5962));
    longlong _S5963 = _S5816 / bounds_stride_23;
    float2  mm1_391 = *(bounds_23 + int(_S5963));
    longlong _S5964 = _S5817 / bounds_stride_23;
    float2  * _S5965 = bounds_23 + int(_S5964);
    float _S5966 = mm0_391.x;
    float _S5967 = mm1_391.x;
    float _S5968 = (*_S5965).x;
    float3  _S5969 = _S5961 + make_float3 (pSH7_z_13) * make_float3 (_S5966 + (mm0_391.y - _S5966) * (float(*_S5823) * 0.00001525902189314f), _S5967 + (mm1_391.y - _S5967) * (float(*_S5825) * 0.00001525902189314f), _S5968 + ((*_S5965).y - _S5968) * (float(*_S5827) * 0.00001525902189314f));
    longlong _S5970 = _S5787 / bounds_stride_23;
    float2  mm0_392 = *(bounds_23 + int(_S5970));
    longlong _S5971 = _S5788 / bounds_stride_23;
    float2  mm1_392 = *(bounds_23 + int(_S5971));
    longlong _S5972 = _S5789 / bounds_stride_23;
    float2  * _S5973 = bounds_23 + int(_S5972);
    float _S5974 = mm0_392.x;
    float _S5975 = mm1_392.x;
    float _S5976 = (*_S5973).x;
    float3  dir_n_27 = make_float3 (x_47, y_43, z_44);
    float3  v_dir_n_43 = make_float3 (v_x_37, v_y_37, _S5882 + dot_0(_S5842, _S5969 + make_float3 (pSH5_z_13) * make_float3 (_S5974 + (mm0_392.y - _S5974) * (float(*_S5795) * 0.00001525902189314f), _S5975 + (mm1_392.y - _S5975) * (float(*_S5797) * 0.00001525902189314f), _S5976 + ((*_S5973).y - _S5976) * (float(*_S5799) * 0.00001525902189314f))));
    float3  v_viewdir_79 = v_viewdir_78 + (v_dir_n_43 - make_float3 (dot_0(v_dir_n_43, dir_n_27)) * dir_n_27) * make_float3 (inv_norm_45);
    Matrix<float, 3, 3>  _S5977 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S5978;
    (&_S5978)->primal_0 = _S5725;
    (&_S5978)->differential_0 = _S5977;
    float3  _S5979 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S5980;
    (&_S5980)->primal_0 = t_53;
    (&_S5980)->differential_0 = _S5979;
    s_bwd_prop_mul_0(&_S5978, &_S5980, v_viewdir_79);
    Matrix<float, 3, 3>  _S5981 = transpose_0(_S5978.differential_0);
    *v_mean_35 = *v_mean_35 + v_viewdir_79;
    *v_R_35 = *v_R_35 + _S5981;
    *v_t_35 = *v_t_35 + _S5980.differential_0;
    return;
}

inline __device__ float3  sh3_to_color_q16(float3  mean_54, Matrix<float, 3, 3>  R_54, float3  t_54, float3  coeff_dc_59, ushort * packed_24, float2  * bounds_24, longlong base_24, longlong bounds_stride_24, longlong pair_pitch_24)
{
    float3  _S5982 = mean_54 + mul_0(transpose_0(R_54), t_54);
    float3  colors_65 = make_float3 (0.282094806432724f) * coeff_dc_59;
    float _S5983 = _S5982.x;
    float _S5984 = _S5982.y;
    float _S5985 = _S5982.z;
    float inv_norm_46 = (F32_rsqrt((_S5983 * _S5983 + _S5984 * _S5984 + _S5985 * _S5985)));
    float x_48 = _S5983 * inv_norm_46;
    float y_44 = _S5984 * inv_norm_46;
    float z_45 = _S5985 * inv_norm_46;
    float _S5986 = - y_44;
    int pair_18 = int((I64_min((pair_pitch_24), (1LL))));
    longlong pitch_18 = pair_pitch_24 + longlong(int(1) - pair_18);
    longlong _S5987 = base_24 + longlong(int(0) >> pair_18) * pitch_18 + longlong(int(0) & pair_18);
    longlong _S5988 = base_24 + longlong(int(1) >> pair_18) * pitch_18 + longlong(int(1) & pair_18);
    longlong _S5989 = base_24 + longlong(int(2) >> pair_18) * pitch_18 + longlong(int(2) & pair_18);
    longlong _S5990 = _S5987 / bounds_stride_24;
    float2  mm0_393 = *(bounds_24 + int(_S5990));
    longlong _S5991 = _S5988 / bounds_stride_24;
    float2  mm1_393 = *(bounds_24 + int(_S5991));
    longlong _S5992 = _S5989 / bounds_stride_24;
    float2  * _S5993 = bounds_24 + int(_S5992);
    float _S5994 = mm0_393.x;
    float _S5995 = mm1_393.x;
    float _S5996 = (*_S5993).x;
    float3  _S5997 = make_float3 (_S5986) * make_float3 (_S5994 + (mm0_393.y - _S5994) * (float(*(packed_24 + _S5987)) * 0.00001525902189314f), _S5995 + (mm1_393.y - _S5995) * (float(*(packed_24 + _S5988)) * 0.00001525902189314f), _S5996 + ((*_S5993).y - _S5996) * (float(*(packed_24 + _S5989)) * 0.00001525902189314f));
    longlong _S5998 = base_24 + longlong(int(3) >> pair_18) * pitch_18 + longlong(int(3) & pair_18);
    longlong _S5999 = base_24 + longlong(int(4) >> pair_18) * pitch_18 + longlong(int(4) & pair_18);
    longlong _S6000 = base_24 + longlong(int(5) >> pair_18) * pitch_18 + longlong(int(5) & pair_18);
    longlong _S6001 = _S5998 / bounds_stride_24;
    float2  mm0_394 = *(bounds_24 + int(_S6001));
    longlong _S6002 = _S5999 / bounds_stride_24;
    float2  mm1_394 = *(bounds_24 + int(_S6002));
    longlong _S6003 = _S6000 / bounds_stride_24;
    float2  * _S6004 = bounds_24 + int(_S6003);
    float _S6005 = mm0_394.x;
    float _S6006 = mm1_394.x;
    float _S6007 = (*_S6004).x;
    float3  _S6008 = _S5997 + make_float3 (z_45) * make_float3 (_S6005 + (mm0_394.y - _S6005) * (float(*(packed_24 + _S5998)) * 0.00001525902189314f), _S6006 + (mm1_394.y - _S6006) * (float(*(packed_24 + _S5999)) * 0.00001525902189314f), _S6007 + ((*_S6004).y - _S6007) * (float(*(packed_24 + _S6000)) * 0.00001525902189314f));
    longlong _S6009 = base_24 + longlong(int(6) >> pair_18) * pitch_18 + longlong(int(6) & pair_18);
    longlong _S6010 = base_24 + longlong(int(7) >> pair_18) * pitch_18 + longlong(int(7) & pair_18);
    longlong _S6011 = base_24 + longlong(int(8) >> pair_18) * pitch_18 + longlong(int(8) & pair_18);
    longlong _S6012 = _S6009 / bounds_stride_24;
    float2  mm0_395 = *(bounds_24 + int(_S6012));
    longlong _S6013 = _S6010 / bounds_stride_24;
    float2  mm1_395 = *(bounds_24 + int(_S6013));
    longlong _S6014 = _S6011 / bounds_stride_24;
    float2  * _S6015 = bounds_24 + int(_S6014);
    float _S6016 = mm0_395.x;
    float _S6017 = mm1_395.x;
    float _S6018 = (*_S6015).x;
    float3  colors_66 = colors_65 + make_float3 (0.48860251903533936f) * (_S6008 - make_float3 (x_48) * make_float3 (_S6016 + (mm0_395.y - _S6016) * (float(*(packed_24 + _S6009)) * 0.00001525902189314f), _S6017 + (mm1_395.y - _S6017) * (float(*(packed_24 + _S6010)) * 0.00001525902189314f), _S6018 + ((*_S6015).y - _S6018) * (float(*(packed_24 + _S6011)) * 0.00001525902189314f)));
    float z2_21 = z_45 * z_45;
    float fTmp0B_34 = -1.09254848957061768f * z_45;
    float fC1_21 = x_48 * x_48 - y_44 * y_44;
    float fS1_21 = 2.0f * x_48 * y_44;
    float pSH6_30 = 0.94617468118667603f * z2_21 - 0.31539157032966614f;
    float pSH7_27 = fTmp0B_34 * x_48;
    float pSH5_27 = fTmp0B_34 * y_44;
    float pSH8_27 = 0.54627424478530884f * fC1_21;
    float pSH4_27 = 0.54627424478530884f * fS1_21;
    longlong _S6019 = base_24 + longlong(int(9) >> pair_18) * pitch_18 + longlong(int(9) & pair_18);
    longlong _S6020 = base_24 + longlong(int(10) >> pair_18) * pitch_18 + longlong(int(10) & pair_18);
    longlong _S6021 = base_24 + longlong(int(11) >> pair_18) * pitch_18 + longlong(int(11) & pair_18);
    longlong _S6022 = _S6019 / bounds_stride_24;
    float2  mm0_396 = *(bounds_24 + int(_S6022));
    longlong _S6023 = _S6020 / bounds_stride_24;
    float2  mm1_396 = *(bounds_24 + int(_S6023));
    longlong _S6024 = _S6021 / bounds_stride_24;
    float2  * _S6025 = bounds_24 + int(_S6024);
    float _S6026 = mm0_396.x;
    float _S6027 = mm1_396.x;
    float _S6028 = (*_S6025).x;
    float3  _S6029 = make_float3 (pSH4_27) * make_float3 (_S6026 + (mm0_396.y - _S6026) * (float(*(packed_24 + _S6019)) * 0.00001525902189314f), _S6027 + (mm1_396.y - _S6027) * (float(*(packed_24 + _S6020)) * 0.00001525902189314f), _S6028 + ((*_S6025).y - _S6028) * (float(*(packed_24 + _S6021)) * 0.00001525902189314f));
    longlong _S6030 = base_24 + longlong(int(12) >> pair_18) * pitch_18 + longlong(int(12) & pair_18);
    longlong _S6031 = base_24 + longlong(int(13) >> pair_18) * pitch_18 + longlong(int(13) & pair_18);
    longlong _S6032 = base_24 + longlong(int(14) >> pair_18) * pitch_18 + longlong(int(14) & pair_18);
    longlong _S6033 = _S6030 / bounds_stride_24;
    float2  mm0_397 = *(bounds_24 + int(_S6033));
    longlong _S6034 = _S6031 / bounds_stride_24;
    float2  mm1_397 = *(bounds_24 + int(_S6034));
    longlong _S6035 = _S6032 / bounds_stride_24;
    float2  * _S6036 = bounds_24 + int(_S6035);
    float _S6037 = mm0_397.x;
    float _S6038 = mm1_397.x;
    float _S6039 = (*_S6036).x;
    float3  _S6040 = _S6029 + make_float3 (pSH5_27) * make_float3 (_S6037 + (mm0_397.y - _S6037) * (float(*(packed_24 + _S6030)) * 0.00001525902189314f), _S6038 + (mm1_397.y - _S6038) * (float(*(packed_24 + _S6031)) * 0.00001525902189314f), _S6039 + ((*_S6036).y - _S6039) * (float(*(packed_24 + _S6032)) * 0.00001525902189314f));
    longlong _S6041 = base_24 + longlong(int(15) >> pair_18) * pitch_18 + longlong(int(15) & pair_18);
    longlong _S6042 = base_24 + longlong(int(16) >> pair_18) * pitch_18 + longlong(int(16) & pair_18);
    longlong _S6043 = base_24 + longlong(int(17) >> pair_18) * pitch_18 + longlong(int(17) & pair_18);
    longlong _S6044 = _S6041 / bounds_stride_24;
    float2  mm0_398 = *(bounds_24 + int(_S6044));
    longlong _S6045 = _S6042 / bounds_stride_24;
    float2  mm1_398 = *(bounds_24 + int(_S6045));
    longlong _S6046 = _S6043 / bounds_stride_24;
    float2  * _S6047 = bounds_24 + int(_S6046);
    float _S6048 = mm0_398.x;
    float _S6049 = mm1_398.x;
    float _S6050 = (*_S6047).x;
    float3  _S6051 = _S6040 + make_float3 (pSH6_30) * make_float3 (_S6048 + (mm0_398.y - _S6048) * (float(*(packed_24 + _S6041)) * 0.00001525902189314f), _S6049 + (mm1_398.y - _S6049) * (float(*(packed_24 + _S6042)) * 0.00001525902189314f), _S6050 + ((*_S6047).y - _S6050) * (float(*(packed_24 + _S6043)) * 0.00001525902189314f));
    longlong _S6052 = base_24 + longlong(int(18) >> pair_18) * pitch_18 + longlong(int(18) & pair_18);
    longlong _S6053 = base_24 + longlong(int(19) >> pair_18) * pitch_18 + longlong(int(19) & pair_18);
    longlong _S6054 = base_24 + longlong(int(20) >> pair_18) * pitch_18 + longlong(int(20) & pair_18);
    longlong _S6055 = _S6052 / bounds_stride_24;
    float2  mm0_399 = *(bounds_24 + int(_S6055));
    longlong _S6056 = _S6053 / bounds_stride_24;
    float2  mm1_399 = *(bounds_24 + int(_S6056));
    longlong _S6057 = _S6054 / bounds_stride_24;
    float2  * _S6058 = bounds_24 + int(_S6057);
    float _S6059 = mm0_399.x;
    float _S6060 = mm1_399.x;
    float _S6061 = (*_S6058).x;
    float3  _S6062 = _S6051 + make_float3 (pSH7_27) * make_float3 (_S6059 + (mm0_399.y - _S6059) * (float(*(packed_24 + _S6052)) * 0.00001525902189314f), _S6060 + (mm1_399.y - _S6060) * (float(*(packed_24 + _S6053)) * 0.00001525902189314f), _S6061 + ((*_S6058).y - _S6061) * (float(*(packed_24 + _S6054)) * 0.00001525902189314f));
    longlong _S6063 = base_24 + longlong(int(21) >> pair_18) * pitch_18 + longlong(int(21) & pair_18);
    longlong _S6064 = base_24 + longlong(int(22) >> pair_18) * pitch_18 + longlong(int(22) & pair_18);
    longlong _S6065 = base_24 + longlong(int(23) >> pair_18) * pitch_18 + longlong(int(23) & pair_18);
    longlong _S6066 = _S6063 / bounds_stride_24;
    float2  mm0_400 = *(bounds_24 + int(_S6066));
    longlong _S6067 = _S6064 / bounds_stride_24;
    float2  mm1_400 = *(bounds_24 + int(_S6067));
    longlong _S6068 = _S6065 / bounds_stride_24;
    float2  * _S6069 = bounds_24 + int(_S6068);
    float _S6070 = mm0_400.x;
    float _S6071 = mm1_400.x;
    float _S6072 = (*_S6069).x;
    float3  colors_67 = colors_66 + (_S6062 + make_float3 (pSH8_27) * make_float3 (_S6070 + (mm0_400.y - _S6070) * (float(*(packed_24 + _S6063)) * 0.00001525902189314f), _S6071 + (mm1_400.y - _S6071) * (float(*(packed_24 + _S6064)) * 0.00001525902189314f), _S6072 + ((*_S6069).y - _S6072) * (float(*(packed_24 + _S6065)) * 0.00001525902189314f)));
    float fTmp0C_21 = -2.28522896766662598f * z2_21 + 0.4570457935333252f;
    float fTmp1B_21 = 1.44530570507049561f * z_45;
    float pSH12_19 = z_45 * (1.86588168144226074f * z2_21 - 1.11952900886535645f);
    float pSH13_16 = fTmp0C_21 * x_48;
    float pSH11_16 = fTmp0C_21 * y_44;
    float pSH14_16 = fTmp1B_21 * fC1_21;
    float pSH10_16 = fTmp1B_21 * fS1_21;
    float pSH15_16 = -0.59004360437393188f * (x_48 * fC1_21 - y_44 * fS1_21);
    float pSH9_16 = -0.59004360437393188f * (x_48 * fS1_21 + y_44 * fC1_21);
    longlong _S6073 = base_24 + longlong(int(24) >> pair_18) * pitch_18 + longlong(int(24) & pair_18);
    longlong _S6074 = base_24 + longlong(int(25) >> pair_18) * pitch_18 + longlong(int(25) & pair_18);
    longlong _S6075 = base_24 + longlong(int(26) >> pair_18) * pitch_18 + longlong(int(26) & pair_18);
    longlong _S6076 = _S6073 / bounds_stride_24;
    float2  mm0_401 = *(bounds_24 + int(_S6076));
    longlong _S6077 = _S6074 / bounds_stride_24;
    float2  mm1_401 = *(bounds_24 + int(_S6077));
    longlong _S6078 = _S6075 / bounds_stride_24;
    float2  * _S6079 = bounds_24 + int(_S6078);
    float _S6080 = mm0_401.x;
    float _S6081 = mm1_401.x;
    float _S6082 = (*_S6079).x;
    float3  _S6083 = make_float3 (pSH9_16) * make_float3 (_S6080 + (mm0_401.y - _S6080) * (float(*(packed_24 + _S6073)) * 0.00001525902189314f), _S6081 + (mm1_401.y - _S6081) * (float(*(packed_24 + _S6074)) * 0.00001525902189314f), _S6082 + ((*_S6079).y - _S6082) * (float(*(packed_24 + _S6075)) * 0.00001525902189314f));
    longlong _S6084 = base_24 + longlong(int(27) >> pair_18) * pitch_18 + longlong(int(27) & pair_18);
    longlong _S6085 = base_24 + longlong(int(28) >> pair_18) * pitch_18 + longlong(int(28) & pair_18);
    longlong _S6086 = base_24 + longlong(int(29) >> pair_18) * pitch_18 + longlong(int(29) & pair_18);
    longlong _S6087 = _S6084 / bounds_stride_24;
    float2  mm0_402 = *(bounds_24 + int(_S6087));
    longlong _S6088 = _S6085 / bounds_stride_24;
    float2  mm1_402 = *(bounds_24 + int(_S6088));
    longlong _S6089 = _S6086 / bounds_stride_24;
    float2  * _S6090 = bounds_24 + int(_S6089);
    float _S6091 = mm0_402.x;
    float _S6092 = mm1_402.x;
    float _S6093 = (*_S6090).x;
    float3  _S6094 = _S6083 + make_float3 (pSH10_16) * make_float3 (_S6091 + (mm0_402.y - _S6091) * (float(*(packed_24 + _S6084)) * 0.00001525902189314f), _S6092 + (mm1_402.y - _S6092) * (float(*(packed_24 + _S6085)) * 0.00001525902189314f), _S6093 + ((*_S6090).y - _S6093) * (float(*(packed_24 + _S6086)) * 0.00001525902189314f));
    longlong _S6095 = base_24 + longlong(int(30) >> pair_18) * pitch_18 + longlong(int(30) & pair_18);
    longlong _S6096 = base_24 + longlong(int(31) >> pair_18) * pitch_18 + longlong(int(31) & pair_18);
    longlong _S6097 = base_24 + longlong(int(32) >> pair_18) * pitch_18 + longlong(int(32) & pair_18);
    longlong _S6098 = _S6095 / bounds_stride_24;
    float2  mm0_403 = *(bounds_24 + int(_S6098));
    longlong _S6099 = _S6096 / bounds_stride_24;
    float2  mm1_403 = *(bounds_24 + int(_S6099));
    longlong _S6100 = _S6097 / bounds_stride_24;
    float2  * _S6101 = bounds_24 + int(_S6100);
    float _S6102 = mm0_403.x;
    float _S6103 = mm1_403.x;
    float _S6104 = (*_S6101).x;
    float3  _S6105 = _S6094 + make_float3 (pSH11_16) * make_float3 (_S6102 + (mm0_403.y - _S6102) * (float(*(packed_24 + _S6095)) * 0.00001525902189314f), _S6103 + (mm1_403.y - _S6103) * (float(*(packed_24 + _S6096)) * 0.00001525902189314f), _S6104 + ((*_S6101).y - _S6104) * (float(*(packed_24 + _S6097)) * 0.00001525902189314f));
    longlong _S6106 = base_24 + longlong(int(33) >> pair_18) * pitch_18 + longlong(int(33) & pair_18);
    longlong _S6107 = base_24 + longlong(int(34) >> pair_18) * pitch_18 + longlong(int(34) & pair_18);
    longlong _S6108 = base_24 + longlong(int(35) >> pair_18) * pitch_18 + longlong(int(35) & pair_18);
    longlong _S6109 = _S6106 / bounds_stride_24;
    float2  mm0_404 = *(bounds_24 + int(_S6109));
    longlong _S6110 = _S6107 / bounds_stride_24;
    float2  mm1_404 = *(bounds_24 + int(_S6110));
    longlong _S6111 = _S6108 / bounds_stride_24;
    float2  * _S6112 = bounds_24 + int(_S6111);
    float _S6113 = mm0_404.x;
    float _S6114 = mm1_404.x;
    float _S6115 = (*_S6112).x;
    float3  _S6116 = _S6105 + make_float3 (pSH12_19) * make_float3 (_S6113 + (mm0_404.y - _S6113) * (float(*(packed_24 + _S6106)) * 0.00001525902189314f), _S6114 + (mm1_404.y - _S6114) * (float(*(packed_24 + _S6107)) * 0.00001525902189314f), _S6115 + ((*_S6112).y - _S6115) * (float(*(packed_24 + _S6108)) * 0.00001525902189314f));
    longlong _S6117 = base_24 + longlong(int(36) >> pair_18) * pitch_18 + longlong(int(36) & pair_18);
    longlong _S6118 = base_24 + longlong(int(37) >> pair_18) * pitch_18 + longlong(int(37) & pair_18);
    longlong _S6119 = base_24 + longlong(int(38) >> pair_18) * pitch_18 + longlong(int(38) & pair_18);
    longlong _S6120 = _S6117 / bounds_stride_24;
    float2  mm0_405 = *(bounds_24 + int(_S6120));
    longlong _S6121 = _S6118 / bounds_stride_24;
    float2  mm1_405 = *(bounds_24 + int(_S6121));
    longlong _S6122 = _S6119 / bounds_stride_24;
    float2  * _S6123 = bounds_24 + int(_S6122);
    float _S6124 = mm0_405.x;
    float _S6125 = mm1_405.x;
    float _S6126 = (*_S6123).x;
    float3  _S6127 = _S6116 + make_float3 (pSH13_16) * make_float3 (_S6124 + (mm0_405.y - _S6124) * (float(*(packed_24 + _S6117)) * 0.00001525902189314f), _S6125 + (mm1_405.y - _S6125) * (float(*(packed_24 + _S6118)) * 0.00001525902189314f), _S6126 + ((*_S6123).y - _S6126) * (float(*(packed_24 + _S6119)) * 0.00001525902189314f));
    longlong _S6128 = base_24 + longlong(int(39) >> pair_18) * pitch_18 + longlong(int(39) & pair_18);
    longlong _S6129 = base_24 + longlong(int(40) >> pair_18) * pitch_18 + longlong(int(40) & pair_18);
    longlong _S6130 = base_24 + longlong(int(41) >> pair_18) * pitch_18 + longlong(int(41) & pair_18);
    longlong _S6131 = _S6128 / bounds_stride_24;
    float2  mm0_406 = *(bounds_24 + int(_S6131));
    longlong _S6132 = _S6129 / bounds_stride_24;
    float2  mm1_406 = *(bounds_24 + int(_S6132));
    longlong _S6133 = _S6130 / bounds_stride_24;
    float2  * _S6134 = bounds_24 + int(_S6133);
    float _S6135 = mm0_406.x;
    float _S6136 = mm1_406.x;
    float _S6137 = (*_S6134).x;
    float3  _S6138 = _S6127 + make_float3 (pSH14_16) * make_float3 (_S6135 + (mm0_406.y - _S6135) * (float(*(packed_24 + _S6128)) * 0.00001525902189314f), _S6136 + (mm1_406.y - _S6136) * (float(*(packed_24 + _S6129)) * 0.00001525902189314f), _S6137 + ((*_S6134).y - _S6137) * (float(*(packed_24 + _S6130)) * 0.00001525902189314f));
    longlong _S6139 = base_24 + longlong(int(42) >> pair_18) * pitch_18 + longlong(int(42) & pair_18);
    longlong _S6140 = base_24 + longlong(int(43) >> pair_18) * pitch_18 + longlong(int(43) & pair_18);
    longlong _S6141 = base_24 + longlong(int(44) >> pair_18) * pitch_18 + longlong(int(44) & pair_18);
    longlong _S6142 = _S6139 / bounds_stride_24;
    float2  mm0_407 = *(bounds_24 + int(_S6142));
    longlong _S6143 = _S6140 / bounds_stride_24;
    float2  mm1_407 = *(bounds_24 + int(_S6143));
    longlong _S6144 = _S6141 / bounds_stride_24;
    float2  * _S6145 = bounds_24 + int(_S6144);
    float _S6146 = mm0_407.x;
    float _S6147 = mm1_407.x;
    float _S6148 = (*_S6145).x;
    return max_0(colors_67 + (_S6138 + make_float3 (pSH15_16) * make_float3 (_S6146 + (mm0_407.y - _S6146) * (float(*(packed_24 + _S6139)) * 0.00001525902189314f), _S6147 + (mm1_407.y - _S6147) * (float(*(packed_24 + _S6140)) * 0.00001525902189314f), _S6148 + ((*_S6145).y - _S6148) * (float(*(packed_24 + _S6141)) * 0.00001525902189314f))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh3_to_color_q16_vjp_inplace(float3  mean_55, Matrix<float, 3, 3>  R_55, float3  t_55, float3  coeff_dc_60, ushort * packed_25, float2  * bounds_25, longlong base_25, longlong bounds_stride_25, longlong pair_pitch_25, float3  v_colors_37, float3  * v_coeff_dc_36, float3  * v_coeffs_36, float3  * v_mean_36, Matrix<float, 3, 3>  * v_R_36, float3  * v_t_36)
{
    Matrix<float, 3, 3>  _S6149 = transpose_0(R_55);
    float3  _S6150 = mean_55 + mul_0(_S6149, t_55);
    float3  colors_68 = make_float3 (0.282094806432724f) * coeff_dc_60;
    float _S6151 = _S6150.x;
    float _S6152 = _S6150.y;
    float _S6153 = _S6150.z;
    float inv_norm_47 = (F32_rsqrt((_S6151 * _S6151 + _S6152 * _S6152 + _S6153 * _S6153)));
    float x_49 = _S6151 * inv_norm_47;
    float y_45 = _S6152 * inv_norm_47;
    float z_46 = _S6153 * inv_norm_47;
    float _S6154 = - y_45;
    int pair_19 = int((I64_min((pair_pitch_25), (1LL))));
    longlong pitch_19 = pair_pitch_25 + longlong(int(1) - pair_19);
    longlong _S6155 = base_25 + longlong(int(0) >> pair_19) * pitch_19 + longlong(int(0) & pair_19);
    longlong _S6156 = base_25 + longlong(int(1) >> pair_19) * pitch_19 + longlong(int(1) & pair_19);
    longlong _S6157 = base_25 + longlong(int(2) >> pair_19) * pitch_19 + longlong(int(2) & pair_19);
    longlong _S6158 = _S6155 / bounds_stride_25;
    float2  mm0_408 = *(bounds_25 + int(_S6158));
    longlong _S6159 = _S6156 / bounds_stride_25;
    float2  mm1_408 = *(bounds_25 + int(_S6159));
    longlong _S6160 = _S6157 / bounds_stride_25;
    float2  * _S6161 = bounds_25 + int(_S6160);
    float _S6162 = mm0_408.x;
    ushort * _S6163 = packed_25 + _S6155;
    float _S6164 = mm1_408.x;
    ushort * _S6165 = packed_25 + _S6156;
    float _S6166 = (*_S6161).x;
    ushort * _S6167 = packed_25 + _S6157;
    float3  _S6168 = make_float3 (_S6154) * make_float3 (_S6162 + (mm0_408.y - _S6162) * (float(*_S6163) * 0.00001525902189314f), _S6164 + (mm1_408.y - _S6164) * (float(*_S6165) * 0.00001525902189314f), _S6166 + ((*_S6161).y - _S6166) * (float(*_S6167) * 0.00001525902189314f));
    longlong _S6169 = base_25 + longlong(int(3) >> pair_19) * pitch_19 + longlong(int(3) & pair_19);
    longlong _S6170 = base_25 + longlong(int(4) >> pair_19) * pitch_19 + longlong(int(4) & pair_19);
    longlong _S6171 = base_25 + longlong(int(5) >> pair_19) * pitch_19 + longlong(int(5) & pair_19);
    longlong _S6172 = _S6169 / bounds_stride_25;
    float2  mm0_409 = *(bounds_25 + int(_S6172));
    longlong _S6173 = _S6170 / bounds_stride_25;
    float2  mm1_409 = *(bounds_25 + int(_S6173));
    longlong _S6174 = _S6171 / bounds_stride_25;
    float2  * _S6175 = bounds_25 + int(_S6174);
    float _S6176 = mm0_409.x;
    ushort * _S6177 = packed_25 + _S6169;
    float _S6178 = mm1_409.x;
    ushort * _S6179 = packed_25 + _S6170;
    float _S6180 = (*_S6175).x;
    ushort * _S6181 = packed_25 + _S6171;
    float3  _S6182 = _S6168 + make_float3 (z_46) * make_float3 (_S6176 + (mm0_409.y - _S6176) * (float(*_S6177) * 0.00001525902189314f), _S6178 + (mm1_409.y - _S6178) * (float(*_S6179) * 0.00001525902189314f), _S6180 + ((*_S6175).y - _S6180) * (float(*_S6181) * 0.00001525902189314f));
    longlong _S6183 = base_25 + longlong(int(6) >> pair_19) * pitch_19 + longlong(int(6) & pair_19);
    longlong _S6184 = base_25 + longlong(int(7) >> pair_19) * pitch_19 + longlong(int(7) & pair_19);
    longlong _S6185 = base_25 + longlong(int(8) >> pair_19) * pitch_19 + longlong(int(8) & pair_19);
    longlong _S6186 = _S6183 / bounds_stride_25;
    float2  mm0_410 = *(bounds_25 + int(_S6186));
    longlong _S6187 = _S6184 / bounds_stride_25;
    float2  mm1_410 = *(bounds_25 + int(_S6187));
    longlong _S6188 = _S6185 / bounds_stride_25;
    float2  * _S6189 = bounds_25 + int(_S6188);
    float _S6190 = mm0_410.x;
    ushort * _S6191 = packed_25 + _S6183;
    float _S6192 = mm1_410.x;
    ushort * _S6193 = packed_25 + _S6184;
    float _S6194 = (*_S6189).x;
    ushort * _S6195 = packed_25 + _S6185;
    float3  colors_69 = colors_68 + make_float3 (0.48860251903533936f) * (_S6182 - make_float3 (x_49) * make_float3 (_S6190 + (mm0_410.y - _S6190) * (float(*_S6191) * 0.00001525902189314f), _S6192 + (mm1_410.y - _S6192) * (float(*_S6193) * 0.00001525902189314f), _S6194 + ((*_S6189).y - _S6194) * (float(*_S6195) * 0.00001525902189314f)));
    float z2_22 = z_46 * z_46;
    float fTmp0B_35 = -1.09254848957061768f * z_46;
    float fC1_22 = x_49 * x_49 - y_45 * y_45;
    float _S6196 = 2.0f * x_49;
    float fS1_22 = _S6196 * y_45;
    float pSH6_31 = 0.94617468118667603f * z2_22 - 0.31539157032966614f;
    float pSH7_28 = fTmp0B_35 * x_49;
    float pSH5_28 = fTmp0B_35 * y_45;
    float pSH8_28 = 0.54627424478530884f * fC1_22;
    float pSH4_28 = 0.54627424478530884f * fS1_22;
    longlong _S6197 = base_25 + longlong(int(9) >> pair_19) * pitch_19 + longlong(int(9) & pair_19);
    longlong _S6198 = base_25 + longlong(int(10) >> pair_19) * pitch_19 + longlong(int(10) & pair_19);
    longlong _S6199 = base_25 + longlong(int(11) >> pair_19) * pitch_19 + longlong(int(11) & pair_19);
    longlong _S6200 = _S6197 / bounds_stride_25;
    float2  mm0_411 = *(bounds_25 + int(_S6200));
    longlong _S6201 = _S6198 / bounds_stride_25;
    float2  mm1_411 = *(bounds_25 + int(_S6201));
    longlong _S6202 = _S6199 / bounds_stride_25;
    float2  * _S6203 = bounds_25 + int(_S6202);
    float _S6204 = mm0_411.x;
    ushort * _S6205 = packed_25 + _S6197;
    float _S6206 = mm1_411.x;
    ushort * _S6207 = packed_25 + _S6198;
    float _S6208 = (*_S6203).x;
    ushort * _S6209 = packed_25 + _S6199;
    float3  _S6210 = make_float3 (pSH4_28) * make_float3 (_S6204 + (mm0_411.y - _S6204) * (float(*_S6205) * 0.00001525902189314f), _S6206 + (mm1_411.y - _S6206) * (float(*_S6207) * 0.00001525902189314f), _S6208 + ((*_S6203).y - _S6208) * (float(*_S6209) * 0.00001525902189314f));
    longlong _S6211 = base_25 + longlong(int(12) >> pair_19) * pitch_19 + longlong(int(12) & pair_19);
    longlong _S6212 = base_25 + longlong(int(13) >> pair_19) * pitch_19 + longlong(int(13) & pair_19);
    longlong _S6213 = base_25 + longlong(int(14) >> pair_19) * pitch_19 + longlong(int(14) & pair_19);
    longlong _S6214 = _S6211 / bounds_stride_25;
    float2  mm0_412 = *(bounds_25 + int(_S6214));
    longlong _S6215 = _S6212 / bounds_stride_25;
    float2  mm1_412 = *(bounds_25 + int(_S6215));
    longlong _S6216 = _S6213 / bounds_stride_25;
    float2  * _S6217 = bounds_25 + int(_S6216);
    float _S6218 = mm0_412.x;
    ushort * _S6219 = packed_25 + _S6211;
    float _S6220 = mm1_412.x;
    ushort * _S6221 = packed_25 + _S6212;
    float _S6222 = (*_S6217).x;
    ushort * _S6223 = packed_25 + _S6213;
    float3  _S6224 = _S6210 + make_float3 (pSH5_28) * make_float3 (_S6218 + (mm0_412.y - _S6218) * (float(*_S6219) * 0.00001525902189314f), _S6220 + (mm1_412.y - _S6220) * (float(*_S6221) * 0.00001525902189314f), _S6222 + ((*_S6217).y - _S6222) * (float(*_S6223) * 0.00001525902189314f));
    longlong _S6225 = base_25 + longlong(int(15) >> pair_19) * pitch_19 + longlong(int(15) & pair_19);
    longlong _S6226 = base_25 + longlong(int(16) >> pair_19) * pitch_19 + longlong(int(16) & pair_19);
    longlong _S6227 = base_25 + longlong(int(17) >> pair_19) * pitch_19 + longlong(int(17) & pair_19);
    longlong _S6228 = _S6225 / bounds_stride_25;
    float2  mm0_413 = *(bounds_25 + int(_S6228));
    longlong _S6229 = _S6226 / bounds_stride_25;
    float2  mm1_413 = *(bounds_25 + int(_S6229));
    longlong _S6230 = _S6227 / bounds_stride_25;
    float2  * _S6231 = bounds_25 + int(_S6230);
    float _S6232 = mm0_413.x;
    ushort * _S6233 = packed_25 + _S6225;
    float _S6234 = mm1_413.x;
    ushort * _S6235 = packed_25 + _S6226;
    float _S6236 = (*_S6231).x;
    ushort * _S6237 = packed_25 + _S6227;
    float3  _S6238 = _S6224 + make_float3 (pSH6_31) * make_float3 (_S6232 + (mm0_413.y - _S6232) * (float(*_S6233) * 0.00001525902189314f), _S6234 + (mm1_413.y - _S6234) * (float(*_S6235) * 0.00001525902189314f), _S6236 + ((*_S6231).y - _S6236) * (float(*_S6237) * 0.00001525902189314f));
    longlong _S6239 = base_25 + longlong(int(18) >> pair_19) * pitch_19 + longlong(int(18) & pair_19);
    longlong _S6240 = base_25 + longlong(int(19) >> pair_19) * pitch_19 + longlong(int(19) & pair_19);
    longlong _S6241 = base_25 + longlong(int(20) >> pair_19) * pitch_19 + longlong(int(20) & pair_19);
    longlong _S6242 = _S6239 / bounds_stride_25;
    float2  mm0_414 = *(bounds_25 + int(_S6242));
    longlong _S6243 = _S6240 / bounds_stride_25;
    float2  mm1_414 = *(bounds_25 + int(_S6243));
    longlong _S6244 = _S6241 / bounds_stride_25;
    float2  * _S6245 = bounds_25 + int(_S6244);
    float _S6246 = mm0_414.x;
    ushort * _S6247 = packed_25 + _S6239;
    float _S6248 = mm1_414.x;
    ushort * _S6249 = packed_25 + _S6240;
    float _S6250 = (*_S6245).x;
    ushort * _S6251 = packed_25 + _S6241;
    float3  _S6252 = _S6238 + make_float3 (pSH7_28) * make_float3 (_S6246 + (mm0_414.y - _S6246) * (float(*_S6247) * 0.00001525902189314f), _S6248 + (mm1_414.y - _S6248) * (float(*_S6249) * 0.00001525902189314f), _S6250 + ((*_S6245).y - _S6250) * (float(*_S6251) * 0.00001525902189314f));
    longlong _S6253 = base_25 + longlong(int(21) >> pair_19) * pitch_19 + longlong(int(21) & pair_19);
    longlong _S6254 = base_25 + longlong(int(22) >> pair_19) * pitch_19 + longlong(int(22) & pair_19);
    longlong _S6255 = base_25 + longlong(int(23) >> pair_19) * pitch_19 + longlong(int(23) & pair_19);
    longlong _S6256 = _S6253 / bounds_stride_25;
    float2  mm0_415 = *(bounds_25 + int(_S6256));
    longlong _S6257 = _S6254 / bounds_stride_25;
    float2  mm1_415 = *(bounds_25 + int(_S6257));
    longlong _S6258 = _S6255 / bounds_stride_25;
    float2  * _S6259 = bounds_25 + int(_S6258);
    float _S6260 = mm0_415.x;
    ushort * _S6261 = packed_25 + _S6253;
    float _S6262 = mm1_415.x;
    ushort * _S6263 = packed_25 + _S6254;
    float _S6264 = (*_S6259).x;
    ushort * _S6265 = packed_25 + _S6255;
    float3  colors_70 = colors_69 + (_S6252 + make_float3 (pSH8_28) * make_float3 (_S6260 + (mm0_415.y - _S6260) * (float(*_S6261) * 0.00001525902189314f), _S6262 + (mm1_415.y - _S6262) * (float(*_S6263) * 0.00001525902189314f), _S6264 + ((*_S6259).y - _S6264) * (float(*_S6265) * 0.00001525902189314f)));
    float fTmp0C_22 = -2.28522896766662598f * z2_22 + 0.4570457935333252f;
    float fTmp1B_22 = 1.44530570507049561f * z_46;
    float pSH12_20 = z_46 * (1.86588168144226074f * z2_22 - 1.11952900886535645f);
    float pSH13_17 = fTmp0C_22 * x_49;
    float pSH11_17 = fTmp0C_22 * y_45;
    float pSH14_17 = fTmp1B_22 * fC1_22;
    float pSH10_17 = fTmp1B_22 * fS1_22;
    float pSH15_17 = -0.59004360437393188f * (x_49 * fC1_22 - y_45 * fS1_22);
    float pSH9_17 = -0.59004360437393188f * (x_49 * fS1_22 + y_45 * fC1_22);
    longlong _S6266 = base_25 + longlong(int(24) >> pair_19) * pitch_19 + longlong(int(24) & pair_19);
    longlong _S6267 = base_25 + longlong(int(25) >> pair_19) * pitch_19 + longlong(int(25) & pair_19);
    longlong _S6268 = base_25 + longlong(int(26) >> pair_19) * pitch_19 + longlong(int(26) & pair_19);
    longlong _S6269 = _S6266 / bounds_stride_25;
    float2  mm0_416 = *(bounds_25 + int(_S6269));
    longlong _S6270 = _S6267 / bounds_stride_25;
    float2  mm1_416 = *(bounds_25 + int(_S6270));
    longlong _S6271 = _S6268 / bounds_stride_25;
    float2  * _S6272 = bounds_25 + int(_S6271);
    float _S6273 = mm0_416.x;
    ushort * _S6274 = packed_25 + _S6266;
    float _S6275 = mm1_416.x;
    ushort * _S6276 = packed_25 + _S6267;
    float _S6277 = (*_S6272).x;
    ushort * _S6278 = packed_25 + _S6268;
    float3  _S6279 = make_float3 (pSH9_17) * make_float3 (_S6273 + (mm0_416.y - _S6273) * (float(*_S6274) * 0.00001525902189314f), _S6275 + (mm1_416.y - _S6275) * (float(*_S6276) * 0.00001525902189314f), _S6277 + ((*_S6272).y - _S6277) * (float(*_S6278) * 0.00001525902189314f));
    longlong _S6280 = base_25 + longlong(int(27) >> pair_19) * pitch_19 + longlong(int(27) & pair_19);
    longlong _S6281 = base_25 + longlong(int(28) >> pair_19) * pitch_19 + longlong(int(28) & pair_19);
    longlong _S6282 = base_25 + longlong(int(29) >> pair_19) * pitch_19 + longlong(int(29) & pair_19);
    longlong _S6283 = _S6280 / bounds_stride_25;
    float2  mm0_417 = *(bounds_25 + int(_S6283));
    longlong _S6284 = _S6281 / bounds_stride_25;
    float2  mm1_417 = *(bounds_25 + int(_S6284));
    longlong _S6285 = _S6282 / bounds_stride_25;
    float2  * _S6286 = bounds_25 + int(_S6285);
    float _S6287 = mm0_417.x;
    ushort * _S6288 = packed_25 + _S6280;
    float _S6289 = mm1_417.x;
    ushort * _S6290 = packed_25 + _S6281;
    float _S6291 = (*_S6286).x;
    ushort * _S6292 = packed_25 + _S6282;
    float3  _S6293 = _S6279 + make_float3 (pSH10_17) * make_float3 (_S6287 + (mm0_417.y - _S6287) * (float(*_S6288) * 0.00001525902189314f), _S6289 + (mm1_417.y - _S6289) * (float(*_S6290) * 0.00001525902189314f), _S6291 + ((*_S6286).y - _S6291) * (float(*_S6292) * 0.00001525902189314f));
    longlong _S6294 = base_25 + longlong(int(30) >> pair_19) * pitch_19 + longlong(int(30) & pair_19);
    longlong _S6295 = base_25 + longlong(int(31) >> pair_19) * pitch_19 + longlong(int(31) & pair_19);
    longlong _S6296 = base_25 + longlong(int(32) >> pair_19) * pitch_19 + longlong(int(32) & pair_19);
    longlong _S6297 = _S6294 / bounds_stride_25;
    float2  mm0_418 = *(bounds_25 + int(_S6297));
    longlong _S6298 = _S6295 / bounds_stride_25;
    float2  mm1_418 = *(bounds_25 + int(_S6298));
    longlong _S6299 = _S6296 / bounds_stride_25;
    float2  * _S6300 = bounds_25 + int(_S6299);
    float _S6301 = mm0_418.x;
    ushort * _S6302 = packed_25 + _S6294;
    float _S6303 = mm1_418.x;
    ushort * _S6304 = packed_25 + _S6295;
    float _S6305 = (*_S6300).x;
    ushort * _S6306 = packed_25 + _S6296;
    float3  _S6307 = _S6293 + make_float3 (pSH11_17) * make_float3 (_S6301 + (mm0_418.y - _S6301) * (float(*_S6302) * 0.00001525902189314f), _S6303 + (mm1_418.y - _S6303) * (float(*_S6304) * 0.00001525902189314f), _S6305 + ((*_S6300).y - _S6305) * (float(*_S6306) * 0.00001525902189314f));
    longlong _S6308 = base_25 + longlong(int(33) >> pair_19) * pitch_19 + longlong(int(33) & pair_19);
    longlong _S6309 = base_25 + longlong(int(34) >> pair_19) * pitch_19 + longlong(int(34) & pair_19);
    longlong _S6310 = base_25 + longlong(int(35) >> pair_19) * pitch_19 + longlong(int(35) & pair_19);
    longlong _S6311 = _S6308 / bounds_stride_25;
    float2  mm0_419 = *(bounds_25 + int(_S6311));
    longlong _S6312 = _S6309 / bounds_stride_25;
    float2  mm1_419 = *(bounds_25 + int(_S6312));
    longlong _S6313 = _S6310 / bounds_stride_25;
    float2  * _S6314 = bounds_25 + int(_S6313);
    float _S6315 = mm0_419.x;
    ushort * _S6316 = packed_25 + _S6308;
    float _S6317 = mm1_419.x;
    ushort * _S6318 = packed_25 + _S6309;
    float _S6319 = (*_S6314).x;
    ushort * _S6320 = packed_25 + _S6310;
    float3  _S6321 = _S6307 + make_float3 (pSH12_20) * make_float3 (_S6315 + (mm0_419.y - _S6315) * (float(*_S6316) * 0.00001525902189314f), _S6317 + (mm1_419.y - _S6317) * (float(*_S6318) * 0.00001525902189314f), _S6319 + ((*_S6314).y - _S6319) * (float(*_S6320) * 0.00001525902189314f));
    longlong _S6322 = base_25 + longlong(int(36) >> pair_19) * pitch_19 + longlong(int(36) & pair_19);
    longlong _S6323 = base_25 + longlong(int(37) >> pair_19) * pitch_19 + longlong(int(37) & pair_19);
    longlong _S6324 = base_25 + longlong(int(38) >> pair_19) * pitch_19 + longlong(int(38) & pair_19);
    longlong _S6325 = _S6322 / bounds_stride_25;
    float2  mm0_420 = *(bounds_25 + int(_S6325));
    longlong _S6326 = _S6323 / bounds_stride_25;
    float2  mm1_420 = *(bounds_25 + int(_S6326));
    longlong _S6327 = _S6324 / bounds_stride_25;
    float2  * _S6328 = bounds_25 + int(_S6327);
    float _S6329 = mm0_420.x;
    ushort * _S6330 = packed_25 + _S6322;
    float _S6331 = mm1_420.x;
    ushort * _S6332 = packed_25 + _S6323;
    float _S6333 = (*_S6328).x;
    ushort * _S6334 = packed_25 + _S6324;
    float3  _S6335 = _S6321 + make_float3 (pSH13_17) * make_float3 (_S6329 + (mm0_420.y - _S6329) * (float(*_S6330) * 0.00001525902189314f), _S6331 + (mm1_420.y - _S6331) * (float(*_S6332) * 0.00001525902189314f), _S6333 + ((*_S6328).y - _S6333) * (float(*_S6334) * 0.00001525902189314f));
    longlong _S6336 = base_25 + longlong(int(39) >> pair_19) * pitch_19 + longlong(int(39) & pair_19);
    longlong _S6337 = base_25 + longlong(int(40) >> pair_19) * pitch_19 + longlong(int(40) & pair_19);
    longlong _S6338 = base_25 + longlong(int(41) >> pair_19) * pitch_19 + longlong(int(41) & pair_19);
    longlong _S6339 = _S6336 / bounds_stride_25;
    float2  mm0_421 = *(bounds_25 + int(_S6339));
    longlong _S6340 = _S6337 / bounds_stride_25;
    float2  mm1_421 = *(bounds_25 + int(_S6340));
    longlong _S6341 = _S6338 / bounds_stride_25;
    float2  * _S6342 = bounds_25 + int(_S6341);
    float _S6343 = mm0_421.x;
    ushort * _S6344 = packed_25 + _S6336;
    float _S6345 = mm1_421.x;
    ushort * _S6346 = packed_25 + _S6337;
    float _S6347 = (*_S6342).x;
    ushort * _S6348 = packed_25 + _S6338;
    float3  _S6349 = _S6335 + make_float3 (pSH14_17) * make_float3 (_S6343 + (mm0_421.y - _S6343) * (float(*_S6344) * 0.00001525902189314f), _S6345 + (mm1_421.y - _S6345) * (float(*_S6346) * 0.00001525902189314f), _S6347 + ((*_S6342).y - _S6347) * (float(*_S6348) * 0.00001525902189314f));
    longlong _S6350 = base_25 + longlong(int(42) >> pair_19) * pitch_19 + longlong(int(42) & pair_19);
    longlong _S6351 = base_25 + longlong(int(43) >> pair_19) * pitch_19 + longlong(int(43) & pair_19);
    longlong _S6352 = base_25 + longlong(int(44) >> pair_19) * pitch_19 + longlong(int(44) & pair_19);
    longlong _S6353 = _S6350 / bounds_stride_25;
    float2  mm0_422 = *(bounds_25 + int(_S6353));
    longlong _S6354 = _S6351 / bounds_stride_25;
    float2  mm1_422 = *(bounds_25 + int(_S6354));
    longlong _S6355 = _S6352 / bounds_stride_25;
    float2  * _S6356 = bounds_25 + int(_S6355);
    float _S6357 = mm0_422.x;
    ushort * _S6358 = packed_25 + _S6350;
    float _S6359 = mm1_422.x;
    ushort * _S6360 = packed_25 + _S6351;
    float _S6361 = (*_S6356).x;
    ushort * _S6362 = packed_25 + _S6352;
    float3  colors_71 = colors_70 + (_S6349 + make_float3 (pSH15_17) * make_float3 (_S6357 + (mm0_422.y - _S6357) * (float(*_S6358) * 0.00001525902189314f), _S6359 + (mm1_422.y - _S6359) * (float(*_S6360) * 0.00001525902189314f), _S6361 + ((*_S6356).y - _S6361) * (float(*_S6362) * 0.00001525902189314f)));
    float3  _S6363 = v_colors_37 * make_float3 (float((colors_71.x) >= -0.5f), float((colors_71.y) >= -0.5f), float((colors_71.z) >= -0.5f));
    float3  v_viewdir_80 = {};
    *v_coeff_dc_36 = *v_coeff_dc_36 + make_float3 (0.282094806432724f) * _S6363;
    float3  * _S6364 = v_coeffs_36 + int(0);
    *_S6364 = *_S6364 + make_float3 (-0.48860251903533936f * y_45) * _S6363;
    float3  * _S6365 = v_coeffs_36 + int(1);
    *_S6365 = *_S6365 + make_float3 (0.48860251903533936f * z_46) * _S6363;
    float3  * _S6366 = v_coeffs_36 + int(2);
    *_S6366 = *_S6366 + make_float3 (-0.48860251903533936f * x_49) * _S6363;
    longlong _S6367 = _S6183 / bounds_stride_25;
    float2  mm0_423 = *(bounds_25 + int(_S6367));
    longlong _S6368 = _S6184 / bounds_stride_25;
    float2  mm1_423 = *(bounds_25 + int(_S6368));
    longlong _S6369 = _S6185 / bounds_stride_25;
    float2  * _S6370 = bounds_25 + int(_S6369);
    float _S6371 = mm0_423.x;
    float _S6372 = mm1_423.x;
    float _S6373 = (*_S6370).x;
    float _S6374 = -0.48860251903533936f * dot_0(make_float3 (_S6371 + (mm0_423.y - _S6371) * (float(*_S6191) * 0.00001525902189314f), _S6372 + (mm1_423.y - _S6372) * (float(*_S6193) * 0.00001525902189314f), _S6373 + ((*_S6370).y - _S6373) * (float(*_S6195) * 0.00001525902189314f)), _S6363);
    longlong _S6375 = _S6155 / bounds_stride_25;
    float2  mm0_424 = *(bounds_25 + int(_S6375));
    longlong _S6376 = _S6156 / bounds_stride_25;
    float2  mm1_424 = *(bounds_25 + int(_S6376));
    longlong _S6377 = _S6157 / bounds_stride_25;
    float2  * _S6378 = bounds_25 + int(_S6377);
    float _S6379 = mm0_424.x;
    float _S6380 = mm1_424.x;
    float _S6381 = (*_S6378).x;
    float _S6382 = -0.48860251903533936f * dot_0(make_float3 (_S6379 + (mm0_424.y - _S6379) * (float(*_S6163) * 0.00001525902189314f), _S6380 + (mm1_424.y - _S6380) * (float(*_S6165) * 0.00001525902189314f), _S6381 + ((*_S6378).y - _S6381) * (float(*_S6167) * 0.00001525902189314f)), _S6363);
    longlong _S6383 = _S6169 / bounds_stride_25;
    float2  mm0_425 = *(bounds_25 + int(_S6383));
    longlong _S6384 = _S6170 / bounds_stride_25;
    float2  mm1_425 = *(bounds_25 + int(_S6384));
    longlong _S6385 = _S6171 / bounds_stride_25;
    float2  * _S6386 = bounds_25 + int(_S6385);
    float _S6387 = mm0_425.x;
    float _S6388 = mm1_425.x;
    float _S6389 = (*_S6386).x;
    float _S6390 = 0.48860251903533936f * dot_0(make_float3 (_S6387 + (mm0_425.y - _S6387) * (float(*_S6177) * 0.00001525902189314f), _S6388 + (mm1_425.y - _S6388) * (float(*_S6179) * 0.00001525902189314f), _S6389 + ((*_S6386).y - _S6389) * (float(*_S6181) * 0.00001525902189314f)), _S6363);
    float3  * _S6391 = v_coeffs_36 + int(3);
    *_S6391 = *_S6391 + make_float3 (pSH4_28) * _S6363;
    float3  * _S6392 = v_coeffs_36 + int(4);
    *_S6392 = *_S6392 + make_float3 (pSH5_28) * _S6363;
    float3  * _S6393 = v_coeffs_36 + int(5);
    *_S6393 = *_S6393 + make_float3 (pSH6_31) * _S6363;
    float3  * _S6394 = v_coeffs_36 + int(6);
    *_S6394 = *_S6394 + make_float3 (pSH7_28) * _S6363;
    float3  * _S6395 = v_coeffs_36 + int(7);
    *_S6395 = *_S6395 + make_float3 (pSH8_28) * _S6363;
    float fC1_y_12 = -2.0f * y_45;
    float fS1_x_12 = 2.0f * y_45;
    float pSH6_z_16 = 1.89234936237335205f * z_46;
    float pSH7_z_14 = -1.09254848957061768f * x_49;
    float pSH5_z_14 = -1.09254848957061768f * y_45;
    float pSH8_x_20 = 0.54627424478530884f * _S6196;
    float pSH8_y_14 = 0.54627424478530884f * fC1_y_12;
    float pSH4_x_14 = 0.54627424478530884f * fS1_x_12;
    longlong _S6396 = _S6197 / bounds_stride_25;
    float2  mm0_426 = *(bounds_25 + int(_S6396));
    longlong _S6397 = _S6198 / bounds_stride_25;
    float2  mm1_426 = *(bounds_25 + int(_S6397));
    longlong _S6398 = _S6199 / bounds_stride_25;
    float2  * _S6399 = bounds_25 + int(_S6398);
    float _S6400 = mm0_426.x;
    float _S6401 = mm1_426.x;
    float _S6402 = (*_S6399).x;
    float3  _S6403 = make_float3 (pSH4_x_14) * make_float3 (_S6400 + (mm0_426.y - _S6400) * (float(*_S6205) * 0.00001525902189314f), _S6401 + (mm1_426.y - _S6401) * (float(*_S6207) * 0.00001525902189314f), _S6402 + ((*_S6399).y - _S6402) * (float(*_S6209) * 0.00001525902189314f));
    longlong _S6404 = _S6253 / bounds_stride_25;
    float2  mm0_427 = *(bounds_25 + int(_S6404));
    longlong _S6405 = _S6254 / bounds_stride_25;
    float2  mm1_427 = *(bounds_25 + int(_S6405));
    longlong _S6406 = _S6255 / bounds_stride_25;
    float2  * _S6407 = bounds_25 + int(_S6406);
    float _S6408 = mm0_427.x;
    float _S6409 = mm1_427.x;
    float _S6410 = (*_S6407).x;
    float3  _S6411 = _S6403 + make_float3 (pSH8_x_20) * make_float3 (_S6408 + (mm0_427.y - _S6408) * (float(*_S6261) * 0.00001525902189314f), _S6409 + (mm1_427.y - _S6409) * (float(*_S6263) * 0.00001525902189314f), _S6410 + ((*_S6407).y - _S6410) * (float(*_S6265) * 0.00001525902189314f));
    longlong _S6412 = _S6239 / bounds_stride_25;
    float2  mm0_428 = *(bounds_25 + int(_S6412));
    longlong _S6413 = _S6240 / bounds_stride_25;
    float2  mm1_428 = *(bounds_25 + int(_S6413));
    longlong _S6414 = _S6241 / bounds_stride_25;
    float2  * _S6415 = bounds_25 + int(_S6414);
    float _S6416 = mm0_428.x;
    float _S6417 = mm1_428.x;
    float _S6418 = (*_S6415).x;
    float v_x_38 = _S6374 + dot_0(_S6363, _S6411 + make_float3 (fTmp0B_35) * make_float3 (_S6416 + (mm0_428.y - _S6416) * (float(*_S6247) * 0.00001525902189314f), _S6417 + (mm1_428.y - _S6417) * (float(*_S6249) * 0.00001525902189314f), _S6418 + ((*_S6415).y - _S6418) * (float(*_S6251) * 0.00001525902189314f)));
    longlong _S6419 = _S6197 / bounds_stride_25;
    float2  mm0_429 = *(bounds_25 + int(_S6419));
    longlong _S6420 = _S6198 / bounds_stride_25;
    float2  mm1_429 = *(bounds_25 + int(_S6420));
    longlong _S6421 = _S6199 / bounds_stride_25;
    float2  * _S6422 = bounds_25 + int(_S6421);
    float _S6423 = mm0_429.x;
    float _S6424 = mm1_429.x;
    float _S6425 = (*_S6422).x;
    float3  _S6426 = make_float3 (pSH8_x_20) * make_float3 (_S6423 + (mm0_429.y - _S6423) * (float(*_S6205) * 0.00001525902189314f), _S6424 + (mm1_429.y - _S6424) * (float(*_S6207) * 0.00001525902189314f), _S6425 + ((*_S6422).y - _S6425) * (float(*_S6209) * 0.00001525902189314f));
    longlong _S6427 = _S6253 / bounds_stride_25;
    float2  mm0_430 = *(bounds_25 + int(_S6427));
    longlong _S6428 = _S6254 / bounds_stride_25;
    float2  mm1_430 = *(bounds_25 + int(_S6428));
    longlong _S6429 = _S6255 / bounds_stride_25;
    float2  * _S6430 = bounds_25 + int(_S6429);
    float _S6431 = mm0_430.x;
    float _S6432 = mm1_430.x;
    float _S6433 = (*_S6430).x;
    float3  _S6434 = _S6426 + make_float3 (pSH8_y_14) * make_float3 (_S6431 + (mm0_430.y - _S6431) * (float(*_S6261) * 0.00001525902189314f), _S6432 + (mm1_430.y - _S6432) * (float(*_S6263) * 0.00001525902189314f), _S6433 + ((*_S6430).y - _S6433) * (float(*_S6265) * 0.00001525902189314f));
    longlong _S6435 = _S6211 / bounds_stride_25;
    float2  mm0_431 = *(bounds_25 + int(_S6435));
    longlong _S6436 = _S6212 / bounds_stride_25;
    float2  mm1_431 = *(bounds_25 + int(_S6436));
    longlong _S6437 = _S6213 / bounds_stride_25;
    float2  * _S6438 = bounds_25 + int(_S6437);
    float _S6439 = mm0_431.x;
    float _S6440 = mm1_431.x;
    float _S6441 = (*_S6438).x;
    float v_y_38 = _S6382 + dot_0(_S6363, _S6434 + make_float3 (fTmp0B_35) * make_float3 (_S6439 + (mm0_431.y - _S6439) * (float(*_S6219) * 0.00001525902189314f), _S6440 + (mm1_431.y - _S6440) * (float(*_S6221) * 0.00001525902189314f), _S6441 + ((*_S6438).y - _S6441) * (float(*_S6223) * 0.00001525902189314f)));
    longlong _S6442 = _S6225 / bounds_stride_25;
    float2  mm0_432 = *(bounds_25 + int(_S6442));
    longlong _S6443 = _S6226 / bounds_stride_25;
    float2  mm1_432 = *(bounds_25 + int(_S6443));
    longlong _S6444 = _S6227 / bounds_stride_25;
    float2  * _S6445 = bounds_25 + int(_S6444);
    float _S6446 = mm0_432.x;
    float _S6447 = mm1_432.x;
    float _S6448 = (*_S6445).x;
    float3  _S6449 = make_float3 (pSH6_z_16) * make_float3 (_S6446 + (mm0_432.y - _S6446) * (float(*_S6233) * 0.00001525902189314f), _S6447 + (mm1_432.y - _S6447) * (float(*_S6235) * 0.00001525902189314f), _S6448 + ((*_S6445).y - _S6448) * (float(*_S6237) * 0.00001525902189314f));
    longlong _S6450 = _S6239 / bounds_stride_25;
    float2  mm0_433 = *(bounds_25 + int(_S6450));
    longlong _S6451 = _S6240 / bounds_stride_25;
    float2  mm1_433 = *(bounds_25 + int(_S6451));
    longlong _S6452 = _S6241 / bounds_stride_25;
    float2  * _S6453 = bounds_25 + int(_S6452);
    float _S6454 = mm0_433.x;
    float _S6455 = mm1_433.x;
    float _S6456 = (*_S6453).x;
    float3  _S6457 = _S6449 + make_float3 (pSH7_z_14) * make_float3 (_S6454 + (mm0_433.y - _S6454) * (float(*_S6247) * 0.00001525902189314f), _S6455 + (mm1_433.y - _S6455) * (float(*_S6249) * 0.00001525902189314f), _S6456 + ((*_S6453).y - _S6456) * (float(*_S6251) * 0.00001525902189314f));
    longlong _S6458 = _S6211 / bounds_stride_25;
    float2  mm0_434 = *(bounds_25 + int(_S6458));
    longlong _S6459 = _S6212 / bounds_stride_25;
    float2  mm1_434 = *(bounds_25 + int(_S6459));
    longlong _S6460 = _S6213 / bounds_stride_25;
    float2  * _S6461 = bounds_25 + int(_S6460);
    float _S6462 = mm0_434.x;
    float _S6463 = mm1_434.x;
    float _S6464 = (*_S6461).x;
    float v_z_30 = _S6390 + dot_0(_S6363, _S6457 + make_float3 (pSH5_z_14) * make_float3 (_S6462 + (mm0_434.y - _S6462) * (float(*_S6219) * 0.00001525902189314f), _S6463 + (mm1_434.y - _S6463) * (float(*_S6221) * 0.00001525902189314f), _S6464 + ((*_S6461).y - _S6464) * (float(*_S6223) * 0.00001525902189314f)));
    float3  * _S6465 = v_coeffs_36 + int(8);
    *_S6465 = *_S6465 + make_float3 (pSH9_17) * _S6363;
    float3  * _S6466 = v_coeffs_36 + int(9);
    *_S6466 = *_S6466 + make_float3 (pSH10_17) * _S6363;
    float3  * _S6467 = v_coeffs_36 + int(10);
    *_S6467 = *_S6467 + make_float3 (pSH11_17) * _S6363;
    float3  * _S6468 = v_coeffs_36 + int(11);
    *_S6468 = *_S6468 + make_float3 (pSH12_20) * _S6363;
    float3  * _S6469 = v_coeffs_36 + int(12);
    *_S6469 = *_S6469 + make_float3 (pSH13_17) * _S6363;
    float3  * _S6470 = v_coeffs_36 + int(13);
    *_S6470 = *_S6470 + make_float3 (pSH14_17) * _S6363;
    float3  * _S6471 = v_coeffs_36 + int(14);
    *_S6471 = *_S6471 + make_float3 (pSH15_17) * _S6363;
    float fTmp0C_z_12 = -4.57045793533325195f * z_46;
    float _S6472 = x_49 * _S6196;
    float _S6473 = y_45 * _S6196;
    float pSH12_z_10 = 5.59764480590820312f * z2_22 - 1.11952900886535645f;
    float pSH13_z_8 = fTmp0C_z_12 * x_49;
    float pSH11_z_8 = fTmp0C_z_12 * y_45;
    float pSH14_x_12 = fTmp1B_22 * _S6196;
    float pSH14_y_8 = fTmp1B_22 * fC1_y_12;
    float pSH14_z_8 = 1.44530570507049561f * fC1_22;
    float pSH10_x_8 = fTmp1B_22 * fS1_x_12;
    float pSH10_z_8 = 1.44530570507049561f * fS1_22;
    float pSH15_x_8 = -0.59004360437393188f * (fC1_22 + _S6472 - y_45 * fS1_x_12);
    float pSH15_y_8 = -0.59004360437393188f * (x_49 * fC1_y_12 - fS1_22 - _S6473);
    float pSH9_x_8 = -0.59004360437393188f * (fS1_22 + x_49 * fS1_x_12 + _S6473);
    float pSH9_y_8 = -0.59004360437393188f * (_S6472 + fC1_22 + y_45 * fC1_y_12);
    longlong _S6474 = _S6266 / bounds_stride_25;
    float2  mm0_435 = *(bounds_25 + int(_S6474));
    longlong _S6475 = _S6267 / bounds_stride_25;
    float2  mm1_435 = *(bounds_25 + int(_S6475));
    longlong _S6476 = _S6268 / bounds_stride_25;
    float2  * _S6477 = bounds_25 + int(_S6476);
    float _S6478 = mm0_435.x;
    float _S6479 = mm1_435.x;
    float _S6480 = (*_S6477).x;
    float3  _S6481 = make_float3 (pSH9_x_8) * make_float3 (_S6478 + (mm0_435.y - _S6478) * (float(*_S6274) * 0.00001525902189314f), _S6479 + (mm1_435.y - _S6479) * (float(*_S6276) * 0.00001525902189314f), _S6480 + ((*_S6477).y - _S6480) * (float(*_S6278) * 0.00001525902189314f));
    longlong _S6482 = _S6350 / bounds_stride_25;
    float2  mm0_436 = *(bounds_25 + int(_S6482));
    longlong _S6483 = _S6351 / bounds_stride_25;
    float2  mm1_436 = *(bounds_25 + int(_S6483));
    longlong _S6484 = _S6352 / bounds_stride_25;
    float2  * _S6485 = bounds_25 + int(_S6484);
    float _S6486 = mm0_436.x;
    float _S6487 = mm1_436.x;
    float _S6488 = (*_S6485).x;
    float3  _S6489 = _S6481 + make_float3 (pSH15_x_8) * make_float3 (_S6486 + (mm0_436.y - _S6486) * (float(*_S6358) * 0.00001525902189314f), _S6487 + (mm1_436.y - _S6487) * (float(*_S6360) * 0.00001525902189314f), _S6488 + ((*_S6485).y - _S6488) * (float(*_S6362) * 0.00001525902189314f));
    longlong _S6490 = _S6280 / bounds_stride_25;
    float2  mm0_437 = *(bounds_25 + int(_S6490));
    longlong _S6491 = _S6281 / bounds_stride_25;
    float2  mm1_437 = *(bounds_25 + int(_S6491));
    longlong _S6492 = _S6282 / bounds_stride_25;
    float2  * _S6493 = bounds_25 + int(_S6492);
    float _S6494 = mm0_437.x;
    float _S6495 = mm1_437.x;
    float _S6496 = (*_S6493).x;
    float3  _S6497 = _S6489 + make_float3 (pSH10_x_8) * make_float3 (_S6494 + (mm0_437.y - _S6494) * (float(*_S6288) * 0.00001525902189314f), _S6495 + (mm1_437.y - _S6495) * (float(*_S6290) * 0.00001525902189314f), _S6496 + ((*_S6493).y - _S6496) * (float(*_S6292) * 0.00001525902189314f));
    longlong _S6498 = _S6336 / bounds_stride_25;
    float2  mm0_438 = *(bounds_25 + int(_S6498));
    longlong _S6499 = _S6337 / bounds_stride_25;
    float2  mm1_438 = *(bounds_25 + int(_S6499));
    longlong _S6500 = _S6338 / bounds_stride_25;
    float2  * _S6501 = bounds_25 + int(_S6500);
    float _S6502 = mm0_438.x;
    float _S6503 = mm1_438.x;
    float _S6504 = (*_S6501).x;
    float3  _S6505 = _S6497 + make_float3 (pSH14_x_12) * make_float3 (_S6502 + (mm0_438.y - _S6502) * (float(*_S6344) * 0.00001525902189314f), _S6503 + (mm1_438.y - _S6503) * (float(*_S6346) * 0.00001525902189314f), _S6504 + ((*_S6501).y - _S6504) * (float(*_S6348) * 0.00001525902189314f));
    longlong _S6506 = _S6322 / bounds_stride_25;
    float2  mm0_439 = *(bounds_25 + int(_S6506));
    longlong _S6507 = _S6323 / bounds_stride_25;
    float2  mm1_439 = *(bounds_25 + int(_S6507));
    longlong _S6508 = _S6324 / bounds_stride_25;
    float2  * _S6509 = bounds_25 + int(_S6508);
    float _S6510 = mm0_439.x;
    float _S6511 = mm1_439.x;
    float _S6512 = (*_S6509).x;
    float v_x_39 = v_x_38 + dot_0(_S6363, _S6505 + make_float3 (fTmp0C_22) * make_float3 (_S6510 + (mm0_439.y - _S6510) * (float(*_S6330) * 0.00001525902189314f), _S6511 + (mm1_439.y - _S6511) * (float(*_S6332) * 0.00001525902189314f), _S6512 + ((*_S6509).y - _S6512) * (float(*_S6334) * 0.00001525902189314f)));
    longlong _S6513 = _S6266 / bounds_stride_25;
    float2  mm0_440 = *(bounds_25 + int(_S6513));
    longlong _S6514 = _S6267 / bounds_stride_25;
    float2  mm1_440 = *(bounds_25 + int(_S6514));
    longlong _S6515 = _S6268 / bounds_stride_25;
    float2  * _S6516 = bounds_25 + int(_S6515);
    float _S6517 = mm0_440.x;
    float _S6518 = mm1_440.x;
    float _S6519 = (*_S6516).x;
    float3  _S6520 = make_float3 (pSH9_y_8) * make_float3 (_S6517 + (mm0_440.y - _S6517) * (float(*_S6274) * 0.00001525902189314f), _S6518 + (mm1_440.y - _S6518) * (float(*_S6276) * 0.00001525902189314f), _S6519 + ((*_S6516).y - _S6519) * (float(*_S6278) * 0.00001525902189314f));
    longlong _S6521 = _S6350 / bounds_stride_25;
    float2  mm0_441 = *(bounds_25 + int(_S6521));
    longlong _S6522 = _S6351 / bounds_stride_25;
    float2  mm1_441 = *(bounds_25 + int(_S6522));
    longlong _S6523 = _S6352 / bounds_stride_25;
    float2  * _S6524 = bounds_25 + int(_S6523);
    float _S6525 = mm0_441.x;
    float _S6526 = mm1_441.x;
    float _S6527 = (*_S6524).x;
    float3  _S6528 = _S6520 + make_float3 (pSH15_y_8) * make_float3 (_S6525 + (mm0_441.y - _S6525) * (float(*_S6358) * 0.00001525902189314f), _S6526 + (mm1_441.y - _S6526) * (float(*_S6360) * 0.00001525902189314f), _S6527 + ((*_S6524).y - _S6527) * (float(*_S6362) * 0.00001525902189314f));
    longlong _S6529 = _S6280 / bounds_stride_25;
    float2  mm0_442 = *(bounds_25 + int(_S6529));
    longlong _S6530 = _S6281 / bounds_stride_25;
    float2  mm1_442 = *(bounds_25 + int(_S6530));
    longlong _S6531 = _S6282 / bounds_stride_25;
    float2  * _S6532 = bounds_25 + int(_S6531);
    float _S6533 = mm0_442.x;
    float _S6534 = mm1_442.x;
    float _S6535 = (*_S6532).x;
    float3  _S6536 = _S6528 + make_float3 (pSH14_x_12) * make_float3 (_S6533 + (mm0_442.y - _S6533) * (float(*_S6288) * 0.00001525902189314f), _S6534 + (mm1_442.y - _S6534) * (float(*_S6290) * 0.00001525902189314f), _S6535 + ((*_S6532).y - _S6535) * (float(*_S6292) * 0.00001525902189314f));
    longlong _S6537 = _S6336 / bounds_stride_25;
    float2  mm0_443 = *(bounds_25 + int(_S6537));
    longlong _S6538 = _S6337 / bounds_stride_25;
    float2  mm1_443 = *(bounds_25 + int(_S6538));
    longlong _S6539 = _S6338 / bounds_stride_25;
    float2  * _S6540 = bounds_25 + int(_S6539);
    float _S6541 = mm0_443.x;
    float _S6542 = mm1_443.x;
    float _S6543 = (*_S6540).x;
    float3  _S6544 = _S6536 + make_float3 (pSH14_y_8) * make_float3 (_S6541 + (mm0_443.y - _S6541) * (float(*_S6344) * 0.00001525902189314f), _S6542 + (mm1_443.y - _S6542) * (float(*_S6346) * 0.00001525902189314f), _S6543 + ((*_S6540).y - _S6543) * (float(*_S6348) * 0.00001525902189314f));
    longlong _S6545 = _S6294 / bounds_stride_25;
    float2  mm0_444 = *(bounds_25 + int(_S6545));
    longlong _S6546 = _S6295 / bounds_stride_25;
    float2  mm1_444 = *(bounds_25 + int(_S6546));
    longlong _S6547 = _S6296 / bounds_stride_25;
    float2  * _S6548 = bounds_25 + int(_S6547);
    float _S6549 = mm0_444.x;
    float _S6550 = mm1_444.x;
    float _S6551 = (*_S6548).x;
    float v_y_39 = v_y_38 + dot_0(_S6363, _S6544 + make_float3 (fTmp0C_22) * make_float3 (_S6549 + (mm0_444.y - _S6549) * (float(*_S6302) * 0.00001525902189314f), _S6550 + (mm1_444.y - _S6550) * (float(*_S6304) * 0.00001525902189314f), _S6551 + ((*_S6548).y - _S6551) * (float(*_S6306) * 0.00001525902189314f)));
    longlong _S6552 = _S6308 / bounds_stride_25;
    float2  mm0_445 = *(bounds_25 + int(_S6552));
    longlong _S6553 = _S6309 / bounds_stride_25;
    float2  mm1_445 = *(bounds_25 + int(_S6553));
    longlong _S6554 = _S6310 / bounds_stride_25;
    float2  * _S6555 = bounds_25 + int(_S6554);
    float _S6556 = mm0_445.x;
    float _S6557 = mm1_445.x;
    float _S6558 = (*_S6555).x;
    float3  _S6559 = make_float3 (pSH12_z_10) * make_float3 (_S6556 + (mm0_445.y - _S6556) * (float(*_S6316) * 0.00001525902189314f), _S6557 + (mm1_445.y - _S6557) * (float(*_S6318) * 0.00001525902189314f), _S6558 + ((*_S6555).y - _S6558) * (float(*_S6320) * 0.00001525902189314f));
    longlong _S6560 = _S6322 / bounds_stride_25;
    float2  mm0_446 = *(bounds_25 + int(_S6560));
    longlong _S6561 = _S6323 / bounds_stride_25;
    float2  mm1_446 = *(bounds_25 + int(_S6561));
    longlong _S6562 = _S6324 / bounds_stride_25;
    float2  * _S6563 = bounds_25 + int(_S6562);
    float _S6564 = mm0_446.x;
    float _S6565 = mm1_446.x;
    float _S6566 = (*_S6563).x;
    float3  _S6567 = _S6559 + make_float3 (pSH13_z_8) * make_float3 (_S6564 + (mm0_446.y - _S6564) * (float(*_S6330) * 0.00001525902189314f), _S6565 + (mm1_446.y - _S6565) * (float(*_S6332) * 0.00001525902189314f), _S6566 + ((*_S6563).y - _S6566) * (float(*_S6334) * 0.00001525902189314f));
    longlong _S6568 = _S6294 / bounds_stride_25;
    float2  mm0_447 = *(bounds_25 + int(_S6568));
    longlong _S6569 = _S6295 / bounds_stride_25;
    float2  mm1_447 = *(bounds_25 + int(_S6569));
    longlong _S6570 = _S6296 / bounds_stride_25;
    float2  * _S6571 = bounds_25 + int(_S6570);
    float _S6572 = mm0_447.x;
    float _S6573 = mm1_447.x;
    float _S6574 = (*_S6571).x;
    float3  _S6575 = _S6567 + make_float3 (pSH11_z_8) * make_float3 (_S6572 + (mm0_447.y - _S6572) * (float(*_S6302) * 0.00001525902189314f), _S6573 + (mm1_447.y - _S6573) * (float(*_S6304) * 0.00001525902189314f), _S6574 + ((*_S6571).y - _S6574) * (float(*_S6306) * 0.00001525902189314f));
    longlong _S6576 = _S6336 / bounds_stride_25;
    float2  mm0_448 = *(bounds_25 + int(_S6576));
    longlong _S6577 = _S6337 / bounds_stride_25;
    float2  mm1_448 = *(bounds_25 + int(_S6577));
    longlong _S6578 = _S6338 / bounds_stride_25;
    float2  * _S6579 = bounds_25 + int(_S6578);
    float _S6580 = mm0_448.x;
    float _S6581 = mm1_448.x;
    float _S6582 = (*_S6579).x;
    float3  _S6583 = _S6575 + make_float3 (pSH14_z_8) * make_float3 (_S6580 + (mm0_448.y - _S6580) * (float(*_S6344) * 0.00001525902189314f), _S6581 + (mm1_448.y - _S6581) * (float(*_S6346) * 0.00001525902189314f), _S6582 + ((*_S6579).y - _S6582) * (float(*_S6348) * 0.00001525902189314f));
    longlong _S6584 = _S6280 / bounds_stride_25;
    float2  mm0_449 = *(bounds_25 + int(_S6584));
    longlong _S6585 = _S6281 / bounds_stride_25;
    float2  mm1_449 = *(bounds_25 + int(_S6585));
    longlong _S6586 = _S6282 / bounds_stride_25;
    float2  * _S6587 = bounds_25 + int(_S6586);
    float _S6588 = mm0_449.x;
    float _S6589 = mm1_449.x;
    float _S6590 = (*_S6587).x;
    float3  dir_n_28 = make_float3 (x_49, y_45, z_46);
    float3  v_dir_n_44 = make_float3 (v_x_39, v_y_39, v_z_30 + dot_0(_S6363, _S6583 + make_float3 (pSH10_z_8) * make_float3 (_S6588 + (mm0_449.y - _S6588) * (float(*_S6288) * 0.00001525902189314f), _S6589 + (mm1_449.y - _S6589) * (float(*_S6290) * 0.00001525902189314f), _S6590 + ((*_S6587).y - _S6590) * (float(*_S6292) * 0.00001525902189314f))));
    float3  v_viewdir_81 = v_viewdir_80 + (v_dir_n_44 - make_float3 (dot_0(v_dir_n_44, dir_n_28)) * dir_n_28) * make_float3 (inv_norm_47);
    Matrix<float, 3, 3>  _S6591 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S6592;
    (&_S6592)->primal_0 = _S6149;
    (&_S6592)->differential_0 = _S6591;
    float3  _S6593 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S6594;
    (&_S6594)->primal_0 = t_55;
    (&_S6594)->differential_0 = _S6593;
    s_bwd_prop_mul_0(&_S6592, &_S6594, v_viewdir_81);
    Matrix<float, 3, 3>  _S6595 = transpose_0(_S6592.differential_0);
    *v_mean_36 = *v_mean_36 + v_viewdir_81;
    *v_R_36 = *v_R_36 + _S6595;
    *v_t_36 = *v_t_36 + _S6594.differential_0;
    return;
}

inline __device__ void sh3_to_color_q16_vjp_atomic(float3  mean_56, Matrix<float, 3, 3>  R_56, float3  t_56, float3  coeff_dc_61, ushort * packed_26, float2  * bounds_26, longlong base_26, longlong bounds_stride_26, longlong pair_pitch_26, float3  v_colors_38, float3  * v_coeff_dc_37, float3  * v_coeffs_37, float3  * v_mean_37, Matrix<float, 3, 3>  * v_R_37, float3  * v_t_37)
{
    Matrix<float, 3, 3>  _S6596 = transpose_0(R_56);
    float3  _S6597 = mean_56 + mul_0(_S6596, t_56);
    float3  colors_72 = make_float3 (0.282094806432724f) * coeff_dc_61;
    float _S6598 = _S6597.x;
    float _S6599 = _S6597.y;
    float _S6600 = _S6597.z;
    float inv_norm_48 = (F32_rsqrt((_S6598 * _S6598 + _S6599 * _S6599 + _S6600 * _S6600)));
    float x_50 = _S6598 * inv_norm_48;
    float y_46 = _S6599 * inv_norm_48;
    float z_47 = _S6600 * inv_norm_48;
    float _S6601 = - y_46;
    int pair_20 = int((I64_min((pair_pitch_26), (1LL))));
    longlong pitch_20 = pair_pitch_26 + longlong(int(1) - pair_20);
    longlong _S6602 = base_26 + longlong(int(0) >> pair_20) * pitch_20 + longlong(int(0) & pair_20);
    longlong _S6603 = base_26 + longlong(int(1) >> pair_20) * pitch_20 + longlong(int(1) & pair_20);
    longlong _S6604 = base_26 + longlong(int(2) >> pair_20) * pitch_20 + longlong(int(2) & pair_20);
    longlong _S6605 = _S6602 / bounds_stride_26;
    float2  mm0_450 = *(bounds_26 + int(_S6605));
    longlong _S6606 = _S6603 / bounds_stride_26;
    float2  mm1_450 = *(bounds_26 + int(_S6606));
    longlong _S6607 = _S6604 / bounds_stride_26;
    float2  * _S6608 = bounds_26 + int(_S6607);
    float _S6609 = mm0_450.x;
    ushort * _S6610 = packed_26 + _S6602;
    float _S6611 = mm1_450.x;
    ushort * _S6612 = packed_26 + _S6603;
    float _S6613 = (*_S6608).x;
    ushort * _S6614 = packed_26 + _S6604;
    float3  _S6615 = make_float3 (_S6601) * make_float3 (_S6609 + (mm0_450.y - _S6609) * (float(*_S6610) * 0.00001525902189314f), _S6611 + (mm1_450.y - _S6611) * (float(*_S6612) * 0.00001525902189314f), _S6613 + ((*_S6608).y - _S6613) * (float(*_S6614) * 0.00001525902189314f));
    longlong _S6616 = base_26 + longlong(int(3) >> pair_20) * pitch_20 + longlong(int(3) & pair_20);
    longlong _S6617 = base_26 + longlong(int(4) >> pair_20) * pitch_20 + longlong(int(4) & pair_20);
    longlong _S6618 = base_26 + longlong(int(5) >> pair_20) * pitch_20 + longlong(int(5) & pair_20);
    longlong _S6619 = _S6616 / bounds_stride_26;
    float2  mm0_451 = *(bounds_26 + int(_S6619));
    longlong _S6620 = _S6617 / bounds_stride_26;
    float2  mm1_451 = *(bounds_26 + int(_S6620));
    longlong _S6621 = _S6618 / bounds_stride_26;
    float2  * _S6622 = bounds_26 + int(_S6621);
    float _S6623 = mm0_451.x;
    ushort * _S6624 = packed_26 + _S6616;
    float _S6625 = mm1_451.x;
    ushort * _S6626 = packed_26 + _S6617;
    float _S6627 = (*_S6622).x;
    ushort * _S6628 = packed_26 + _S6618;
    float3  _S6629 = _S6615 + make_float3 (z_47) * make_float3 (_S6623 + (mm0_451.y - _S6623) * (float(*_S6624) * 0.00001525902189314f), _S6625 + (mm1_451.y - _S6625) * (float(*_S6626) * 0.00001525902189314f), _S6627 + ((*_S6622).y - _S6627) * (float(*_S6628) * 0.00001525902189314f));
    longlong _S6630 = base_26 + longlong(int(6) >> pair_20) * pitch_20 + longlong(int(6) & pair_20);
    longlong _S6631 = base_26 + longlong(int(7) >> pair_20) * pitch_20 + longlong(int(7) & pair_20);
    longlong _S6632 = base_26 + longlong(int(8) >> pair_20) * pitch_20 + longlong(int(8) & pair_20);
    longlong _S6633 = _S6630 / bounds_stride_26;
    float2  mm0_452 = *(bounds_26 + int(_S6633));
    longlong _S6634 = _S6631 / bounds_stride_26;
    float2  mm1_452 = *(bounds_26 + int(_S6634));
    longlong _S6635 = _S6632 / bounds_stride_26;
    float2  * _S6636 = bounds_26 + int(_S6635);
    float _S6637 = mm0_452.x;
    ushort * _S6638 = packed_26 + _S6630;
    float _S6639 = mm1_452.x;
    ushort * _S6640 = packed_26 + _S6631;
    float _S6641 = (*_S6636).x;
    ushort * _S6642 = packed_26 + _S6632;
    float3  colors_73 = colors_72 + make_float3 (0.48860251903533936f) * (_S6629 - make_float3 (x_50) * make_float3 (_S6637 + (mm0_452.y - _S6637) * (float(*_S6638) * 0.00001525902189314f), _S6639 + (mm1_452.y - _S6639) * (float(*_S6640) * 0.00001525902189314f), _S6641 + ((*_S6636).y - _S6641) * (float(*_S6642) * 0.00001525902189314f)));
    float z2_23 = z_47 * z_47;
    float fTmp0B_36 = -1.09254848957061768f * z_47;
    float fC1_23 = x_50 * x_50 - y_46 * y_46;
    float _S6643 = 2.0f * x_50;
    float fS1_23 = _S6643 * y_46;
    float pSH6_32 = 0.94617468118667603f * z2_23 - 0.31539157032966614f;
    float pSH7_29 = fTmp0B_36 * x_50;
    float pSH5_29 = fTmp0B_36 * y_46;
    float pSH8_29 = 0.54627424478530884f * fC1_23;
    float pSH4_29 = 0.54627424478530884f * fS1_23;
    longlong _S6644 = base_26 + longlong(int(9) >> pair_20) * pitch_20 + longlong(int(9) & pair_20);
    longlong _S6645 = base_26 + longlong(int(10) >> pair_20) * pitch_20 + longlong(int(10) & pair_20);
    longlong _S6646 = base_26 + longlong(int(11) >> pair_20) * pitch_20 + longlong(int(11) & pair_20);
    longlong _S6647 = _S6644 / bounds_stride_26;
    float2  mm0_453 = *(bounds_26 + int(_S6647));
    longlong _S6648 = _S6645 / bounds_stride_26;
    float2  mm1_453 = *(bounds_26 + int(_S6648));
    longlong _S6649 = _S6646 / bounds_stride_26;
    float2  * _S6650 = bounds_26 + int(_S6649);
    float _S6651 = mm0_453.x;
    ushort * _S6652 = packed_26 + _S6644;
    float _S6653 = mm1_453.x;
    ushort * _S6654 = packed_26 + _S6645;
    float _S6655 = (*_S6650).x;
    ushort * _S6656 = packed_26 + _S6646;
    float3  _S6657 = make_float3 (pSH4_29) * make_float3 (_S6651 + (mm0_453.y - _S6651) * (float(*_S6652) * 0.00001525902189314f), _S6653 + (mm1_453.y - _S6653) * (float(*_S6654) * 0.00001525902189314f), _S6655 + ((*_S6650).y - _S6655) * (float(*_S6656) * 0.00001525902189314f));
    longlong _S6658 = base_26 + longlong(int(12) >> pair_20) * pitch_20 + longlong(int(12) & pair_20);
    longlong _S6659 = base_26 + longlong(int(13) >> pair_20) * pitch_20 + longlong(int(13) & pair_20);
    longlong _S6660 = base_26 + longlong(int(14) >> pair_20) * pitch_20 + longlong(int(14) & pair_20);
    longlong _S6661 = _S6658 / bounds_stride_26;
    float2  mm0_454 = *(bounds_26 + int(_S6661));
    longlong _S6662 = _S6659 / bounds_stride_26;
    float2  mm1_454 = *(bounds_26 + int(_S6662));
    longlong _S6663 = _S6660 / bounds_stride_26;
    float2  * _S6664 = bounds_26 + int(_S6663);
    float _S6665 = mm0_454.x;
    ushort * _S6666 = packed_26 + _S6658;
    float _S6667 = mm1_454.x;
    ushort * _S6668 = packed_26 + _S6659;
    float _S6669 = (*_S6664).x;
    ushort * _S6670 = packed_26 + _S6660;
    float3  _S6671 = _S6657 + make_float3 (pSH5_29) * make_float3 (_S6665 + (mm0_454.y - _S6665) * (float(*_S6666) * 0.00001525902189314f), _S6667 + (mm1_454.y - _S6667) * (float(*_S6668) * 0.00001525902189314f), _S6669 + ((*_S6664).y - _S6669) * (float(*_S6670) * 0.00001525902189314f));
    longlong _S6672 = base_26 + longlong(int(15) >> pair_20) * pitch_20 + longlong(int(15) & pair_20);
    longlong _S6673 = base_26 + longlong(int(16) >> pair_20) * pitch_20 + longlong(int(16) & pair_20);
    longlong _S6674 = base_26 + longlong(int(17) >> pair_20) * pitch_20 + longlong(int(17) & pair_20);
    longlong _S6675 = _S6672 / bounds_stride_26;
    float2  mm0_455 = *(bounds_26 + int(_S6675));
    longlong _S6676 = _S6673 / bounds_stride_26;
    float2  mm1_455 = *(bounds_26 + int(_S6676));
    longlong _S6677 = _S6674 / bounds_stride_26;
    float2  * _S6678 = bounds_26 + int(_S6677);
    float _S6679 = mm0_455.x;
    ushort * _S6680 = packed_26 + _S6672;
    float _S6681 = mm1_455.x;
    ushort * _S6682 = packed_26 + _S6673;
    float _S6683 = (*_S6678).x;
    ushort * _S6684 = packed_26 + _S6674;
    float3  _S6685 = _S6671 + make_float3 (pSH6_32) * make_float3 (_S6679 + (mm0_455.y - _S6679) * (float(*_S6680) * 0.00001525902189314f), _S6681 + (mm1_455.y - _S6681) * (float(*_S6682) * 0.00001525902189314f), _S6683 + ((*_S6678).y - _S6683) * (float(*_S6684) * 0.00001525902189314f));
    longlong _S6686 = base_26 + longlong(int(18) >> pair_20) * pitch_20 + longlong(int(18) & pair_20);
    longlong _S6687 = base_26 + longlong(int(19) >> pair_20) * pitch_20 + longlong(int(19) & pair_20);
    longlong _S6688 = base_26 + longlong(int(20) >> pair_20) * pitch_20 + longlong(int(20) & pair_20);
    longlong _S6689 = _S6686 / bounds_stride_26;
    float2  mm0_456 = *(bounds_26 + int(_S6689));
    longlong _S6690 = _S6687 / bounds_stride_26;
    float2  mm1_456 = *(bounds_26 + int(_S6690));
    longlong _S6691 = _S6688 / bounds_stride_26;
    float2  * _S6692 = bounds_26 + int(_S6691);
    float _S6693 = mm0_456.x;
    ushort * _S6694 = packed_26 + _S6686;
    float _S6695 = mm1_456.x;
    ushort * _S6696 = packed_26 + _S6687;
    float _S6697 = (*_S6692).x;
    ushort * _S6698 = packed_26 + _S6688;
    float3  _S6699 = _S6685 + make_float3 (pSH7_29) * make_float3 (_S6693 + (mm0_456.y - _S6693) * (float(*_S6694) * 0.00001525902189314f), _S6695 + (mm1_456.y - _S6695) * (float(*_S6696) * 0.00001525902189314f), _S6697 + ((*_S6692).y - _S6697) * (float(*_S6698) * 0.00001525902189314f));
    longlong _S6700 = base_26 + longlong(int(21) >> pair_20) * pitch_20 + longlong(int(21) & pair_20);
    longlong _S6701 = base_26 + longlong(int(22) >> pair_20) * pitch_20 + longlong(int(22) & pair_20);
    longlong _S6702 = base_26 + longlong(int(23) >> pair_20) * pitch_20 + longlong(int(23) & pair_20);
    longlong _S6703 = _S6700 / bounds_stride_26;
    float2  mm0_457 = *(bounds_26 + int(_S6703));
    longlong _S6704 = _S6701 / bounds_stride_26;
    float2  mm1_457 = *(bounds_26 + int(_S6704));
    longlong _S6705 = _S6702 / bounds_stride_26;
    float2  * _S6706 = bounds_26 + int(_S6705);
    float _S6707 = mm0_457.x;
    ushort * _S6708 = packed_26 + _S6700;
    float _S6709 = mm1_457.x;
    ushort * _S6710 = packed_26 + _S6701;
    float _S6711 = (*_S6706).x;
    ushort * _S6712 = packed_26 + _S6702;
    float3  colors_74 = colors_73 + (_S6699 + make_float3 (pSH8_29) * make_float3 (_S6707 + (mm0_457.y - _S6707) * (float(*_S6708) * 0.00001525902189314f), _S6709 + (mm1_457.y - _S6709) * (float(*_S6710) * 0.00001525902189314f), _S6711 + ((*_S6706).y - _S6711) * (float(*_S6712) * 0.00001525902189314f)));
    float fTmp0C_23 = -2.28522896766662598f * z2_23 + 0.4570457935333252f;
    float fTmp1B_23 = 1.44530570507049561f * z_47;
    float pSH12_21 = z_47 * (1.86588168144226074f * z2_23 - 1.11952900886535645f);
    float pSH13_18 = fTmp0C_23 * x_50;
    float pSH11_18 = fTmp0C_23 * y_46;
    float pSH14_18 = fTmp1B_23 * fC1_23;
    float pSH10_18 = fTmp1B_23 * fS1_23;
    float pSH15_18 = -0.59004360437393188f * (x_50 * fC1_23 - y_46 * fS1_23);
    float pSH9_18 = -0.59004360437393188f * (x_50 * fS1_23 + y_46 * fC1_23);
    longlong _S6713 = base_26 + longlong(int(24) >> pair_20) * pitch_20 + longlong(int(24) & pair_20);
    longlong _S6714 = base_26 + longlong(int(25) >> pair_20) * pitch_20 + longlong(int(25) & pair_20);
    longlong _S6715 = base_26 + longlong(int(26) >> pair_20) * pitch_20 + longlong(int(26) & pair_20);
    longlong _S6716 = _S6713 / bounds_stride_26;
    float2  mm0_458 = *(bounds_26 + int(_S6716));
    longlong _S6717 = _S6714 / bounds_stride_26;
    float2  mm1_458 = *(bounds_26 + int(_S6717));
    longlong _S6718 = _S6715 / bounds_stride_26;
    float2  * _S6719 = bounds_26 + int(_S6718);
    float _S6720 = mm0_458.x;
    ushort * _S6721 = packed_26 + _S6713;
    float _S6722 = mm1_458.x;
    ushort * _S6723 = packed_26 + _S6714;
    float _S6724 = (*_S6719).x;
    ushort * _S6725 = packed_26 + _S6715;
    float3  _S6726 = make_float3 (pSH9_18) * make_float3 (_S6720 + (mm0_458.y - _S6720) * (float(*_S6721) * 0.00001525902189314f), _S6722 + (mm1_458.y - _S6722) * (float(*_S6723) * 0.00001525902189314f), _S6724 + ((*_S6719).y - _S6724) * (float(*_S6725) * 0.00001525902189314f));
    longlong _S6727 = base_26 + longlong(int(27) >> pair_20) * pitch_20 + longlong(int(27) & pair_20);
    longlong _S6728 = base_26 + longlong(int(28) >> pair_20) * pitch_20 + longlong(int(28) & pair_20);
    longlong _S6729 = base_26 + longlong(int(29) >> pair_20) * pitch_20 + longlong(int(29) & pair_20);
    longlong _S6730 = _S6727 / bounds_stride_26;
    float2  mm0_459 = *(bounds_26 + int(_S6730));
    longlong _S6731 = _S6728 / bounds_stride_26;
    float2  mm1_459 = *(bounds_26 + int(_S6731));
    longlong _S6732 = _S6729 / bounds_stride_26;
    float2  * _S6733 = bounds_26 + int(_S6732);
    float _S6734 = mm0_459.x;
    ushort * _S6735 = packed_26 + _S6727;
    float _S6736 = mm1_459.x;
    ushort * _S6737 = packed_26 + _S6728;
    float _S6738 = (*_S6733).x;
    ushort * _S6739 = packed_26 + _S6729;
    float3  _S6740 = _S6726 + make_float3 (pSH10_18) * make_float3 (_S6734 + (mm0_459.y - _S6734) * (float(*_S6735) * 0.00001525902189314f), _S6736 + (mm1_459.y - _S6736) * (float(*_S6737) * 0.00001525902189314f), _S6738 + ((*_S6733).y - _S6738) * (float(*_S6739) * 0.00001525902189314f));
    longlong _S6741 = base_26 + longlong(int(30) >> pair_20) * pitch_20 + longlong(int(30) & pair_20);
    longlong _S6742 = base_26 + longlong(int(31) >> pair_20) * pitch_20 + longlong(int(31) & pair_20);
    longlong _S6743 = base_26 + longlong(int(32) >> pair_20) * pitch_20 + longlong(int(32) & pair_20);
    longlong _S6744 = _S6741 / bounds_stride_26;
    float2  mm0_460 = *(bounds_26 + int(_S6744));
    longlong _S6745 = _S6742 / bounds_stride_26;
    float2  mm1_460 = *(bounds_26 + int(_S6745));
    longlong _S6746 = _S6743 / bounds_stride_26;
    float2  * _S6747 = bounds_26 + int(_S6746);
    float _S6748 = mm0_460.x;
    ushort * _S6749 = packed_26 + _S6741;
    float _S6750 = mm1_460.x;
    ushort * _S6751 = packed_26 + _S6742;
    float _S6752 = (*_S6747).x;
    ushort * _S6753 = packed_26 + _S6743;
    float3  _S6754 = _S6740 + make_float3 (pSH11_18) * make_float3 (_S6748 + (mm0_460.y - _S6748) * (float(*_S6749) * 0.00001525902189314f), _S6750 + (mm1_460.y - _S6750) * (float(*_S6751) * 0.00001525902189314f), _S6752 + ((*_S6747).y - _S6752) * (float(*_S6753) * 0.00001525902189314f));
    longlong _S6755 = base_26 + longlong(int(33) >> pair_20) * pitch_20 + longlong(int(33) & pair_20);
    longlong _S6756 = base_26 + longlong(int(34) >> pair_20) * pitch_20 + longlong(int(34) & pair_20);
    longlong _S6757 = base_26 + longlong(int(35) >> pair_20) * pitch_20 + longlong(int(35) & pair_20);
    longlong _S6758 = _S6755 / bounds_stride_26;
    float2  mm0_461 = *(bounds_26 + int(_S6758));
    longlong _S6759 = _S6756 / bounds_stride_26;
    float2  mm1_461 = *(bounds_26 + int(_S6759));
    longlong _S6760 = _S6757 / bounds_stride_26;
    float2  * _S6761 = bounds_26 + int(_S6760);
    float _S6762 = mm0_461.x;
    ushort * _S6763 = packed_26 + _S6755;
    float _S6764 = mm1_461.x;
    ushort * _S6765 = packed_26 + _S6756;
    float _S6766 = (*_S6761).x;
    ushort * _S6767 = packed_26 + _S6757;
    float3  _S6768 = _S6754 + make_float3 (pSH12_21) * make_float3 (_S6762 + (mm0_461.y - _S6762) * (float(*_S6763) * 0.00001525902189314f), _S6764 + (mm1_461.y - _S6764) * (float(*_S6765) * 0.00001525902189314f), _S6766 + ((*_S6761).y - _S6766) * (float(*_S6767) * 0.00001525902189314f));
    longlong _S6769 = base_26 + longlong(int(36) >> pair_20) * pitch_20 + longlong(int(36) & pair_20);
    longlong _S6770 = base_26 + longlong(int(37) >> pair_20) * pitch_20 + longlong(int(37) & pair_20);
    longlong _S6771 = base_26 + longlong(int(38) >> pair_20) * pitch_20 + longlong(int(38) & pair_20);
    longlong _S6772 = _S6769 / bounds_stride_26;
    float2  mm0_462 = *(bounds_26 + int(_S6772));
    longlong _S6773 = _S6770 / bounds_stride_26;
    float2  mm1_462 = *(bounds_26 + int(_S6773));
    longlong _S6774 = _S6771 / bounds_stride_26;
    float2  * _S6775 = bounds_26 + int(_S6774);
    float _S6776 = mm0_462.x;
    ushort * _S6777 = packed_26 + _S6769;
    float _S6778 = mm1_462.x;
    ushort * _S6779 = packed_26 + _S6770;
    float _S6780 = (*_S6775).x;
    ushort * _S6781 = packed_26 + _S6771;
    float3  _S6782 = _S6768 + make_float3 (pSH13_18) * make_float3 (_S6776 + (mm0_462.y - _S6776) * (float(*_S6777) * 0.00001525902189314f), _S6778 + (mm1_462.y - _S6778) * (float(*_S6779) * 0.00001525902189314f), _S6780 + ((*_S6775).y - _S6780) * (float(*_S6781) * 0.00001525902189314f));
    longlong _S6783 = base_26 + longlong(int(39) >> pair_20) * pitch_20 + longlong(int(39) & pair_20);
    longlong _S6784 = base_26 + longlong(int(40) >> pair_20) * pitch_20 + longlong(int(40) & pair_20);
    longlong _S6785 = base_26 + longlong(int(41) >> pair_20) * pitch_20 + longlong(int(41) & pair_20);
    longlong _S6786 = _S6783 / bounds_stride_26;
    float2  mm0_463 = *(bounds_26 + int(_S6786));
    longlong _S6787 = _S6784 / bounds_stride_26;
    float2  mm1_463 = *(bounds_26 + int(_S6787));
    longlong _S6788 = _S6785 / bounds_stride_26;
    float2  * _S6789 = bounds_26 + int(_S6788);
    float _S6790 = mm0_463.x;
    ushort * _S6791 = packed_26 + _S6783;
    float _S6792 = mm1_463.x;
    ushort * _S6793 = packed_26 + _S6784;
    float _S6794 = (*_S6789).x;
    ushort * _S6795 = packed_26 + _S6785;
    float3  _S6796 = _S6782 + make_float3 (pSH14_18) * make_float3 (_S6790 + (mm0_463.y - _S6790) * (float(*_S6791) * 0.00001525902189314f), _S6792 + (mm1_463.y - _S6792) * (float(*_S6793) * 0.00001525902189314f), _S6794 + ((*_S6789).y - _S6794) * (float(*_S6795) * 0.00001525902189314f));
    longlong _S6797 = base_26 + longlong(int(42) >> pair_20) * pitch_20 + longlong(int(42) & pair_20);
    longlong _S6798 = base_26 + longlong(int(43) >> pair_20) * pitch_20 + longlong(int(43) & pair_20);
    longlong _S6799 = base_26 + longlong(int(44) >> pair_20) * pitch_20 + longlong(int(44) & pair_20);
    longlong _S6800 = _S6797 / bounds_stride_26;
    float2  mm0_464 = *(bounds_26 + int(_S6800));
    longlong _S6801 = _S6798 / bounds_stride_26;
    float2  mm1_464 = *(bounds_26 + int(_S6801));
    longlong _S6802 = _S6799 / bounds_stride_26;
    float2  * _S6803 = bounds_26 + int(_S6802);
    float _S6804 = mm0_464.x;
    ushort * _S6805 = packed_26 + _S6797;
    float _S6806 = mm1_464.x;
    ushort * _S6807 = packed_26 + _S6798;
    float _S6808 = (*_S6803).x;
    ushort * _S6809 = packed_26 + _S6799;
    float3  colors_75 = colors_74 + (_S6796 + make_float3 (pSH15_18) * make_float3 (_S6804 + (mm0_464.y - _S6804) * (float(*_S6805) * 0.00001525902189314f), _S6806 + (mm1_464.y - _S6806) * (float(*_S6807) * 0.00001525902189314f), _S6808 + ((*_S6803).y - _S6808) * (float(*_S6809) * 0.00001525902189314f)));
    float3  _S6810 = v_colors_38 * make_float3 (float((colors_75.x) >= -0.5f), float((colors_75.y) >= -0.5f), float((colors_75.z) >= -0.5f));
    float3  v_viewdir_82 = {};
    *v_coeff_dc_37 = *v_coeff_dc_37 + make_float3 (0.282094806432724f) * _S6810;
    float3  temp_261 = make_float3 (-0.48860251903533936f * y_46) * _S6810;
    float _S6811 = dot_0(temp_261, temp_261);
    bool _S6812;
    if((F32_isfinite((_S6811))))
    {
        _S6812 = _S6811 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6813 = v_coeffs_37 + int(0);
        float _S6814 = atomicAdd(&(_S6813->x), temp_261.x);
        float _S6815 = atomicAdd(&(_S6813->y), temp_261.y);
        float _S6816 = atomicAdd(&(_S6813->z), temp_261.z);
    }
    float3  temp_262 = make_float3 (0.48860251903533936f * z_47) * _S6810;
    float _S6817 = dot_0(temp_262, temp_262);
    if((F32_isfinite((_S6817))))
    {
        _S6812 = _S6817 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6818 = v_coeffs_37 + int(1);
        float _S6819 = atomicAdd(&(_S6818->x), temp_262.x);
        float _S6820 = atomicAdd(&(_S6818->y), temp_262.y);
        float _S6821 = atomicAdd(&(_S6818->z), temp_262.z);
    }
    float3  temp_263 = make_float3 (-0.48860251903533936f * x_50) * _S6810;
    float _S6822 = dot_0(temp_263, temp_263);
    if((F32_isfinite((_S6822))))
    {
        _S6812 = _S6822 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6823 = v_coeffs_37 + int(2);
        float _S6824 = atomicAdd(&(_S6823->x), temp_263.x);
        float _S6825 = atomicAdd(&(_S6823->y), temp_263.y);
        float _S6826 = atomicAdd(&(_S6823->z), temp_263.z);
    }
    longlong _S6827 = _S6630 / bounds_stride_26;
    float2  mm0_465 = *(bounds_26 + int(_S6827));
    longlong _S6828 = _S6631 / bounds_stride_26;
    float2  mm1_465 = *(bounds_26 + int(_S6828));
    longlong _S6829 = _S6632 / bounds_stride_26;
    float2  * _S6830 = bounds_26 + int(_S6829);
    float _S6831 = mm0_465.x;
    float _S6832 = mm1_465.x;
    float _S6833 = (*_S6830).x;
    float _S6834 = -0.48860251903533936f * dot_0(make_float3 (_S6831 + (mm0_465.y - _S6831) * (float(*_S6638) * 0.00001525902189314f), _S6832 + (mm1_465.y - _S6832) * (float(*_S6640) * 0.00001525902189314f), _S6833 + ((*_S6830).y - _S6833) * (float(*_S6642) * 0.00001525902189314f)), _S6810);
    longlong _S6835 = _S6602 / bounds_stride_26;
    float2  mm0_466 = *(bounds_26 + int(_S6835));
    longlong _S6836 = _S6603 / bounds_stride_26;
    float2  mm1_466 = *(bounds_26 + int(_S6836));
    longlong _S6837 = _S6604 / bounds_stride_26;
    float2  * _S6838 = bounds_26 + int(_S6837);
    float _S6839 = mm0_466.x;
    float _S6840 = mm1_466.x;
    float _S6841 = (*_S6838).x;
    float _S6842 = -0.48860251903533936f * dot_0(make_float3 (_S6839 + (mm0_466.y - _S6839) * (float(*_S6610) * 0.00001525902189314f), _S6840 + (mm1_466.y - _S6840) * (float(*_S6612) * 0.00001525902189314f), _S6841 + ((*_S6838).y - _S6841) * (float(*_S6614) * 0.00001525902189314f)), _S6810);
    longlong _S6843 = _S6616 / bounds_stride_26;
    float2  mm0_467 = *(bounds_26 + int(_S6843));
    longlong _S6844 = _S6617 / bounds_stride_26;
    float2  mm1_467 = *(bounds_26 + int(_S6844));
    longlong _S6845 = _S6618 / bounds_stride_26;
    float2  * _S6846 = bounds_26 + int(_S6845);
    float _S6847 = mm0_467.x;
    float _S6848 = mm1_467.x;
    float _S6849 = (*_S6846).x;
    float _S6850 = 0.48860251903533936f * dot_0(make_float3 (_S6847 + (mm0_467.y - _S6847) * (float(*_S6624) * 0.00001525902189314f), _S6848 + (mm1_467.y - _S6848) * (float(*_S6626) * 0.00001525902189314f), _S6849 + ((*_S6846).y - _S6849) * (float(*_S6628) * 0.00001525902189314f)), _S6810);
    float3  temp_264 = make_float3 (pSH4_29) * _S6810;
    float _S6851 = dot_0(temp_264, temp_264);
    if((F32_isfinite((_S6851))))
    {
        _S6812 = _S6851 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6852 = v_coeffs_37 + int(3);
        float _S6853 = atomicAdd(&(_S6852->x), temp_264.x);
        float _S6854 = atomicAdd(&(_S6852->y), temp_264.y);
        float _S6855 = atomicAdd(&(_S6852->z), temp_264.z);
    }
    float3  temp_265 = make_float3 (pSH5_29) * _S6810;
    float _S6856 = dot_0(temp_265, temp_265);
    if((F32_isfinite((_S6856))))
    {
        _S6812 = _S6856 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6857 = v_coeffs_37 + int(4);
        float _S6858 = atomicAdd(&(_S6857->x), temp_265.x);
        float _S6859 = atomicAdd(&(_S6857->y), temp_265.y);
        float _S6860 = atomicAdd(&(_S6857->z), temp_265.z);
    }
    float3  temp_266 = make_float3 (pSH6_32) * _S6810;
    float _S6861 = dot_0(temp_266, temp_266);
    if((F32_isfinite((_S6861))))
    {
        _S6812 = _S6861 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6862 = v_coeffs_37 + int(5);
        float _S6863 = atomicAdd(&(_S6862->x), temp_266.x);
        float _S6864 = atomicAdd(&(_S6862->y), temp_266.y);
        float _S6865 = atomicAdd(&(_S6862->z), temp_266.z);
    }
    float3  temp_267 = make_float3 (pSH7_29) * _S6810;
    float _S6866 = dot_0(temp_267, temp_267);
    if((F32_isfinite((_S6866))))
    {
        _S6812 = _S6866 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6867 = v_coeffs_37 + int(6);
        float _S6868 = atomicAdd(&(_S6867->x), temp_267.x);
        float _S6869 = atomicAdd(&(_S6867->y), temp_267.y);
        float _S6870 = atomicAdd(&(_S6867->z), temp_267.z);
    }
    float3  temp_268 = make_float3 (pSH8_29) * _S6810;
    float _S6871 = dot_0(temp_268, temp_268);
    if((F32_isfinite((_S6871))))
    {
        _S6812 = _S6871 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6872 = v_coeffs_37 + int(7);
        float _S6873 = atomicAdd(&(_S6872->x), temp_268.x);
        float _S6874 = atomicAdd(&(_S6872->y), temp_268.y);
        float _S6875 = atomicAdd(&(_S6872->z), temp_268.z);
    }
    float fC1_y_13 = -2.0f * y_46;
    float fS1_x_13 = 2.0f * y_46;
    float pSH6_z_17 = 1.89234936237335205f * z_47;
    float pSH7_z_15 = -1.09254848957061768f * x_50;
    float pSH5_z_15 = -1.09254848957061768f * y_46;
    float pSH8_x_21 = 0.54627424478530884f * _S6643;
    float pSH8_y_15 = 0.54627424478530884f * fC1_y_13;
    float pSH4_x_15 = 0.54627424478530884f * fS1_x_13;
    longlong _S6876 = _S6644 / bounds_stride_26;
    float2  mm0_468 = *(bounds_26 + int(_S6876));
    longlong _S6877 = _S6645 / bounds_stride_26;
    float2  mm1_468 = *(bounds_26 + int(_S6877));
    longlong _S6878 = _S6646 / bounds_stride_26;
    float2  * _S6879 = bounds_26 + int(_S6878);
    float _S6880 = mm0_468.x;
    float _S6881 = mm1_468.x;
    float _S6882 = (*_S6879).x;
    float3  _S6883 = make_float3 (pSH4_x_15) * make_float3 (_S6880 + (mm0_468.y - _S6880) * (float(*_S6652) * 0.00001525902189314f), _S6881 + (mm1_468.y - _S6881) * (float(*_S6654) * 0.00001525902189314f), _S6882 + ((*_S6879).y - _S6882) * (float(*_S6656) * 0.00001525902189314f));
    longlong _S6884 = _S6700 / bounds_stride_26;
    float2  mm0_469 = *(bounds_26 + int(_S6884));
    longlong _S6885 = _S6701 / bounds_stride_26;
    float2  mm1_469 = *(bounds_26 + int(_S6885));
    longlong _S6886 = _S6702 / bounds_stride_26;
    float2  * _S6887 = bounds_26 + int(_S6886);
    float _S6888 = mm0_469.x;
    float _S6889 = mm1_469.x;
    float _S6890 = (*_S6887).x;
    float3  _S6891 = _S6883 + make_float3 (pSH8_x_21) * make_float3 (_S6888 + (mm0_469.y - _S6888) * (float(*_S6708) * 0.00001525902189314f), _S6889 + (mm1_469.y - _S6889) * (float(*_S6710) * 0.00001525902189314f), _S6890 + ((*_S6887).y - _S6890) * (float(*_S6712) * 0.00001525902189314f));
    longlong _S6892 = _S6686 / bounds_stride_26;
    float2  mm0_470 = *(bounds_26 + int(_S6892));
    longlong _S6893 = _S6687 / bounds_stride_26;
    float2  mm1_470 = *(bounds_26 + int(_S6893));
    longlong _S6894 = _S6688 / bounds_stride_26;
    float2  * _S6895 = bounds_26 + int(_S6894);
    float _S6896 = mm0_470.x;
    float _S6897 = mm1_470.x;
    float _S6898 = (*_S6895).x;
    float v_x_40 = _S6834 + dot_0(_S6810, _S6891 + make_float3 (fTmp0B_36) * make_float3 (_S6896 + (mm0_470.y - _S6896) * (float(*_S6694) * 0.00001525902189314f), _S6897 + (mm1_470.y - _S6897) * (float(*_S6696) * 0.00001525902189314f), _S6898 + ((*_S6895).y - _S6898) * (float(*_S6698) * 0.00001525902189314f)));
    longlong _S6899 = _S6644 / bounds_stride_26;
    float2  mm0_471 = *(bounds_26 + int(_S6899));
    longlong _S6900 = _S6645 / bounds_stride_26;
    float2  mm1_471 = *(bounds_26 + int(_S6900));
    longlong _S6901 = _S6646 / bounds_stride_26;
    float2  * _S6902 = bounds_26 + int(_S6901);
    float _S6903 = mm0_471.x;
    float _S6904 = mm1_471.x;
    float _S6905 = (*_S6902).x;
    float3  _S6906 = make_float3 (pSH8_x_21) * make_float3 (_S6903 + (mm0_471.y - _S6903) * (float(*_S6652) * 0.00001525902189314f), _S6904 + (mm1_471.y - _S6904) * (float(*_S6654) * 0.00001525902189314f), _S6905 + ((*_S6902).y - _S6905) * (float(*_S6656) * 0.00001525902189314f));
    longlong _S6907 = _S6700 / bounds_stride_26;
    float2  mm0_472 = *(bounds_26 + int(_S6907));
    longlong _S6908 = _S6701 / bounds_stride_26;
    float2  mm1_472 = *(bounds_26 + int(_S6908));
    longlong _S6909 = _S6702 / bounds_stride_26;
    float2  * _S6910 = bounds_26 + int(_S6909);
    float _S6911 = mm0_472.x;
    float _S6912 = mm1_472.x;
    float _S6913 = (*_S6910).x;
    float3  _S6914 = _S6906 + make_float3 (pSH8_y_15) * make_float3 (_S6911 + (mm0_472.y - _S6911) * (float(*_S6708) * 0.00001525902189314f), _S6912 + (mm1_472.y - _S6912) * (float(*_S6710) * 0.00001525902189314f), _S6913 + ((*_S6910).y - _S6913) * (float(*_S6712) * 0.00001525902189314f));
    longlong _S6915 = _S6658 / bounds_stride_26;
    float2  mm0_473 = *(bounds_26 + int(_S6915));
    longlong _S6916 = _S6659 / bounds_stride_26;
    float2  mm1_473 = *(bounds_26 + int(_S6916));
    longlong _S6917 = _S6660 / bounds_stride_26;
    float2  * _S6918 = bounds_26 + int(_S6917);
    float _S6919 = mm0_473.x;
    float _S6920 = mm1_473.x;
    float _S6921 = (*_S6918).x;
    float v_y_40 = _S6842 + dot_0(_S6810, _S6914 + make_float3 (fTmp0B_36) * make_float3 (_S6919 + (mm0_473.y - _S6919) * (float(*_S6666) * 0.00001525902189314f), _S6920 + (mm1_473.y - _S6920) * (float(*_S6668) * 0.00001525902189314f), _S6921 + ((*_S6918).y - _S6921) * (float(*_S6670) * 0.00001525902189314f)));
    longlong _S6922 = _S6672 / bounds_stride_26;
    float2  mm0_474 = *(bounds_26 + int(_S6922));
    longlong _S6923 = _S6673 / bounds_stride_26;
    float2  mm1_474 = *(bounds_26 + int(_S6923));
    longlong _S6924 = _S6674 / bounds_stride_26;
    float2  * _S6925 = bounds_26 + int(_S6924);
    float _S6926 = mm0_474.x;
    float _S6927 = mm1_474.x;
    float _S6928 = (*_S6925).x;
    float3  _S6929 = make_float3 (pSH6_z_17) * make_float3 (_S6926 + (mm0_474.y - _S6926) * (float(*_S6680) * 0.00001525902189314f), _S6927 + (mm1_474.y - _S6927) * (float(*_S6682) * 0.00001525902189314f), _S6928 + ((*_S6925).y - _S6928) * (float(*_S6684) * 0.00001525902189314f));
    longlong _S6930 = _S6686 / bounds_stride_26;
    float2  mm0_475 = *(bounds_26 + int(_S6930));
    longlong _S6931 = _S6687 / bounds_stride_26;
    float2  mm1_475 = *(bounds_26 + int(_S6931));
    longlong _S6932 = _S6688 / bounds_stride_26;
    float2  * _S6933 = bounds_26 + int(_S6932);
    float _S6934 = mm0_475.x;
    float _S6935 = mm1_475.x;
    float _S6936 = (*_S6933).x;
    float3  _S6937 = _S6929 + make_float3 (pSH7_z_15) * make_float3 (_S6934 + (mm0_475.y - _S6934) * (float(*_S6694) * 0.00001525902189314f), _S6935 + (mm1_475.y - _S6935) * (float(*_S6696) * 0.00001525902189314f), _S6936 + ((*_S6933).y - _S6936) * (float(*_S6698) * 0.00001525902189314f));
    longlong _S6938 = _S6658 / bounds_stride_26;
    float2  mm0_476 = *(bounds_26 + int(_S6938));
    longlong _S6939 = _S6659 / bounds_stride_26;
    float2  mm1_476 = *(bounds_26 + int(_S6939));
    longlong _S6940 = _S6660 / bounds_stride_26;
    float2  * _S6941 = bounds_26 + int(_S6940);
    float _S6942 = mm0_476.x;
    float _S6943 = mm1_476.x;
    float _S6944 = (*_S6941).x;
    float v_z_31 = _S6850 + dot_0(_S6810, _S6937 + make_float3 (pSH5_z_15) * make_float3 (_S6942 + (mm0_476.y - _S6942) * (float(*_S6666) * 0.00001525902189314f), _S6943 + (mm1_476.y - _S6943) * (float(*_S6668) * 0.00001525902189314f), _S6944 + ((*_S6941).y - _S6944) * (float(*_S6670) * 0.00001525902189314f)));
    float3  temp_269 = make_float3 (pSH9_18) * _S6810;
    float _S6945 = dot_0(temp_269, temp_269);
    if((F32_isfinite((_S6945))))
    {
        _S6812 = _S6945 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6946 = v_coeffs_37 + int(8);
        float _S6947 = atomicAdd(&(_S6946->x), temp_269.x);
        float _S6948 = atomicAdd(&(_S6946->y), temp_269.y);
        float _S6949 = atomicAdd(&(_S6946->z), temp_269.z);
    }
    float3  temp_270 = make_float3 (pSH10_18) * _S6810;
    float _S6950 = dot_0(temp_270, temp_270);
    if((F32_isfinite((_S6950))))
    {
        _S6812 = _S6950 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6951 = v_coeffs_37 + int(9);
        float _S6952 = atomicAdd(&(_S6951->x), temp_270.x);
        float _S6953 = atomicAdd(&(_S6951->y), temp_270.y);
        float _S6954 = atomicAdd(&(_S6951->z), temp_270.z);
    }
    float3  temp_271 = make_float3 (pSH11_18) * _S6810;
    float _S6955 = dot_0(temp_271, temp_271);
    if((F32_isfinite((_S6955))))
    {
        _S6812 = _S6955 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6956 = v_coeffs_37 + int(10);
        float _S6957 = atomicAdd(&(_S6956->x), temp_271.x);
        float _S6958 = atomicAdd(&(_S6956->y), temp_271.y);
        float _S6959 = atomicAdd(&(_S6956->z), temp_271.z);
    }
    float3  temp_272 = make_float3 (pSH12_21) * _S6810;
    float _S6960 = dot_0(temp_272, temp_272);
    if((F32_isfinite((_S6960))))
    {
        _S6812 = _S6960 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6961 = v_coeffs_37 + int(11);
        float _S6962 = atomicAdd(&(_S6961->x), temp_272.x);
        float _S6963 = atomicAdd(&(_S6961->y), temp_272.y);
        float _S6964 = atomicAdd(&(_S6961->z), temp_272.z);
    }
    float3  temp_273 = make_float3 (pSH13_18) * _S6810;
    float _S6965 = dot_0(temp_273, temp_273);
    if((F32_isfinite((_S6965))))
    {
        _S6812 = _S6965 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6966 = v_coeffs_37 + int(12);
        float _S6967 = atomicAdd(&(_S6966->x), temp_273.x);
        float _S6968 = atomicAdd(&(_S6966->y), temp_273.y);
        float _S6969 = atomicAdd(&(_S6966->z), temp_273.z);
    }
    float3  temp_274 = make_float3 (pSH14_18) * _S6810;
    float _S6970 = dot_0(temp_274, temp_274);
    if((F32_isfinite((_S6970))))
    {
        _S6812 = _S6970 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6971 = v_coeffs_37 + int(13);
        float _S6972 = atomicAdd(&(_S6971->x), temp_274.x);
        float _S6973 = atomicAdd(&(_S6971->y), temp_274.y);
        float _S6974 = atomicAdd(&(_S6971->z), temp_274.z);
    }
    float3  temp_275 = make_float3 (pSH15_18) * _S6810;
    float _S6975 = dot_0(temp_275, temp_275);
    if((F32_isfinite((_S6975))))
    {
        _S6812 = _S6975 != 0.0f;
    }
    else
    {
        _S6812 = false;
    }
    if(_S6812)
    {
        float3  * _S6976 = v_coeffs_37 + int(14);
        float _S6977 = atomicAdd(&(_S6976->x), temp_275.x);
        float _S6978 = atomicAdd(&(_S6976->y), temp_275.y);
        float _S6979 = atomicAdd(&(_S6976->z), temp_275.z);
    }
    float fTmp0C_z_13 = -4.57045793533325195f * z_47;
    float _S6980 = x_50 * _S6643;
    float _S6981 = y_46 * _S6643;
    float pSH12_z_11 = 5.59764480590820312f * z2_23 - 1.11952900886535645f;
    float pSH13_z_9 = fTmp0C_z_13 * x_50;
    float pSH11_z_9 = fTmp0C_z_13 * y_46;
    float pSH14_x_13 = fTmp1B_23 * _S6643;
    float pSH14_y_9 = fTmp1B_23 * fC1_y_13;
    float pSH14_z_9 = 1.44530570507049561f * fC1_23;
    float pSH10_x_9 = fTmp1B_23 * fS1_x_13;
    float pSH10_z_9 = 1.44530570507049561f * fS1_23;
    float pSH15_x_9 = -0.59004360437393188f * (fC1_23 + _S6980 - y_46 * fS1_x_13);
    float pSH15_y_9 = -0.59004360437393188f * (x_50 * fC1_y_13 - fS1_23 - _S6981);
    float pSH9_x_9 = -0.59004360437393188f * (fS1_23 + x_50 * fS1_x_13 + _S6981);
    float pSH9_y_9 = -0.59004360437393188f * (_S6980 + fC1_23 + y_46 * fC1_y_13);
    longlong _S6982 = _S6713 / bounds_stride_26;
    float2  mm0_477 = *(bounds_26 + int(_S6982));
    longlong _S6983 = _S6714 / bounds_stride_26;
    float2  mm1_477 = *(bounds_26 + int(_S6983));
    longlong _S6984 = _S6715 / bounds_stride_26;
    float2  * _S6985 = bounds_26 + int(_S6984);
    float _S6986 = mm0_477.x;
    float _S6987 = mm1_477.x;
    float _S6988 = (*_S6985).x;
    float3  _S6989 = make_float3 (pSH9_x_9) * make_float3 (_S6986 + (mm0_477.y - _S6986) * (float(*_S6721) * 0.00001525902189314f), _S6987 + (mm1_477.y - _S6987) * (float(*_S6723) * 0.00001525902189314f), _S6988 + ((*_S6985).y - _S6988) * (float(*_S6725) * 0.00001525902189314f));
    longlong _S6990 = _S6797 / bounds_stride_26;
    float2  mm0_478 = *(bounds_26 + int(_S6990));
    longlong _S6991 = _S6798 / bounds_stride_26;
    float2  mm1_478 = *(bounds_26 + int(_S6991));
    longlong _S6992 = _S6799 / bounds_stride_26;
    float2  * _S6993 = bounds_26 + int(_S6992);
    float _S6994 = mm0_478.x;
    float _S6995 = mm1_478.x;
    float _S6996 = (*_S6993).x;
    float3  _S6997 = _S6989 + make_float3 (pSH15_x_9) * make_float3 (_S6994 + (mm0_478.y - _S6994) * (float(*_S6805) * 0.00001525902189314f), _S6995 + (mm1_478.y - _S6995) * (float(*_S6807) * 0.00001525902189314f), _S6996 + ((*_S6993).y - _S6996) * (float(*_S6809) * 0.00001525902189314f));
    longlong _S6998 = _S6727 / bounds_stride_26;
    float2  mm0_479 = *(bounds_26 + int(_S6998));
    longlong _S6999 = _S6728 / bounds_stride_26;
    float2  mm1_479 = *(bounds_26 + int(_S6999));
    longlong _S7000 = _S6729 / bounds_stride_26;
    float2  * _S7001 = bounds_26 + int(_S7000);
    float _S7002 = mm0_479.x;
    float _S7003 = mm1_479.x;
    float _S7004 = (*_S7001).x;
    float3  _S7005 = _S6997 + make_float3 (pSH10_x_9) * make_float3 (_S7002 + (mm0_479.y - _S7002) * (float(*_S6735) * 0.00001525902189314f), _S7003 + (mm1_479.y - _S7003) * (float(*_S6737) * 0.00001525902189314f), _S7004 + ((*_S7001).y - _S7004) * (float(*_S6739) * 0.00001525902189314f));
    longlong _S7006 = _S6783 / bounds_stride_26;
    float2  mm0_480 = *(bounds_26 + int(_S7006));
    longlong _S7007 = _S6784 / bounds_stride_26;
    float2  mm1_480 = *(bounds_26 + int(_S7007));
    longlong _S7008 = _S6785 / bounds_stride_26;
    float2  * _S7009 = bounds_26 + int(_S7008);
    float _S7010 = mm0_480.x;
    float _S7011 = mm1_480.x;
    float _S7012 = (*_S7009).x;
    float3  _S7013 = _S7005 + make_float3 (pSH14_x_13) * make_float3 (_S7010 + (mm0_480.y - _S7010) * (float(*_S6791) * 0.00001525902189314f), _S7011 + (mm1_480.y - _S7011) * (float(*_S6793) * 0.00001525902189314f), _S7012 + ((*_S7009).y - _S7012) * (float(*_S6795) * 0.00001525902189314f));
    longlong _S7014 = _S6769 / bounds_stride_26;
    float2  mm0_481 = *(bounds_26 + int(_S7014));
    longlong _S7015 = _S6770 / bounds_stride_26;
    float2  mm1_481 = *(bounds_26 + int(_S7015));
    longlong _S7016 = _S6771 / bounds_stride_26;
    float2  * _S7017 = bounds_26 + int(_S7016);
    float _S7018 = mm0_481.x;
    float _S7019 = mm1_481.x;
    float _S7020 = (*_S7017).x;
    float v_x_41 = v_x_40 + dot_0(_S6810, _S7013 + make_float3 (fTmp0C_23) * make_float3 (_S7018 + (mm0_481.y - _S7018) * (float(*_S6777) * 0.00001525902189314f), _S7019 + (mm1_481.y - _S7019) * (float(*_S6779) * 0.00001525902189314f), _S7020 + ((*_S7017).y - _S7020) * (float(*_S6781) * 0.00001525902189314f)));
    longlong _S7021 = _S6713 / bounds_stride_26;
    float2  mm0_482 = *(bounds_26 + int(_S7021));
    longlong _S7022 = _S6714 / bounds_stride_26;
    float2  mm1_482 = *(bounds_26 + int(_S7022));
    longlong _S7023 = _S6715 / bounds_stride_26;
    float2  * _S7024 = bounds_26 + int(_S7023);
    float _S7025 = mm0_482.x;
    float _S7026 = mm1_482.x;
    float _S7027 = (*_S7024).x;
    float3  _S7028 = make_float3 (pSH9_y_9) * make_float3 (_S7025 + (mm0_482.y - _S7025) * (float(*_S6721) * 0.00001525902189314f), _S7026 + (mm1_482.y - _S7026) * (float(*_S6723) * 0.00001525902189314f), _S7027 + ((*_S7024).y - _S7027) * (float(*_S6725) * 0.00001525902189314f));
    longlong _S7029 = _S6797 / bounds_stride_26;
    float2  mm0_483 = *(bounds_26 + int(_S7029));
    longlong _S7030 = _S6798 / bounds_stride_26;
    float2  mm1_483 = *(bounds_26 + int(_S7030));
    longlong _S7031 = _S6799 / bounds_stride_26;
    float2  * _S7032 = bounds_26 + int(_S7031);
    float _S7033 = mm0_483.x;
    float _S7034 = mm1_483.x;
    float _S7035 = (*_S7032).x;
    float3  _S7036 = _S7028 + make_float3 (pSH15_y_9) * make_float3 (_S7033 + (mm0_483.y - _S7033) * (float(*_S6805) * 0.00001525902189314f), _S7034 + (mm1_483.y - _S7034) * (float(*_S6807) * 0.00001525902189314f), _S7035 + ((*_S7032).y - _S7035) * (float(*_S6809) * 0.00001525902189314f));
    longlong _S7037 = _S6727 / bounds_stride_26;
    float2  mm0_484 = *(bounds_26 + int(_S7037));
    longlong _S7038 = _S6728 / bounds_stride_26;
    float2  mm1_484 = *(bounds_26 + int(_S7038));
    longlong _S7039 = _S6729 / bounds_stride_26;
    float2  * _S7040 = bounds_26 + int(_S7039);
    float _S7041 = mm0_484.x;
    float _S7042 = mm1_484.x;
    float _S7043 = (*_S7040).x;
    float3  _S7044 = _S7036 + make_float3 (pSH14_x_13) * make_float3 (_S7041 + (mm0_484.y - _S7041) * (float(*_S6735) * 0.00001525902189314f), _S7042 + (mm1_484.y - _S7042) * (float(*_S6737) * 0.00001525902189314f), _S7043 + ((*_S7040).y - _S7043) * (float(*_S6739) * 0.00001525902189314f));
    longlong _S7045 = _S6783 / bounds_stride_26;
    float2  mm0_485 = *(bounds_26 + int(_S7045));
    longlong _S7046 = _S6784 / bounds_stride_26;
    float2  mm1_485 = *(bounds_26 + int(_S7046));
    longlong _S7047 = _S6785 / bounds_stride_26;
    float2  * _S7048 = bounds_26 + int(_S7047);
    float _S7049 = mm0_485.x;
    float _S7050 = mm1_485.x;
    float _S7051 = (*_S7048).x;
    float3  _S7052 = _S7044 + make_float3 (pSH14_y_9) * make_float3 (_S7049 + (mm0_485.y - _S7049) * (float(*_S6791) * 0.00001525902189314f), _S7050 + (mm1_485.y - _S7050) * (float(*_S6793) * 0.00001525902189314f), _S7051 + ((*_S7048).y - _S7051) * (float(*_S6795) * 0.00001525902189314f));
    longlong _S7053 = _S6741 / bounds_stride_26;
    float2  mm0_486 = *(bounds_26 + int(_S7053));
    longlong _S7054 = _S6742 / bounds_stride_26;
    float2  mm1_486 = *(bounds_26 + int(_S7054));
    longlong _S7055 = _S6743 / bounds_stride_26;
    float2  * _S7056 = bounds_26 + int(_S7055);
    float _S7057 = mm0_486.x;
    float _S7058 = mm1_486.x;
    float _S7059 = (*_S7056).x;
    float v_y_41 = v_y_40 + dot_0(_S6810, _S7052 + make_float3 (fTmp0C_23) * make_float3 (_S7057 + (mm0_486.y - _S7057) * (float(*_S6749) * 0.00001525902189314f), _S7058 + (mm1_486.y - _S7058) * (float(*_S6751) * 0.00001525902189314f), _S7059 + ((*_S7056).y - _S7059) * (float(*_S6753) * 0.00001525902189314f)));
    longlong _S7060 = _S6755 / bounds_stride_26;
    float2  mm0_487 = *(bounds_26 + int(_S7060));
    longlong _S7061 = _S6756 / bounds_stride_26;
    float2  mm1_487 = *(bounds_26 + int(_S7061));
    longlong _S7062 = _S6757 / bounds_stride_26;
    float2  * _S7063 = bounds_26 + int(_S7062);
    float _S7064 = mm0_487.x;
    float _S7065 = mm1_487.x;
    float _S7066 = (*_S7063).x;
    float3  _S7067 = make_float3 (pSH12_z_11) * make_float3 (_S7064 + (mm0_487.y - _S7064) * (float(*_S6763) * 0.00001525902189314f), _S7065 + (mm1_487.y - _S7065) * (float(*_S6765) * 0.00001525902189314f), _S7066 + ((*_S7063).y - _S7066) * (float(*_S6767) * 0.00001525902189314f));
    longlong _S7068 = _S6769 / bounds_stride_26;
    float2  mm0_488 = *(bounds_26 + int(_S7068));
    longlong _S7069 = _S6770 / bounds_stride_26;
    float2  mm1_488 = *(bounds_26 + int(_S7069));
    longlong _S7070 = _S6771 / bounds_stride_26;
    float2  * _S7071 = bounds_26 + int(_S7070);
    float _S7072 = mm0_488.x;
    float _S7073 = mm1_488.x;
    float _S7074 = (*_S7071).x;
    float3  _S7075 = _S7067 + make_float3 (pSH13_z_9) * make_float3 (_S7072 + (mm0_488.y - _S7072) * (float(*_S6777) * 0.00001525902189314f), _S7073 + (mm1_488.y - _S7073) * (float(*_S6779) * 0.00001525902189314f), _S7074 + ((*_S7071).y - _S7074) * (float(*_S6781) * 0.00001525902189314f));
    longlong _S7076 = _S6741 / bounds_stride_26;
    float2  mm0_489 = *(bounds_26 + int(_S7076));
    longlong _S7077 = _S6742 / bounds_stride_26;
    float2  mm1_489 = *(bounds_26 + int(_S7077));
    longlong _S7078 = _S6743 / bounds_stride_26;
    float2  * _S7079 = bounds_26 + int(_S7078);
    float _S7080 = mm0_489.x;
    float _S7081 = mm1_489.x;
    float _S7082 = (*_S7079).x;
    float3  _S7083 = _S7075 + make_float3 (pSH11_z_9) * make_float3 (_S7080 + (mm0_489.y - _S7080) * (float(*_S6749) * 0.00001525902189314f), _S7081 + (mm1_489.y - _S7081) * (float(*_S6751) * 0.00001525902189314f), _S7082 + ((*_S7079).y - _S7082) * (float(*_S6753) * 0.00001525902189314f));
    longlong _S7084 = _S6783 / bounds_stride_26;
    float2  mm0_490 = *(bounds_26 + int(_S7084));
    longlong _S7085 = _S6784 / bounds_stride_26;
    float2  mm1_490 = *(bounds_26 + int(_S7085));
    longlong _S7086 = _S6785 / bounds_stride_26;
    float2  * _S7087 = bounds_26 + int(_S7086);
    float _S7088 = mm0_490.x;
    float _S7089 = mm1_490.x;
    float _S7090 = (*_S7087).x;
    float3  _S7091 = _S7083 + make_float3 (pSH14_z_9) * make_float3 (_S7088 + (mm0_490.y - _S7088) * (float(*_S6791) * 0.00001525902189314f), _S7089 + (mm1_490.y - _S7089) * (float(*_S6793) * 0.00001525902189314f), _S7090 + ((*_S7087).y - _S7090) * (float(*_S6795) * 0.00001525902189314f));
    longlong _S7092 = _S6727 / bounds_stride_26;
    float2  mm0_491 = *(bounds_26 + int(_S7092));
    longlong _S7093 = _S6728 / bounds_stride_26;
    float2  mm1_491 = *(bounds_26 + int(_S7093));
    longlong _S7094 = _S6729 / bounds_stride_26;
    float2  * _S7095 = bounds_26 + int(_S7094);
    float _S7096 = mm0_491.x;
    float _S7097 = mm1_491.x;
    float _S7098 = (*_S7095).x;
    float3  dir_n_29 = make_float3 (x_50, y_46, z_47);
    float3  v_dir_n_45 = make_float3 (v_x_41, v_y_41, v_z_31 + dot_0(_S6810, _S7091 + make_float3 (pSH10_z_9) * make_float3 (_S7096 + (mm0_491.y - _S7096) * (float(*_S6735) * 0.00001525902189314f), _S7097 + (mm1_491.y - _S7097) * (float(*_S6737) * 0.00001525902189314f), _S7098 + ((*_S7095).y - _S7098) * (float(*_S6739) * 0.00001525902189314f))));
    float3  v_viewdir_83 = v_viewdir_82 + (v_dir_n_45 - make_float3 (dot_0(v_dir_n_45, dir_n_29)) * dir_n_29) * make_float3 (inv_norm_48);
    Matrix<float, 3, 3>  _S7099 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S7100;
    (&_S7100)->primal_0 = _S6596;
    (&_S7100)->differential_0 = _S7099;
    float3  _S7101 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S7102;
    (&_S7102)->primal_0 = t_56;
    (&_S7102)->differential_0 = _S7101;
    s_bwd_prop_mul_0(&_S7100, &_S7102, v_viewdir_83);
    Matrix<float, 3, 3>  _S7103 = transpose_0(_S7100.differential_0);
    *v_mean_37 = *v_mean_37 + v_viewdir_83;
    *v_R_37 = *v_R_37 + _S7103;
    *v_t_37 = *v_t_37 + _S7102.differential_0;
    return;
}

inline __device__ float3  sh4_to_color_q16(float3  mean_57, Matrix<float, 3, 3>  R_57, float3  t_57, float3  coeff_dc_62, ushort * packed_27, float2  * bounds_27, longlong base_27, longlong bounds_stride_27, longlong pair_pitch_27)
{
    float3  _S7104 = mean_57 + mul_0(transpose_0(R_57), t_57);
    float3  colors_76 = make_float3 (0.282094806432724f) * coeff_dc_62;
    float _S7105 = _S7104.x;
    float _S7106 = _S7104.y;
    float _S7107 = _S7104.z;
    float inv_norm_49 = (F32_rsqrt((_S7105 * _S7105 + _S7106 * _S7106 + _S7107 * _S7107)));
    float x_51 = _S7105 * inv_norm_49;
    float y_47 = _S7106 * inv_norm_49;
    float z_48 = _S7107 * inv_norm_49;
    float _S7108 = - y_47;
    int pair_21 = int((I64_min((pair_pitch_27), (1LL))));
    longlong pitch_21 = pair_pitch_27 + longlong(int(1) - pair_21);
    longlong _S7109 = base_27 + longlong(int(0) >> pair_21) * pitch_21 + longlong(int(0) & pair_21);
    longlong _S7110 = base_27 + longlong(int(1) >> pair_21) * pitch_21 + longlong(int(1) & pair_21);
    longlong _S7111 = base_27 + longlong(int(2) >> pair_21) * pitch_21 + longlong(int(2) & pair_21);
    longlong _S7112 = _S7109 / bounds_stride_27;
    float2  mm0_492 = *(bounds_27 + int(_S7112));
    longlong _S7113 = _S7110 / bounds_stride_27;
    float2  mm1_492 = *(bounds_27 + int(_S7113));
    longlong _S7114 = _S7111 / bounds_stride_27;
    float2  * _S7115 = bounds_27 + int(_S7114);
    float _S7116 = mm0_492.x;
    float _S7117 = mm1_492.x;
    float _S7118 = (*_S7115).x;
    float3  _S7119 = make_float3 (_S7108) * make_float3 (_S7116 + (mm0_492.y - _S7116) * (float(*(packed_27 + _S7109)) * 0.00001525902189314f), _S7117 + (mm1_492.y - _S7117) * (float(*(packed_27 + _S7110)) * 0.00001525902189314f), _S7118 + ((*_S7115).y - _S7118) * (float(*(packed_27 + _S7111)) * 0.00001525902189314f));
    longlong _S7120 = base_27 + longlong(int(3) >> pair_21) * pitch_21 + longlong(int(3) & pair_21);
    longlong _S7121 = base_27 + longlong(int(4) >> pair_21) * pitch_21 + longlong(int(4) & pair_21);
    longlong _S7122 = base_27 + longlong(int(5) >> pair_21) * pitch_21 + longlong(int(5) & pair_21);
    longlong _S7123 = _S7120 / bounds_stride_27;
    float2  mm0_493 = *(bounds_27 + int(_S7123));
    longlong _S7124 = _S7121 / bounds_stride_27;
    float2  mm1_493 = *(bounds_27 + int(_S7124));
    longlong _S7125 = _S7122 / bounds_stride_27;
    float2  * _S7126 = bounds_27 + int(_S7125);
    float _S7127 = mm0_493.x;
    float _S7128 = mm1_493.x;
    float _S7129 = (*_S7126).x;
    float3  _S7130 = _S7119 + make_float3 (z_48) * make_float3 (_S7127 + (mm0_493.y - _S7127) * (float(*(packed_27 + _S7120)) * 0.00001525902189314f), _S7128 + (mm1_493.y - _S7128) * (float(*(packed_27 + _S7121)) * 0.00001525902189314f), _S7129 + ((*_S7126).y - _S7129) * (float(*(packed_27 + _S7122)) * 0.00001525902189314f));
    longlong _S7131 = base_27 + longlong(int(6) >> pair_21) * pitch_21 + longlong(int(6) & pair_21);
    longlong _S7132 = base_27 + longlong(int(7) >> pair_21) * pitch_21 + longlong(int(7) & pair_21);
    longlong _S7133 = base_27 + longlong(int(8) >> pair_21) * pitch_21 + longlong(int(8) & pair_21);
    longlong _S7134 = _S7131 / bounds_stride_27;
    float2  mm0_494 = *(bounds_27 + int(_S7134));
    longlong _S7135 = _S7132 / bounds_stride_27;
    float2  mm1_494 = *(bounds_27 + int(_S7135));
    longlong _S7136 = _S7133 / bounds_stride_27;
    float2  * _S7137 = bounds_27 + int(_S7136);
    float _S7138 = mm0_494.x;
    float _S7139 = mm1_494.x;
    float _S7140 = (*_S7137).x;
    float3  colors_77 = colors_76 + make_float3 (0.48860251903533936f) * (_S7130 - make_float3 (x_51) * make_float3 (_S7138 + (mm0_494.y - _S7138) * (float(*(packed_27 + _S7131)) * 0.00001525902189314f), _S7139 + (mm1_494.y - _S7139) * (float(*(packed_27 + _S7132)) * 0.00001525902189314f), _S7140 + ((*_S7137).y - _S7140) * (float(*(packed_27 + _S7133)) * 0.00001525902189314f)));
    float z2_24 = z_48 * z_48;
    float fTmp0B_37 = -1.09254848957061768f * z_48;
    float fC1_24 = x_51 * x_51 - y_47 * y_47;
    float fS1_24 = 2.0f * x_51 * y_47;
    float pSH6_33 = 0.94617468118667603f * z2_24 - 0.31539157032966614f;
    float pSH7_30 = fTmp0B_37 * x_51;
    float pSH5_30 = fTmp0B_37 * y_47;
    float pSH8_30 = 0.54627424478530884f * fC1_24;
    float pSH4_30 = 0.54627424478530884f * fS1_24;
    longlong _S7141 = base_27 + longlong(int(9) >> pair_21) * pitch_21 + longlong(int(9) & pair_21);
    longlong _S7142 = base_27 + longlong(int(10) >> pair_21) * pitch_21 + longlong(int(10) & pair_21);
    longlong _S7143 = base_27 + longlong(int(11) >> pair_21) * pitch_21 + longlong(int(11) & pair_21);
    longlong _S7144 = _S7141 / bounds_stride_27;
    float2  mm0_495 = *(bounds_27 + int(_S7144));
    longlong _S7145 = _S7142 / bounds_stride_27;
    float2  mm1_495 = *(bounds_27 + int(_S7145));
    longlong _S7146 = _S7143 / bounds_stride_27;
    float2  * _S7147 = bounds_27 + int(_S7146);
    float _S7148 = mm0_495.x;
    float _S7149 = mm1_495.x;
    float _S7150 = (*_S7147).x;
    float3  _S7151 = make_float3 (pSH4_30) * make_float3 (_S7148 + (mm0_495.y - _S7148) * (float(*(packed_27 + _S7141)) * 0.00001525902189314f), _S7149 + (mm1_495.y - _S7149) * (float(*(packed_27 + _S7142)) * 0.00001525902189314f), _S7150 + ((*_S7147).y - _S7150) * (float(*(packed_27 + _S7143)) * 0.00001525902189314f));
    longlong _S7152 = base_27 + longlong(int(12) >> pair_21) * pitch_21 + longlong(int(12) & pair_21);
    longlong _S7153 = base_27 + longlong(int(13) >> pair_21) * pitch_21 + longlong(int(13) & pair_21);
    longlong _S7154 = base_27 + longlong(int(14) >> pair_21) * pitch_21 + longlong(int(14) & pair_21);
    longlong _S7155 = _S7152 / bounds_stride_27;
    float2  mm0_496 = *(bounds_27 + int(_S7155));
    longlong _S7156 = _S7153 / bounds_stride_27;
    float2  mm1_496 = *(bounds_27 + int(_S7156));
    longlong _S7157 = _S7154 / bounds_stride_27;
    float2  * _S7158 = bounds_27 + int(_S7157);
    float _S7159 = mm0_496.x;
    float _S7160 = mm1_496.x;
    float _S7161 = (*_S7158).x;
    float3  _S7162 = _S7151 + make_float3 (pSH5_30) * make_float3 (_S7159 + (mm0_496.y - _S7159) * (float(*(packed_27 + _S7152)) * 0.00001525902189314f), _S7160 + (mm1_496.y - _S7160) * (float(*(packed_27 + _S7153)) * 0.00001525902189314f), _S7161 + ((*_S7158).y - _S7161) * (float(*(packed_27 + _S7154)) * 0.00001525902189314f));
    longlong _S7163 = base_27 + longlong(int(15) >> pair_21) * pitch_21 + longlong(int(15) & pair_21);
    longlong _S7164 = base_27 + longlong(int(16) >> pair_21) * pitch_21 + longlong(int(16) & pair_21);
    longlong _S7165 = base_27 + longlong(int(17) >> pair_21) * pitch_21 + longlong(int(17) & pair_21);
    longlong _S7166 = _S7163 / bounds_stride_27;
    float2  mm0_497 = *(bounds_27 + int(_S7166));
    longlong _S7167 = _S7164 / bounds_stride_27;
    float2  mm1_497 = *(bounds_27 + int(_S7167));
    longlong _S7168 = _S7165 / bounds_stride_27;
    float2  * _S7169 = bounds_27 + int(_S7168);
    float _S7170 = mm0_497.x;
    float _S7171 = mm1_497.x;
    float _S7172 = (*_S7169).x;
    float3  _S7173 = _S7162 + make_float3 (pSH6_33) * make_float3 (_S7170 + (mm0_497.y - _S7170) * (float(*(packed_27 + _S7163)) * 0.00001525902189314f), _S7171 + (mm1_497.y - _S7171) * (float(*(packed_27 + _S7164)) * 0.00001525902189314f), _S7172 + ((*_S7169).y - _S7172) * (float(*(packed_27 + _S7165)) * 0.00001525902189314f));
    longlong _S7174 = base_27 + longlong(int(18) >> pair_21) * pitch_21 + longlong(int(18) & pair_21);
    longlong _S7175 = base_27 + longlong(int(19) >> pair_21) * pitch_21 + longlong(int(19) & pair_21);
    longlong _S7176 = base_27 + longlong(int(20) >> pair_21) * pitch_21 + longlong(int(20) & pair_21);
    longlong _S7177 = _S7174 / bounds_stride_27;
    float2  mm0_498 = *(bounds_27 + int(_S7177));
    longlong _S7178 = _S7175 / bounds_stride_27;
    float2  mm1_498 = *(bounds_27 + int(_S7178));
    longlong _S7179 = _S7176 / bounds_stride_27;
    float2  * _S7180 = bounds_27 + int(_S7179);
    float _S7181 = mm0_498.x;
    float _S7182 = mm1_498.x;
    float _S7183 = (*_S7180).x;
    float3  _S7184 = _S7173 + make_float3 (pSH7_30) * make_float3 (_S7181 + (mm0_498.y - _S7181) * (float(*(packed_27 + _S7174)) * 0.00001525902189314f), _S7182 + (mm1_498.y - _S7182) * (float(*(packed_27 + _S7175)) * 0.00001525902189314f), _S7183 + ((*_S7180).y - _S7183) * (float(*(packed_27 + _S7176)) * 0.00001525902189314f));
    longlong _S7185 = base_27 + longlong(int(21) >> pair_21) * pitch_21 + longlong(int(21) & pair_21);
    longlong _S7186 = base_27 + longlong(int(22) >> pair_21) * pitch_21 + longlong(int(22) & pair_21);
    longlong _S7187 = base_27 + longlong(int(23) >> pair_21) * pitch_21 + longlong(int(23) & pair_21);
    longlong _S7188 = _S7185 / bounds_stride_27;
    float2  mm0_499 = *(bounds_27 + int(_S7188));
    longlong _S7189 = _S7186 / bounds_stride_27;
    float2  mm1_499 = *(bounds_27 + int(_S7189));
    longlong _S7190 = _S7187 / bounds_stride_27;
    float2  * _S7191 = bounds_27 + int(_S7190);
    float _S7192 = mm0_499.x;
    float _S7193 = mm1_499.x;
    float _S7194 = (*_S7191).x;
    float3  colors_78 = colors_77 + (_S7184 + make_float3 (pSH8_30) * make_float3 (_S7192 + (mm0_499.y - _S7192) * (float(*(packed_27 + _S7185)) * 0.00001525902189314f), _S7193 + (mm1_499.y - _S7193) * (float(*(packed_27 + _S7186)) * 0.00001525902189314f), _S7194 + ((*_S7191).y - _S7194) * (float(*(packed_27 + _S7187)) * 0.00001525902189314f)));
    float fTmp0C_24 = -2.28522896766662598f * z2_24 + 0.4570457935333252f;
    float fTmp1B_24 = 1.44530570507049561f * z_48;
    float fC2_11 = x_51 * fC1_24 - y_47 * fS1_24;
    float fS2_11 = x_51 * fS1_24 + y_47 * fC1_24;
    float pSH12_22 = z_48 * (1.86588168144226074f * z2_24 - 1.11952900886535645f);
    float pSH13_19 = fTmp0C_24 * x_51;
    float pSH11_19 = fTmp0C_24 * y_47;
    float pSH14_19 = fTmp1B_24 * fC1_24;
    float pSH10_19 = fTmp1B_24 * fS1_24;
    float pSH15_19 = -0.59004360437393188f * fC2_11;
    float pSH9_19 = -0.59004360437393188f * fS2_11;
    longlong _S7195 = base_27 + longlong(int(24) >> pair_21) * pitch_21 + longlong(int(24) & pair_21);
    longlong _S7196 = base_27 + longlong(int(25) >> pair_21) * pitch_21 + longlong(int(25) & pair_21);
    longlong _S7197 = base_27 + longlong(int(26) >> pair_21) * pitch_21 + longlong(int(26) & pair_21);
    longlong _S7198 = _S7195 / bounds_stride_27;
    float2  mm0_500 = *(bounds_27 + int(_S7198));
    longlong _S7199 = _S7196 / bounds_stride_27;
    float2  mm1_500 = *(bounds_27 + int(_S7199));
    longlong _S7200 = _S7197 / bounds_stride_27;
    float2  * _S7201 = bounds_27 + int(_S7200);
    float _S7202 = mm0_500.x;
    float _S7203 = mm1_500.x;
    float _S7204 = (*_S7201).x;
    float3  _S7205 = make_float3 (pSH9_19) * make_float3 (_S7202 + (mm0_500.y - _S7202) * (float(*(packed_27 + _S7195)) * 0.00001525902189314f), _S7203 + (mm1_500.y - _S7203) * (float(*(packed_27 + _S7196)) * 0.00001525902189314f), _S7204 + ((*_S7201).y - _S7204) * (float(*(packed_27 + _S7197)) * 0.00001525902189314f));
    longlong _S7206 = base_27 + longlong(int(27) >> pair_21) * pitch_21 + longlong(int(27) & pair_21);
    longlong _S7207 = base_27 + longlong(int(28) >> pair_21) * pitch_21 + longlong(int(28) & pair_21);
    longlong _S7208 = base_27 + longlong(int(29) >> pair_21) * pitch_21 + longlong(int(29) & pair_21);
    longlong _S7209 = _S7206 / bounds_stride_27;
    float2  mm0_501 = *(bounds_27 + int(_S7209));
    longlong _S7210 = _S7207 / bounds_stride_27;
    float2  mm1_501 = *(bounds_27 + int(_S7210));
    longlong _S7211 = _S7208 / bounds_stride_27;
    float2  * _S7212 = bounds_27 + int(_S7211);
    float _S7213 = mm0_501.x;
    float _S7214 = mm1_501.x;
    float _S7215 = (*_S7212).x;
    float3  _S7216 = _S7205 + make_float3 (pSH10_19) * make_float3 (_S7213 + (mm0_501.y - _S7213) * (float(*(packed_27 + _S7206)) * 0.00001525902189314f), _S7214 + (mm1_501.y - _S7214) * (float(*(packed_27 + _S7207)) * 0.00001525902189314f), _S7215 + ((*_S7212).y - _S7215) * (float(*(packed_27 + _S7208)) * 0.00001525902189314f));
    longlong _S7217 = base_27 + longlong(int(30) >> pair_21) * pitch_21 + longlong(int(30) & pair_21);
    longlong _S7218 = base_27 + longlong(int(31) >> pair_21) * pitch_21 + longlong(int(31) & pair_21);
    longlong _S7219 = base_27 + longlong(int(32) >> pair_21) * pitch_21 + longlong(int(32) & pair_21);
    longlong _S7220 = _S7217 / bounds_stride_27;
    float2  mm0_502 = *(bounds_27 + int(_S7220));
    longlong _S7221 = _S7218 / bounds_stride_27;
    float2  mm1_502 = *(bounds_27 + int(_S7221));
    longlong _S7222 = _S7219 / bounds_stride_27;
    float2  * _S7223 = bounds_27 + int(_S7222);
    float _S7224 = mm0_502.x;
    float _S7225 = mm1_502.x;
    float _S7226 = (*_S7223).x;
    float3  _S7227 = _S7216 + make_float3 (pSH11_19) * make_float3 (_S7224 + (mm0_502.y - _S7224) * (float(*(packed_27 + _S7217)) * 0.00001525902189314f), _S7225 + (mm1_502.y - _S7225) * (float(*(packed_27 + _S7218)) * 0.00001525902189314f), _S7226 + ((*_S7223).y - _S7226) * (float(*(packed_27 + _S7219)) * 0.00001525902189314f));
    longlong _S7228 = base_27 + longlong(int(33) >> pair_21) * pitch_21 + longlong(int(33) & pair_21);
    longlong _S7229 = base_27 + longlong(int(34) >> pair_21) * pitch_21 + longlong(int(34) & pair_21);
    longlong _S7230 = base_27 + longlong(int(35) >> pair_21) * pitch_21 + longlong(int(35) & pair_21);
    longlong _S7231 = _S7228 / bounds_stride_27;
    float2  mm0_503 = *(bounds_27 + int(_S7231));
    longlong _S7232 = _S7229 / bounds_stride_27;
    float2  mm1_503 = *(bounds_27 + int(_S7232));
    longlong _S7233 = _S7230 / bounds_stride_27;
    float2  * _S7234 = bounds_27 + int(_S7233);
    float _S7235 = mm0_503.x;
    float _S7236 = mm1_503.x;
    float _S7237 = (*_S7234).x;
    float3  _S7238 = _S7227 + make_float3 (pSH12_22) * make_float3 (_S7235 + (mm0_503.y - _S7235) * (float(*(packed_27 + _S7228)) * 0.00001525902189314f), _S7236 + (mm1_503.y - _S7236) * (float(*(packed_27 + _S7229)) * 0.00001525902189314f), _S7237 + ((*_S7234).y - _S7237) * (float(*(packed_27 + _S7230)) * 0.00001525902189314f));
    longlong _S7239 = base_27 + longlong(int(36) >> pair_21) * pitch_21 + longlong(int(36) & pair_21);
    longlong _S7240 = base_27 + longlong(int(37) >> pair_21) * pitch_21 + longlong(int(37) & pair_21);
    longlong _S7241 = base_27 + longlong(int(38) >> pair_21) * pitch_21 + longlong(int(38) & pair_21);
    longlong _S7242 = _S7239 / bounds_stride_27;
    float2  mm0_504 = *(bounds_27 + int(_S7242));
    longlong _S7243 = _S7240 / bounds_stride_27;
    float2  mm1_504 = *(bounds_27 + int(_S7243));
    longlong _S7244 = _S7241 / bounds_stride_27;
    float2  * _S7245 = bounds_27 + int(_S7244);
    float _S7246 = mm0_504.x;
    float _S7247 = mm1_504.x;
    float _S7248 = (*_S7245).x;
    float3  _S7249 = _S7238 + make_float3 (pSH13_19) * make_float3 (_S7246 + (mm0_504.y - _S7246) * (float(*(packed_27 + _S7239)) * 0.00001525902189314f), _S7247 + (mm1_504.y - _S7247) * (float(*(packed_27 + _S7240)) * 0.00001525902189314f), _S7248 + ((*_S7245).y - _S7248) * (float(*(packed_27 + _S7241)) * 0.00001525902189314f));
    longlong _S7250 = base_27 + longlong(int(39) >> pair_21) * pitch_21 + longlong(int(39) & pair_21);
    longlong _S7251 = base_27 + longlong(int(40) >> pair_21) * pitch_21 + longlong(int(40) & pair_21);
    longlong _S7252 = base_27 + longlong(int(41) >> pair_21) * pitch_21 + longlong(int(41) & pair_21);
    longlong _S7253 = _S7250 / bounds_stride_27;
    float2  mm0_505 = *(bounds_27 + int(_S7253));
    longlong _S7254 = _S7251 / bounds_stride_27;
    float2  mm1_505 = *(bounds_27 + int(_S7254));
    longlong _S7255 = _S7252 / bounds_stride_27;
    float2  * _S7256 = bounds_27 + int(_S7255);
    float _S7257 = mm0_505.x;
    float _S7258 = mm1_505.x;
    float _S7259 = (*_S7256).x;
    float3  _S7260 = _S7249 + make_float3 (pSH14_19) * make_float3 (_S7257 + (mm0_505.y - _S7257) * (float(*(packed_27 + _S7250)) * 0.00001525902189314f), _S7258 + (mm1_505.y - _S7258) * (float(*(packed_27 + _S7251)) * 0.00001525902189314f), _S7259 + ((*_S7256).y - _S7259) * (float(*(packed_27 + _S7252)) * 0.00001525902189314f));
    longlong _S7261 = base_27 + longlong(int(42) >> pair_21) * pitch_21 + longlong(int(42) & pair_21);
    longlong _S7262 = base_27 + longlong(int(43) >> pair_21) * pitch_21 + longlong(int(43) & pair_21);
    longlong _S7263 = base_27 + longlong(int(44) >> pair_21) * pitch_21 + longlong(int(44) & pair_21);
    longlong _S7264 = _S7261 / bounds_stride_27;
    float2  mm0_506 = *(bounds_27 + int(_S7264));
    longlong _S7265 = _S7262 / bounds_stride_27;
    float2  mm1_506 = *(bounds_27 + int(_S7265));
    longlong _S7266 = _S7263 / bounds_stride_27;
    float2  * _S7267 = bounds_27 + int(_S7266);
    float _S7268 = mm0_506.x;
    float _S7269 = mm1_506.x;
    float _S7270 = (*_S7267).x;
    float3  colors_79 = colors_78 + (_S7260 + make_float3 (pSH15_19) * make_float3 (_S7268 + (mm0_506.y - _S7268) * (float(*(packed_27 + _S7261)) * 0.00001525902189314f), _S7269 + (mm1_506.y - _S7269) * (float(*(packed_27 + _S7262)) * 0.00001525902189314f), _S7270 + ((*_S7267).y - _S7270) * (float(*(packed_27 + _S7263)) * 0.00001525902189314f)));
    float fTmp0D_11 = z_48 * (-4.68332576751708984f * z2_24 + 2.00713968276977539f);
    float fTmp1C_11 = 3.31161141395568848f * z2_24 - 0.47308734059333801f;
    float fTmp2B_11 = -1.77013075351715088f * z_48;
    float pSH20_12 = 1.9843134880065918f * z_48 * pSH12_22 - 1.00623059272766113f * pSH6_33;
    float pSH21_8 = fTmp0D_11 * x_51;
    float pSH19_8 = fTmp0D_11 * y_47;
    float pSH22_8 = fTmp1C_11 * fC1_24;
    float pSH18_8 = fTmp1C_11 * fS1_24;
    float pSH23_8 = fTmp2B_11 * fC2_11;
    float pSH17_8 = fTmp2B_11 * fS2_11;
    float pSH24_8 = 0.62583571672439575f * (x_51 * fC2_11 - y_47 * fS2_11);
    float pSH16_8 = 0.62583571672439575f * (x_51 * fS2_11 + y_47 * fC2_11);
    longlong _S7271 = base_27 + longlong(int(45) >> pair_21) * pitch_21 + longlong(int(45) & pair_21);
    longlong _S7272 = base_27 + longlong(int(46) >> pair_21) * pitch_21 + longlong(int(46) & pair_21);
    longlong _S7273 = base_27 + longlong(int(47) >> pair_21) * pitch_21 + longlong(int(47) & pair_21);
    longlong _S7274 = _S7271 / bounds_stride_27;
    float2  mm0_507 = *(bounds_27 + int(_S7274));
    longlong _S7275 = _S7272 / bounds_stride_27;
    float2  mm1_507 = *(bounds_27 + int(_S7275));
    longlong _S7276 = _S7273 / bounds_stride_27;
    float2  * _S7277 = bounds_27 + int(_S7276);
    float _S7278 = mm0_507.x;
    float _S7279 = mm1_507.x;
    float _S7280 = (*_S7277).x;
    float3  _S7281 = make_float3 (pSH16_8) * make_float3 (_S7278 + (mm0_507.y - _S7278) * (float(*(packed_27 + _S7271)) * 0.00001525902189314f), _S7279 + (mm1_507.y - _S7279) * (float(*(packed_27 + _S7272)) * 0.00001525902189314f), _S7280 + ((*_S7277).y - _S7280) * (float(*(packed_27 + _S7273)) * 0.00001525902189314f));
    longlong _S7282 = base_27 + longlong(int(48) >> pair_21) * pitch_21 + longlong(int(48) & pair_21);
    longlong _S7283 = base_27 + longlong(int(49) >> pair_21) * pitch_21 + longlong(int(49) & pair_21);
    longlong _S7284 = base_27 + longlong(int(50) >> pair_21) * pitch_21 + longlong(int(50) & pair_21);
    longlong _S7285 = _S7282 / bounds_stride_27;
    float2  mm0_508 = *(bounds_27 + int(_S7285));
    longlong _S7286 = _S7283 / bounds_stride_27;
    float2  mm1_508 = *(bounds_27 + int(_S7286));
    longlong _S7287 = _S7284 / bounds_stride_27;
    float2  * _S7288 = bounds_27 + int(_S7287);
    float _S7289 = mm0_508.x;
    float _S7290 = mm1_508.x;
    float _S7291 = (*_S7288).x;
    float3  _S7292 = _S7281 + make_float3 (pSH17_8) * make_float3 (_S7289 + (mm0_508.y - _S7289) * (float(*(packed_27 + _S7282)) * 0.00001525902189314f), _S7290 + (mm1_508.y - _S7290) * (float(*(packed_27 + _S7283)) * 0.00001525902189314f), _S7291 + ((*_S7288).y - _S7291) * (float(*(packed_27 + _S7284)) * 0.00001525902189314f));
    longlong _S7293 = base_27 + longlong(int(51) >> pair_21) * pitch_21 + longlong(int(51) & pair_21);
    longlong _S7294 = base_27 + longlong(int(52) >> pair_21) * pitch_21 + longlong(int(52) & pair_21);
    longlong _S7295 = base_27 + longlong(int(53) >> pair_21) * pitch_21 + longlong(int(53) & pair_21);
    longlong _S7296 = _S7293 / bounds_stride_27;
    float2  mm0_509 = *(bounds_27 + int(_S7296));
    longlong _S7297 = _S7294 / bounds_stride_27;
    float2  mm1_509 = *(bounds_27 + int(_S7297));
    longlong _S7298 = _S7295 / bounds_stride_27;
    float2  * _S7299 = bounds_27 + int(_S7298);
    float _S7300 = mm0_509.x;
    float _S7301 = mm1_509.x;
    float _S7302 = (*_S7299).x;
    float3  _S7303 = _S7292 + make_float3 (pSH18_8) * make_float3 (_S7300 + (mm0_509.y - _S7300) * (float(*(packed_27 + _S7293)) * 0.00001525902189314f), _S7301 + (mm1_509.y - _S7301) * (float(*(packed_27 + _S7294)) * 0.00001525902189314f), _S7302 + ((*_S7299).y - _S7302) * (float(*(packed_27 + _S7295)) * 0.00001525902189314f));
    longlong _S7304 = base_27 + longlong(int(54) >> pair_21) * pitch_21 + longlong(int(54) & pair_21);
    longlong _S7305 = base_27 + longlong(int(55) >> pair_21) * pitch_21 + longlong(int(55) & pair_21);
    longlong _S7306 = base_27 + longlong(int(56) >> pair_21) * pitch_21 + longlong(int(56) & pair_21);
    longlong _S7307 = _S7304 / bounds_stride_27;
    float2  mm0_510 = *(bounds_27 + int(_S7307));
    longlong _S7308 = _S7305 / bounds_stride_27;
    float2  mm1_510 = *(bounds_27 + int(_S7308));
    longlong _S7309 = _S7306 / bounds_stride_27;
    float2  * _S7310 = bounds_27 + int(_S7309);
    float _S7311 = mm0_510.x;
    float _S7312 = mm1_510.x;
    float _S7313 = (*_S7310).x;
    float3  _S7314 = _S7303 + make_float3 (pSH19_8) * make_float3 (_S7311 + (mm0_510.y - _S7311) * (float(*(packed_27 + _S7304)) * 0.00001525902189314f), _S7312 + (mm1_510.y - _S7312) * (float(*(packed_27 + _S7305)) * 0.00001525902189314f), _S7313 + ((*_S7310).y - _S7313) * (float(*(packed_27 + _S7306)) * 0.00001525902189314f));
    longlong _S7315 = base_27 + longlong(int(57) >> pair_21) * pitch_21 + longlong(int(57) & pair_21);
    longlong _S7316 = base_27 + longlong(int(58) >> pair_21) * pitch_21 + longlong(int(58) & pair_21);
    longlong _S7317 = base_27 + longlong(int(59) >> pair_21) * pitch_21 + longlong(int(59) & pair_21);
    longlong _S7318 = _S7315 / bounds_stride_27;
    float2  mm0_511 = *(bounds_27 + int(_S7318));
    longlong _S7319 = _S7316 / bounds_stride_27;
    float2  mm1_511 = *(bounds_27 + int(_S7319));
    longlong _S7320 = _S7317 / bounds_stride_27;
    float2  * _S7321 = bounds_27 + int(_S7320);
    float _S7322 = mm0_511.x;
    float _S7323 = mm1_511.x;
    float _S7324 = (*_S7321).x;
    float3  _S7325 = _S7314 + make_float3 (pSH20_12) * make_float3 (_S7322 + (mm0_511.y - _S7322) * (float(*(packed_27 + _S7315)) * 0.00001525902189314f), _S7323 + (mm1_511.y - _S7323) * (float(*(packed_27 + _S7316)) * 0.00001525902189314f), _S7324 + ((*_S7321).y - _S7324) * (float(*(packed_27 + _S7317)) * 0.00001525902189314f));
    longlong _S7326 = base_27 + longlong(int(60) >> pair_21) * pitch_21 + longlong(int(60) & pair_21);
    longlong _S7327 = base_27 + longlong(int(61) >> pair_21) * pitch_21 + longlong(int(61) & pair_21);
    longlong _S7328 = base_27 + longlong(int(62) >> pair_21) * pitch_21 + longlong(int(62) & pair_21);
    longlong _S7329 = _S7326 / bounds_stride_27;
    float2  mm0_512 = *(bounds_27 + int(_S7329));
    longlong _S7330 = _S7327 / bounds_stride_27;
    float2  mm1_512 = *(bounds_27 + int(_S7330));
    longlong _S7331 = _S7328 / bounds_stride_27;
    float2  * _S7332 = bounds_27 + int(_S7331);
    float _S7333 = mm0_512.x;
    float _S7334 = mm1_512.x;
    float _S7335 = (*_S7332).x;
    float3  _S7336 = _S7325 + make_float3 (pSH21_8) * make_float3 (_S7333 + (mm0_512.y - _S7333) * (float(*(packed_27 + _S7326)) * 0.00001525902189314f), _S7334 + (mm1_512.y - _S7334) * (float(*(packed_27 + _S7327)) * 0.00001525902189314f), _S7335 + ((*_S7332).y - _S7335) * (float(*(packed_27 + _S7328)) * 0.00001525902189314f));
    longlong _S7337 = base_27 + longlong(int(63) >> pair_21) * pitch_21 + longlong(int(63) & pair_21);
    longlong _S7338 = base_27 + longlong(int(64) >> pair_21) * pitch_21 + longlong(int(64) & pair_21);
    longlong _S7339 = base_27 + longlong(int(65) >> pair_21) * pitch_21 + longlong(int(65) & pair_21);
    longlong _S7340 = _S7337 / bounds_stride_27;
    float2  mm0_513 = *(bounds_27 + int(_S7340));
    longlong _S7341 = _S7338 / bounds_stride_27;
    float2  mm1_513 = *(bounds_27 + int(_S7341));
    longlong _S7342 = _S7339 / bounds_stride_27;
    float2  * _S7343 = bounds_27 + int(_S7342);
    float _S7344 = mm0_513.x;
    float _S7345 = mm1_513.x;
    float _S7346 = (*_S7343).x;
    float3  _S7347 = _S7336 + make_float3 (pSH22_8) * make_float3 (_S7344 + (mm0_513.y - _S7344) * (float(*(packed_27 + _S7337)) * 0.00001525902189314f), _S7345 + (mm1_513.y - _S7345) * (float(*(packed_27 + _S7338)) * 0.00001525902189314f), _S7346 + ((*_S7343).y - _S7346) * (float(*(packed_27 + _S7339)) * 0.00001525902189314f));
    longlong _S7348 = base_27 + longlong(int(66) >> pair_21) * pitch_21 + longlong(int(66) & pair_21);
    longlong _S7349 = base_27 + longlong(int(67) >> pair_21) * pitch_21 + longlong(int(67) & pair_21);
    longlong _S7350 = base_27 + longlong(int(68) >> pair_21) * pitch_21 + longlong(int(68) & pair_21);
    longlong _S7351 = _S7348 / bounds_stride_27;
    float2  mm0_514 = *(bounds_27 + int(_S7351));
    longlong _S7352 = _S7349 / bounds_stride_27;
    float2  mm1_514 = *(bounds_27 + int(_S7352));
    longlong _S7353 = _S7350 / bounds_stride_27;
    float2  * _S7354 = bounds_27 + int(_S7353);
    float _S7355 = mm0_514.x;
    float _S7356 = mm1_514.x;
    float _S7357 = (*_S7354).x;
    float3  _S7358 = _S7347 + make_float3 (pSH23_8) * make_float3 (_S7355 + (mm0_514.y - _S7355) * (float(*(packed_27 + _S7348)) * 0.00001525902189314f), _S7356 + (mm1_514.y - _S7356) * (float(*(packed_27 + _S7349)) * 0.00001525902189314f), _S7357 + ((*_S7354).y - _S7357) * (float(*(packed_27 + _S7350)) * 0.00001525902189314f));
    longlong _S7359 = base_27 + longlong(int(69) >> pair_21) * pitch_21 + longlong(int(69) & pair_21);
    longlong _S7360 = base_27 + longlong(int(70) >> pair_21) * pitch_21 + longlong(int(70) & pair_21);
    longlong _S7361 = base_27 + longlong(int(71) >> pair_21) * pitch_21 + longlong(int(71) & pair_21);
    longlong _S7362 = _S7359 / bounds_stride_27;
    float2  mm0_515 = *(bounds_27 + int(_S7362));
    longlong _S7363 = _S7360 / bounds_stride_27;
    float2  mm1_515 = *(bounds_27 + int(_S7363));
    longlong _S7364 = _S7361 / bounds_stride_27;
    float2  * _S7365 = bounds_27 + int(_S7364);
    float _S7366 = mm0_515.x;
    float _S7367 = mm1_515.x;
    float _S7368 = (*_S7365).x;
    return max_0(colors_79 + (_S7358 + make_float3 (pSH24_8) * make_float3 (_S7366 + (mm0_515.y - _S7366) * (float(*(packed_27 + _S7359)) * 0.00001525902189314f), _S7367 + (mm1_515.y - _S7367) * (float(*(packed_27 + _S7360)) * 0.00001525902189314f), _S7368 + ((*_S7365).y - _S7368) * (float(*(packed_27 + _S7361)) * 0.00001525902189314f))) + make_float3 (0.5f), make_float3 (0.0f));
}

inline __device__ void sh4_to_color_q16_vjp_inplace(float3  mean_58, Matrix<float, 3, 3>  R_58, float3  t_58, float3  coeff_dc_63, ushort * packed_28, float2  * bounds_28, longlong base_28, longlong bounds_stride_28, longlong pair_pitch_28, float3  v_colors_39, float3  * v_coeff_dc_38, float3  * v_coeffs_38, float3  * v_mean_38, Matrix<float, 3, 3>  * v_R_38, float3  * v_t_38)
{
    Matrix<float, 3, 3>  _S7369 = transpose_0(R_58);
    float3  _S7370 = mean_58 + mul_0(_S7369, t_58);
    float3  colors_80 = make_float3 (0.282094806432724f) * coeff_dc_63;
    float _S7371 = _S7370.x;
    float _S7372 = _S7370.y;
    float _S7373 = _S7370.z;
    float inv_norm_50 = (F32_rsqrt((_S7371 * _S7371 + _S7372 * _S7372 + _S7373 * _S7373)));
    float x_52 = _S7371 * inv_norm_50;
    float y_48 = _S7372 * inv_norm_50;
    float z_49 = _S7373 * inv_norm_50;
    float _S7374 = - y_48;
    int pair_22 = int((I64_min((pair_pitch_28), (1LL))));
    longlong pitch_22 = pair_pitch_28 + longlong(int(1) - pair_22);
    longlong _S7375 = base_28 + longlong(int(0) >> pair_22) * pitch_22 + longlong(int(0) & pair_22);
    longlong _S7376 = base_28 + longlong(int(1) >> pair_22) * pitch_22 + longlong(int(1) & pair_22);
    longlong _S7377 = base_28 + longlong(int(2) >> pair_22) * pitch_22 + longlong(int(2) & pair_22);
    longlong _S7378 = _S7375 / bounds_stride_28;
    float2  mm0_516 = *(bounds_28 + int(_S7378));
    longlong _S7379 = _S7376 / bounds_stride_28;
    float2  mm1_516 = *(bounds_28 + int(_S7379));
    longlong _S7380 = _S7377 / bounds_stride_28;
    float2  * _S7381 = bounds_28 + int(_S7380);
    float _S7382 = mm0_516.x;
    ushort * _S7383 = packed_28 + _S7375;
    float _S7384 = mm1_516.x;
    ushort * _S7385 = packed_28 + _S7376;
    float _S7386 = (*_S7381).x;
    ushort * _S7387 = packed_28 + _S7377;
    float3  _S7388 = make_float3 (_S7374) * make_float3 (_S7382 + (mm0_516.y - _S7382) * (float(*_S7383) * 0.00001525902189314f), _S7384 + (mm1_516.y - _S7384) * (float(*_S7385) * 0.00001525902189314f), _S7386 + ((*_S7381).y - _S7386) * (float(*_S7387) * 0.00001525902189314f));
    longlong _S7389 = base_28 + longlong(int(3) >> pair_22) * pitch_22 + longlong(int(3) & pair_22);
    longlong _S7390 = base_28 + longlong(int(4) >> pair_22) * pitch_22 + longlong(int(4) & pair_22);
    longlong _S7391 = base_28 + longlong(int(5) >> pair_22) * pitch_22 + longlong(int(5) & pair_22);
    longlong _S7392 = _S7389 / bounds_stride_28;
    float2  mm0_517 = *(bounds_28 + int(_S7392));
    longlong _S7393 = _S7390 / bounds_stride_28;
    float2  mm1_517 = *(bounds_28 + int(_S7393));
    longlong _S7394 = _S7391 / bounds_stride_28;
    float2  * _S7395 = bounds_28 + int(_S7394);
    float _S7396 = mm0_517.x;
    ushort * _S7397 = packed_28 + _S7389;
    float _S7398 = mm1_517.x;
    ushort * _S7399 = packed_28 + _S7390;
    float _S7400 = (*_S7395).x;
    ushort * _S7401 = packed_28 + _S7391;
    float3  _S7402 = _S7388 + make_float3 (z_49) * make_float3 (_S7396 + (mm0_517.y - _S7396) * (float(*_S7397) * 0.00001525902189314f), _S7398 + (mm1_517.y - _S7398) * (float(*_S7399) * 0.00001525902189314f), _S7400 + ((*_S7395).y - _S7400) * (float(*_S7401) * 0.00001525902189314f));
    longlong _S7403 = base_28 + longlong(int(6) >> pair_22) * pitch_22 + longlong(int(6) & pair_22);
    longlong _S7404 = base_28 + longlong(int(7) >> pair_22) * pitch_22 + longlong(int(7) & pair_22);
    longlong _S7405 = base_28 + longlong(int(8) >> pair_22) * pitch_22 + longlong(int(8) & pair_22);
    longlong _S7406 = _S7403 / bounds_stride_28;
    float2  mm0_518 = *(bounds_28 + int(_S7406));
    longlong _S7407 = _S7404 / bounds_stride_28;
    float2  mm1_518 = *(bounds_28 + int(_S7407));
    longlong _S7408 = _S7405 / bounds_stride_28;
    float2  * _S7409 = bounds_28 + int(_S7408);
    float _S7410 = mm0_518.x;
    ushort * _S7411 = packed_28 + _S7403;
    float _S7412 = mm1_518.x;
    ushort * _S7413 = packed_28 + _S7404;
    float _S7414 = (*_S7409).x;
    ushort * _S7415 = packed_28 + _S7405;
    float3  colors_81 = colors_80 + make_float3 (0.48860251903533936f) * (_S7402 - make_float3 (x_52) * make_float3 (_S7410 + (mm0_518.y - _S7410) * (float(*_S7411) * 0.00001525902189314f), _S7412 + (mm1_518.y - _S7412) * (float(*_S7413) * 0.00001525902189314f), _S7414 + ((*_S7409).y - _S7414) * (float(*_S7415) * 0.00001525902189314f)));
    float z2_25 = z_49 * z_49;
    float fTmp0B_38 = -1.09254848957061768f * z_49;
    float fC1_25 = x_52 * x_52 - y_48 * y_48;
    float _S7416 = 2.0f * x_52;
    float fS1_25 = _S7416 * y_48;
    float pSH6_34 = 0.94617468118667603f * z2_25 - 0.31539157032966614f;
    float pSH7_31 = fTmp0B_38 * x_52;
    float pSH5_31 = fTmp0B_38 * y_48;
    float pSH8_31 = 0.54627424478530884f * fC1_25;
    float pSH4_31 = 0.54627424478530884f * fS1_25;
    longlong _S7417 = base_28 + longlong(int(9) >> pair_22) * pitch_22 + longlong(int(9) & pair_22);
    longlong _S7418 = base_28 + longlong(int(10) >> pair_22) * pitch_22 + longlong(int(10) & pair_22);
    longlong _S7419 = base_28 + longlong(int(11) >> pair_22) * pitch_22 + longlong(int(11) & pair_22);
    longlong _S7420 = _S7417 / bounds_stride_28;
    float2  mm0_519 = *(bounds_28 + int(_S7420));
    longlong _S7421 = _S7418 / bounds_stride_28;
    float2  mm1_519 = *(bounds_28 + int(_S7421));
    longlong _S7422 = _S7419 / bounds_stride_28;
    float2  * _S7423 = bounds_28 + int(_S7422);
    float _S7424 = mm0_519.x;
    ushort * _S7425 = packed_28 + _S7417;
    float _S7426 = mm1_519.x;
    ushort * _S7427 = packed_28 + _S7418;
    float _S7428 = (*_S7423).x;
    ushort * _S7429 = packed_28 + _S7419;
    float3  _S7430 = make_float3 (pSH4_31) * make_float3 (_S7424 + (mm0_519.y - _S7424) * (float(*_S7425) * 0.00001525902189314f), _S7426 + (mm1_519.y - _S7426) * (float(*_S7427) * 0.00001525902189314f), _S7428 + ((*_S7423).y - _S7428) * (float(*_S7429) * 0.00001525902189314f));
    longlong _S7431 = base_28 + longlong(int(12) >> pair_22) * pitch_22 + longlong(int(12) & pair_22);
    longlong _S7432 = base_28 + longlong(int(13) >> pair_22) * pitch_22 + longlong(int(13) & pair_22);
    longlong _S7433 = base_28 + longlong(int(14) >> pair_22) * pitch_22 + longlong(int(14) & pair_22);
    longlong _S7434 = _S7431 / bounds_stride_28;
    float2  mm0_520 = *(bounds_28 + int(_S7434));
    longlong _S7435 = _S7432 / bounds_stride_28;
    float2  mm1_520 = *(bounds_28 + int(_S7435));
    longlong _S7436 = _S7433 / bounds_stride_28;
    float2  * _S7437 = bounds_28 + int(_S7436);
    float _S7438 = mm0_520.x;
    ushort * _S7439 = packed_28 + _S7431;
    float _S7440 = mm1_520.x;
    ushort * _S7441 = packed_28 + _S7432;
    float _S7442 = (*_S7437).x;
    ushort * _S7443 = packed_28 + _S7433;
    float3  _S7444 = _S7430 + make_float3 (pSH5_31) * make_float3 (_S7438 + (mm0_520.y - _S7438) * (float(*_S7439) * 0.00001525902189314f), _S7440 + (mm1_520.y - _S7440) * (float(*_S7441) * 0.00001525902189314f), _S7442 + ((*_S7437).y - _S7442) * (float(*_S7443) * 0.00001525902189314f));
    longlong _S7445 = base_28 + longlong(int(15) >> pair_22) * pitch_22 + longlong(int(15) & pair_22);
    longlong _S7446 = base_28 + longlong(int(16) >> pair_22) * pitch_22 + longlong(int(16) & pair_22);
    longlong _S7447 = base_28 + longlong(int(17) >> pair_22) * pitch_22 + longlong(int(17) & pair_22);
    longlong _S7448 = _S7445 / bounds_stride_28;
    float2  mm0_521 = *(bounds_28 + int(_S7448));
    longlong _S7449 = _S7446 / bounds_stride_28;
    float2  mm1_521 = *(bounds_28 + int(_S7449));
    longlong _S7450 = _S7447 / bounds_stride_28;
    float2  * _S7451 = bounds_28 + int(_S7450);
    float _S7452 = mm0_521.x;
    ushort * _S7453 = packed_28 + _S7445;
    float _S7454 = mm1_521.x;
    ushort * _S7455 = packed_28 + _S7446;
    float _S7456 = (*_S7451).x;
    ushort * _S7457 = packed_28 + _S7447;
    float3  _S7458 = _S7444 + make_float3 (pSH6_34) * make_float3 (_S7452 + (mm0_521.y - _S7452) * (float(*_S7453) * 0.00001525902189314f), _S7454 + (mm1_521.y - _S7454) * (float(*_S7455) * 0.00001525902189314f), _S7456 + ((*_S7451).y - _S7456) * (float(*_S7457) * 0.00001525902189314f));
    longlong _S7459 = base_28 + longlong(int(18) >> pair_22) * pitch_22 + longlong(int(18) & pair_22);
    longlong _S7460 = base_28 + longlong(int(19) >> pair_22) * pitch_22 + longlong(int(19) & pair_22);
    longlong _S7461 = base_28 + longlong(int(20) >> pair_22) * pitch_22 + longlong(int(20) & pair_22);
    longlong _S7462 = _S7459 / bounds_stride_28;
    float2  mm0_522 = *(bounds_28 + int(_S7462));
    longlong _S7463 = _S7460 / bounds_stride_28;
    float2  mm1_522 = *(bounds_28 + int(_S7463));
    longlong _S7464 = _S7461 / bounds_stride_28;
    float2  * _S7465 = bounds_28 + int(_S7464);
    float _S7466 = mm0_522.x;
    ushort * _S7467 = packed_28 + _S7459;
    float _S7468 = mm1_522.x;
    ushort * _S7469 = packed_28 + _S7460;
    float _S7470 = (*_S7465).x;
    ushort * _S7471 = packed_28 + _S7461;
    float3  _S7472 = _S7458 + make_float3 (pSH7_31) * make_float3 (_S7466 + (mm0_522.y - _S7466) * (float(*_S7467) * 0.00001525902189314f), _S7468 + (mm1_522.y - _S7468) * (float(*_S7469) * 0.00001525902189314f), _S7470 + ((*_S7465).y - _S7470) * (float(*_S7471) * 0.00001525902189314f));
    longlong _S7473 = base_28 + longlong(int(21) >> pair_22) * pitch_22 + longlong(int(21) & pair_22);
    longlong _S7474 = base_28 + longlong(int(22) >> pair_22) * pitch_22 + longlong(int(22) & pair_22);
    longlong _S7475 = base_28 + longlong(int(23) >> pair_22) * pitch_22 + longlong(int(23) & pair_22);
    longlong _S7476 = _S7473 / bounds_stride_28;
    float2  mm0_523 = *(bounds_28 + int(_S7476));
    longlong _S7477 = _S7474 / bounds_stride_28;
    float2  mm1_523 = *(bounds_28 + int(_S7477));
    longlong _S7478 = _S7475 / bounds_stride_28;
    float2  * _S7479 = bounds_28 + int(_S7478);
    float _S7480 = mm0_523.x;
    ushort * _S7481 = packed_28 + _S7473;
    float _S7482 = mm1_523.x;
    ushort * _S7483 = packed_28 + _S7474;
    float _S7484 = (*_S7479).x;
    ushort * _S7485 = packed_28 + _S7475;
    float3  colors_82 = colors_81 + (_S7472 + make_float3 (pSH8_31) * make_float3 (_S7480 + (mm0_523.y - _S7480) * (float(*_S7481) * 0.00001525902189314f), _S7482 + (mm1_523.y - _S7482) * (float(*_S7483) * 0.00001525902189314f), _S7484 + ((*_S7479).y - _S7484) * (float(*_S7485) * 0.00001525902189314f)));
    float fTmp0C_25 = -2.28522896766662598f * z2_25 + 0.4570457935333252f;
    float fTmp1B_25 = 1.44530570507049561f * z_49;
    float fC2_12 = x_52 * fC1_25 - y_48 * fS1_25;
    float fS2_12 = x_52 * fS1_25 + y_48 * fC1_25;
    float pSH12_23 = z_49 * (1.86588168144226074f * z2_25 - 1.11952900886535645f);
    float pSH13_20 = fTmp0C_25 * x_52;
    float pSH11_20 = fTmp0C_25 * y_48;
    float pSH14_20 = fTmp1B_25 * fC1_25;
    float pSH10_20 = fTmp1B_25 * fS1_25;
    float pSH15_20 = -0.59004360437393188f * fC2_12;
    float pSH9_20 = -0.59004360437393188f * fS2_12;
    longlong _S7486 = base_28 + longlong(int(24) >> pair_22) * pitch_22 + longlong(int(24) & pair_22);
    longlong _S7487 = base_28 + longlong(int(25) >> pair_22) * pitch_22 + longlong(int(25) & pair_22);
    longlong _S7488 = base_28 + longlong(int(26) >> pair_22) * pitch_22 + longlong(int(26) & pair_22);
    longlong _S7489 = _S7486 / bounds_stride_28;
    float2  mm0_524 = *(bounds_28 + int(_S7489));
    longlong _S7490 = _S7487 / bounds_stride_28;
    float2  mm1_524 = *(bounds_28 + int(_S7490));
    longlong _S7491 = _S7488 / bounds_stride_28;
    float2  * _S7492 = bounds_28 + int(_S7491);
    float _S7493 = mm0_524.x;
    ushort * _S7494 = packed_28 + _S7486;
    float _S7495 = mm1_524.x;
    ushort * _S7496 = packed_28 + _S7487;
    float _S7497 = (*_S7492).x;
    ushort * _S7498 = packed_28 + _S7488;
    float3  _S7499 = make_float3 (pSH9_20) * make_float3 (_S7493 + (mm0_524.y - _S7493) * (float(*_S7494) * 0.00001525902189314f), _S7495 + (mm1_524.y - _S7495) * (float(*_S7496) * 0.00001525902189314f), _S7497 + ((*_S7492).y - _S7497) * (float(*_S7498) * 0.00001525902189314f));
    longlong _S7500 = base_28 + longlong(int(27) >> pair_22) * pitch_22 + longlong(int(27) & pair_22);
    longlong _S7501 = base_28 + longlong(int(28) >> pair_22) * pitch_22 + longlong(int(28) & pair_22);
    longlong _S7502 = base_28 + longlong(int(29) >> pair_22) * pitch_22 + longlong(int(29) & pair_22);
    longlong _S7503 = _S7500 / bounds_stride_28;
    float2  mm0_525 = *(bounds_28 + int(_S7503));
    longlong _S7504 = _S7501 / bounds_stride_28;
    float2  mm1_525 = *(bounds_28 + int(_S7504));
    longlong _S7505 = _S7502 / bounds_stride_28;
    float2  * _S7506 = bounds_28 + int(_S7505);
    float _S7507 = mm0_525.x;
    ushort * _S7508 = packed_28 + _S7500;
    float _S7509 = mm1_525.x;
    ushort * _S7510 = packed_28 + _S7501;
    float _S7511 = (*_S7506).x;
    ushort * _S7512 = packed_28 + _S7502;
    float3  _S7513 = _S7499 + make_float3 (pSH10_20) * make_float3 (_S7507 + (mm0_525.y - _S7507) * (float(*_S7508) * 0.00001525902189314f), _S7509 + (mm1_525.y - _S7509) * (float(*_S7510) * 0.00001525902189314f), _S7511 + ((*_S7506).y - _S7511) * (float(*_S7512) * 0.00001525902189314f));
    longlong _S7514 = base_28 + longlong(int(30) >> pair_22) * pitch_22 + longlong(int(30) & pair_22);
    longlong _S7515 = base_28 + longlong(int(31) >> pair_22) * pitch_22 + longlong(int(31) & pair_22);
    longlong _S7516 = base_28 + longlong(int(32) >> pair_22) * pitch_22 + longlong(int(32) & pair_22);
    longlong _S7517 = _S7514 / bounds_stride_28;
    float2  mm0_526 = *(bounds_28 + int(_S7517));
    longlong _S7518 = _S7515 / bounds_stride_28;
    float2  mm1_526 = *(bounds_28 + int(_S7518));
    longlong _S7519 = _S7516 / bounds_stride_28;
    float2  * _S7520 = bounds_28 + int(_S7519);
    float _S7521 = mm0_526.x;
    ushort * _S7522 = packed_28 + _S7514;
    float _S7523 = mm1_526.x;
    ushort * _S7524 = packed_28 + _S7515;
    float _S7525 = (*_S7520).x;
    ushort * _S7526 = packed_28 + _S7516;
    float3  _S7527 = _S7513 + make_float3 (pSH11_20) * make_float3 (_S7521 + (mm0_526.y - _S7521) * (float(*_S7522) * 0.00001525902189314f), _S7523 + (mm1_526.y - _S7523) * (float(*_S7524) * 0.00001525902189314f), _S7525 + ((*_S7520).y - _S7525) * (float(*_S7526) * 0.00001525902189314f));
    longlong _S7528 = base_28 + longlong(int(33) >> pair_22) * pitch_22 + longlong(int(33) & pair_22);
    longlong _S7529 = base_28 + longlong(int(34) >> pair_22) * pitch_22 + longlong(int(34) & pair_22);
    longlong _S7530 = base_28 + longlong(int(35) >> pair_22) * pitch_22 + longlong(int(35) & pair_22);
    longlong _S7531 = _S7528 / bounds_stride_28;
    float2  mm0_527 = *(bounds_28 + int(_S7531));
    longlong _S7532 = _S7529 / bounds_stride_28;
    float2  mm1_527 = *(bounds_28 + int(_S7532));
    longlong _S7533 = _S7530 / bounds_stride_28;
    float2  * _S7534 = bounds_28 + int(_S7533);
    float _S7535 = mm0_527.x;
    ushort * _S7536 = packed_28 + _S7528;
    float _S7537 = mm1_527.x;
    ushort * _S7538 = packed_28 + _S7529;
    float _S7539 = (*_S7534).x;
    ushort * _S7540 = packed_28 + _S7530;
    float3  _S7541 = _S7527 + make_float3 (pSH12_23) * make_float3 (_S7535 + (mm0_527.y - _S7535) * (float(*_S7536) * 0.00001525902189314f), _S7537 + (mm1_527.y - _S7537) * (float(*_S7538) * 0.00001525902189314f), _S7539 + ((*_S7534).y - _S7539) * (float(*_S7540) * 0.00001525902189314f));
    longlong _S7542 = base_28 + longlong(int(36) >> pair_22) * pitch_22 + longlong(int(36) & pair_22);
    longlong _S7543 = base_28 + longlong(int(37) >> pair_22) * pitch_22 + longlong(int(37) & pair_22);
    longlong _S7544 = base_28 + longlong(int(38) >> pair_22) * pitch_22 + longlong(int(38) & pair_22);
    longlong _S7545 = _S7542 / bounds_stride_28;
    float2  mm0_528 = *(bounds_28 + int(_S7545));
    longlong _S7546 = _S7543 / bounds_stride_28;
    float2  mm1_528 = *(bounds_28 + int(_S7546));
    longlong _S7547 = _S7544 / bounds_stride_28;
    float2  * _S7548 = bounds_28 + int(_S7547);
    float _S7549 = mm0_528.x;
    ushort * _S7550 = packed_28 + _S7542;
    float _S7551 = mm1_528.x;
    ushort * _S7552 = packed_28 + _S7543;
    float _S7553 = (*_S7548).x;
    ushort * _S7554 = packed_28 + _S7544;
    float3  _S7555 = _S7541 + make_float3 (pSH13_20) * make_float3 (_S7549 + (mm0_528.y - _S7549) * (float(*_S7550) * 0.00001525902189314f), _S7551 + (mm1_528.y - _S7551) * (float(*_S7552) * 0.00001525902189314f), _S7553 + ((*_S7548).y - _S7553) * (float(*_S7554) * 0.00001525902189314f));
    longlong _S7556 = base_28 + longlong(int(39) >> pair_22) * pitch_22 + longlong(int(39) & pair_22);
    longlong _S7557 = base_28 + longlong(int(40) >> pair_22) * pitch_22 + longlong(int(40) & pair_22);
    longlong _S7558 = base_28 + longlong(int(41) >> pair_22) * pitch_22 + longlong(int(41) & pair_22);
    longlong _S7559 = _S7556 / bounds_stride_28;
    float2  mm0_529 = *(bounds_28 + int(_S7559));
    longlong _S7560 = _S7557 / bounds_stride_28;
    float2  mm1_529 = *(bounds_28 + int(_S7560));
    longlong _S7561 = _S7558 / bounds_stride_28;
    float2  * _S7562 = bounds_28 + int(_S7561);
    float _S7563 = mm0_529.x;
    ushort * _S7564 = packed_28 + _S7556;
    float _S7565 = mm1_529.x;
    ushort * _S7566 = packed_28 + _S7557;
    float _S7567 = (*_S7562).x;
    ushort * _S7568 = packed_28 + _S7558;
    float3  _S7569 = _S7555 + make_float3 (pSH14_20) * make_float3 (_S7563 + (mm0_529.y - _S7563) * (float(*_S7564) * 0.00001525902189314f), _S7565 + (mm1_529.y - _S7565) * (float(*_S7566) * 0.00001525902189314f), _S7567 + ((*_S7562).y - _S7567) * (float(*_S7568) * 0.00001525902189314f));
    longlong _S7570 = base_28 + longlong(int(42) >> pair_22) * pitch_22 + longlong(int(42) & pair_22);
    longlong _S7571 = base_28 + longlong(int(43) >> pair_22) * pitch_22 + longlong(int(43) & pair_22);
    longlong _S7572 = base_28 + longlong(int(44) >> pair_22) * pitch_22 + longlong(int(44) & pair_22);
    longlong _S7573 = _S7570 / bounds_stride_28;
    float2  mm0_530 = *(bounds_28 + int(_S7573));
    longlong _S7574 = _S7571 / bounds_stride_28;
    float2  mm1_530 = *(bounds_28 + int(_S7574));
    longlong _S7575 = _S7572 / bounds_stride_28;
    float2  * _S7576 = bounds_28 + int(_S7575);
    float _S7577 = mm0_530.x;
    ushort * _S7578 = packed_28 + _S7570;
    float _S7579 = mm1_530.x;
    ushort * _S7580 = packed_28 + _S7571;
    float _S7581 = (*_S7576).x;
    ushort * _S7582 = packed_28 + _S7572;
    float3  colors_83 = colors_82 + (_S7569 + make_float3 (pSH15_20) * make_float3 (_S7577 + (mm0_530.y - _S7577) * (float(*_S7578) * 0.00001525902189314f), _S7579 + (mm1_530.y - _S7579) * (float(*_S7580) * 0.00001525902189314f), _S7581 + ((*_S7576).y - _S7581) * (float(*_S7582) * 0.00001525902189314f)));
    float fTmp0D_12 = z_49 * (-4.68332576751708984f * z2_25 + 2.00713968276977539f);
    float fTmp1C_12 = 3.31161141395568848f * z2_25 - 0.47308734059333801f;
    float fTmp2B_12 = -1.77013075351715088f * z_49;
    float _S7583 = 1.9843134880065918f * z_49 * pSH12_23;
    float pSH20_13 = _S7583 - 1.00623059272766113f * pSH6_34;
    float pSH21_9 = fTmp0D_12 * x_52;
    float pSH19_9 = fTmp0D_12 * y_48;
    float pSH22_9 = fTmp1C_12 * fC1_25;
    float pSH18_9 = fTmp1C_12 * fS1_25;
    float pSH23_9 = fTmp2B_12 * fC2_12;
    float pSH17_9 = fTmp2B_12 * fS2_12;
    float pSH24_9 = 0.62583571672439575f * (x_52 * fC2_12 - y_48 * fS2_12);
    float pSH16_9 = 0.62583571672439575f * (x_52 * fS2_12 + y_48 * fC2_12);
    longlong _S7584 = base_28 + longlong(int(45) >> pair_22) * pitch_22 + longlong(int(45) & pair_22);
    longlong _S7585 = base_28 + longlong(int(46) >> pair_22) * pitch_22 + longlong(int(46) & pair_22);
    longlong _S7586 = base_28 + longlong(int(47) >> pair_22) * pitch_22 + longlong(int(47) & pair_22);
    longlong _S7587 = _S7584 / bounds_stride_28;
    float2  mm0_531 = *(bounds_28 + int(_S7587));
    longlong _S7588 = _S7585 / bounds_stride_28;
    float2  mm1_531 = *(bounds_28 + int(_S7588));
    longlong _S7589 = _S7586 / bounds_stride_28;
    float2  * _S7590 = bounds_28 + int(_S7589);
    float _S7591 = mm0_531.x;
    ushort * _S7592 = packed_28 + _S7584;
    float _S7593 = mm1_531.x;
    ushort * _S7594 = packed_28 + _S7585;
    float _S7595 = (*_S7590).x;
    ushort * _S7596 = packed_28 + _S7586;
    float3  _S7597 = make_float3 (pSH16_9) * make_float3 (_S7591 + (mm0_531.y - _S7591) * (float(*_S7592) * 0.00001525902189314f), _S7593 + (mm1_531.y - _S7593) * (float(*_S7594) * 0.00001525902189314f), _S7595 + ((*_S7590).y - _S7595) * (float(*_S7596) * 0.00001525902189314f));
    longlong _S7598 = base_28 + longlong(int(48) >> pair_22) * pitch_22 + longlong(int(48) & pair_22);
    longlong _S7599 = base_28 + longlong(int(49) >> pair_22) * pitch_22 + longlong(int(49) & pair_22);
    longlong _S7600 = base_28 + longlong(int(50) >> pair_22) * pitch_22 + longlong(int(50) & pair_22);
    longlong _S7601 = _S7598 / bounds_stride_28;
    float2  mm0_532 = *(bounds_28 + int(_S7601));
    longlong _S7602 = _S7599 / bounds_stride_28;
    float2  mm1_532 = *(bounds_28 + int(_S7602));
    longlong _S7603 = _S7600 / bounds_stride_28;
    float2  * _S7604 = bounds_28 + int(_S7603);
    float _S7605 = mm0_532.x;
    ushort * _S7606 = packed_28 + _S7598;
    float _S7607 = mm1_532.x;
    ushort * _S7608 = packed_28 + _S7599;
    float _S7609 = (*_S7604).x;
    ushort * _S7610 = packed_28 + _S7600;
    float3  _S7611 = _S7597 + make_float3 (pSH17_9) * make_float3 (_S7605 + (mm0_532.y - _S7605) * (float(*_S7606) * 0.00001525902189314f), _S7607 + (mm1_532.y - _S7607) * (float(*_S7608) * 0.00001525902189314f), _S7609 + ((*_S7604).y - _S7609) * (float(*_S7610) * 0.00001525902189314f));
    longlong _S7612 = base_28 + longlong(int(51) >> pair_22) * pitch_22 + longlong(int(51) & pair_22);
    longlong _S7613 = base_28 + longlong(int(52) >> pair_22) * pitch_22 + longlong(int(52) & pair_22);
    longlong _S7614 = base_28 + longlong(int(53) >> pair_22) * pitch_22 + longlong(int(53) & pair_22);
    longlong _S7615 = _S7612 / bounds_stride_28;
    float2  mm0_533 = *(bounds_28 + int(_S7615));
    longlong _S7616 = _S7613 / bounds_stride_28;
    float2  mm1_533 = *(bounds_28 + int(_S7616));
    longlong _S7617 = _S7614 / bounds_stride_28;
    float2  * _S7618 = bounds_28 + int(_S7617);
    float _S7619 = mm0_533.x;
    ushort * _S7620 = packed_28 + _S7612;
    float _S7621 = mm1_533.x;
    ushort * _S7622 = packed_28 + _S7613;
    float _S7623 = (*_S7618).x;
    ushort * _S7624 = packed_28 + _S7614;
    float3  _S7625 = _S7611 + make_float3 (pSH18_9) * make_float3 (_S7619 + (mm0_533.y - _S7619) * (float(*_S7620) * 0.00001525902189314f), _S7621 + (mm1_533.y - _S7621) * (float(*_S7622) * 0.00001525902189314f), _S7623 + ((*_S7618).y - _S7623) * (float(*_S7624) * 0.00001525902189314f));
    longlong _S7626 = base_28 + longlong(int(54) >> pair_22) * pitch_22 + longlong(int(54) & pair_22);
    longlong _S7627 = base_28 + longlong(int(55) >> pair_22) * pitch_22 + longlong(int(55) & pair_22);
    longlong _S7628 = base_28 + longlong(int(56) >> pair_22) * pitch_22 + longlong(int(56) & pair_22);
    longlong _S7629 = _S7626 / bounds_stride_28;
    float2  mm0_534 = *(bounds_28 + int(_S7629));
    longlong _S7630 = _S7627 / bounds_stride_28;
    float2  mm1_534 = *(bounds_28 + int(_S7630));
    longlong _S7631 = _S7628 / bounds_stride_28;
    float2  * _S7632 = bounds_28 + int(_S7631);
    float _S7633 = mm0_534.x;
    ushort * _S7634 = packed_28 + _S7626;
    float _S7635 = mm1_534.x;
    ushort * _S7636 = packed_28 + _S7627;
    float _S7637 = (*_S7632).x;
    ushort * _S7638 = packed_28 + _S7628;
    float3  _S7639 = _S7625 + make_float3 (pSH19_9) * make_float3 (_S7633 + (mm0_534.y - _S7633) * (float(*_S7634) * 0.00001525902189314f), _S7635 + (mm1_534.y - _S7635) * (float(*_S7636) * 0.00001525902189314f), _S7637 + ((*_S7632).y - _S7637) * (float(*_S7638) * 0.00001525902189314f));
    longlong _S7640 = base_28 + longlong(int(57) >> pair_22) * pitch_22 + longlong(int(57) & pair_22);
    longlong _S7641 = base_28 + longlong(int(58) >> pair_22) * pitch_22 + longlong(int(58) & pair_22);
    longlong _S7642 = base_28 + longlong(int(59) >> pair_22) * pitch_22 + longlong(int(59) & pair_22);
    longlong _S7643 = _S7640 / bounds_stride_28;
    float2  mm0_535 = *(bounds_28 + int(_S7643));
    longlong _S7644 = _S7641 / bounds_stride_28;
    float2  mm1_535 = *(bounds_28 + int(_S7644));
    longlong _S7645 = _S7642 / bounds_stride_28;
    float2  * _S7646 = bounds_28 + int(_S7645);
    float _S7647 = mm0_535.x;
    ushort * _S7648 = packed_28 + _S7640;
    float _S7649 = mm1_535.x;
    ushort * _S7650 = packed_28 + _S7641;
    float _S7651 = (*_S7646).x;
    ushort * _S7652 = packed_28 + _S7642;
    float3  _S7653 = _S7639 + make_float3 (pSH20_13) * make_float3 (_S7647 + (mm0_535.y - _S7647) * (float(*_S7648) * 0.00001525902189314f), _S7649 + (mm1_535.y - _S7649) * (float(*_S7650) * 0.00001525902189314f), _S7651 + ((*_S7646).y - _S7651) * (float(*_S7652) * 0.00001525902189314f));
    longlong _S7654 = base_28 + longlong(int(60) >> pair_22) * pitch_22 + longlong(int(60) & pair_22);
    longlong _S7655 = base_28 + longlong(int(61) >> pair_22) * pitch_22 + longlong(int(61) & pair_22);
    longlong _S7656 = base_28 + longlong(int(62) >> pair_22) * pitch_22 + longlong(int(62) & pair_22);
    longlong _S7657 = _S7654 / bounds_stride_28;
    float2  mm0_536 = *(bounds_28 + int(_S7657));
    longlong _S7658 = _S7655 / bounds_stride_28;
    float2  mm1_536 = *(bounds_28 + int(_S7658));
    longlong _S7659 = _S7656 / bounds_stride_28;
    float2  * _S7660 = bounds_28 + int(_S7659);
    float _S7661 = mm0_536.x;
    ushort * _S7662 = packed_28 + _S7654;
    float _S7663 = mm1_536.x;
    ushort * _S7664 = packed_28 + _S7655;
    float _S7665 = (*_S7660).x;
    ushort * _S7666 = packed_28 + _S7656;
    float3  _S7667 = _S7653 + make_float3 (pSH21_9) * make_float3 (_S7661 + (mm0_536.y - _S7661) * (float(*_S7662) * 0.00001525902189314f), _S7663 + (mm1_536.y - _S7663) * (float(*_S7664) * 0.00001525902189314f), _S7665 + ((*_S7660).y - _S7665) * (float(*_S7666) * 0.00001525902189314f));
    longlong _S7668 = base_28 + longlong(int(63) >> pair_22) * pitch_22 + longlong(int(63) & pair_22);
    longlong _S7669 = base_28 + longlong(int(64) >> pair_22) * pitch_22 + longlong(int(64) & pair_22);
    longlong _S7670 = base_28 + longlong(int(65) >> pair_22) * pitch_22 + longlong(int(65) & pair_22);
    longlong _S7671 = _S7668 / bounds_stride_28;
    float2  mm0_537 = *(bounds_28 + int(_S7671));
    longlong _S7672 = _S7669 / bounds_stride_28;
    float2  mm1_537 = *(bounds_28 + int(_S7672));
    longlong _S7673 = _S7670 / bounds_stride_28;
    float2  * _S7674 = bounds_28 + int(_S7673);
    float _S7675 = mm0_537.x;
    ushort * _S7676 = packed_28 + _S7668;
    float _S7677 = mm1_537.x;
    ushort * _S7678 = packed_28 + _S7669;
    float _S7679 = (*_S7674).x;
    ushort * _S7680 = packed_28 + _S7670;
    float3  _S7681 = _S7667 + make_float3 (pSH22_9) * make_float3 (_S7675 + (mm0_537.y - _S7675) * (float(*_S7676) * 0.00001525902189314f), _S7677 + (mm1_537.y - _S7677) * (float(*_S7678) * 0.00001525902189314f), _S7679 + ((*_S7674).y - _S7679) * (float(*_S7680) * 0.00001525902189314f));
    longlong _S7682 = base_28 + longlong(int(66) >> pair_22) * pitch_22 + longlong(int(66) & pair_22);
    longlong _S7683 = base_28 + longlong(int(67) >> pair_22) * pitch_22 + longlong(int(67) & pair_22);
    longlong _S7684 = base_28 + longlong(int(68) >> pair_22) * pitch_22 + longlong(int(68) & pair_22);
    longlong _S7685 = _S7682 / bounds_stride_28;
    float2  mm0_538 = *(bounds_28 + int(_S7685));
    longlong _S7686 = _S7683 / bounds_stride_28;
    float2  mm1_538 = *(bounds_28 + int(_S7686));
    longlong _S7687 = _S7684 / bounds_stride_28;
    float2  * _S7688 = bounds_28 + int(_S7687);
    float _S7689 = mm0_538.x;
    ushort * _S7690 = packed_28 + _S7682;
    float _S7691 = mm1_538.x;
    ushort * _S7692 = packed_28 + _S7683;
    float _S7693 = (*_S7688).x;
    ushort * _S7694 = packed_28 + _S7684;
    float3  _S7695 = _S7681 + make_float3 (pSH23_9) * make_float3 (_S7689 + (mm0_538.y - _S7689) * (float(*_S7690) * 0.00001525902189314f), _S7691 + (mm1_538.y - _S7691) * (float(*_S7692) * 0.00001525902189314f), _S7693 + ((*_S7688).y - _S7693) * (float(*_S7694) * 0.00001525902189314f));
    longlong _S7696 = base_28 + longlong(int(69) >> pair_22) * pitch_22 + longlong(int(69) & pair_22);
    longlong _S7697 = base_28 + longlong(int(70) >> pair_22) * pitch_22 + longlong(int(70) & pair_22);
    longlong _S7698 = base_28 + longlong(int(71) >> pair_22) * pitch_22 + longlong(int(71) & pair_22);
    longlong _S7699 = _S7696 / bounds_stride_28;
    float2  mm0_539 = *(bounds_28 + int(_S7699));
    longlong _S7700 = _S7697 / bounds_stride_28;
    float2  mm1_539 = *(bounds_28 + int(_S7700));
    longlong _S7701 = _S7698 / bounds_stride_28;
    float2  * _S7702 = bounds_28 + int(_S7701);
    float _S7703 = mm0_539.x;
    ushort * _S7704 = packed_28 + _S7696;
    float _S7705 = mm1_539.x;
    ushort * _S7706 = packed_28 + _S7697;
    float _S7707 = (*_S7702).x;
    ushort * _S7708 = packed_28 + _S7698;
    float3  colors_84 = colors_83 + (_S7695 + make_float3 (pSH24_9) * make_float3 (_S7703 + (mm0_539.y - _S7703) * (float(*_S7704) * 0.00001525902189314f), _S7705 + (mm1_539.y - _S7705) * (float(*_S7706) * 0.00001525902189314f), _S7707 + ((*_S7702).y - _S7707) * (float(*_S7708) * 0.00001525902189314f)));
    float3  _S7709 = v_colors_39 * make_float3 (float((colors_84.x) >= -0.5f), float((colors_84.y) >= -0.5f), float((colors_84.z) >= -0.5f));
    float3  v_viewdir_84 = {};
    *v_coeff_dc_38 = *v_coeff_dc_38 + make_float3 (0.282094806432724f) * _S7709;
    float3  * _S7710 = v_coeffs_38 + int(0);
    *_S7710 = *_S7710 + make_float3 (-0.48860251903533936f * y_48) * _S7709;
    float3  * _S7711 = v_coeffs_38 + int(1);
    *_S7711 = *_S7711 + make_float3 (0.48860251903533936f * z_49) * _S7709;
    float3  * _S7712 = v_coeffs_38 + int(2);
    *_S7712 = *_S7712 + make_float3 (-0.48860251903533936f * x_52) * _S7709;
    longlong _S7713 = _S7403 / bounds_stride_28;
    float2  mm0_540 = *(bounds_28 + int(_S7713));
    longlong _S7714 = _S7404 / bounds_stride_28;
    float2  mm1_540 = *(bounds_28 + int(_S7714));
    longlong _S7715 = _S7405 / bounds_stride_28;
    float2  * _S7716 = bounds_28 + int(_S7715);
    float _S7717 = mm0_540.x;
    float _S7718 = mm1_540.x;
    float _S7719 = (*_S7716).x;
    float _S7720 = -0.48860251903533936f * dot_0(make_float3 (_S7717 + (mm0_540.y - _S7717) * (float(*_S7411) * 0.00001525902189314f), _S7718 + (mm1_540.y - _S7718) * (float(*_S7413) * 0.00001525902189314f), _S7719 + ((*_S7716).y - _S7719) * (float(*_S7415) * 0.00001525902189314f)), _S7709);
    longlong _S7721 = _S7375 / bounds_stride_28;
    float2  mm0_541 = *(bounds_28 + int(_S7721));
    longlong _S7722 = _S7376 / bounds_stride_28;
    float2  mm1_541 = *(bounds_28 + int(_S7722));
    longlong _S7723 = _S7377 / bounds_stride_28;
    float2  * _S7724 = bounds_28 + int(_S7723);
    float _S7725 = mm0_541.x;
    float _S7726 = mm1_541.x;
    float _S7727 = (*_S7724).x;
    float _S7728 = -0.48860251903533936f * dot_0(make_float3 (_S7725 + (mm0_541.y - _S7725) * (float(*_S7383) * 0.00001525902189314f), _S7726 + (mm1_541.y - _S7726) * (float(*_S7385) * 0.00001525902189314f), _S7727 + ((*_S7724).y - _S7727) * (float(*_S7387) * 0.00001525902189314f)), _S7709);
    longlong _S7729 = _S7389 / bounds_stride_28;
    float2  mm0_542 = *(bounds_28 + int(_S7729));
    longlong _S7730 = _S7390 / bounds_stride_28;
    float2  mm1_542 = *(bounds_28 + int(_S7730));
    longlong _S7731 = _S7391 / bounds_stride_28;
    float2  * _S7732 = bounds_28 + int(_S7731);
    float _S7733 = mm0_542.x;
    float _S7734 = mm1_542.x;
    float _S7735 = (*_S7732).x;
    float _S7736 = 0.48860251903533936f * dot_0(make_float3 (_S7733 + (mm0_542.y - _S7733) * (float(*_S7397) * 0.00001525902189314f), _S7734 + (mm1_542.y - _S7734) * (float(*_S7399) * 0.00001525902189314f), _S7735 + ((*_S7732).y - _S7735) * (float(*_S7401) * 0.00001525902189314f)), _S7709);
    float3  * _S7737 = v_coeffs_38 + int(3);
    *_S7737 = *_S7737 + make_float3 (pSH4_31) * _S7709;
    float3  * _S7738 = v_coeffs_38 + int(4);
    *_S7738 = *_S7738 + make_float3 (pSH5_31) * _S7709;
    float3  * _S7739 = v_coeffs_38 + int(5);
    *_S7739 = *_S7739 + make_float3 (pSH6_34) * _S7709;
    float3  * _S7740 = v_coeffs_38 + int(6);
    *_S7740 = *_S7740 + make_float3 (pSH7_31) * _S7709;
    float3  * _S7741 = v_coeffs_38 + int(7);
    *_S7741 = *_S7741 + make_float3 (pSH8_31) * _S7709;
    float fC1_y_14 = -2.0f * y_48;
    float fS1_x_14 = 2.0f * y_48;
    float pSH6_z_18 = 1.89234936237335205f * z_49;
    float pSH7_z_16 = -1.09254848957061768f * x_52;
    float pSH5_z_16 = -1.09254848957061768f * y_48;
    float pSH8_x_22 = 0.54627424478530884f * _S7416;
    float pSH8_y_16 = 0.54627424478530884f * fC1_y_14;
    float pSH4_x_16 = 0.54627424478530884f * fS1_x_14;
    longlong _S7742 = _S7417 / bounds_stride_28;
    float2  mm0_543 = *(bounds_28 + int(_S7742));
    longlong _S7743 = _S7418 / bounds_stride_28;
    float2  mm1_543 = *(bounds_28 + int(_S7743));
    longlong _S7744 = _S7419 / bounds_stride_28;
    float2  * _S7745 = bounds_28 + int(_S7744);
    float _S7746 = mm0_543.x;
    float _S7747 = mm1_543.x;
    float _S7748 = (*_S7745).x;
    float3  _S7749 = make_float3 (pSH4_x_16) * make_float3 (_S7746 + (mm0_543.y - _S7746) * (float(*_S7425) * 0.00001525902189314f), _S7747 + (mm1_543.y - _S7747) * (float(*_S7427) * 0.00001525902189314f), _S7748 + ((*_S7745).y - _S7748) * (float(*_S7429) * 0.00001525902189314f));
    longlong _S7750 = _S7473 / bounds_stride_28;
    float2  mm0_544 = *(bounds_28 + int(_S7750));
    longlong _S7751 = _S7474 / bounds_stride_28;
    float2  mm1_544 = *(bounds_28 + int(_S7751));
    longlong _S7752 = _S7475 / bounds_stride_28;
    float2  * _S7753 = bounds_28 + int(_S7752);
    float _S7754 = mm0_544.x;
    float _S7755 = mm1_544.x;
    float _S7756 = (*_S7753).x;
    float3  _S7757 = _S7749 + make_float3 (pSH8_x_22) * make_float3 (_S7754 + (mm0_544.y - _S7754) * (float(*_S7481) * 0.00001525902189314f), _S7755 + (mm1_544.y - _S7755) * (float(*_S7483) * 0.00001525902189314f), _S7756 + ((*_S7753).y - _S7756) * (float(*_S7485) * 0.00001525902189314f));
    longlong _S7758 = _S7459 / bounds_stride_28;
    float2  mm0_545 = *(bounds_28 + int(_S7758));
    longlong _S7759 = _S7460 / bounds_stride_28;
    float2  mm1_545 = *(bounds_28 + int(_S7759));
    longlong _S7760 = _S7461 / bounds_stride_28;
    float2  * _S7761 = bounds_28 + int(_S7760);
    float _S7762 = mm0_545.x;
    float _S7763 = mm1_545.x;
    float _S7764 = (*_S7761).x;
    float v_x_42 = _S7720 + dot_0(_S7709, _S7757 + make_float3 (fTmp0B_38) * make_float3 (_S7762 + (mm0_545.y - _S7762) * (float(*_S7467) * 0.00001525902189314f), _S7763 + (mm1_545.y - _S7763) * (float(*_S7469) * 0.00001525902189314f), _S7764 + ((*_S7761).y - _S7764) * (float(*_S7471) * 0.00001525902189314f)));
    longlong _S7765 = _S7417 / bounds_stride_28;
    float2  mm0_546 = *(bounds_28 + int(_S7765));
    longlong _S7766 = _S7418 / bounds_stride_28;
    float2  mm1_546 = *(bounds_28 + int(_S7766));
    longlong _S7767 = _S7419 / bounds_stride_28;
    float2  * _S7768 = bounds_28 + int(_S7767);
    float _S7769 = mm0_546.x;
    float _S7770 = mm1_546.x;
    float _S7771 = (*_S7768).x;
    float3  _S7772 = make_float3 (pSH8_x_22) * make_float3 (_S7769 + (mm0_546.y - _S7769) * (float(*_S7425) * 0.00001525902189314f), _S7770 + (mm1_546.y - _S7770) * (float(*_S7427) * 0.00001525902189314f), _S7771 + ((*_S7768).y - _S7771) * (float(*_S7429) * 0.00001525902189314f));
    longlong _S7773 = _S7473 / bounds_stride_28;
    float2  mm0_547 = *(bounds_28 + int(_S7773));
    longlong _S7774 = _S7474 / bounds_stride_28;
    float2  mm1_547 = *(bounds_28 + int(_S7774));
    longlong _S7775 = _S7475 / bounds_stride_28;
    float2  * _S7776 = bounds_28 + int(_S7775);
    float _S7777 = mm0_547.x;
    float _S7778 = mm1_547.x;
    float _S7779 = (*_S7776).x;
    float3  _S7780 = _S7772 + make_float3 (pSH8_y_16) * make_float3 (_S7777 + (mm0_547.y - _S7777) * (float(*_S7481) * 0.00001525902189314f), _S7778 + (mm1_547.y - _S7778) * (float(*_S7483) * 0.00001525902189314f), _S7779 + ((*_S7776).y - _S7779) * (float(*_S7485) * 0.00001525902189314f));
    longlong _S7781 = _S7431 / bounds_stride_28;
    float2  mm0_548 = *(bounds_28 + int(_S7781));
    longlong _S7782 = _S7432 / bounds_stride_28;
    float2  mm1_548 = *(bounds_28 + int(_S7782));
    longlong _S7783 = _S7433 / bounds_stride_28;
    float2  * _S7784 = bounds_28 + int(_S7783);
    float _S7785 = mm0_548.x;
    float _S7786 = mm1_548.x;
    float _S7787 = (*_S7784).x;
    float v_y_42 = _S7728 + dot_0(_S7709, _S7780 + make_float3 (fTmp0B_38) * make_float3 (_S7785 + (mm0_548.y - _S7785) * (float(*_S7439) * 0.00001525902189314f), _S7786 + (mm1_548.y - _S7786) * (float(*_S7441) * 0.00001525902189314f), _S7787 + ((*_S7784).y - _S7787) * (float(*_S7443) * 0.00001525902189314f)));
    longlong _S7788 = _S7445 / bounds_stride_28;
    float2  mm0_549 = *(bounds_28 + int(_S7788));
    longlong _S7789 = _S7446 / bounds_stride_28;
    float2  mm1_549 = *(bounds_28 + int(_S7789));
    longlong _S7790 = _S7447 / bounds_stride_28;
    float2  * _S7791 = bounds_28 + int(_S7790);
    float _S7792 = mm0_549.x;
    float _S7793 = mm1_549.x;
    float _S7794 = (*_S7791).x;
    float3  _S7795 = make_float3 (pSH6_z_18) * make_float3 (_S7792 + (mm0_549.y - _S7792) * (float(*_S7453) * 0.00001525902189314f), _S7793 + (mm1_549.y - _S7793) * (float(*_S7455) * 0.00001525902189314f), _S7794 + ((*_S7791).y - _S7794) * (float(*_S7457) * 0.00001525902189314f));
    longlong _S7796 = _S7459 / bounds_stride_28;
    float2  mm0_550 = *(bounds_28 + int(_S7796));
    longlong _S7797 = _S7460 / bounds_stride_28;
    float2  mm1_550 = *(bounds_28 + int(_S7797));
    longlong _S7798 = _S7461 / bounds_stride_28;
    float2  * _S7799 = bounds_28 + int(_S7798);
    float _S7800 = mm0_550.x;
    float _S7801 = mm1_550.x;
    float _S7802 = (*_S7799).x;
    float3  _S7803 = _S7795 + make_float3 (pSH7_z_16) * make_float3 (_S7800 + (mm0_550.y - _S7800) * (float(*_S7467) * 0.00001525902189314f), _S7801 + (mm1_550.y - _S7801) * (float(*_S7469) * 0.00001525902189314f), _S7802 + ((*_S7799).y - _S7802) * (float(*_S7471) * 0.00001525902189314f));
    longlong _S7804 = _S7431 / bounds_stride_28;
    float2  mm0_551 = *(bounds_28 + int(_S7804));
    longlong _S7805 = _S7432 / bounds_stride_28;
    float2  mm1_551 = *(bounds_28 + int(_S7805));
    longlong _S7806 = _S7433 / bounds_stride_28;
    float2  * _S7807 = bounds_28 + int(_S7806);
    float _S7808 = mm0_551.x;
    float _S7809 = mm1_551.x;
    float _S7810 = (*_S7807).x;
    float v_z_32 = _S7736 + dot_0(_S7709, _S7803 + make_float3 (pSH5_z_16) * make_float3 (_S7808 + (mm0_551.y - _S7808) * (float(*_S7439) * 0.00001525902189314f), _S7809 + (mm1_551.y - _S7809) * (float(*_S7441) * 0.00001525902189314f), _S7810 + ((*_S7807).y - _S7810) * (float(*_S7443) * 0.00001525902189314f)));
    float3  * _S7811 = v_coeffs_38 + int(8);
    *_S7811 = *_S7811 + make_float3 (pSH9_20) * _S7709;
    float3  * _S7812 = v_coeffs_38 + int(9);
    *_S7812 = *_S7812 + make_float3 (pSH10_20) * _S7709;
    float3  * _S7813 = v_coeffs_38 + int(10);
    *_S7813 = *_S7813 + make_float3 (pSH11_20) * _S7709;
    float3  * _S7814 = v_coeffs_38 + int(11);
    *_S7814 = *_S7814 + make_float3 (pSH12_23) * _S7709;
    float3  * _S7815 = v_coeffs_38 + int(12);
    *_S7815 = *_S7815 + make_float3 (pSH13_20) * _S7709;
    float3  * _S7816 = v_coeffs_38 + int(13);
    *_S7816 = *_S7816 + make_float3 (pSH14_20) * _S7709;
    float3  * _S7817 = v_coeffs_38 + int(14);
    *_S7817 = *_S7817 + make_float3 (pSH15_20) * _S7709;
    float fTmp0C_z_14 = -4.57045793533325195f * z_49;
    float _S7818 = x_52 * _S7416;
    float fC2_x_6 = fC1_25 + _S7818 - y_48 * fS1_x_14;
    float _S7819 = y_48 * _S7416;
    float fC2_y_6 = x_52 * fC1_y_14 - fS1_25 - _S7819;
    float fS2_x_6 = fS1_25 + x_52 * fS1_x_14 + _S7819;
    float fS2_y_6 = _S7818 + fC1_25 + y_48 * fC1_y_14;
    float pSH12_z_12 = 5.59764480590820312f * z2_25 - 1.11952900886535645f;
    float pSH13_z_10 = fTmp0C_z_14 * x_52;
    float pSH11_z_10 = fTmp0C_z_14 * y_48;
    float pSH14_x_14 = fTmp1B_25 * _S7416;
    float pSH14_y_10 = fTmp1B_25 * fC1_y_14;
    float pSH14_z_10 = 1.44530570507049561f * fC1_25;
    float pSH10_x_10 = fTmp1B_25 * fS1_x_14;
    float pSH10_z_10 = 1.44530570507049561f * fS1_25;
    float pSH15_x_10 = -0.59004360437393188f * fC2_x_6;
    float pSH15_y_10 = -0.59004360437393188f * fC2_y_6;
    float pSH9_x_10 = -0.59004360437393188f * fS2_x_6;
    float pSH9_y_10 = -0.59004360437393188f * fS2_y_6;
    longlong _S7820 = _S7486 / bounds_stride_28;
    float2  mm0_552 = *(bounds_28 + int(_S7820));
    longlong _S7821 = _S7487 / bounds_stride_28;
    float2  mm1_552 = *(bounds_28 + int(_S7821));
    longlong _S7822 = _S7488 / bounds_stride_28;
    float2  * _S7823 = bounds_28 + int(_S7822);
    float _S7824 = mm0_552.x;
    float _S7825 = mm1_552.x;
    float _S7826 = (*_S7823).x;
    float3  _S7827 = make_float3 (pSH9_x_10) * make_float3 (_S7824 + (mm0_552.y - _S7824) * (float(*_S7494) * 0.00001525902189314f), _S7825 + (mm1_552.y - _S7825) * (float(*_S7496) * 0.00001525902189314f), _S7826 + ((*_S7823).y - _S7826) * (float(*_S7498) * 0.00001525902189314f));
    longlong _S7828 = _S7570 / bounds_stride_28;
    float2  mm0_553 = *(bounds_28 + int(_S7828));
    longlong _S7829 = _S7571 / bounds_stride_28;
    float2  mm1_553 = *(bounds_28 + int(_S7829));
    longlong _S7830 = _S7572 / bounds_stride_28;
    float2  * _S7831 = bounds_28 + int(_S7830);
    float _S7832 = mm0_553.x;
    float _S7833 = mm1_553.x;
    float _S7834 = (*_S7831).x;
    float3  _S7835 = _S7827 + make_float3 (pSH15_x_10) * make_float3 (_S7832 + (mm0_553.y - _S7832) * (float(*_S7578) * 0.00001525902189314f), _S7833 + (mm1_553.y - _S7833) * (float(*_S7580) * 0.00001525902189314f), _S7834 + ((*_S7831).y - _S7834) * (float(*_S7582) * 0.00001525902189314f));
    longlong _S7836 = _S7500 / bounds_stride_28;
    float2  mm0_554 = *(bounds_28 + int(_S7836));
    longlong _S7837 = _S7501 / bounds_stride_28;
    float2  mm1_554 = *(bounds_28 + int(_S7837));
    longlong _S7838 = _S7502 / bounds_stride_28;
    float2  * _S7839 = bounds_28 + int(_S7838);
    float _S7840 = mm0_554.x;
    float _S7841 = mm1_554.x;
    float _S7842 = (*_S7839).x;
    float3  _S7843 = _S7835 + make_float3 (pSH10_x_10) * make_float3 (_S7840 + (mm0_554.y - _S7840) * (float(*_S7508) * 0.00001525902189314f), _S7841 + (mm1_554.y - _S7841) * (float(*_S7510) * 0.00001525902189314f), _S7842 + ((*_S7839).y - _S7842) * (float(*_S7512) * 0.00001525902189314f));
    longlong _S7844 = _S7556 / bounds_stride_28;
    float2  mm0_555 = *(bounds_28 + int(_S7844));
    longlong _S7845 = _S7557 / bounds_stride_28;
    float2  mm1_555 = *(bounds_28 + int(_S7845));
    longlong _S7846 = _S7558 / bounds_stride_28;
    float2  * _S7847 = bounds_28 + int(_S7846);
    float _S7848 = mm0_555.x;
    float _S7849 = mm1_555.x;
    float _S7850 = (*_S7847).x;
    float3  _S7851 = _S7843 + make_float3 (pSH14_x_14) * make_float3 (_S7848 + (mm0_555.y - _S7848) * (float(*_S7564) * 0.00001525902189314f), _S7849 + (mm1_555.y - _S7849) * (float(*_S7566) * 0.00001525902189314f), _S7850 + ((*_S7847).y - _S7850) * (float(*_S7568) * 0.00001525902189314f));
    longlong _S7852 = _S7542 / bounds_stride_28;
    float2  mm0_556 = *(bounds_28 + int(_S7852));
    longlong _S7853 = _S7543 / bounds_stride_28;
    float2  mm1_556 = *(bounds_28 + int(_S7853));
    longlong _S7854 = _S7544 / bounds_stride_28;
    float2  * _S7855 = bounds_28 + int(_S7854);
    float _S7856 = mm0_556.x;
    float _S7857 = mm1_556.x;
    float _S7858 = (*_S7855).x;
    float v_x_43 = v_x_42 + dot_0(_S7709, _S7851 + make_float3 (fTmp0C_25) * make_float3 (_S7856 + (mm0_556.y - _S7856) * (float(*_S7550) * 0.00001525902189314f), _S7857 + (mm1_556.y - _S7857) * (float(*_S7552) * 0.00001525902189314f), _S7858 + ((*_S7855).y - _S7858) * (float(*_S7554) * 0.00001525902189314f)));
    longlong _S7859 = _S7486 / bounds_stride_28;
    float2  mm0_557 = *(bounds_28 + int(_S7859));
    longlong _S7860 = _S7487 / bounds_stride_28;
    float2  mm1_557 = *(bounds_28 + int(_S7860));
    longlong _S7861 = _S7488 / bounds_stride_28;
    float2  * _S7862 = bounds_28 + int(_S7861);
    float _S7863 = mm0_557.x;
    float _S7864 = mm1_557.x;
    float _S7865 = (*_S7862).x;
    float3  _S7866 = make_float3 (pSH9_y_10) * make_float3 (_S7863 + (mm0_557.y - _S7863) * (float(*_S7494) * 0.00001525902189314f), _S7864 + (mm1_557.y - _S7864) * (float(*_S7496) * 0.00001525902189314f), _S7865 + ((*_S7862).y - _S7865) * (float(*_S7498) * 0.00001525902189314f));
    longlong _S7867 = _S7570 / bounds_stride_28;
    float2  mm0_558 = *(bounds_28 + int(_S7867));
    longlong _S7868 = _S7571 / bounds_stride_28;
    float2  mm1_558 = *(bounds_28 + int(_S7868));
    longlong _S7869 = _S7572 / bounds_stride_28;
    float2  * _S7870 = bounds_28 + int(_S7869);
    float _S7871 = mm0_558.x;
    float _S7872 = mm1_558.x;
    float _S7873 = (*_S7870).x;
    float3  _S7874 = _S7866 + make_float3 (pSH15_y_10) * make_float3 (_S7871 + (mm0_558.y - _S7871) * (float(*_S7578) * 0.00001525902189314f), _S7872 + (mm1_558.y - _S7872) * (float(*_S7580) * 0.00001525902189314f), _S7873 + ((*_S7870).y - _S7873) * (float(*_S7582) * 0.00001525902189314f));
    longlong _S7875 = _S7500 / bounds_stride_28;
    float2  mm0_559 = *(bounds_28 + int(_S7875));
    longlong _S7876 = _S7501 / bounds_stride_28;
    float2  mm1_559 = *(bounds_28 + int(_S7876));
    longlong _S7877 = _S7502 / bounds_stride_28;
    float2  * _S7878 = bounds_28 + int(_S7877);
    float _S7879 = mm0_559.x;
    float _S7880 = mm1_559.x;
    float _S7881 = (*_S7878).x;
    float3  _S7882 = _S7874 + make_float3 (pSH14_x_14) * make_float3 (_S7879 + (mm0_559.y - _S7879) * (float(*_S7508) * 0.00001525902189314f), _S7880 + (mm1_559.y - _S7880) * (float(*_S7510) * 0.00001525902189314f), _S7881 + ((*_S7878).y - _S7881) * (float(*_S7512) * 0.00001525902189314f));
    longlong _S7883 = _S7556 / bounds_stride_28;
    float2  mm0_560 = *(bounds_28 + int(_S7883));
    longlong _S7884 = _S7557 / bounds_stride_28;
    float2  mm1_560 = *(bounds_28 + int(_S7884));
    longlong _S7885 = _S7558 / bounds_stride_28;
    float2  * _S7886 = bounds_28 + int(_S7885);
    float _S7887 = mm0_560.x;
    float _S7888 = mm1_560.x;
    float _S7889 = (*_S7886).x;
    float3  _S7890 = _S7882 + make_float3 (pSH14_y_10) * make_float3 (_S7887 + (mm0_560.y - _S7887) * (float(*_S7564) * 0.00001525902189314f), _S7888 + (mm1_560.y - _S7888) * (float(*_S7566) * 0.00001525902189314f), _S7889 + ((*_S7886).y - _S7889) * (float(*_S7568) * 0.00001525902189314f));
    longlong _S7891 = _S7514 / bounds_stride_28;
    float2  mm0_561 = *(bounds_28 + int(_S7891));
    longlong _S7892 = _S7515 / bounds_stride_28;
    float2  mm1_561 = *(bounds_28 + int(_S7892));
    longlong _S7893 = _S7516 / bounds_stride_28;
    float2  * _S7894 = bounds_28 + int(_S7893);
    float _S7895 = mm0_561.x;
    float _S7896 = mm1_561.x;
    float _S7897 = (*_S7894).x;
    float v_y_43 = v_y_42 + dot_0(_S7709, _S7890 + make_float3 (fTmp0C_25) * make_float3 (_S7895 + (mm0_561.y - _S7895) * (float(*_S7522) * 0.00001525902189314f), _S7896 + (mm1_561.y - _S7896) * (float(*_S7524) * 0.00001525902189314f), _S7897 + ((*_S7894).y - _S7897) * (float(*_S7526) * 0.00001525902189314f)));
    longlong _S7898 = _S7528 / bounds_stride_28;
    float2  mm0_562 = *(bounds_28 + int(_S7898));
    longlong _S7899 = _S7529 / bounds_stride_28;
    float2  mm1_562 = *(bounds_28 + int(_S7899));
    longlong _S7900 = _S7530 / bounds_stride_28;
    float2  * _S7901 = bounds_28 + int(_S7900);
    float _S7902 = mm0_562.x;
    float _S7903 = mm1_562.x;
    float _S7904 = (*_S7901).x;
    float3  _S7905 = make_float3 (pSH12_z_12) * make_float3 (_S7902 + (mm0_562.y - _S7902) * (float(*_S7536) * 0.00001525902189314f), _S7903 + (mm1_562.y - _S7903) * (float(*_S7538) * 0.00001525902189314f), _S7904 + ((*_S7901).y - _S7904) * (float(*_S7540) * 0.00001525902189314f));
    longlong _S7906 = _S7542 / bounds_stride_28;
    float2  mm0_563 = *(bounds_28 + int(_S7906));
    longlong _S7907 = _S7543 / bounds_stride_28;
    float2  mm1_563 = *(bounds_28 + int(_S7907));
    longlong _S7908 = _S7544 / bounds_stride_28;
    float2  * _S7909 = bounds_28 + int(_S7908);
    float _S7910 = mm0_563.x;
    float _S7911 = mm1_563.x;
    float _S7912 = (*_S7909).x;
    float3  _S7913 = _S7905 + make_float3 (pSH13_z_10) * make_float3 (_S7910 + (mm0_563.y - _S7910) * (float(*_S7550) * 0.00001525902189314f), _S7911 + (mm1_563.y - _S7911) * (float(*_S7552) * 0.00001525902189314f), _S7912 + ((*_S7909).y - _S7912) * (float(*_S7554) * 0.00001525902189314f));
    longlong _S7914 = _S7514 / bounds_stride_28;
    float2  mm0_564 = *(bounds_28 + int(_S7914));
    longlong _S7915 = _S7515 / bounds_stride_28;
    float2  mm1_564 = *(bounds_28 + int(_S7915));
    longlong _S7916 = _S7516 / bounds_stride_28;
    float2  * _S7917 = bounds_28 + int(_S7916);
    float _S7918 = mm0_564.x;
    float _S7919 = mm1_564.x;
    float _S7920 = (*_S7917).x;
    float3  _S7921 = _S7913 + make_float3 (pSH11_z_10) * make_float3 (_S7918 + (mm0_564.y - _S7918) * (float(*_S7522) * 0.00001525902189314f), _S7919 + (mm1_564.y - _S7919) * (float(*_S7524) * 0.00001525902189314f), _S7920 + ((*_S7917).y - _S7920) * (float(*_S7526) * 0.00001525902189314f));
    longlong _S7922 = _S7556 / bounds_stride_28;
    float2  mm0_565 = *(bounds_28 + int(_S7922));
    longlong _S7923 = _S7557 / bounds_stride_28;
    float2  mm1_565 = *(bounds_28 + int(_S7923));
    longlong _S7924 = _S7558 / bounds_stride_28;
    float2  * _S7925 = bounds_28 + int(_S7924);
    float _S7926 = mm0_565.x;
    float _S7927 = mm1_565.x;
    float _S7928 = (*_S7925).x;
    float3  _S7929 = _S7921 + make_float3 (pSH14_z_10) * make_float3 (_S7926 + (mm0_565.y - _S7926) * (float(*_S7564) * 0.00001525902189314f), _S7927 + (mm1_565.y - _S7927) * (float(*_S7566) * 0.00001525902189314f), _S7928 + ((*_S7925).y - _S7928) * (float(*_S7568) * 0.00001525902189314f));
    longlong _S7930 = _S7500 / bounds_stride_28;
    float2  mm0_566 = *(bounds_28 + int(_S7930));
    longlong _S7931 = _S7501 / bounds_stride_28;
    float2  mm1_566 = *(bounds_28 + int(_S7931));
    longlong _S7932 = _S7502 / bounds_stride_28;
    float2  * _S7933 = bounds_28 + int(_S7932);
    float _S7934 = mm0_566.x;
    float _S7935 = mm1_566.x;
    float _S7936 = (*_S7933).x;
    float v_z_33 = v_z_32 + dot_0(_S7709, _S7929 + make_float3 (pSH10_z_10) * make_float3 (_S7934 + (mm0_566.y - _S7934) * (float(*_S7508) * 0.00001525902189314f), _S7935 + (mm1_566.y - _S7935) * (float(*_S7510) * 0.00001525902189314f), _S7936 + ((*_S7933).y - _S7936) * (float(*_S7512) * 0.00001525902189314f)));
    float pSH20_14 = _S7583 + -1.00623059272766113f * pSH6_34;
    float3  * _S7937 = v_coeffs_38 + int(15);
    *_S7937 = *_S7937 + make_float3 (pSH16_9) * _S7709;
    float3  * _S7938 = v_coeffs_38 + int(16);
    *_S7938 = *_S7938 + make_float3 (pSH17_9) * _S7709;
    float3  * _S7939 = v_coeffs_38 + int(17);
    *_S7939 = *_S7939 + make_float3 (pSH18_9) * _S7709;
    float3  * _S7940 = v_coeffs_38 + int(18);
    *_S7940 = *_S7940 + make_float3 (pSH19_9) * _S7709;
    float3  * _S7941 = v_coeffs_38 + int(19);
    *_S7941 = *_S7941 + make_float3 (pSH20_14) * _S7709;
    float3  * _S7942 = v_coeffs_38 + int(20);
    *_S7942 = *_S7942 + make_float3 (pSH21_9) * _S7709;
    float3  * _S7943 = v_coeffs_38 + int(21);
    *_S7943 = *_S7943 + make_float3 (pSH22_9) * _S7709;
    float3  * _S7944 = v_coeffs_38 + int(22);
    *_S7944 = *_S7944 + make_float3 (pSH23_9) * _S7709;
    float3  * _S7945 = v_coeffs_38 + int(23);
    *_S7945 = *_S7945 + make_float3 (pSH24_9) * _S7709;
    float fTmp0D_z_6 = -14.04997730255126953f * z2_25 + 2.00713968276977539f;
    float fTmp1C_z_6 = 6.62322282791137695f * z_49;
    float pSH20_z_4 = 1.9843134880065918f * (pSH12_23 + z_49 * pSH12_z_12) + -1.00623059272766113f * pSH6_z_18;
    float pSH21_z_4 = fTmp0D_z_6 * x_52;
    float pSH19_z_4 = fTmp0D_z_6 * y_48;
    float pSH22_x_6 = fTmp1C_12 * _S7416;
    float pSH22_y_4 = fTmp1C_12 * fC1_y_14;
    float pSH22_z_4 = fTmp1C_z_6 * fC1_25;
    float pSH18_x_4 = fTmp1C_12 * fS1_x_14;
    float pSH18_z_4 = fTmp1C_z_6 * fS1_25;
    float pSH23_x_4 = fTmp2B_12 * fC2_x_6;
    float pSH23_y_4 = fTmp2B_12 * fC2_y_6;
    float pSH23_z_4 = -1.77013075351715088f * fC2_12;
    float pSH17_x_4 = fTmp2B_12 * fS2_x_6;
    float pSH17_y_4 = fTmp2B_12 * fS2_y_6;
    float pSH17_z_4 = -1.77013075351715088f * fS2_12;
    float pSH24_x_4 = 0.62583571672439575f * (fC2_12 + x_52 * fC2_x_6 - y_48 * fS2_x_6);
    float pSH24_y_4 = 0.62583571672439575f * (x_52 * fC2_y_6 - fS2_12 - y_48 * fS2_y_6);
    float pSH16_x_4 = 0.62583571672439575f * (fS2_12 + y_48 * fC2_x_6 + x_52 * fS2_x_6);
    float pSH16_y_4 = 0.62583571672439575f * (x_52 * fS2_y_6 + fC2_12 + y_48 * fC2_y_6);
    longlong _S7946 = _S7584 / bounds_stride_28;
    float2  mm0_567 = *(bounds_28 + int(_S7946));
    longlong _S7947 = _S7585 / bounds_stride_28;
    float2  mm1_567 = *(bounds_28 + int(_S7947));
    longlong _S7948 = _S7586 / bounds_stride_28;
    float2  * _S7949 = bounds_28 + int(_S7948);
    float _S7950 = mm0_567.x;
    float _S7951 = mm1_567.x;
    float _S7952 = (*_S7949).x;
    float3  _S7953 = make_float3 (pSH16_x_4) * make_float3 (_S7950 + (mm0_567.y - _S7950) * (float(*_S7592) * 0.00001525902189314f), _S7951 + (mm1_567.y - _S7951) * (float(*_S7594) * 0.00001525902189314f), _S7952 + ((*_S7949).y - _S7952) * (float(*_S7596) * 0.00001525902189314f));
    longlong _S7954 = _S7696 / bounds_stride_28;
    float2  mm0_568 = *(bounds_28 + int(_S7954));
    longlong _S7955 = _S7697 / bounds_stride_28;
    float2  mm1_568 = *(bounds_28 + int(_S7955));
    longlong _S7956 = _S7698 / bounds_stride_28;
    float2  * _S7957 = bounds_28 + int(_S7956);
    float _S7958 = mm0_568.x;
    float _S7959 = mm1_568.x;
    float _S7960 = (*_S7957).x;
    float3  _S7961 = _S7953 + make_float3 (pSH24_x_4) * make_float3 (_S7958 + (mm0_568.y - _S7958) * (float(*_S7704) * 0.00001525902189314f), _S7959 + (mm1_568.y - _S7959) * (float(*_S7706) * 0.00001525902189314f), _S7960 + ((*_S7957).y - _S7960) * (float(*_S7708) * 0.00001525902189314f));
    longlong _S7962 = _S7598 / bounds_stride_28;
    float2  mm0_569 = *(bounds_28 + int(_S7962));
    longlong _S7963 = _S7599 / bounds_stride_28;
    float2  mm1_569 = *(bounds_28 + int(_S7963));
    longlong _S7964 = _S7600 / bounds_stride_28;
    float2  * _S7965 = bounds_28 + int(_S7964);
    float _S7966 = mm0_569.x;
    float _S7967 = mm1_569.x;
    float _S7968 = (*_S7965).x;
    float3  _S7969 = _S7961 + make_float3 (pSH17_x_4) * make_float3 (_S7966 + (mm0_569.y - _S7966) * (float(*_S7606) * 0.00001525902189314f), _S7967 + (mm1_569.y - _S7967) * (float(*_S7608) * 0.00001525902189314f), _S7968 + ((*_S7965).y - _S7968) * (float(*_S7610) * 0.00001525902189314f));
    longlong _S7970 = _S7682 / bounds_stride_28;
    float2  mm0_570 = *(bounds_28 + int(_S7970));
    longlong _S7971 = _S7683 / bounds_stride_28;
    float2  mm1_570 = *(bounds_28 + int(_S7971));
    longlong _S7972 = _S7684 / bounds_stride_28;
    float2  * _S7973 = bounds_28 + int(_S7972);
    float _S7974 = mm0_570.x;
    float _S7975 = mm1_570.x;
    float _S7976 = (*_S7973).x;
    float3  _S7977 = _S7969 + make_float3 (pSH23_x_4) * make_float3 (_S7974 + (mm0_570.y - _S7974) * (float(*_S7690) * 0.00001525902189314f), _S7975 + (mm1_570.y - _S7975) * (float(*_S7692) * 0.00001525902189314f), _S7976 + ((*_S7973).y - _S7976) * (float(*_S7694) * 0.00001525902189314f));
    longlong _S7978 = _S7612 / bounds_stride_28;
    float2  mm0_571 = *(bounds_28 + int(_S7978));
    longlong _S7979 = _S7613 / bounds_stride_28;
    float2  mm1_571 = *(bounds_28 + int(_S7979));
    longlong _S7980 = _S7614 / bounds_stride_28;
    float2  * _S7981 = bounds_28 + int(_S7980);
    float _S7982 = mm0_571.x;
    float _S7983 = mm1_571.x;
    float _S7984 = (*_S7981).x;
    float3  _S7985 = _S7977 + make_float3 (pSH18_x_4) * make_float3 (_S7982 + (mm0_571.y - _S7982) * (float(*_S7620) * 0.00001525902189314f), _S7983 + (mm1_571.y - _S7983) * (float(*_S7622) * 0.00001525902189314f), _S7984 + ((*_S7981).y - _S7984) * (float(*_S7624) * 0.00001525902189314f));
    longlong _S7986 = _S7668 / bounds_stride_28;
    float2  mm0_572 = *(bounds_28 + int(_S7986));
    longlong _S7987 = _S7669 / bounds_stride_28;
    float2  mm1_572 = *(bounds_28 + int(_S7987));
    longlong _S7988 = _S7670 / bounds_stride_28;
    float2  * _S7989 = bounds_28 + int(_S7988);
    float _S7990 = mm0_572.x;
    float _S7991 = mm1_572.x;
    float _S7992 = (*_S7989).x;
    float3  _S7993 = _S7985 + make_float3 (pSH22_x_6) * make_float3 (_S7990 + (mm0_572.y - _S7990) * (float(*_S7676) * 0.00001525902189314f), _S7991 + (mm1_572.y - _S7991) * (float(*_S7678) * 0.00001525902189314f), _S7992 + ((*_S7989).y - _S7992) * (float(*_S7680) * 0.00001525902189314f));
    longlong _S7994 = _S7654 / bounds_stride_28;
    float2  mm0_573 = *(bounds_28 + int(_S7994));
    longlong _S7995 = _S7655 / bounds_stride_28;
    float2  mm1_573 = *(bounds_28 + int(_S7995));
    longlong _S7996 = _S7656 / bounds_stride_28;
    float2  * _S7997 = bounds_28 + int(_S7996);
    float _S7998 = mm0_573.x;
    float _S7999 = mm1_573.x;
    float _S8000 = (*_S7997).x;
    float v_x_44 = v_x_43 + dot_0(_S7709, _S7993 + make_float3 (fTmp0D_12) * make_float3 (_S7998 + (mm0_573.y - _S7998) * (float(*_S7662) * 0.00001525902189314f), _S7999 + (mm1_573.y - _S7999) * (float(*_S7664) * 0.00001525902189314f), _S8000 + ((*_S7997).y - _S8000) * (float(*_S7666) * 0.00001525902189314f)));
    longlong _S8001 = _S7584 / bounds_stride_28;
    float2  mm0_574 = *(bounds_28 + int(_S8001));
    longlong _S8002 = _S7585 / bounds_stride_28;
    float2  mm1_574 = *(bounds_28 + int(_S8002));
    longlong _S8003 = _S7586 / bounds_stride_28;
    float2  * _S8004 = bounds_28 + int(_S8003);
    float _S8005 = mm0_574.x;
    float _S8006 = mm1_574.x;
    float _S8007 = (*_S8004).x;
    float3  _S8008 = make_float3 (pSH16_y_4) * make_float3 (_S8005 + (mm0_574.y - _S8005) * (float(*_S7592) * 0.00001525902189314f), _S8006 + (mm1_574.y - _S8006) * (float(*_S7594) * 0.00001525902189314f), _S8007 + ((*_S8004).y - _S8007) * (float(*_S7596) * 0.00001525902189314f));
    longlong _S8009 = _S7696 / bounds_stride_28;
    float2  mm0_575 = *(bounds_28 + int(_S8009));
    longlong _S8010 = _S7697 / bounds_stride_28;
    float2  mm1_575 = *(bounds_28 + int(_S8010));
    longlong _S8011 = _S7698 / bounds_stride_28;
    float2  * _S8012 = bounds_28 + int(_S8011);
    float _S8013 = mm0_575.x;
    float _S8014 = mm1_575.x;
    float _S8015 = (*_S8012).x;
    float3  _S8016 = _S8008 + make_float3 (pSH24_y_4) * make_float3 (_S8013 + (mm0_575.y - _S8013) * (float(*_S7704) * 0.00001525902189314f), _S8014 + (mm1_575.y - _S8014) * (float(*_S7706) * 0.00001525902189314f), _S8015 + ((*_S8012).y - _S8015) * (float(*_S7708) * 0.00001525902189314f));
    longlong _S8017 = _S7598 / bounds_stride_28;
    float2  mm0_576 = *(bounds_28 + int(_S8017));
    longlong _S8018 = _S7599 / bounds_stride_28;
    float2  mm1_576 = *(bounds_28 + int(_S8018));
    longlong _S8019 = _S7600 / bounds_stride_28;
    float2  * _S8020 = bounds_28 + int(_S8019);
    float _S8021 = mm0_576.x;
    float _S8022 = mm1_576.x;
    float _S8023 = (*_S8020).x;
    float3  _S8024 = _S8016 + make_float3 (pSH17_y_4) * make_float3 (_S8021 + (mm0_576.y - _S8021) * (float(*_S7606) * 0.00001525902189314f), _S8022 + (mm1_576.y - _S8022) * (float(*_S7608) * 0.00001525902189314f), _S8023 + ((*_S8020).y - _S8023) * (float(*_S7610) * 0.00001525902189314f));
    longlong _S8025 = _S7682 / bounds_stride_28;
    float2  mm0_577 = *(bounds_28 + int(_S8025));
    longlong _S8026 = _S7683 / bounds_stride_28;
    float2  mm1_577 = *(bounds_28 + int(_S8026));
    longlong _S8027 = _S7684 / bounds_stride_28;
    float2  * _S8028 = bounds_28 + int(_S8027);
    float _S8029 = mm0_577.x;
    float _S8030 = mm1_577.x;
    float _S8031 = (*_S8028).x;
    float3  _S8032 = _S8024 + make_float3 (pSH23_y_4) * make_float3 (_S8029 + (mm0_577.y - _S8029) * (float(*_S7690) * 0.00001525902189314f), _S8030 + (mm1_577.y - _S8030) * (float(*_S7692) * 0.00001525902189314f), _S8031 + ((*_S8028).y - _S8031) * (float(*_S7694) * 0.00001525902189314f));
    longlong _S8033 = _S7612 / bounds_stride_28;
    float2  mm0_578 = *(bounds_28 + int(_S8033));
    longlong _S8034 = _S7613 / bounds_stride_28;
    float2  mm1_578 = *(bounds_28 + int(_S8034));
    longlong _S8035 = _S7614 / bounds_stride_28;
    float2  * _S8036 = bounds_28 + int(_S8035);
    float _S8037 = mm0_578.x;
    float _S8038 = mm1_578.x;
    float _S8039 = (*_S8036).x;
    float3  _S8040 = _S8032 + make_float3 (pSH22_x_6) * make_float3 (_S8037 + (mm0_578.y - _S8037) * (float(*_S7620) * 0.00001525902189314f), _S8038 + (mm1_578.y - _S8038) * (float(*_S7622) * 0.00001525902189314f), _S8039 + ((*_S8036).y - _S8039) * (float(*_S7624) * 0.00001525902189314f));
    longlong _S8041 = _S7668 / bounds_stride_28;
    float2  mm0_579 = *(bounds_28 + int(_S8041));
    longlong _S8042 = _S7669 / bounds_stride_28;
    float2  mm1_579 = *(bounds_28 + int(_S8042));
    longlong _S8043 = _S7670 / bounds_stride_28;
    float2  * _S8044 = bounds_28 + int(_S8043);
    float _S8045 = mm0_579.x;
    float _S8046 = mm1_579.x;
    float _S8047 = (*_S8044).x;
    float3  _S8048 = _S8040 + make_float3 (pSH22_y_4) * make_float3 (_S8045 + (mm0_579.y - _S8045) * (float(*_S7676) * 0.00001525902189314f), _S8046 + (mm1_579.y - _S8046) * (float(*_S7678) * 0.00001525902189314f), _S8047 + ((*_S8044).y - _S8047) * (float(*_S7680) * 0.00001525902189314f));
    longlong _S8049 = _S7626 / bounds_stride_28;
    float2  mm0_580 = *(bounds_28 + int(_S8049));
    longlong _S8050 = _S7627 / bounds_stride_28;
    float2  mm1_580 = *(bounds_28 + int(_S8050));
    longlong _S8051 = _S7628 / bounds_stride_28;
    float2  * _S8052 = bounds_28 + int(_S8051);
    float _S8053 = mm0_580.x;
    float _S8054 = mm1_580.x;
    float _S8055 = (*_S8052).x;
    float v_y_44 = v_y_43 + dot_0(_S7709, _S8048 + make_float3 (fTmp0D_12) * make_float3 (_S8053 + (mm0_580.y - _S8053) * (float(*_S7634) * 0.00001525902189314f), _S8054 + (mm1_580.y - _S8054) * (float(*_S7636) * 0.00001525902189314f), _S8055 + ((*_S8052).y - _S8055) * (float(*_S7638) * 0.00001525902189314f)));
    longlong _S8056 = _S7640 / bounds_stride_28;
    float2  mm0_581 = *(bounds_28 + int(_S8056));
    longlong _S8057 = _S7641 / bounds_stride_28;
    float2  mm1_581 = *(bounds_28 + int(_S8057));
    longlong _S8058 = _S7642 / bounds_stride_28;
    float2  * _S8059 = bounds_28 + int(_S8058);
    float _S8060 = mm0_581.x;
    float _S8061 = mm1_581.x;
    float _S8062 = (*_S8059).x;
    float3  _S8063 = make_float3 (pSH20_z_4) * make_float3 (_S8060 + (mm0_581.y - _S8060) * (float(*_S7648) * 0.00001525902189314f), _S8061 + (mm1_581.y - _S8061) * (float(*_S7650) * 0.00001525902189314f), _S8062 + ((*_S8059).y - _S8062) * (float(*_S7652) * 0.00001525902189314f));
    longlong _S8064 = _S7654 / bounds_stride_28;
    float2  mm0_582 = *(bounds_28 + int(_S8064));
    longlong _S8065 = _S7655 / bounds_stride_28;
    float2  mm1_582 = *(bounds_28 + int(_S8065));
    longlong _S8066 = _S7656 / bounds_stride_28;
    float2  * _S8067 = bounds_28 + int(_S8066);
    float _S8068 = mm0_582.x;
    float _S8069 = mm1_582.x;
    float _S8070 = (*_S8067).x;
    float3  _S8071 = _S8063 + make_float3 (pSH21_z_4) * make_float3 (_S8068 + (mm0_582.y - _S8068) * (float(*_S7662) * 0.00001525902189314f), _S8069 + (mm1_582.y - _S8069) * (float(*_S7664) * 0.00001525902189314f), _S8070 + ((*_S8067).y - _S8070) * (float(*_S7666) * 0.00001525902189314f));
    longlong _S8072 = _S7626 / bounds_stride_28;
    float2  mm0_583 = *(bounds_28 + int(_S8072));
    longlong _S8073 = _S7627 / bounds_stride_28;
    float2  mm1_583 = *(bounds_28 + int(_S8073));
    longlong _S8074 = _S7628 / bounds_stride_28;
    float2  * _S8075 = bounds_28 + int(_S8074);
    float _S8076 = mm0_583.x;
    float _S8077 = mm1_583.x;
    float _S8078 = (*_S8075).x;
    float3  _S8079 = _S8071 + make_float3 (pSH19_z_4) * make_float3 (_S8076 + (mm0_583.y - _S8076) * (float(*_S7634) * 0.00001525902189314f), _S8077 + (mm1_583.y - _S8077) * (float(*_S7636) * 0.00001525902189314f), _S8078 + ((*_S8075).y - _S8078) * (float(*_S7638) * 0.00001525902189314f));
    longlong _S8080 = _S7668 / bounds_stride_28;
    float2  mm0_584 = *(bounds_28 + int(_S8080));
    longlong _S8081 = _S7669 / bounds_stride_28;
    float2  mm1_584 = *(bounds_28 + int(_S8081));
    longlong _S8082 = _S7670 / bounds_stride_28;
    float2  * _S8083 = bounds_28 + int(_S8082);
    float _S8084 = mm0_584.x;
    float _S8085 = mm1_584.x;
    float _S8086 = (*_S8083).x;
    float3  _S8087 = _S8079 + make_float3 (pSH22_z_4) * make_float3 (_S8084 + (mm0_584.y - _S8084) * (float(*_S7676) * 0.00001525902189314f), _S8085 + (mm1_584.y - _S8085) * (float(*_S7678) * 0.00001525902189314f), _S8086 + ((*_S8083).y - _S8086) * (float(*_S7680) * 0.00001525902189314f));
    longlong _S8088 = _S7612 / bounds_stride_28;
    float2  mm0_585 = *(bounds_28 + int(_S8088));
    longlong _S8089 = _S7613 / bounds_stride_28;
    float2  mm1_585 = *(bounds_28 + int(_S8089));
    longlong _S8090 = _S7614 / bounds_stride_28;
    float2  * _S8091 = bounds_28 + int(_S8090);
    float _S8092 = mm0_585.x;
    float _S8093 = mm1_585.x;
    float _S8094 = (*_S8091).x;
    float3  _S8095 = _S8087 + make_float3 (pSH18_z_4) * make_float3 (_S8092 + (mm0_585.y - _S8092) * (float(*_S7620) * 0.00001525902189314f), _S8093 + (mm1_585.y - _S8093) * (float(*_S7622) * 0.00001525902189314f), _S8094 + ((*_S8091).y - _S8094) * (float(*_S7624) * 0.00001525902189314f));
    longlong _S8096 = _S7682 / bounds_stride_28;
    float2  mm0_586 = *(bounds_28 + int(_S8096));
    longlong _S8097 = _S7683 / bounds_stride_28;
    float2  mm1_586 = *(bounds_28 + int(_S8097));
    longlong _S8098 = _S7684 / bounds_stride_28;
    float2  * _S8099 = bounds_28 + int(_S8098);
    float _S8100 = mm0_586.x;
    float _S8101 = mm1_586.x;
    float _S8102 = (*_S8099).x;
    float3  _S8103 = _S8095 + make_float3 (pSH23_z_4) * make_float3 (_S8100 + (mm0_586.y - _S8100) * (float(*_S7690) * 0.00001525902189314f), _S8101 + (mm1_586.y - _S8101) * (float(*_S7692) * 0.00001525902189314f), _S8102 + ((*_S8099).y - _S8102) * (float(*_S7694) * 0.00001525902189314f));
    longlong _S8104 = _S7598 / bounds_stride_28;
    float2  mm0_587 = *(bounds_28 + int(_S8104));
    longlong _S8105 = _S7599 / bounds_stride_28;
    float2  mm1_587 = *(bounds_28 + int(_S8105));
    longlong _S8106 = _S7600 / bounds_stride_28;
    float2  * _S8107 = bounds_28 + int(_S8106);
    float _S8108 = mm0_587.x;
    float _S8109 = mm1_587.x;
    float _S8110 = (*_S8107).x;
    float3  dir_n_30 = make_float3 (x_52, y_48, z_49);
    float3  v_dir_n_46 = make_float3 (v_x_44, v_y_44, v_z_33 + dot_0(_S7709, _S8103 + make_float3 (pSH17_z_4) * make_float3 (_S8108 + (mm0_587.y - _S8108) * (float(*_S7606) * 0.00001525902189314f), _S8109 + (mm1_587.y - _S8109) * (float(*_S7608) * 0.00001525902189314f), _S8110 + ((*_S8107).y - _S8110) * (float(*_S7610) * 0.00001525902189314f))));
    float3  v_viewdir_85 = v_viewdir_84 + (v_dir_n_46 - make_float3 (dot_0(v_dir_n_46, dir_n_30)) * dir_n_30) * make_float3 (inv_norm_50);
    Matrix<float, 3, 3>  _S8111 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S8112;
    (&_S8112)->primal_0 = _S7369;
    (&_S8112)->differential_0 = _S8111;
    float3  _S8113 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S8114;
    (&_S8114)->primal_0 = t_58;
    (&_S8114)->differential_0 = _S8113;
    s_bwd_prop_mul_0(&_S8112, &_S8114, v_viewdir_85);
    Matrix<float, 3, 3>  _S8115 = transpose_0(_S8112.differential_0);
    *v_mean_38 = *v_mean_38 + v_viewdir_85;
    *v_R_38 = *v_R_38 + _S8115;
    *v_t_38 = *v_t_38 + _S8114.differential_0;
    return;
}

inline __device__ void sh4_to_color_q16_vjp_atomic(float3  mean_59, Matrix<float, 3, 3>  R_59, float3  t_59, float3  coeff_dc_64, ushort * packed_29, float2  * bounds_29, longlong base_29, longlong bounds_stride_29, longlong pair_pitch_29, float3  v_colors_40, float3  * v_coeff_dc_39, float3  * v_coeffs_39, float3  * v_mean_39, Matrix<float, 3, 3>  * v_R_39, float3  * v_t_39)
{
    Matrix<float, 3, 3>  _S8116 = transpose_0(R_59);
    float3  _S8117 = mean_59 + mul_0(_S8116, t_59);
    float3  colors_85 = make_float3 (0.282094806432724f) * coeff_dc_64;
    float _S8118 = _S8117.x;
    float _S8119 = _S8117.y;
    float _S8120 = _S8117.z;
    float inv_norm_51 = (F32_rsqrt((_S8118 * _S8118 + _S8119 * _S8119 + _S8120 * _S8120)));
    float x_53 = _S8118 * inv_norm_51;
    float y_49 = _S8119 * inv_norm_51;
    float z_50 = _S8120 * inv_norm_51;
    float _S8121 = - y_49;
    int pair_23 = int((I64_min((pair_pitch_29), (1LL))));
    longlong pitch_23 = pair_pitch_29 + longlong(int(1) - pair_23);
    longlong _S8122 = base_29 + longlong(int(0) >> pair_23) * pitch_23 + longlong(int(0) & pair_23);
    longlong _S8123 = base_29 + longlong(int(1) >> pair_23) * pitch_23 + longlong(int(1) & pair_23);
    longlong _S8124 = base_29 + longlong(int(2) >> pair_23) * pitch_23 + longlong(int(2) & pair_23);
    longlong _S8125 = _S8122 / bounds_stride_29;
    float2  mm0_588 = *(bounds_29 + int(_S8125));
    longlong _S8126 = _S8123 / bounds_stride_29;
    float2  mm1_588 = *(bounds_29 + int(_S8126));
    longlong _S8127 = _S8124 / bounds_stride_29;
    float2  * _S8128 = bounds_29 + int(_S8127);
    float _S8129 = mm0_588.x;
    ushort * _S8130 = packed_29 + _S8122;
    float _S8131 = mm1_588.x;
    ushort * _S8132 = packed_29 + _S8123;
    float _S8133 = (*_S8128).x;
    ushort * _S8134 = packed_29 + _S8124;
    float3  _S8135 = make_float3 (_S8121) * make_float3 (_S8129 + (mm0_588.y - _S8129) * (float(*_S8130) * 0.00001525902189314f), _S8131 + (mm1_588.y - _S8131) * (float(*_S8132) * 0.00001525902189314f), _S8133 + ((*_S8128).y - _S8133) * (float(*_S8134) * 0.00001525902189314f));
    longlong _S8136 = base_29 + longlong(int(3) >> pair_23) * pitch_23 + longlong(int(3) & pair_23);
    longlong _S8137 = base_29 + longlong(int(4) >> pair_23) * pitch_23 + longlong(int(4) & pair_23);
    longlong _S8138 = base_29 + longlong(int(5) >> pair_23) * pitch_23 + longlong(int(5) & pair_23);
    longlong _S8139 = _S8136 / bounds_stride_29;
    float2  mm0_589 = *(bounds_29 + int(_S8139));
    longlong _S8140 = _S8137 / bounds_stride_29;
    float2  mm1_589 = *(bounds_29 + int(_S8140));
    longlong _S8141 = _S8138 / bounds_stride_29;
    float2  * _S8142 = bounds_29 + int(_S8141);
    float _S8143 = mm0_589.x;
    ushort * _S8144 = packed_29 + _S8136;
    float _S8145 = mm1_589.x;
    ushort * _S8146 = packed_29 + _S8137;
    float _S8147 = (*_S8142).x;
    ushort * _S8148 = packed_29 + _S8138;
    float3  _S8149 = _S8135 + make_float3 (z_50) * make_float3 (_S8143 + (mm0_589.y - _S8143) * (float(*_S8144) * 0.00001525902189314f), _S8145 + (mm1_589.y - _S8145) * (float(*_S8146) * 0.00001525902189314f), _S8147 + ((*_S8142).y - _S8147) * (float(*_S8148) * 0.00001525902189314f));
    longlong _S8150 = base_29 + longlong(int(6) >> pair_23) * pitch_23 + longlong(int(6) & pair_23);
    longlong _S8151 = base_29 + longlong(int(7) >> pair_23) * pitch_23 + longlong(int(7) & pair_23);
    longlong _S8152 = base_29 + longlong(int(8) >> pair_23) * pitch_23 + longlong(int(8) & pair_23);
    longlong _S8153 = _S8150 / bounds_stride_29;
    float2  mm0_590 = *(bounds_29 + int(_S8153));
    longlong _S8154 = _S8151 / bounds_stride_29;
    float2  mm1_590 = *(bounds_29 + int(_S8154));
    longlong _S8155 = _S8152 / bounds_stride_29;
    float2  * _S8156 = bounds_29 + int(_S8155);
    float _S8157 = mm0_590.x;
    ushort * _S8158 = packed_29 + _S8150;
    float _S8159 = mm1_590.x;
    ushort * _S8160 = packed_29 + _S8151;
    float _S8161 = (*_S8156).x;
    ushort * _S8162 = packed_29 + _S8152;
    float3  colors_86 = colors_85 + make_float3 (0.48860251903533936f) * (_S8149 - make_float3 (x_53) * make_float3 (_S8157 + (mm0_590.y - _S8157) * (float(*_S8158) * 0.00001525902189314f), _S8159 + (mm1_590.y - _S8159) * (float(*_S8160) * 0.00001525902189314f), _S8161 + ((*_S8156).y - _S8161) * (float(*_S8162) * 0.00001525902189314f)));
    float z2_26 = z_50 * z_50;
    float fTmp0B_39 = -1.09254848957061768f * z_50;
    float fC1_26 = x_53 * x_53 - y_49 * y_49;
    float _S8163 = 2.0f * x_53;
    float fS1_26 = _S8163 * y_49;
    float pSH6_35 = 0.94617468118667603f * z2_26 - 0.31539157032966614f;
    float pSH7_32 = fTmp0B_39 * x_53;
    float pSH5_32 = fTmp0B_39 * y_49;
    float pSH8_32 = 0.54627424478530884f * fC1_26;
    float pSH4_32 = 0.54627424478530884f * fS1_26;
    longlong _S8164 = base_29 + longlong(int(9) >> pair_23) * pitch_23 + longlong(int(9) & pair_23);
    longlong _S8165 = base_29 + longlong(int(10) >> pair_23) * pitch_23 + longlong(int(10) & pair_23);
    longlong _S8166 = base_29 + longlong(int(11) >> pair_23) * pitch_23 + longlong(int(11) & pair_23);
    longlong _S8167 = _S8164 / bounds_stride_29;
    float2  mm0_591 = *(bounds_29 + int(_S8167));
    longlong _S8168 = _S8165 / bounds_stride_29;
    float2  mm1_591 = *(bounds_29 + int(_S8168));
    longlong _S8169 = _S8166 / bounds_stride_29;
    float2  * _S8170 = bounds_29 + int(_S8169);
    float _S8171 = mm0_591.x;
    ushort * _S8172 = packed_29 + _S8164;
    float _S8173 = mm1_591.x;
    ushort * _S8174 = packed_29 + _S8165;
    float _S8175 = (*_S8170).x;
    ushort * _S8176 = packed_29 + _S8166;
    float3  _S8177 = make_float3 (pSH4_32) * make_float3 (_S8171 + (mm0_591.y - _S8171) * (float(*_S8172) * 0.00001525902189314f), _S8173 + (mm1_591.y - _S8173) * (float(*_S8174) * 0.00001525902189314f), _S8175 + ((*_S8170).y - _S8175) * (float(*_S8176) * 0.00001525902189314f));
    longlong _S8178 = base_29 + longlong(int(12) >> pair_23) * pitch_23 + longlong(int(12) & pair_23);
    longlong _S8179 = base_29 + longlong(int(13) >> pair_23) * pitch_23 + longlong(int(13) & pair_23);
    longlong _S8180 = base_29 + longlong(int(14) >> pair_23) * pitch_23 + longlong(int(14) & pair_23);
    longlong _S8181 = _S8178 / bounds_stride_29;
    float2  mm0_592 = *(bounds_29 + int(_S8181));
    longlong _S8182 = _S8179 / bounds_stride_29;
    float2  mm1_592 = *(bounds_29 + int(_S8182));
    longlong _S8183 = _S8180 / bounds_stride_29;
    float2  * _S8184 = bounds_29 + int(_S8183);
    float _S8185 = mm0_592.x;
    ushort * _S8186 = packed_29 + _S8178;
    float _S8187 = mm1_592.x;
    ushort * _S8188 = packed_29 + _S8179;
    float _S8189 = (*_S8184).x;
    ushort * _S8190 = packed_29 + _S8180;
    float3  _S8191 = _S8177 + make_float3 (pSH5_32) * make_float3 (_S8185 + (mm0_592.y - _S8185) * (float(*_S8186) * 0.00001525902189314f), _S8187 + (mm1_592.y - _S8187) * (float(*_S8188) * 0.00001525902189314f), _S8189 + ((*_S8184).y - _S8189) * (float(*_S8190) * 0.00001525902189314f));
    longlong _S8192 = base_29 + longlong(int(15) >> pair_23) * pitch_23 + longlong(int(15) & pair_23);
    longlong _S8193 = base_29 + longlong(int(16) >> pair_23) * pitch_23 + longlong(int(16) & pair_23);
    longlong _S8194 = base_29 + longlong(int(17) >> pair_23) * pitch_23 + longlong(int(17) & pair_23);
    longlong _S8195 = _S8192 / bounds_stride_29;
    float2  mm0_593 = *(bounds_29 + int(_S8195));
    longlong _S8196 = _S8193 / bounds_stride_29;
    float2  mm1_593 = *(bounds_29 + int(_S8196));
    longlong _S8197 = _S8194 / bounds_stride_29;
    float2  * _S8198 = bounds_29 + int(_S8197);
    float _S8199 = mm0_593.x;
    ushort * _S8200 = packed_29 + _S8192;
    float _S8201 = mm1_593.x;
    ushort * _S8202 = packed_29 + _S8193;
    float _S8203 = (*_S8198).x;
    ushort * _S8204 = packed_29 + _S8194;
    float3  _S8205 = _S8191 + make_float3 (pSH6_35) * make_float3 (_S8199 + (mm0_593.y - _S8199) * (float(*_S8200) * 0.00001525902189314f), _S8201 + (mm1_593.y - _S8201) * (float(*_S8202) * 0.00001525902189314f), _S8203 + ((*_S8198).y - _S8203) * (float(*_S8204) * 0.00001525902189314f));
    longlong _S8206 = base_29 + longlong(int(18) >> pair_23) * pitch_23 + longlong(int(18) & pair_23);
    longlong _S8207 = base_29 + longlong(int(19) >> pair_23) * pitch_23 + longlong(int(19) & pair_23);
    longlong _S8208 = base_29 + longlong(int(20) >> pair_23) * pitch_23 + longlong(int(20) & pair_23);
    longlong _S8209 = _S8206 / bounds_stride_29;
    float2  mm0_594 = *(bounds_29 + int(_S8209));
    longlong _S8210 = _S8207 / bounds_stride_29;
    float2  mm1_594 = *(bounds_29 + int(_S8210));
    longlong _S8211 = _S8208 / bounds_stride_29;
    float2  * _S8212 = bounds_29 + int(_S8211);
    float _S8213 = mm0_594.x;
    ushort * _S8214 = packed_29 + _S8206;
    float _S8215 = mm1_594.x;
    ushort * _S8216 = packed_29 + _S8207;
    float _S8217 = (*_S8212).x;
    ushort * _S8218 = packed_29 + _S8208;
    float3  _S8219 = _S8205 + make_float3 (pSH7_32) * make_float3 (_S8213 + (mm0_594.y - _S8213) * (float(*_S8214) * 0.00001525902189314f), _S8215 + (mm1_594.y - _S8215) * (float(*_S8216) * 0.00001525902189314f), _S8217 + ((*_S8212).y - _S8217) * (float(*_S8218) * 0.00001525902189314f));
    longlong _S8220 = base_29 + longlong(int(21) >> pair_23) * pitch_23 + longlong(int(21) & pair_23);
    longlong _S8221 = base_29 + longlong(int(22) >> pair_23) * pitch_23 + longlong(int(22) & pair_23);
    longlong _S8222 = base_29 + longlong(int(23) >> pair_23) * pitch_23 + longlong(int(23) & pair_23);
    longlong _S8223 = _S8220 / bounds_stride_29;
    float2  mm0_595 = *(bounds_29 + int(_S8223));
    longlong _S8224 = _S8221 / bounds_stride_29;
    float2  mm1_595 = *(bounds_29 + int(_S8224));
    longlong _S8225 = _S8222 / bounds_stride_29;
    float2  * _S8226 = bounds_29 + int(_S8225);
    float _S8227 = mm0_595.x;
    ushort * _S8228 = packed_29 + _S8220;
    float _S8229 = mm1_595.x;
    ushort * _S8230 = packed_29 + _S8221;
    float _S8231 = (*_S8226).x;
    ushort * _S8232 = packed_29 + _S8222;
    float3  colors_87 = colors_86 + (_S8219 + make_float3 (pSH8_32) * make_float3 (_S8227 + (mm0_595.y - _S8227) * (float(*_S8228) * 0.00001525902189314f), _S8229 + (mm1_595.y - _S8229) * (float(*_S8230) * 0.00001525902189314f), _S8231 + ((*_S8226).y - _S8231) * (float(*_S8232) * 0.00001525902189314f)));
    float fTmp0C_26 = -2.28522896766662598f * z2_26 + 0.4570457935333252f;
    float fTmp1B_26 = 1.44530570507049561f * z_50;
    float fC2_13 = x_53 * fC1_26 - y_49 * fS1_26;
    float fS2_13 = x_53 * fS1_26 + y_49 * fC1_26;
    float pSH12_24 = z_50 * (1.86588168144226074f * z2_26 - 1.11952900886535645f);
    float pSH13_21 = fTmp0C_26 * x_53;
    float pSH11_21 = fTmp0C_26 * y_49;
    float pSH14_21 = fTmp1B_26 * fC1_26;
    float pSH10_21 = fTmp1B_26 * fS1_26;
    float pSH15_21 = -0.59004360437393188f * fC2_13;
    float pSH9_21 = -0.59004360437393188f * fS2_13;
    longlong _S8233 = base_29 + longlong(int(24) >> pair_23) * pitch_23 + longlong(int(24) & pair_23);
    longlong _S8234 = base_29 + longlong(int(25) >> pair_23) * pitch_23 + longlong(int(25) & pair_23);
    longlong _S8235 = base_29 + longlong(int(26) >> pair_23) * pitch_23 + longlong(int(26) & pair_23);
    longlong _S8236 = _S8233 / bounds_stride_29;
    float2  mm0_596 = *(bounds_29 + int(_S8236));
    longlong _S8237 = _S8234 / bounds_stride_29;
    float2  mm1_596 = *(bounds_29 + int(_S8237));
    longlong _S8238 = _S8235 / bounds_stride_29;
    float2  * _S8239 = bounds_29 + int(_S8238);
    float _S8240 = mm0_596.x;
    ushort * _S8241 = packed_29 + _S8233;
    float _S8242 = mm1_596.x;
    ushort * _S8243 = packed_29 + _S8234;
    float _S8244 = (*_S8239).x;
    ushort * _S8245 = packed_29 + _S8235;
    float3  _S8246 = make_float3 (pSH9_21) * make_float3 (_S8240 + (mm0_596.y - _S8240) * (float(*_S8241) * 0.00001525902189314f), _S8242 + (mm1_596.y - _S8242) * (float(*_S8243) * 0.00001525902189314f), _S8244 + ((*_S8239).y - _S8244) * (float(*_S8245) * 0.00001525902189314f));
    longlong _S8247 = base_29 + longlong(int(27) >> pair_23) * pitch_23 + longlong(int(27) & pair_23);
    longlong _S8248 = base_29 + longlong(int(28) >> pair_23) * pitch_23 + longlong(int(28) & pair_23);
    longlong _S8249 = base_29 + longlong(int(29) >> pair_23) * pitch_23 + longlong(int(29) & pair_23);
    longlong _S8250 = _S8247 / bounds_stride_29;
    float2  mm0_597 = *(bounds_29 + int(_S8250));
    longlong _S8251 = _S8248 / bounds_stride_29;
    float2  mm1_597 = *(bounds_29 + int(_S8251));
    longlong _S8252 = _S8249 / bounds_stride_29;
    float2  * _S8253 = bounds_29 + int(_S8252);
    float _S8254 = mm0_597.x;
    ushort * _S8255 = packed_29 + _S8247;
    float _S8256 = mm1_597.x;
    ushort * _S8257 = packed_29 + _S8248;
    float _S8258 = (*_S8253).x;
    ushort * _S8259 = packed_29 + _S8249;
    float3  _S8260 = _S8246 + make_float3 (pSH10_21) * make_float3 (_S8254 + (mm0_597.y - _S8254) * (float(*_S8255) * 0.00001525902189314f), _S8256 + (mm1_597.y - _S8256) * (float(*_S8257) * 0.00001525902189314f), _S8258 + ((*_S8253).y - _S8258) * (float(*_S8259) * 0.00001525902189314f));
    longlong _S8261 = base_29 + longlong(int(30) >> pair_23) * pitch_23 + longlong(int(30) & pair_23);
    longlong _S8262 = base_29 + longlong(int(31) >> pair_23) * pitch_23 + longlong(int(31) & pair_23);
    longlong _S8263 = base_29 + longlong(int(32) >> pair_23) * pitch_23 + longlong(int(32) & pair_23);
    longlong _S8264 = _S8261 / bounds_stride_29;
    float2  mm0_598 = *(bounds_29 + int(_S8264));
    longlong _S8265 = _S8262 / bounds_stride_29;
    float2  mm1_598 = *(bounds_29 + int(_S8265));
    longlong _S8266 = _S8263 / bounds_stride_29;
    float2  * _S8267 = bounds_29 + int(_S8266);
    float _S8268 = mm0_598.x;
    ushort * _S8269 = packed_29 + _S8261;
    float _S8270 = mm1_598.x;
    ushort * _S8271 = packed_29 + _S8262;
    float _S8272 = (*_S8267).x;
    ushort * _S8273 = packed_29 + _S8263;
    float3  _S8274 = _S8260 + make_float3 (pSH11_21) * make_float3 (_S8268 + (mm0_598.y - _S8268) * (float(*_S8269) * 0.00001525902189314f), _S8270 + (mm1_598.y - _S8270) * (float(*_S8271) * 0.00001525902189314f), _S8272 + ((*_S8267).y - _S8272) * (float(*_S8273) * 0.00001525902189314f));
    longlong _S8275 = base_29 + longlong(int(33) >> pair_23) * pitch_23 + longlong(int(33) & pair_23);
    longlong _S8276 = base_29 + longlong(int(34) >> pair_23) * pitch_23 + longlong(int(34) & pair_23);
    longlong _S8277 = base_29 + longlong(int(35) >> pair_23) * pitch_23 + longlong(int(35) & pair_23);
    longlong _S8278 = _S8275 / bounds_stride_29;
    float2  mm0_599 = *(bounds_29 + int(_S8278));
    longlong _S8279 = _S8276 / bounds_stride_29;
    float2  mm1_599 = *(bounds_29 + int(_S8279));
    longlong _S8280 = _S8277 / bounds_stride_29;
    float2  * _S8281 = bounds_29 + int(_S8280);
    float _S8282 = mm0_599.x;
    ushort * _S8283 = packed_29 + _S8275;
    float _S8284 = mm1_599.x;
    ushort * _S8285 = packed_29 + _S8276;
    float _S8286 = (*_S8281).x;
    ushort * _S8287 = packed_29 + _S8277;
    float3  _S8288 = _S8274 + make_float3 (pSH12_24) * make_float3 (_S8282 + (mm0_599.y - _S8282) * (float(*_S8283) * 0.00001525902189314f), _S8284 + (mm1_599.y - _S8284) * (float(*_S8285) * 0.00001525902189314f), _S8286 + ((*_S8281).y - _S8286) * (float(*_S8287) * 0.00001525902189314f));
    longlong _S8289 = base_29 + longlong(int(36) >> pair_23) * pitch_23 + longlong(int(36) & pair_23);
    longlong _S8290 = base_29 + longlong(int(37) >> pair_23) * pitch_23 + longlong(int(37) & pair_23);
    longlong _S8291 = base_29 + longlong(int(38) >> pair_23) * pitch_23 + longlong(int(38) & pair_23);
    longlong _S8292 = _S8289 / bounds_stride_29;
    float2  mm0_600 = *(bounds_29 + int(_S8292));
    longlong _S8293 = _S8290 / bounds_stride_29;
    float2  mm1_600 = *(bounds_29 + int(_S8293));
    longlong _S8294 = _S8291 / bounds_stride_29;
    float2  * _S8295 = bounds_29 + int(_S8294);
    float _S8296 = mm0_600.x;
    ushort * _S8297 = packed_29 + _S8289;
    float _S8298 = mm1_600.x;
    ushort * _S8299 = packed_29 + _S8290;
    float _S8300 = (*_S8295).x;
    ushort * _S8301 = packed_29 + _S8291;
    float3  _S8302 = _S8288 + make_float3 (pSH13_21) * make_float3 (_S8296 + (mm0_600.y - _S8296) * (float(*_S8297) * 0.00001525902189314f), _S8298 + (mm1_600.y - _S8298) * (float(*_S8299) * 0.00001525902189314f), _S8300 + ((*_S8295).y - _S8300) * (float(*_S8301) * 0.00001525902189314f));
    longlong _S8303 = base_29 + longlong(int(39) >> pair_23) * pitch_23 + longlong(int(39) & pair_23);
    longlong _S8304 = base_29 + longlong(int(40) >> pair_23) * pitch_23 + longlong(int(40) & pair_23);
    longlong _S8305 = base_29 + longlong(int(41) >> pair_23) * pitch_23 + longlong(int(41) & pair_23);
    longlong _S8306 = _S8303 / bounds_stride_29;
    float2  mm0_601 = *(bounds_29 + int(_S8306));
    longlong _S8307 = _S8304 / bounds_stride_29;
    float2  mm1_601 = *(bounds_29 + int(_S8307));
    longlong _S8308 = _S8305 / bounds_stride_29;
    float2  * _S8309 = bounds_29 + int(_S8308);
    float _S8310 = mm0_601.x;
    ushort * _S8311 = packed_29 + _S8303;
    float _S8312 = mm1_601.x;
    ushort * _S8313 = packed_29 + _S8304;
    float _S8314 = (*_S8309).x;
    ushort * _S8315 = packed_29 + _S8305;
    float3  _S8316 = _S8302 + make_float3 (pSH14_21) * make_float3 (_S8310 + (mm0_601.y - _S8310) * (float(*_S8311) * 0.00001525902189314f), _S8312 + (mm1_601.y - _S8312) * (float(*_S8313) * 0.00001525902189314f), _S8314 + ((*_S8309).y - _S8314) * (float(*_S8315) * 0.00001525902189314f));
    longlong _S8317 = base_29 + longlong(int(42) >> pair_23) * pitch_23 + longlong(int(42) & pair_23);
    longlong _S8318 = base_29 + longlong(int(43) >> pair_23) * pitch_23 + longlong(int(43) & pair_23);
    longlong _S8319 = base_29 + longlong(int(44) >> pair_23) * pitch_23 + longlong(int(44) & pair_23);
    longlong _S8320 = _S8317 / bounds_stride_29;
    float2  mm0_602 = *(bounds_29 + int(_S8320));
    longlong _S8321 = _S8318 / bounds_stride_29;
    float2  mm1_602 = *(bounds_29 + int(_S8321));
    longlong _S8322 = _S8319 / bounds_stride_29;
    float2  * _S8323 = bounds_29 + int(_S8322);
    float _S8324 = mm0_602.x;
    ushort * _S8325 = packed_29 + _S8317;
    float _S8326 = mm1_602.x;
    ushort * _S8327 = packed_29 + _S8318;
    float _S8328 = (*_S8323).x;
    ushort * _S8329 = packed_29 + _S8319;
    float3  colors_88 = colors_87 + (_S8316 + make_float3 (pSH15_21) * make_float3 (_S8324 + (mm0_602.y - _S8324) * (float(*_S8325) * 0.00001525902189314f), _S8326 + (mm1_602.y - _S8326) * (float(*_S8327) * 0.00001525902189314f), _S8328 + ((*_S8323).y - _S8328) * (float(*_S8329) * 0.00001525902189314f)));
    float fTmp0D_13 = z_50 * (-4.68332576751708984f * z2_26 + 2.00713968276977539f);
    float fTmp1C_13 = 3.31161141395568848f * z2_26 - 0.47308734059333801f;
    float fTmp2B_13 = -1.77013075351715088f * z_50;
    float _S8330 = 1.9843134880065918f * z_50 * pSH12_24;
    float pSH20_15 = _S8330 - 1.00623059272766113f * pSH6_35;
    float pSH21_10 = fTmp0D_13 * x_53;
    float pSH19_10 = fTmp0D_13 * y_49;
    float pSH22_10 = fTmp1C_13 * fC1_26;
    float pSH18_10 = fTmp1C_13 * fS1_26;
    float pSH23_10 = fTmp2B_13 * fC2_13;
    float pSH17_10 = fTmp2B_13 * fS2_13;
    float pSH24_10 = 0.62583571672439575f * (x_53 * fC2_13 - y_49 * fS2_13);
    float pSH16_10 = 0.62583571672439575f * (x_53 * fS2_13 + y_49 * fC2_13);
    longlong _S8331 = base_29 + longlong(int(45) >> pair_23) * pitch_23 + longlong(int(45) & pair_23);
    longlong _S8332 = base_29 + longlong(int(46) >> pair_23) * pitch_23 + longlong(int(46) & pair_23);
    longlong _S8333 = base_29 + longlong(int(47) >> pair_23) * pitch_23 + longlong(int(47) & pair_23);
    longlong _S8334 = _S8331 / bounds_stride_29;
    float2  mm0_603 = *(bounds_29 + int(_S8334));
    longlong _S8335 = _S8332 / bounds_stride_29;
    float2  mm1_603 = *(bounds_29 + int(_S8335));
    longlong _S8336 = _S8333 / bounds_stride_29;
    float2  * _S8337 = bounds_29 + int(_S8336);
    float _S8338 = mm0_603.x;
    ushort * _S8339 = packed_29 + _S8331;
    float _S8340 = mm1_603.x;
    ushort * _S8341 = packed_29 + _S8332;
    float _S8342 = (*_S8337).x;
    ushort * _S8343 = packed_29 + _S8333;
    float3  _S8344 = make_float3 (pSH16_10) * make_float3 (_S8338 + (mm0_603.y - _S8338) * (float(*_S8339) * 0.00001525902189314f), _S8340 + (mm1_603.y - _S8340) * (float(*_S8341) * 0.00001525902189314f), _S8342 + ((*_S8337).y - _S8342) * (float(*_S8343) * 0.00001525902189314f));
    longlong _S8345 = base_29 + longlong(int(48) >> pair_23) * pitch_23 + longlong(int(48) & pair_23);
    longlong _S8346 = base_29 + longlong(int(49) >> pair_23) * pitch_23 + longlong(int(49) & pair_23);
    longlong _S8347 = base_29 + longlong(int(50) >> pair_23) * pitch_23 + longlong(int(50) & pair_23);
    longlong _S8348 = _S8345 / bounds_stride_29;
    float2  mm0_604 = *(bounds_29 + int(_S8348));
    longlong _S8349 = _S8346 / bounds_stride_29;
    float2  mm1_604 = *(bounds_29 + int(_S8349));
    longlong _S8350 = _S8347 / bounds_stride_29;
    float2  * _S8351 = bounds_29 + int(_S8350);
    float _S8352 = mm0_604.x;
    ushort * _S8353 = packed_29 + _S8345;
    float _S8354 = mm1_604.x;
    ushort * _S8355 = packed_29 + _S8346;
    float _S8356 = (*_S8351).x;
    ushort * _S8357 = packed_29 + _S8347;
    float3  _S8358 = _S8344 + make_float3 (pSH17_10) * make_float3 (_S8352 + (mm0_604.y - _S8352) * (float(*_S8353) * 0.00001525902189314f), _S8354 + (mm1_604.y - _S8354) * (float(*_S8355) * 0.00001525902189314f), _S8356 + ((*_S8351).y - _S8356) * (float(*_S8357) * 0.00001525902189314f));
    longlong _S8359 = base_29 + longlong(int(51) >> pair_23) * pitch_23 + longlong(int(51) & pair_23);
    longlong _S8360 = base_29 + longlong(int(52) >> pair_23) * pitch_23 + longlong(int(52) & pair_23);
    longlong _S8361 = base_29 + longlong(int(53) >> pair_23) * pitch_23 + longlong(int(53) & pair_23);
    longlong _S8362 = _S8359 / bounds_stride_29;
    float2  mm0_605 = *(bounds_29 + int(_S8362));
    longlong _S8363 = _S8360 / bounds_stride_29;
    float2  mm1_605 = *(bounds_29 + int(_S8363));
    longlong _S8364 = _S8361 / bounds_stride_29;
    float2  * _S8365 = bounds_29 + int(_S8364);
    float _S8366 = mm0_605.x;
    ushort * _S8367 = packed_29 + _S8359;
    float _S8368 = mm1_605.x;
    ushort * _S8369 = packed_29 + _S8360;
    float _S8370 = (*_S8365).x;
    ushort * _S8371 = packed_29 + _S8361;
    float3  _S8372 = _S8358 + make_float3 (pSH18_10) * make_float3 (_S8366 + (mm0_605.y - _S8366) * (float(*_S8367) * 0.00001525902189314f), _S8368 + (mm1_605.y - _S8368) * (float(*_S8369) * 0.00001525902189314f), _S8370 + ((*_S8365).y - _S8370) * (float(*_S8371) * 0.00001525902189314f));
    longlong _S8373 = base_29 + longlong(int(54) >> pair_23) * pitch_23 + longlong(int(54) & pair_23);
    longlong _S8374 = base_29 + longlong(int(55) >> pair_23) * pitch_23 + longlong(int(55) & pair_23);
    longlong _S8375 = base_29 + longlong(int(56) >> pair_23) * pitch_23 + longlong(int(56) & pair_23);
    longlong _S8376 = _S8373 / bounds_stride_29;
    float2  mm0_606 = *(bounds_29 + int(_S8376));
    longlong _S8377 = _S8374 / bounds_stride_29;
    float2  mm1_606 = *(bounds_29 + int(_S8377));
    longlong _S8378 = _S8375 / bounds_stride_29;
    float2  * _S8379 = bounds_29 + int(_S8378);
    float _S8380 = mm0_606.x;
    ushort * _S8381 = packed_29 + _S8373;
    float _S8382 = mm1_606.x;
    ushort * _S8383 = packed_29 + _S8374;
    float _S8384 = (*_S8379).x;
    ushort * _S8385 = packed_29 + _S8375;
    float3  _S8386 = _S8372 + make_float3 (pSH19_10) * make_float3 (_S8380 + (mm0_606.y - _S8380) * (float(*_S8381) * 0.00001525902189314f), _S8382 + (mm1_606.y - _S8382) * (float(*_S8383) * 0.00001525902189314f), _S8384 + ((*_S8379).y - _S8384) * (float(*_S8385) * 0.00001525902189314f));
    longlong _S8387 = base_29 + longlong(int(57) >> pair_23) * pitch_23 + longlong(int(57) & pair_23);
    longlong _S8388 = base_29 + longlong(int(58) >> pair_23) * pitch_23 + longlong(int(58) & pair_23);
    longlong _S8389 = base_29 + longlong(int(59) >> pair_23) * pitch_23 + longlong(int(59) & pair_23);
    longlong _S8390 = _S8387 / bounds_stride_29;
    float2  mm0_607 = *(bounds_29 + int(_S8390));
    longlong _S8391 = _S8388 / bounds_stride_29;
    float2  mm1_607 = *(bounds_29 + int(_S8391));
    longlong _S8392 = _S8389 / bounds_stride_29;
    float2  * _S8393 = bounds_29 + int(_S8392);
    float _S8394 = mm0_607.x;
    ushort * _S8395 = packed_29 + _S8387;
    float _S8396 = mm1_607.x;
    ushort * _S8397 = packed_29 + _S8388;
    float _S8398 = (*_S8393).x;
    ushort * _S8399 = packed_29 + _S8389;
    float3  _S8400 = _S8386 + make_float3 (pSH20_15) * make_float3 (_S8394 + (mm0_607.y - _S8394) * (float(*_S8395) * 0.00001525902189314f), _S8396 + (mm1_607.y - _S8396) * (float(*_S8397) * 0.00001525902189314f), _S8398 + ((*_S8393).y - _S8398) * (float(*_S8399) * 0.00001525902189314f));
    longlong _S8401 = base_29 + longlong(int(60) >> pair_23) * pitch_23 + longlong(int(60) & pair_23);
    longlong _S8402 = base_29 + longlong(int(61) >> pair_23) * pitch_23 + longlong(int(61) & pair_23);
    longlong _S8403 = base_29 + longlong(int(62) >> pair_23) * pitch_23 + longlong(int(62) & pair_23);
    longlong _S8404 = _S8401 / bounds_stride_29;
    float2  mm0_608 = *(bounds_29 + int(_S8404));
    longlong _S8405 = _S8402 / bounds_stride_29;
    float2  mm1_608 = *(bounds_29 + int(_S8405));
    longlong _S8406 = _S8403 / bounds_stride_29;
    float2  * _S8407 = bounds_29 + int(_S8406);
    float _S8408 = mm0_608.x;
    ushort * _S8409 = packed_29 + _S8401;
    float _S8410 = mm1_608.x;
    ushort * _S8411 = packed_29 + _S8402;
    float _S8412 = (*_S8407).x;
    ushort * _S8413 = packed_29 + _S8403;
    float3  _S8414 = _S8400 + make_float3 (pSH21_10) * make_float3 (_S8408 + (mm0_608.y - _S8408) * (float(*_S8409) * 0.00001525902189314f), _S8410 + (mm1_608.y - _S8410) * (float(*_S8411) * 0.00001525902189314f), _S8412 + ((*_S8407).y - _S8412) * (float(*_S8413) * 0.00001525902189314f));
    longlong _S8415 = base_29 + longlong(int(63) >> pair_23) * pitch_23 + longlong(int(63) & pair_23);
    longlong _S8416 = base_29 + longlong(int(64) >> pair_23) * pitch_23 + longlong(int(64) & pair_23);
    longlong _S8417 = base_29 + longlong(int(65) >> pair_23) * pitch_23 + longlong(int(65) & pair_23);
    longlong _S8418 = _S8415 / bounds_stride_29;
    float2  mm0_609 = *(bounds_29 + int(_S8418));
    longlong _S8419 = _S8416 / bounds_stride_29;
    float2  mm1_609 = *(bounds_29 + int(_S8419));
    longlong _S8420 = _S8417 / bounds_stride_29;
    float2  * _S8421 = bounds_29 + int(_S8420);
    float _S8422 = mm0_609.x;
    ushort * _S8423 = packed_29 + _S8415;
    float _S8424 = mm1_609.x;
    ushort * _S8425 = packed_29 + _S8416;
    float _S8426 = (*_S8421).x;
    ushort * _S8427 = packed_29 + _S8417;
    float3  _S8428 = _S8414 + make_float3 (pSH22_10) * make_float3 (_S8422 + (mm0_609.y - _S8422) * (float(*_S8423) * 0.00001525902189314f), _S8424 + (mm1_609.y - _S8424) * (float(*_S8425) * 0.00001525902189314f), _S8426 + ((*_S8421).y - _S8426) * (float(*_S8427) * 0.00001525902189314f));
    longlong _S8429 = base_29 + longlong(int(66) >> pair_23) * pitch_23 + longlong(int(66) & pair_23);
    longlong _S8430 = base_29 + longlong(int(67) >> pair_23) * pitch_23 + longlong(int(67) & pair_23);
    longlong _S8431 = base_29 + longlong(int(68) >> pair_23) * pitch_23 + longlong(int(68) & pair_23);
    longlong _S8432 = _S8429 / bounds_stride_29;
    float2  mm0_610 = *(bounds_29 + int(_S8432));
    longlong _S8433 = _S8430 / bounds_stride_29;
    float2  mm1_610 = *(bounds_29 + int(_S8433));
    longlong _S8434 = _S8431 / bounds_stride_29;
    float2  * _S8435 = bounds_29 + int(_S8434);
    float _S8436 = mm0_610.x;
    ushort * _S8437 = packed_29 + _S8429;
    float _S8438 = mm1_610.x;
    ushort * _S8439 = packed_29 + _S8430;
    float _S8440 = (*_S8435).x;
    ushort * _S8441 = packed_29 + _S8431;
    float3  _S8442 = _S8428 + make_float3 (pSH23_10) * make_float3 (_S8436 + (mm0_610.y - _S8436) * (float(*_S8437) * 0.00001525902189314f), _S8438 + (mm1_610.y - _S8438) * (float(*_S8439) * 0.00001525902189314f), _S8440 + ((*_S8435).y - _S8440) * (float(*_S8441) * 0.00001525902189314f));
    longlong _S8443 = base_29 + longlong(int(69) >> pair_23) * pitch_23 + longlong(int(69) & pair_23);
    longlong _S8444 = base_29 + longlong(int(70) >> pair_23) * pitch_23 + longlong(int(70) & pair_23);
    longlong _S8445 = base_29 + longlong(int(71) >> pair_23) * pitch_23 + longlong(int(71) & pair_23);
    longlong _S8446 = _S8443 / bounds_stride_29;
    float2  mm0_611 = *(bounds_29 + int(_S8446));
    longlong _S8447 = _S8444 / bounds_stride_29;
    float2  mm1_611 = *(bounds_29 + int(_S8447));
    longlong _S8448 = _S8445 / bounds_stride_29;
    float2  * _S8449 = bounds_29 + int(_S8448);
    float _S8450 = mm0_611.x;
    ushort * _S8451 = packed_29 + _S8443;
    float _S8452 = mm1_611.x;
    ushort * _S8453 = packed_29 + _S8444;
    float _S8454 = (*_S8449).x;
    ushort * _S8455 = packed_29 + _S8445;
    float3  colors_89 = colors_88 + (_S8442 + make_float3 (pSH24_10) * make_float3 (_S8450 + (mm0_611.y - _S8450) * (float(*_S8451) * 0.00001525902189314f), _S8452 + (mm1_611.y - _S8452) * (float(*_S8453) * 0.00001525902189314f), _S8454 + ((*_S8449).y - _S8454) * (float(*_S8455) * 0.00001525902189314f)));
    float3  _S8456 = v_colors_40 * make_float3 (float((colors_89.x) >= -0.5f), float((colors_89.y) >= -0.5f), float((colors_89.z) >= -0.5f));
    float3  v_viewdir_86 = {};
    *v_coeff_dc_39 = *v_coeff_dc_39 + make_float3 (0.282094806432724f) * _S8456;
    float3  temp_276 = make_float3 (-0.48860251903533936f * y_49) * _S8456;
    float _S8457 = dot_0(temp_276, temp_276);
    bool _S8458;
    if((F32_isfinite((_S8457))))
    {
        _S8458 = _S8457 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8459 = v_coeffs_39 + int(0);
        float _S8460 = atomicAdd(&(_S8459->x), temp_276.x);
        float _S8461 = atomicAdd(&(_S8459->y), temp_276.y);
        float _S8462 = atomicAdd(&(_S8459->z), temp_276.z);
    }
    float3  temp_277 = make_float3 (0.48860251903533936f * z_50) * _S8456;
    float _S8463 = dot_0(temp_277, temp_277);
    if((F32_isfinite((_S8463))))
    {
        _S8458 = _S8463 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8464 = v_coeffs_39 + int(1);
        float _S8465 = atomicAdd(&(_S8464->x), temp_277.x);
        float _S8466 = atomicAdd(&(_S8464->y), temp_277.y);
        float _S8467 = atomicAdd(&(_S8464->z), temp_277.z);
    }
    float3  temp_278 = make_float3 (-0.48860251903533936f * x_53) * _S8456;
    float _S8468 = dot_0(temp_278, temp_278);
    if((F32_isfinite((_S8468))))
    {
        _S8458 = _S8468 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8469 = v_coeffs_39 + int(2);
        float _S8470 = atomicAdd(&(_S8469->x), temp_278.x);
        float _S8471 = atomicAdd(&(_S8469->y), temp_278.y);
        float _S8472 = atomicAdd(&(_S8469->z), temp_278.z);
    }
    longlong _S8473 = _S8150 / bounds_stride_29;
    float2  mm0_612 = *(bounds_29 + int(_S8473));
    longlong _S8474 = _S8151 / bounds_stride_29;
    float2  mm1_612 = *(bounds_29 + int(_S8474));
    longlong _S8475 = _S8152 / bounds_stride_29;
    float2  * _S8476 = bounds_29 + int(_S8475);
    float _S8477 = mm0_612.x;
    float _S8478 = mm1_612.x;
    float _S8479 = (*_S8476).x;
    float _S8480 = -0.48860251903533936f * dot_0(make_float3 (_S8477 + (mm0_612.y - _S8477) * (float(*_S8158) * 0.00001525902189314f), _S8478 + (mm1_612.y - _S8478) * (float(*_S8160) * 0.00001525902189314f), _S8479 + ((*_S8476).y - _S8479) * (float(*_S8162) * 0.00001525902189314f)), _S8456);
    longlong _S8481 = _S8122 / bounds_stride_29;
    float2  mm0_613 = *(bounds_29 + int(_S8481));
    longlong _S8482 = _S8123 / bounds_stride_29;
    float2  mm1_613 = *(bounds_29 + int(_S8482));
    longlong _S8483 = _S8124 / bounds_stride_29;
    float2  * _S8484 = bounds_29 + int(_S8483);
    float _S8485 = mm0_613.x;
    float _S8486 = mm1_613.x;
    float _S8487 = (*_S8484).x;
    float _S8488 = -0.48860251903533936f * dot_0(make_float3 (_S8485 + (mm0_613.y - _S8485) * (float(*_S8130) * 0.00001525902189314f), _S8486 + (mm1_613.y - _S8486) * (float(*_S8132) * 0.00001525902189314f), _S8487 + ((*_S8484).y - _S8487) * (float(*_S8134) * 0.00001525902189314f)), _S8456);
    longlong _S8489 = _S8136 / bounds_stride_29;
    float2  mm0_614 = *(bounds_29 + int(_S8489));
    longlong _S8490 = _S8137 / bounds_stride_29;
    float2  mm1_614 = *(bounds_29 + int(_S8490));
    longlong _S8491 = _S8138 / bounds_stride_29;
    float2  * _S8492 = bounds_29 + int(_S8491);
    float _S8493 = mm0_614.x;
    float _S8494 = mm1_614.x;
    float _S8495 = (*_S8492).x;
    float _S8496 = 0.48860251903533936f * dot_0(make_float3 (_S8493 + (mm0_614.y - _S8493) * (float(*_S8144) * 0.00001525902189314f), _S8494 + (mm1_614.y - _S8494) * (float(*_S8146) * 0.00001525902189314f), _S8495 + ((*_S8492).y - _S8495) * (float(*_S8148) * 0.00001525902189314f)), _S8456);
    float3  temp_279 = make_float3 (pSH4_32) * _S8456;
    float _S8497 = dot_0(temp_279, temp_279);
    if((F32_isfinite((_S8497))))
    {
        _S8458 = _S8497 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8498 = v_coeffs_39 + int(3);
        float _S8499 = atomicAdd(&(_S8498->x), temp_279.x);
        float _S8500 = atomicAdd(&(_S8498->y), temp_279.y);
        float _S8501 = atomicAdd(&(_S8498->z), temp_279.z);
    }
    float3  temp_280 = make_float3 (pSH5_32) * _S8456;
    float _S8502 = dot_0(temp_280, temp_280);
    if((F32_isfinite((_S8502))))
    {
        _S8458 = _S8502 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8503 = v_coeffs_39 + int(4);
        float _S8504 = atomicAdd(&(_S8503->x), temp_280.x);
        float _S8505 = atomicAdd(&(_S8503->y), temp_280.y);
        float _S8506 = atomicAdd(&(_S8503->z), temp_280.z);
    }
    float3  temp_281 = make_float3 (pSH6_35) * _S8456;
    float _S8507 = dot_0(temp_281, temp_281);
    if((F32_isfinite((_S8507))))
    {
        _S8458 = _S8507 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8508 = v_coeffs_39 + int(5);
        float _S8509 = atomicAdd(&(_S8508->x), temp_281.x);
        float _S8510 = atomicAdd(&(_S8508->y), temp_281.y);
        float _S8511 = atomicAdd(&(_S8508->z), temp_281.z);
    }
    float3  temp_282 = make_float3 (pSH7_32) * _S8456;
    float _S8512 = dot_0(temp_282, temp_282);
    if((F32_isfinite((_S8512))))
    {
        _S8458 = _S8512 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8513 = v_coeffs_39 + int(6);
        float _S8514 = atomicAdd(&(_S8513->x), temp_282.x);
        float _S8515 = atomicAdd(&(_S8513->y), temp_282.y);
        float _S8516 = atomicAdd(&(_S8513->z), temp_282.z);
    }
    float3  temp_283 = make_float3 (pSH8_32) * _S8456;
    float _S8517 = dot_0(temp_283, temp_283);
    if((F32_isfinite((_S8517))))
    {
        _S8458 = _S8517 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8518 = v_coeffs_39 + int(7);
        float _S8519 = atomicAdd(&(_S8518->x), temp_283.x);
        float _S8520 = atomicAdd(&(_S8518->y), temp_283.y);
        float _S8521 = atomicAdd(&(_S8518->z), temp_283.z);
    }
    float fC1_y_15 = -2.0f * y_49;
    float fS1_x_15 = 2.0f * y_49;
    float pSH6_z_19 = 1.89234936237335205f * z_50;
    float pSH7_z_17 = -1.09254848957061768f * x_53;
    float pSH5_z_17 = -1.09254848957061768f * y_49;
    float pSH8_x_23 = 0.54627424478530884f * _S8163;
    float pSH8_y_17 = 0.54627424478530884f * fC1_y_15;
    float pSH4_x_17 = 0.54627424478530884f * fS1_x_15;
    longlong _S8522 = _S8164 / bounds_stride_29;
    float2  mm0_615 = *(bounds_29 + int(_S8522));
    longlong _S8523 = _S8165 / bounds_stride_29;
    float2  mm1_615 = *(bounds_29 + int(_S8523));
    longlong _S8524 = _S8166 / bounds_stride_29;
    float2  * _S8525 = bounds_29 + int(_S8524);
    float _S8526 = mm0_615.x;
    float _S8527 = mm1_615.x;
    float _S8528 = (*_S8525).x;
    float3  _S8529 = make_float3 (pSH4_x_17) * make_float3 (_S8526 + (mm0_615.y - _S8526) * (float(*_S8172) * 0.00001525902189314f), _S8527 + (mm1_615.y - _S8527) * (float(*_S8174) * 0.00001525902189314f), _S8528 + ((*_S8525).y - _S8528) * (float(*_S8176) * 0.00001525902189314f));
    longlong _S8530 = _S8220 / bounds_stride_29;
    float2  mm0_616 = *(bounds_29 + int(_S8530));
    longlong _S8531 = _S8221 / bounds_stride_29;
    float2  mm1_616 = *(bounds_29 + int(_S8531));
    longlong _S8532 = _S8222 / bounds_stride_29;
    float2  * _S8533 = bounds_29 + int(_S8532);
    float _S8534 = mm0_616.x;
    float _S8535 = mm1_616.x;
    float _S8536 = (*_S8533).x;
    float3  _S8537 = _S8529 + make_float3 (pSH8_x_23) * make_float3 (_S8534 + (mm0_616.y - _S8534) * (float(*_S8228) * 0.00001525902189314f), _S8535 + (mm1_616.y - _S8535) * (float(*_S8230) * 0.00001525902189314f), _S8536 + ((*_S8533).y - _S8536) * (float(*_S8232) * 0.00001525902189314f));
    longlong _S8538 = _S8206 / bounds_stride_29;
    float2  mm0_617 = *(bounds_29 + int(_S8538));
    longlong _S8539 = _S8207 / bounds_stride_29;
    float2  mm1_617 = *(bounds_29 + int(_S8539));
    longlong _S8540 = _S8208 / bounds_stride_29;
    float2  * _S8541 = bounds_29 + int(_S8540);
    float _S8542 = mm0_617.x;
    float _S8543 = mm1_617.x;
    float _S8544 = (*_S8541).x;
    float v_x_45 = _S8480 + dot_0(_S8456, _S8537 + make_float3 (fTmp0B_39) * make_float3 (_S8542 + (mm0_617.y - _S8542) * (float(*_S8214) * 0.00001525902189314f), _S8543 + (mm1_617.y - _S8543) * (float(*_S8216) * 0.00001525902189314f), _S8544 + ((*_S8541).y - _S8544) * (float(*_S8218) * 0.00001525902189314f)));
    longlong _S8545 = _S8164 / bounds_stride_29;
    float2  mm0_618 = *(bounds_29 + int(_S8545));
    longlong _S8546 = _S8165 / bounds_stride_29;
    float2  mm1_618 = *(bounds_29 + int(_S8546));
    longlong _S8547 = _S8166 / bounds_stride_29;
    float2  * _S8548 = bounds_29 + int(_S8547);
    float _S8549 = mm0_618.x;
    float _S8550 = mm1_618.x;
    float _S8551 = (*_S8548).x;
    float3  _S8552 = make_float3 (pSH8_x_23) * make_float3 (_S8549 + (mm0_618.y - _S8549) * (float(*_S8172) * 0.00001525902189314f), _S8550 + (mm1_618.y - _S8550) * (float(*_S8174) * 0.00001525902189314f), _S8551 + ((*_S8548).y - _S8551) * (float(*_S8176) * 0.00001525902189314f));
    longlong _S8553 = _S8220 / bounds_stride_29;
    float2  mm0_619 = *(bounds_29 + int(_S8553));
    longlong _S8554 = _S8221 / bounds_stride_29;
    float2  mm1_619 = *(bounds_29 + int(_S8554));
    longlong _S8555 = _S8222 / bounds_stride_29;
    float2  * _S8556 = bounds_29 + int(_S8555);
    float _S8557 = mm0_619.x;
    float _S8558 = mm1_619.x;
    float _S8559 = (*_S8556).x;
    float3  _S8560 = _S8552 + make_float3 (pSH8_y_17) * make_float3 (_S8557 + (mm0_619.y - _S8557) * (float(*_S8228) * 0.00001525902189314f), _S8558 + (mm1_619.y - _S8558) * (float(*_S8230) * 0.00001525902189314f), _S8559 + ((*_S8556).y - _S8559) * (float(*_S8232) * 0.00001525902189314f));
    longlong _S8561 = _S8178 / bounds_stride_29;
    float2  mm0_620 = *(bounds_29 + int(_S8561));
    longlong _S8562 = _S8179 / bounds_stride_29;
    float2  mm1_620 = *(bounds_29 + int(_S8562));
    longlong _S8563 = _S8180 / bounds_stride_29;
    float2  * _S8564 = bounds_29 + int(_S8563);
    float _S8565 = mm0_620.x;
    float _S8566 = mm1_620.x;
    float _S8567 = (*_S8564).x;
    float v_y_45 = _S8488 + dot_0(_S8456, _S8560 + make_float3 (fTmp0B_39) * make_float3 (_S8565 + (mm0_620.y - _S8565) * (float(*_S8186) * 0.00001525902189314f), _S8566 + (mm1_620.y - _S8566) * (float(*_S8188) * 0.00001525902189314f), _S8567 + ((*_S8564).y - _S8567) * (float(*_S8190) * 0.00001525902189314f)));
    longlong _S8568 = _S8192 / bounds_stride_29;
    float2  mm0_621 = *(bounds_29 + int(_S8568));
    longlong _S8569 = _S8193 / bounds_stride_29;
    float2  mm1_621 = *(bounds_29 + int(_S8569));
    longlong _S8570 = _S8194 / bounds_stride_29;
    float2  * _S8571 = bounds_29 + int(_S8570);
    float _S8572 = mm0_621.x;
    float _S8573 = mm1_621.x;
    float _S8574 = (*_S8571).x;
    float3  _S8575 = make_float3 (pSH6_z_19) * make_float3 (_S8572 + (mm0_621.y - _S8572) * (float(*_S8200) * 0.00001525902189314f), _S8573 + (mm1_621.y - _S8573) * (float(*_S8202) * 0.00001525902189314f), _S8574 + ((*_S8571).y - _S8574) * (float(*_S8204) * 0.00001525902189314f));
    longlong _S8576 = _S8206 / bounds_stride_29;
    float2  mm0_622 = *(bounds_29 + int(_S8576));
    longlong _S8577 = _S8207 / bounds_stride_29;
    float2  mm1_622 = *(bounds_29 + int(_S8577));
    longlong _S8578 = _S8208 / bounds_stride_29;
    float2  * _S8579 = bounds_29 + int(_S8578);
    float _S8580 = mm0_622.x;
    float _S8581 = mm1_622.x;
    float _S8582 = (*_S8579).x;
    float3  _S8583 = _S8575 + make_float3 (pSH7_z_17) * make_float3 (_S8580 + (mm0_622.y - _S8580) * (float(*_S8214) * 0.00001525902189314f), _S8581 + (mm1_622.y - _S8581) * (float(*_S8216) * 0.00001525902189314f), _S8582 + ((*_S8579).y - _S8582) * (float(*_S8218) * 0.00001525902189314f));
    longlong _S8584 = _S8178 / bounds_stride_29;
    float2  mm0_623 = *(bounds_29 + int(_S8584));
    longlong _S8585 = _S8179 / bounds_stride_29;
    float2  mm1_623 = *(bounds_29 + int(_S8585));
    longlong _S8586 = _S8180 / bounds_stride_29;
    float2  * _S8587 = bounds_29 + int(_S8586);
    float _S8588 = mm0_623.x;
    float _S8589 = mm1_623.x;
    float _S8590 = (*_S8587).x;
    float v_z_34 = _S8496 + dot_0(_S8456, _S8583 + make_float3 (pSH5_z_17) * make_float3 (_S8588 + (mm0_623.y - _S8588) * (float(*_S8186) * 0.00001525902189314f), _S8589 + (mm1_623.y - _S8589) * (float(*_S8188) * 0.00001525902189314f), _S8590 + ((*_S8587).y - _S8590) * (float(*_S8190) * 0.00001525902189314f)));
    float3  temp_284 = make_float3 (pSH9_21) * _S8456;
    float _S8591 = dot_0(temp_284, temp_284);
    if((F32_isfinite((_S8591))))
    {
        _S8458 = _S8591 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8592 = v_coeffs_39 + int(8);
        float _S8593 = atomicAdd(&(_S8592->x), temp_284.x);
        float _S8594 = atomicAdd(&(_S8592->y), temp_284.y);
        float _S8595 = atomicAdd(&(_S8592->z), temp_284.z);
    }
    float3  temp_285 = make_float3 (pSH10_21) * _S8456;
    float _S8596 = dot_0(temp_285, temp_285);
    if((F32_isfinite((_S8596))))
    {
        _S8458 = _S8596 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8597 = v_coeffs_39 + int(9);
        float _S8598 = atomicAdd(&(_S8597->x), temp_285.x);
        float _S8599 = atomicAdd(&(_S8597->y), temp_285.y);
        float _S8600 = atomicAdd(&(_S8597->z), temp_285.z);
    }
    float3  temp_286 = make_float3 (pSH11_21) * _S8456;
    float _S8601 = dot_0(temp_286, temp_286);
    if((F32_isfinite((_S8601))))
    {
        _S8458 = _S8601 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8602 = v_coeffs_39 + int(10);
        float _S8603 = atomicAdd(&(_S8602->x), temp_286.x);
        float _S8604 = atomicAdd(&(_S8602->y), temp_286.y);
        float _S8605 = atomicAdd(&(_S8602->z), temp_286.z);
    }
    float3  temp_287 = make_float3 (pSH12_24) * _S8456;
    float _S8606 = dot_0(temp_287, temp_287);
    if((F32_isfinite((_S8606))))
    {
        _S8458 = _S8606 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8607 = v_coeffs_39 + int(11);
        float _S8608 = atomicAdd(&(_S8607->x), temp_287.x);
        float _S8609 = atomicAdd(&(_S8607->y), temp_287.y);
        float _S8610 = atomicAdd(&(_S8607->z), temp_287.z);
    }
    float3  temp_288 = make_float3 (pSH13_21) * _S8456;
    float _S8611 = dot_0(temp_288, temp_288);
    if((F32_isfinite((_S8611))))
    {
        _S8458 = _S8611 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8612 = v_coeffs_39 + int(12);
        float _S8613 = atomicAdd(&(_S8612->x), temp_288.x);
        float _S8614 = atomicAdd(&(_S8612->y), temp_288.y);
        float _S8615 = atomicAdd(&(_S8612->z), temp_288.z);
    }
    float3  temp_289 = make_float3 (pSH14_21) * _S8456;
    float _S8616 = dot_0(temp_289, temp_289);
    if((F32_isfinite((_S8616))))
    {
        _S8458 = _S8616 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8617 = v_coeffs_39 + int(13);
        float _S8618 = atomicAdd(&(_S8617->x), temp_289.x);
        float _S8619 = atomicAdd(&(_S8617->y), temp_289.y);
        float _S8620 = atomicAdd(&(_S8617->z), temp_289.z);
    }
    float3  temp_290 = make_float3 (pSH15_21) * _S8456;
    float _S8621 = dot_0(temp_290, temp_290);
    if((F32_isfinite((_S8621))))
    {
        _S8458 = _S8621 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8622 = v_coeffs_39 + int(14);
        float _S8623 = atomicAdd(&(_S8622->x), temp_290.x);
        float _S8624 = atomicAdd(&(_S8622->y), temp_290.y);
        float _S8625 = atomicAdd(&(_S8622->z), temp_290.z);
    }
    float fTmp0C_z_15 = -4.57045793533325195f * z_50;
    float _S8626 = x_53 * _S8163;
    float fC2_x_7 = fC1_26 + _S8626 - y_49 * fS1_x_15;
    float _S8627 = y_49 * _S8163;
    float fC2_y_7 = x_53 * fC1_y_15 - fS1_26 - _S8627;
    float fS2_x_7 = fS1_26 + x_53 * fS1_x_15 + _S8627;
    float fS2_y_7 = _S8626 + fC1_26 + y_49 * fC1_y_15;
    float pSH12_z_13 = 5.59764480590820312f * z2_26 - 1.11952900886535645f;
    float pSH13_z_11 = fTmp0C_z_15 * x_53;
    float pSH11_z_11 = fTmp0C_z_15 * y_49;
    float pSH14_x_15 = fTmp1B_26 * _S8163;
    float pSH14_y_11 = fTmp1B_26 * fC1_y_15;
    float pSH14_z_11 = 1.44530570507049561f * fC1_26;
    float pSH10_x_11 = fTmp1B_26 * fS1_x_15;
    float pSH10_z_11 = 1.44530570507049561f * fS1_26;
    float pSH15_x_11 = -0.59004360437393188f * fC2_x_7;
    float pSH15_y_11 = -0.59004360437393188f * fC2_y_7;
    float pSH9_x_11 = -0.59004360437393188f * fS2_x_7;
    float pSH9_y_11 = -0.59004360437393188f * fS2_y_7;
    longlong _S8628 = _S8233 / bounds_stride_29;
    float2  mm0_624 = *(bounds_29 + int(_S8628));
    longlong _S8629 = _S8234 / bounds_stride_29;
    float2  mm1_624 = *(bounds_29 + int(_S8629));
    longlong _S8630 = _S8235 / bounds_stride_29;
    float2  * _S8631 = bounds_29 + int(_S8630);
    float _S8632 = mm0_624.x;
    float _S8633 = mm1_624.x;
    float _S8634 = (*_S8631).x;
    float3  _S8635 = make_float3 (pSH9_x_11) * make_float3 (_S8632 + (mm0_624.y - _S8632) * (float(*_S8241) * 0.00001525902189314f), _S8633 + (mm1_624.y - _S8633) * (float(*_S8243) * 0.00001525902189314f), _S8634 + ((*_S8631).y - _S8634) * (float(*_S8245) * 0.00001525902189314f));
    longlong _S8636 = _S8317 / bounds_stride_29;
    float2  mm0_625 = *(bounds_29 + int(_S8636));
    longlong _S8637 = _S8318 / bounds_stride_29;
    float2  mm1_625 = *(bounds_29 + int(_S8637));
    longlong _S8638 = _S8319 / bounds_stride_29;
    float2  * _S8639 = bounds_29 + int(_S8638);
    float _S8640 = mm0_625.x;
    float _S8641 = mm1_625.x;
    float _S8642 = (*_S8639).x;
    float3  _S8643 = _S8635 + make_float3 (pSH15_x_11) * make_float3 (_S8640 + (mm0_625.y - _S8640) * (float(*_S8325) * 0.00001525902189314f), _S8641 + (mm1_625.y - _S8641) * (float(*_S8327) * 0.00001525902189314f), _S8642 + ((*_S8639).y - _S8642) * (float(*_S8329) * 0.00001525902189314f));
    longlong _S8644 = _S8247 / bounds_stride_29;
    float2  mm0_626 = *(bounds_29 + int(_S8644));
    longlong _S8645 = _S8248 / bounds_stride_29;
    float2  mm1_626 = *(bounds_29 + int(_S8645));
    longlong _S8646 = _S8249 / bounds_stride_29;
    float2  * _S8647 = bounds_29 + int(_S8646);
    float _S8648 = mm0_626.x;
    float _S8649 = mm1_626.x;
    float _S8650 = (*_S8647).x;
    float3  _S8651 = _S8643 + make_float3 (pSH10_x_11) * make_float3 (_S8648 + (mm0_626.y - _S8648) * (float(*_S8255) * 0.00001525902189314f), _S8649 + (mm1_626.y - _S8649) * (float(*_S8257) * 0.00001525902189314f), _S8650 + ((*_S8647).y - _S8650) * (float(*_S8259) * 0.00001525902189314f));
    longlong _S8652 = _S8303 / bounds_stride_29;
    float2  mm0_627 = *(bounds_29 + int(_S8652));
    longlong _S8653 = _S8304 / bounds_stride_29;
    float2  mm1_627 = *(bounds_29 + int(_S8653));
    longlong _S8654 = _S8305 / bounds_stride_29;
    float2  * _S8655 = bounds_29 + int(_S8654);
    float _S8656 = mm0_627.x;
    float _S8657 = mm1_627.x;
    float _S8658 = (*_S8655).x;
    float3  _S8659 = _S8651 + make_float3 (pSH14_x_15) * make_float3 (_S8656 + (mm0_627.y - _S8656) * (float(*_S8311) * 0.00001525902189314f), _S8657 + (mm1_627.y - _S8657) * (float(*_S8313) * 0.00001525902189314f), _S8658 + ((*_S8655).y - _S8658) * (float(*_S8315) * 0.00001525902189314f));
    longlong _S8660 = _S8289 / bounds_stride_29;
    float2  mm0_628 = *(bounds_29 + int(_S8660));
    longlong _S8661 = _S8290 / bounds_stride_29;
    float2  mm1_628 = *(bounds_29 + int(_S8661));
    longlong _S8662 = _S8291 / bounds_stride_29;
    float2  * _S8663 = bounds_29 + int(_S8662);
    float _S8664 = mm0_628.x;
    float _S8665 = mm1_628.x;
    float _S8666 = (*_S8663).x;
    float v_x_46 = v_x_45 + dot_0(_S8456, _S8659 + make_float3 (fTmp0C_26) * make_float3 (_S8664 + (mm0_628.y - _S8664) * (float(*_S8297) * 0.00001525902189314f), _S8665 + (mm1_628.y - _S8665) * (float(*_S8299) * 0.00001525902189314f), _S8666 + ((*_S8663).y - _S8666) * (float(*_S8301) * 0.00001525902189314f)));
    longlong _S8667 = _S8233 / bounds_stride_29;
    float2  mm0_629 = *(bounds_29 + int(_S8667));
    longlong _S8668 = _S8234 / bounds_stride_29;
    float2  mm1_629 = *(bounds_29 + int(_S8668));
    longlong _S8669 = _S8235 / bounds_stride_29;
    float2  * _S8670 = bounds_29 + int(_S8669);
    float _S8671 = mm0_629.x;
    float _S8672 = mm1_629.x;
    float _S8673 = (*_S8670).x;
    float3  _S8674 = make_float3 (pSH9_y_11) * make_float3 (_S8671 + (mm0_629.y - _S8671) * (float(*_S8241) * 0.00001525902189314f), _S8672 + (mm1_629.y - _S8672) * (float(*_S8243) * 0.00001525902189314f), _S8673 + ((*_S8670).y - _S8673) * (float(*_S8245) * 0.00001525902189314f));
    longlong _S8675 = _S8317 / bounds_stride_29;
    float2  mm0_630 = *(bounds_29 + int(_S8675));
    longlong _S8676 = _S8318 / bounds_stride_29;
    float2  mm1_630 = *(bounds_29 + int(_S8676));
    longlong _S8677 = _S8319 / bounds_stride_29;
    float2  * _S8678 = bounds_29 + int(_S8677);
    float _S8679 = mm0_630.x;
    float _S8680 = mm1_630.x;
    float _S8681 = (*_S8678).x;
    float3  _S8682 = _S8674 + make_float3 (pSH15_y_11) * make_float3 (_S8679 + (mm0_630.y - _S8679) * (float(*_S8325) * 0.00001525902189314f), _S8680 + (mm1_630.y - _S8680) * (float(*_S8327) * 0.00001525902189314f), _S8681 + ((*_S8678).y - _S8681) * (float(*_S8329) * 0.00001525902189314f));
    longlong _S8683 = _S8247 / bounds_stride_29;
    float2  mm0_631 = *(bounds_29 + int(_S8683));
    longlong _S8684 = _S8248 / bounds_stride_29;
    float2  mm1_631 = *(bounds_29 + int(_S8684));
    longlong _S8685 = _S8249 / bounds_stride_29;
    float2  * _S8686 = bounds_29 + int(_S8685);
    float _S8687 = mm0_631.x;
    float _S8688 = mm1_631.x;
    float _S8689 = (*_S8686).x;
    float3  _S8690 = _S8682 + make_float3 (pSH14_x_15) * make_float3 (_S8687 + (mm0_631.y - _S8687) * (float(*_S8255) * 0.00001525902189314f), _S8688 + (mm1_631.y - _S8688) * (float(*_S8257) * 0.00001525902189314f), _S8689 + ((*_S8686).y - _S8689) * (float(*_S8259) * 0.00001525902189314f));
    longlong _S8691 = _S8303 / bounds_stride_29;
    float2  mm0_632 = *(bounds_29 + int(_S8691));
    longlong _S8692 = _S8304 / bounds_stride_29;
    float2  mm1_632 = *(bounds_29 + int(_S8692));
    longlong _S8693 = _S8305 / bounds_stride_29;
    float2  * _S8694 = bounds_29 + int(_S8693);
    float _S8695 = mm0_632.x;
    float _S8696 = mm1_632.x;
    float _S8697 = (*_S8694).x;
    float3  _S8698 = _S8690 + make_float3 (pSH14_y_11) * make_float3 (_S8695 + (mm0_632.y - _S8695) * (float(*_S8311) * 0.00001525902189314f), _S8696 + (mm1_632.y - _S8696) * (float(*_S8313) * 0.00001525902189314f), _S8697 + ((*_S8694).y - _S8697) * (float(*_S8315) * 0.00001525902189314f));
    longlong _S8699 = _S8261 / bounds_stride_29;
    float2  mm0_633 = *(bounds_29 + int(_S8699));
    longlong _S8700 = _S8262 / bounds_stride_29;
    float2  mm1_633 = *(bounds_29 + int(_S8700));
    longlong _S8701 = _S8263 / bounds_stride_29;
    float2  * _S8702 = bounds_29 + int(_S8701);
    float _S8703 = mm0_633.x;
    float _S8704 = mm1_633.x;
    float _S8705 = (*_S8702).x;
    float v_y_46 = v_y_45 + dot_0(_S8456, _S8698 + make_float3 (fTmp0C_26) * make_float3 (_S8703 + (mm0_633.y - _S8703) * (float(*_S8269) * 0.00001525902189314f), _S8704 + (mm1_633.y - _S8704) * (float(*_S8271) * 0.00001525902189314f), _S8705 + ((*_S8702).y - _S8705) * (float(*_S8273) * 0.00001525902189314f)));
    longlong _S8706 = _S8275 / bounds_stride_29;
    float2  mm0_634 = *(bounds_29 + int(_S8706));
    longlong _S8707 = _S8276 / bounds_stride_29;
    float2  mm1_634 = *(bounds_29 + int(_S8707));
    longlong _S8708 = _S8277 / bounds_stride_29;
    float2  * _S8709 = bounds_29 + int(_S8708);
    float _S8710 = mm0_634.x;
    float _S8711 = mm1_634.x;
    float _S8712 = (*_S8709).x;
    float3  _S8713 = make_float3 (pSH12_z_13) * make_float3 (_S8710 + (mm0_634.y - _S8710) * (float(*_S8283) * 0.00001525902189314f), _S8711 + (mm1_634.y - _S8711) * (float(*_S8285) * 0.00001525902189314f), _S8712 + ((*_S8709).y - _S8712) * (float(*_S8287) * 0.00001525902189314f));
    longlong _S8714 = _S8289 / bounds_stride_29;
    float2  mm0_635 = *(bounds_29 + int(_S8714));
    longlong _S8715 = _S8290 / bounds_stride_29;
    float2  mm1_635 = *(bounds_29 + int(_S8715));
    longlong _S8716 = _S8291 / bounds_stride_29;
    float2  * _S8717 = bounds_29 + int(_S8716);
    float _S8718 = mm0_635.x;
    float _S8719 = mm1_635.x;
    float _S8720 = (*_S8717).x;
    float3  _S8721 = _S8713 + make_float3 (pSH13_z_11) * make_float3 (_S8718 + (mm0_635.y - _S8718) * (float(*_S8297) * 0.00001525902189314f), _S8719 + (mm1_635.y - _S8719) * (float(*_S8299) * 0.00001525902189314f), _S8720 + ((*_S8717).y - _S8720) * (float(*_S8301) * 0.00001525902189314f));
    longlong _S8722 = _S8261 / bounds_stride_29;
    float2  mm0_636 = *(bounds_29 + int(_S8722));
    longlong _S8723 = _S8262 / bounds_stride_29;
    float2  mm1_636 = *(bounds_29 + int(_S8723));
    longlong _S8724 = _S8263 / bounds_stride_29;
    float2  * _S8725 = bounds_29 + int(_S8724);
    float _S8726 = mm0_636.x;
    float _S8727 = mm1_636.x;
    float _S8728 = (*_S8725).x;
    float3  _S8729 = _S8721 + make_float3 (pSH11_z_11) * make_float3 (_S8726 + (mm0_636.y - _S8726) * (float(*_S8269) * 0.00001525902189314f), _S8727 + (mm1_636.y - _S8727) * (float(*_S8271) * 0.00001525902189314f), _S8728 + ((*_S8725).y - _S8728) * (float(*_S8273) * 0.00001525902189314f));
    longlong _S8730 = _S8303 / bounds_stride_29;
    float2  mm0_637 = *(bounds_29 + int(_S8730));
    longlong _S8731 = _S8304 / bounds_stride_29;
    float2  mm1_637 = *(bounds_29 + int(_S8731));
    longlong _S8732 = _S8305 / bounds_stride_29;
    float2  * _S8733 = bounds_29 + int(_S8732);
    float _S8734 = mm0_637.x;
    float _S8735 = mm1_637.x;
    float _S8736 = (*_S8733).x;
    float3  _S8737 = _S8729 + make_float3 (pSH14_z_11) * make_float3 (_S8734 + (mm0_637.y - _S8734) * (float(*_S8311) * 0.00001525902189314f), _S8735 + (mm1_637.y - _S8735) * (float(*_S8313) * 0.00001525902189314f), _S8736 + ((*_S8733).y - _S8736) * (float(*_S8315) * 0.00001525902189314f));
    longlong _S8738 = _S8247 / bounds_stride_29;
    float2  mm0_638 = *(bounds_29 + int(_S8738));
    longlong _S8739 = _S8248 / bounds_stride_29;
    float2  mm1_638 = *(bounds_29 + int(_S8739));
    longlong _S8740 = _S8249 / bounds_stride_29;
    float2  * _S8741 = bounds_29 + int(_S8740);
    float _S8742 = mm0_638.x;
    float _S8743 = mm1_638.x;
    float _S8744 = (*_S8741).x;
    float v_z_35 = v_z_34 + dot_0(_S8456, _S8737 + make_float3 (pSH10_z_11) * make_float3 (_S8742 + (mm0_638.y - _S8742) * (float(*_S8255) * 0.00001525902189314f), _S8743 + (mm1_638.y - _S8743) * (float(*_S8257) * 0.00001525902189314f), _S8744 + ((*_S8741).y - _S8744) * (float(*_S8259) * 0.00001525902189314f)));
    float pSH20_16 = _S8330 + -1.00623059272766113f * pSH6_35;
    float3  temp_291 = make_float3 (pSH16_10) * _S8456;
    float _S8745 = dot_0(temp_291, temp_291);
    if((F32_isfinite((_S8745))))
    {
        _S8458 = _S8745 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8746 = v_coeffs_39 + int(15);
        float _S8747 = atomicAdd(&(_S8746->x), temp_291.x);
        float _S8748 = atomicAdd(&(_S8746->y), temp_291.y);
        float _S8749 = atomicAdd(&(_S8746->z), temp_291.z);
    }
    float3  temp_292 = make_float3 (pSH17_10) * _S8456;
    float _S8750 = dot_0(temp_292, temp_292);
    if((F32_isfinite((_S8750))))
    {
        _S8458 = _S8750 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8751 = v_coeffs_39 + int(16);
        float _S8752 = atomicAdd(&(_S8751->x), temp_292.x);
        float _S8753 = atomicAdd(&(_S8751->y), temp_292.y);
        float _S8754 = atomicAdd(&(_S8751->z), temp_292.z);
    }
    float3  temp_293 = make_float3 (pSH18_10) * _S8456;
    float _S8755 = dot_0(temp_293, temp_293);
    if((F32_isfinite((_S8755))))
    {
        _S8458 = _S8755 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8756 = v_coeffs_39 + int(17);
        float _S8757 = atomicAdd(&(_S8756->x), temp_293.x);
        float _S8758 = atomicAdd(&(_S8756->y), temp_293.y);
        float _S8759 = atomicAdd(&(_S8756->z), temp_293.z);
    }
    float3  temp_294 = make_float3 (pSH19_10) * _S8456;
    float _S8760 = dot_0(temp_294, temp_294);
    if((F32_isfinite((_S8760))))
    {
        _S8458 = _S8760 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8761 = v_coeffs_39 + int(18);
        float _S8762 = atomicAdd(&(_S8761->x), temp_294.x);
        float _S8763 = atomicAdd(&(_S8761->y), temp_294.y);
        float _S8764 = atomicAdd(&(_S8761->z), temp_294.z);
    }
    float3  temp_295 = make_float3 (pSH20_16) * _S8456;
    float _S8765 = dot_0(temp_295, temp_295);
    if((F32_isfinite((_S8765))))
    {
        _S8458 = _S8765 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8766 = v_coeffs_39 + int(19);
        float _S8767 = atomicAdd(&(_S8766->x), temp_295.x);
        float _S8768 = atomicAdd(&(_S8766->y), temp_295.y);
        float _S8769 = atomicAdd(&(_S8766->z), temp_295.z);
    }
    float3  temp_296 = make_float3 (pSH21_10) * _S8456;
    float _S8770 = dot_0(temp_296, temp_296);
    if((F32_isfinite((_S8770))))
    {
        _S8458 = _S8770 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8771 = v_coeffs_39 + int(20);
        float _S8772 = atomicAdd(&(_S8771->x), temp_296.x);
        float _S8773 = atomicAdd(&(_S8771->y), temp_296.y);
        float _S8774 = atomicAdd(&(_S8771->z), temp_296.z);
    }
    float3  temp_297 = make_float3 (pSH22_10) * _S8456;
    float _S8775 = dot_0(temp_297, temp_297);
    if((F32_isfinite((_S8775))))
    {
        _S8458 = _S8775 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8776 = v_coeffs_39 + int(21);
        float _S8777 = atomicAdd(&(_S8776->x), temp_297.x);
        float _S8778 = atomicAdd(&(_S8776->y), temp_297.y);
        float _S8779 = atomicAdd(&(_S8776->z), temp_297.z);
    }
    float3  temp_298 = make_float3 (pSH23_10) * _S8456;
    float _S8780 = dot_0(temp_298, temp_298);
    if((F32_isfinite((_S8780))))
    {
        _S8458 = _S8780 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8781 = v_coeffs_39 + int(22);
        float _S8782 = atomicAdd(&(_S8781->x), temp_298.x);
        float _S8783 = atomicAdd(&(_S8781->y), temp_298.y);
        float _S8784 = atomicAdd(&(_S8781->z), temp_298.z);
    }
    float3  temp_299 = make_float3 (pSH24_10) * _S8456;
    float _S8785 = dot_0(temp_299, temp_299);
    if((F32_isfinite((_S8785))))
    {
        _S8458 = _S8785 != 0.0f;
    }
    else
    {
        _S8458 = false;
    }
    if(_S8458)
    {
        float3  * _S8786 = v_coeffs_39 + int(23);
        float _S8787 = atomicAdd(&(_S8786->x), temp_299.x);
        float _S8788 = atomicAdd(&(_S8786->y), temp_299.y);
        float _S8789 = atomicAdd(&(_S8786->z), temp_299.z);
    }
    float fTmp0D_z_7 = -14.04997730255126953f * z2_26 + 2.00713968276977539f;
    float fTmp1C_z_7 = 6.62322282791137695f * z_50;
    float pSH20_z_5 = 1.9843134880065918f * (pSH12_24 + z_50 * pSH12_z_13) + -1.00623059272766113f * pSH6_z_19;
    float pSH21_z_5 = fTmp0D_z_7 * x_53;
    float pSH19_z_5 = fTmp0D_z_7 * y_49;
    float pSH22_x_7 = fTmp1C_13 * _S8163;
    float pSH22_y_5 = fTmp1C_13 * fC1_y_15;
    float pSH22_z_5 = fTmp1C_z_7 * fC1_26;
    float pSH18_x_5 = fTmp1C_13 * fS1_x_15;
    float pSH18_z_5 = fTmp1C_z_7 * fS1_26;
    float pSH23_x_5 = fTmp2B_13 * fC2_x_7;
    float pSH23_y_5 = fTmp2B_13 * fC2_y_7;
    float pSH23_z_5 = -1.77013075351715088f * fC2_13;
    float pSH17_x_5 = fTmp2B_13 * fS2_x_7;
    float pSH17_y_5 = fTmp2B_13 * fS2_y_7;
    float pSH17_z_5 = -1.77013075351715088f * fS2_13;
    float pSH24_x_5 = 0.62583571672439575f * (fC2_13 + x_53 * fC2_x_7 - y_49 * fS2_x_7);
    float pSH24_y_5 = 0.62583571672439575f * (x_53 * fC2_y_7 - fS2_13 - y_49 * fS2_y_7);
    float pSH16_x_5 = 0.62583571672439575f * (fS2_13 + y_49 * fC2_x_7 + x_53 * fS2_x_7);
    float pSH16_y_5 = 0.62583571672439575f * (x_53 * fS2_y_7 + fC2_13 + y_49 * fC2_y_7);
    longlong _S8790 = _S8331 / bounds_stride_29;
    float2  mm0_639 = *(bounds_29 + int(_S8790));
    longlong _S8791 = _S8332 / bounds_stride_29;
    float2  mm1_639 = *(bounds_29 + int(_S8791));
    longlong _S8792 = _S8333 / bounds_stride_29;
    float2  * _S8793 = bounds_29 + int(_S8792);
    float _S8794 = mm0_639.x;
    float _S8795 = mm1_639.x;
    float _S8796 = (*_S8793).x;
    float3  _S8797 = make_float3 (pSH16_x_5) * make_float3 (_S8794 + (mm0_639.y - _S8794) * (float(*_S8339) * 0.00001525902189314f), _S8795 + (mm1_639.y - _S8795) * (float(*_S8341) * 0.00001525902189314f), _S8796 + ((*_S8793).y - _S8796) * (float(*_S8343) * 0.00001525902189314f));
    longlong _S8798 = _S8443 / bounds_stride_29;
    float2  mm0_640 = *(bounds_29 + int(_S8798));
    longlong _S8799 = _S8444 / bounds_stride_29;
    float2  mm1_640 = *(bounds_29 + int(_S8799));
    longlong _S8800 = _S8445 / bounds_stride_29;
    float2  * _S8801 = bounds_29 + int(_S8800);
    float _S8802 = mm0_640.x;
    float _S8803 = mm1_640.x;
    float _S8804 = (*_S8801).x;
    float3  _S8805 = _S8797 + make_float3 (pSH24_x_5) * make_float3 (_S8802 + (mm0_640.y - _S8802) * (float(*_S8451) * 0.00001525902189314f), _S8803 + (mm1_640.y - _S8803) * (float(*_S8453) * 0.00001525902189314f), _S8804 + ((*_S8801).y - _S8804) * (float(*_S8455) * 0.00001525902189314f));
    longlong _S8806 = _S8345 / bounds_stride_29;
    float2  mm0_641 = *(bounds_29 + int(_S8806));
    longlong _S8807 = _S8346 / bounds_stride_29;
    float2  mm1_641 = *(bounds_29 + int(_S8807));
    longlong _S8808 = _S8347 / bounds_stride_29;
    float2  * _S8809 = bounds_29 + int(_S8808);
    float _S8810 = mm0_641.x;
    float _S8811 = mm1_641.x;
    float _S8812 = (*_S8809).x;
    float3  _S8813 = _S8805 + make_float3 (pSH17_x_5) * make_float3 (_S8810 + (mm0_641.y - _S8810) * (float(*_S8353) * 0.00001525902189314f), _S8811 + (mm1_641.y - _S8811) * (float(*_S8355) * 0.00001525902189314f), _S8812 + ((*_S8809).y - _S8812) * (float(*_S8357) * 0.00001525902189314f));
    longlong _S8814 = _S8429 / bounds_stride_29;
    float2  mm0_642 = *(bounds_29 + int(_S8814));
    longlong _S8815 = _S8430 / bounds_stride_29;
    float2  mm1_642 = *(bounds_29 + int(_S8815));
    longlong _S8816 = _S8431 / bounds_stride_29;
    float2  * _S8817 = bounds_29 + int(_S8816);
    float _S8818 = mm0_642.x;
    float _S8819 = mm1_642.x;
    float _S8820 = (*_S8817).x;
    float3  _S8821 = _S8813 + make_float3 (pSH23_x_5) * make_float3 (_S8818 + (mm0_642.y - _S8818) * (float(*_S8437) * 0.00001525902189314f), _S8819 + (mm1_642.y - _S8819) * (float(*_S8439) * 0.00001525902189314f), _S8820 + ((*_S8817).y - _S8820) * (float(*_S8441) * 0.00001525902189314f));
    longlong _S8822 = _S8359 / bounds_stride_29;
    float2  mm0_643 = *(bounds_29 + int(_S8822));
    longlong _S8823 = _S8360 / bounds_stride_29;
    float2  mm1_643 = *(bounds_29 + int(_S8823));
    longlong _S8824 = _S8361 / bounds_stride_29;
    float2  * _S8825 = bounds_29 + int(_S8824);
    float _S8826 = mm0_643.x;
    float _S8827 = mm1_643.x;
    float _S8828 = (*_S8825).x;
    float3  _S8829 = _S8821 + make_float3 (pSH18_x_5) * make_float3 (_S8826 + (mm0_643.y - _S8826) * (float(*_S8367) * 0.00001525902189314f), _S8827 + (mm1_643.y - _S8827) * (float(*_S8369) * 0.00001525902189314f), _S8828 + ((*_S8825).y - _S8828) * (float(*_S8371) * 0.00001525902189314f));
    longlong _S8830 = _S8415 / bounds_stride_29;
    float2  mm0_644 = *(bounds_29 + int(_S8830));
    longlong _S8831 = _S8416 / bounds_stride_29;
    float2  mm1_644 = *(bounds_29 + int(_S8831));
    longlong _S8832 = _S8417 / bounds_stride_29;
    float2  * _S8833 = bounds_29 + int(_S8832);
    float _S8834 = mm0_644.x;
    float _S8835 = mm1_644.x;
    float _S8836 = (*_S8833).x;
    float3  _S8837 = _S8829 + make_float3 (pSH22_x_7) * make_float3 (_S8834 + (mm0_644.y - _S8834) * (float(*_S8423) * 0.00001525902189314f), _S8835 + (mm1_644.y - _S8835) * (float(*_S8425) * 0.00001525902189314f), _S8836 + ((*_S8833).y - _S8836) * (float(*_S8427) * 0.00001525902189314f));
    longlong _S8838 = _S8401 / bounds_stride_29;
    float2  mm0_645 = *(bounds_29 + int(_S8838));
    longlong _S8839 = _S8402 / bounds_stride_29;
    float2  mm1_645 = *(bounds_29 + int(_S8839));
    longlong _S8840 = _S8403 / bounds_stride_29;
    float2  * _S8841 = bounds_29 + int(_S8840);
    float _S8842 = mm0_645.x;
    float _S8843 = mm1_645.x;
    float _S8844 = (*_S8841).x;
    float v_x_47 = v_x_46 + dot_0(_S8456, _S8837 + make_float3 (fTmp0D_13) * make_float3 (_S8842 + (mm0_645.y - _S8842) * (float(*_S8409) * 0.00001525902189314f), _S8843 + (mm1_645.y - _S8843) * (float(*_S8411) * 0.00001525902189314f), _S8844 + ((*_S8841).y - _S8844) * (float(*_S8413) * 0.00001525902189314f)));
    longlong _S8845 = _S8331 / bounds_stride_29;
    float2  mm0_646 = *(bounds_29 + int(_S8845));
    longlong _S8846 = _S8332 / bounds_stride_29;
    float2  mm1_646 = *(bounds_29 + int(_S8846));
    longlong _S8847 = _S8333 / bounds_stride_29;
    float2  * _S8848 = bounds_29 + int(_S8847);
    float _S8849 = mm0_646.x;
    float _S8850 = mm1_646.x;
    float _S8851 = (*_S8848).x;
    float3  _S8852 = make_float3 (pSH16_y_5) * make_float3 (_S8849 + (mm0_646.y - _S8849) * (float(*_S8339) * 0.00001525902189314f), _S8850 + (mm1_646.y - _S8850) * (float(*_S8341) * 0.00001525902189314f), _S8851 + ((*_S8848).y - _S8851) * (float(*_S8343) * 0.00001525902189314f));
    longlong _S8853 = _S8443 / bounds_stride_29;
    float2  mm0_647 = *(bounds_29 + int(_S8853));
    longlong _S8854 = _S8444 / bounds_stride_29;
    float2  mm1_647 = *(bounds_29 + int(_S8854));
    longlong _S8855 = _S8445 / bounds_stride_29;
    float2  * _S8856 = bounds_29 + int(_S8855);
    float _S8857 = mm0_647.x;
    float _S8858 = mm1_647.x;
    float _S8859 = (*_S8856).x;
    float3  _S8860 = _S8852 + make_float3 (pSH24_y_5) * make_float3 (_S8857 + (mm0_647.y - _S8857) * (float(*_S8451) * 0.00001525902189314f), _S8858 + (mm1_647.y - _S8858) * (float(*_S8453) * 0.00001525902189314f), _S8859 + ((*_S8856).y - _S8859) * (float(*_S8455) * 0.00001525902189314f));
    longlong _S8861 = _S8345 / bounds_stride_29;
    float2  mm0_648 = *(bounds_29 + int(_S8861));
    longlong _S8862 = _S8346 / bounds_stride_29;
    float2  mm1_648 = *(bounds_29 + int(_S8862));
    longlong _S8863 = _S8347 / bounds_stride_29;
    float2  * _S8864 = bounds_29 + int(_S8863);
    float _S8865 = mm0_648.x;
    float _S8866 = mm1_648.x;
    float _S8867 = (*_S8864).x;
    float3  _S8868 = _S8860 + make_float3 (pSH17_y_5) * make_float3 (_S8865 + (mm0_648.y - _S8865) * (float(*_S8353) * 0.00001525902189314f), _S8866 + (mm1_648.y - _S8866) * (float(*_S8355) * 0.00001525902189314f), _S8867 + ((*_S8864).y - _S8867) * (float(*_S8357) * 0.00001525902189314f));
    longlong _S8869 = _S8429 / bounds_stride_29;
    float2  mm0_649 = *(bounds_29 + int(_S8869));
    longlong _S8870 = _S8430 / bounds_stride_29;
    float2  mm1_649 = *(bounds_29 + int(_S8870));
    longlong _S8871 = _S8431 / bounds_stride_29;
    float2  * _S8872 = bounds_29 + int(_S8871);
    float _S8873 = mm0_649.x;
    float _S8874 = mm1_649.x;
    float _S8875 = (*_S8872).x;
    float3  _S8876 = _S8868 + make_float3 (pSH23_y_5) * make_float3 (_S8873 + (mm0_649.y - _S8873) * (float(*_S8437) * 0.00001525902189314f), _S8874 + (mm1_649.y - _S8874) * (float(*_S8439) * 0.00001525902189314f), _S8875 + ((*_S8872).y - _S8875) * (float(*_S8441) * 0.00001525902189314f));
    longlong _S8877 = _S8359 / bounds_stride_29;
    float2  mm0_650 = *(bounds_29 + int(_S8877));
    longlong _S8878 = _S8360 / bounds_stride_29;
    float2  mm1_650 = *(bounds_29 + int(_S8878));
    longlong _S8879 = _S8361 / bounds_stride_29;
    float2  * _S8880 = bounds_29 + int(_S8879);
    float _S8881 = mm0_650.x;
    float _S8882 = mm1_650.x;
    float _S8883 = (*_S8880).x;
    float3  _S8884 = _S8876 + make_float3 (pSH22_x_7) * make_float3 (_S8881 + (mm0_650.y - _S8881) * (float(*_S8367) * 0.00001525902189314f), _S8882 + (mm1_650.y - _S8882) * (float(*_S8369) * 0.00001525902189314f), _S8883 + ((*_S8880).y - _S8883) * (float(*_S8371) * 0.00001525902189314f));
    longlong _S8885 = _S8415 / bounds_stride_29;
    float2  mm0_651 = *(bounds_29 + int(_S8885));
    longlong _S8886 = _S8416 / bounds_stride_29;
    float2  mm1_651 = *(bounds_29 + int(_S8886));
    longlong _S8887 = _S8417 / bounds_stride_29;
    float2  * _S8888 = bounds_29 + int(_S8887);
    float _S8889 = mm0_651.x;
    float _S8890 = mm1_651.x;
    float _S8891 = (*_S8888).x;
    float3  _S8892 = _S8884 + make_float3 (pSH22_y_5) * make_float3 (_S8889 + (mm0_651.y - _S8889) * (float(*_S8423) * 0.00001525902189314f), _S8890 + (mm1_651.y - _S8890) * (float(*_S8425) * 0.00001525902189314f), _S8891 + ((*_S8888).y - _S8891) * (float(*_S8427) * 0.00001525902189314f));
    longlong _S8893 = _S8373 / bounds_stride_29;
    float2  mm0_652 = *(bounds_29 + int(_S8893));
    longlong _S8894 = _S8374 / bounds_stride_29;
    float2  mm1_652 = *(bounds_29 + int(_S8894));
    longlong _S8895 = _S8375 / bounds_stride_29;
    float2  * _S8896 = bounds_29 + int(_S8895);
    float _S8897 = mm0_652.x;
    float _S8898 = mm1_652.x;
    float _S8899 = (*_S8896).x;
    float v_y_47 = v_y_46 + dot_0(_S8456, _S8892 + make_float3 (fTmp0D_13) * make_float3 (_S8897 + (mm0_652.y - _S8897) * (float(*_S8381) * 0.00001525902189314f), _S8898 + (mm1_652.y - _S8898) * (float(*_S8383) * 0.00001525902189314f), _S8899 + ((*_S8896).y - _S8899) * (float(*_S8385) * 0.00001525902189314f)));
    longlong _S8900 = _S8387 / bounds_stride_29;
    float2  mm0_653 = *(bounds_29 + int(_S8900));
    longlong _S8901 = _S8388 / bounds_stride_29;
    float2  mm1_653 = *(bounds_29 + int(_S8901));
    longlong _S8902 = _S8389 / bounds_stride_29;
    float2  * _S8903 = bounds_29 + int(_S8902);
    float _S8904 = mm0_653.x;
    float _S8905 = mm1_653.x;
    float _S8906 = (*_S8903).x;
    float3  _S8907 = make_float3 (pSH20_z_5) * make_float3 (_S8904 + (mm0_653.y - _S8904) * (float(*_S8395) * 0.00001525902189314f), _S8905 + (mm1_653.y - _S8905) * (float(*_S8397) * 0.00001525902189314f), _S8906 + ((*_S8903).y - _S8906) * (float(*_S8399) * 0.00001525902189314f));
    longlong _S8908 = _S8401 / bounds_stride_29;
    float2  mm0_654 = *(bounds_29 + int(_S8908));
    longlong _S8909 = _S8402 / bounds_stride_29;
    float2  mm1_654 = *(bounds_29 + int(_S8909));
    longlong _S8910 = _S8403 / bounds_stride_29;
    float2  * _S8911 = bounds_29 + int(_S8910);
    float _S8912 = mm0_654.x;
    float _S8913 = mm1_654.x;
    float _S8914 = (*_S8911).x;
    float3  _S8915 = _S8907 + make_float3 (pSH21_z_5) * make_float3 (_S8912 + (mm0_654.y - _S8912) * (float(*_S8409) * 0.00001525902189314f), _S8913 + (mm1_654.y - _S8913) * (float(*_S8411) * 0.00001525902189314f), _S8914 + ((*_S8911).y - _S8914) * (float(*_S8413) * 0.00001525902189314f));
    longlong _S8916 = _S8373 / bounds_stride_29;
    float2  mm0_655 = *(bounds_29 + int(_S8916));
    longlong _S8917 = _S8374 / bounds_stride_29;
    float2  mm1_655 = *(bounds_29 + int(_S8917));
    longlong _S8918 = _S8375 / bounds_stride_29;
    float2  * _S8919 = bounds_29 + int(_S8918);
    float _S8920 = mm0_655.x;
    float _S8921 = mm1_655.x;
    float _S8922 = (*_S8919).x;
    float3  _S8923 = _S8915 + make_float3 (pSH19_z_5) * make_float3 (_S8920 + (mm0_655.y - _S8920) * (float(*_S8381) * 0.00001525902189314f), _S8921 + (mm1_655.y - _S8921) * (float(*_S8383) * 0.00001525902189314f), _S8922 + ((*_S8919).y - _S8922) * (float(*_S8385) * 0.00001525902189314f));
    longlong _S8924 = _S8415 / bounds_stride_29;
    float2  mm0_656 = *(bounds_29 + int(_S8924));
    longlong _S8925 = _S8416 / bounds_stride_29;
    float2  mm1_656 = *(bounds_29 + int(_S8925));
    longlong _S8926 = _S8417 / bounds_stride_29;
    float2  * _S8927 = bounds_29 + int(_S8926);
    float _S8928 = mm0_656.x;
    float _S8929 = mm1_656.x;
    float _S8930 = (*_S8927).x;
    float3  _S8931 = _S8923 + make_float3 (pSH22_z_5) * make_float3 (_S8928 + (mm0_656.y - _S8928) * (float(*_S8423) * 0.00001525902189314f), _S8929 + (mm1_656.y - _S8929) * (float(*_S8425) * 0.00001525902189314f), _S8930 + ((*_S8927).y - _S8930) * (float(*_S8427) * 0.00001525902189314f));
    longlong _S8932 = _S8359 / bounds_stride_29;
    float2  mm0_657 = *(bounds_29 + int(_S8932));
    longlong _S8933 = _S8360 / bounds_stride_29;
    float2  mm1_657 = *(bounds_29 + int(_S8933));
    longlong _S8934 = _S8361 / bounds_stride_29;
    float2  * _S8935 = bounds_29 + int(_S8934);
    float _S8936 = mm0_657.x;
    float _S8937 = mm1_657.x;
    float _S8938 = (*_S8935).x;
    float3  _S8939 = _S8931 + make_float3 (pSH18_z_5) * make_float3 (_S8936 + (mm0_657.y - _S8936) * (float(*_S8367) * 0.00001525902189314f), _S8937 + (mm1_657.y - _S8937) * (float(*_S8369) * 0.00001525902189314f), _S8938 + ((*_S8935).y - _S8938) * (float(*_S8371) * 0.00001525902189314f));
    longlong _S8940 = _S8429 / bounds_stride_29;
    float2  mm0_658 = *(bounds_29 + int(_S8940));
    longlong _S8941 = _S8430 / bounds_stride_29;
    float2  mm1_658 = *(bounds_29 + int(_S8941));
    longlong _S8942 = _S8431 / bounds_stride_29;
    float2  * _S8943 = bounds_29 + int(_S8942);
    float _S8944 = mm0_658.x;
    float _S8945 = mm1_658.x;
    float _S8946 = (*_S8943).x;
    float3  _S8947 = _S8939 + make_float3 (pSH23_z_5) * make_float3 (_S8944 + (mm0_658.y - _S8944) * (float(*_S8437) * 0.00001525902189314f), _S8945 + (mm1_658.y - _S8945) * (float(*_S8439) * 0.00001525902189314f), _S8946 + ((*_S8943).y - _S8946) * (float(*_S8441) * 0.00001525902189314f));
    longlong _S8948 = _S8345 / bounds_stride_29;
    float2  mm0_659 = *(bounds_29 + int(_S8948));
    longlong _S8949 = _S8346 / bounds_stride_29;
    float2  mm1_659 = *(bounds_29 + int(_S8949));
    longlong _S8950 = _S8347 / bounds_stride_29;
    float2  * _S8951 = bounds_29 + int(_S8950);
    float _S8952 = mm0_659.x;
    float _S8953 = mm1_659.x;
    float _S8954 = (*_S8951).x;
    float3  dir_n_31 = make_float3 (x_53, y_49, z_50);
    float3  v_dir_n_47 = make_float3 (v_x_47, v_y_47, v_z_35 + dot_0(_S8456, _S8947 + make_float3 (pSH17_z_5) * make_float3 (_S8952 + (mm0_659.y - _S8952) * (float(*_S8353) * 0.00001525902189314f), _S8953 + (mm1_659.y - _S8953) * (float(*_S8355) * 0.00001525902189314f), _S8954 + ((*_S8951).y - _S8954) * (float(*_S8357) * 0.00001525902189314f))));
    float3  v_viewdir_87 = v_viewdir_86 + (v_dir_n_47 - make_float3 (dot_0(v_dir_n_47, dir_n_31)) * dir_n_31) * make_float3 (inv_norm_51);
    Matrix<float, 3, 3>  _S8955 = makeMatrix<float, 3, 3> (0.0f);
    DiffPair_matrixx3Cfloatx2C3x2C3x3E_0 _S8956;
    (&_S8956)->primal_0 = _S8116;
    (&_S8956)->differential_0 = _S8955;
    float3  _S8957 = make_float3 (0.0f);
    DiffPair_vectorx3Cfloatx2C3x3E_0 _S8958;
    (&_S8958)->primal_0 = t_59;
    (&_S8958)->differential_0 = _S8957;
    s_bwd_prop_mul_0(&_S8956, &_S8958, v_viewdir_87);
    Matrix<float, 3, 3>  _S8959 = transpose_0(_S8956.differential_0);
    *v_mean_39 = *v_mean_39 + v_viewdir_87;
    *v_R_39 = *v_R_39 + _S8959;
    *v_t_39 = *v_t_39 + _S8958.differential_0;
    return;
}

inline __device__ float length_0(float3  x_54)
{
    return (F32_sqrt((dot_0(x_54, x_54))));
}

inline __device__ float3  normalize_0(float3  x_55)
{
    return x_55 / make_float3 (length_0(x_55));
}

inline __device__ float3  sb_lobes_to_color(int lobes_0, int sb_base_0, float3  mean_60, Matrix<float, 3, 3>  R_60, float3  t_60, float3  * coeffs_35)
{
    float3  _S8960 = normalize_0(mean_60 + mul_0(transpose_0(R_60), t_60));
    float3  _S8961 = make_float3 (0.0f);
    int l_0 = int(0);
    float3  c_1 = _S8961;
    for(;;)
    {
        if(l_0 < lobes_0)
        {
        }
        else
        {
            break;
        }
        float3  _S8962;
        int _S8963 = sb_base_0 + int(2) * l_0;
        float3  _S8964 = *(coeffs_35 + _S8963);
        float3  _S8965 = *(coeffs_35 + (_S8963 + int(1)));
        for(;;)
        {
            float _S8966 = _S8965.x;
            float _S8967 = _S8965.y;
            float st_0 = (F32_sin((_S8966)));
            float d_0 = dot_0(_S8960, make_float3 (st_0 * (F32_cos((_S8967))), st_0 * (F32_sin((_S8967))), (F32_cos((_S8966)))));
            if(!(d_0 > 0.0f))
            {
                _S8962 = _S8961;
                break;
            }
            float bx_0 = 6.93147182464599609f * _S8964.x;
            float bx_1 = 6.93147182464599609f * _S8964.y;
            float bx_2 = 6.93147182464599609f * _S8964.z;
            _S8962 = make_float3 ((F32_pow((d_0), (4.0f * (F32_exp((_S8965.z))))))) * make_float3 (((F32_max((bx_0), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_0)))))))))) / 6.93147182464599609f, ((F32_max((bx_1), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_1)))))))))) / 6.93147182464599609f, ((F32_max((bx_2), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_2)))))))))) / 6.93147182464599609f);
            break;
        }
        float3  c_2 = c_1 + _S8962;
        l_0 = l_0 + int(1);
        c_1 = c_2;
    }
    return c_1;
}

inline __device__ float3  sb_lobes_to_color_q8(int lobes_1, int sb_base_1, float3  mean_61, Matrix<float, 3, 3>  R_61, float3  t_61, uchar * packed_30, float2  * bounds_30, longlong base_30, longlong bounds_stride_30, longlong pair_pitch_30)
{
    float3  _S8968 = normalize_0(mean_61 + mul_0(transpose_0(R_61), t_61));
    float3  _S8969 = make_float3 (0.0f);
    int l_1 = int(0);
    float3  c_3 = _S8969;
    for(;;)
    {
        if(l_1 < lobes_1)
        {
        }
        else
        {
            break;
        }
        float3  _S8970;
        int _S8971 = sb_base_1 + int(2) * l_1;
        int _S8972 = int(3) * _S8971;
        int pair_24 = int((I64_min((pair_pitch_30), (1LL))));
        longlong pitch_24 = pair_pitch_30 + longlong(int(1) - pair_24);
        longlong _S8973 = base_30 + longlong(_S8972 >> pair_24) * pitch_24 + longlong(_S8972 & pair_24);
        int _S8974 = _S8972 + int(1);
        longlong _S8975 = base_30 + longlong(_S8974 >> pair_24) * pitch_24 + longlong(_S8974 & pair_24);
        int _S8976 = _S8972 + int(2);
        longlong _S8977 = base_30 + longlong(_S8976 >> pair_24) * pitch_24 + longlong(_S8976 & pair_24);
        longlong _S8978 = _S8973 / bounds_stride_30;
        float2  mm0_660 = *(bounds_30 + int(_S8978));
        longlong _S8979 = _S8975 / bounds_stride_30;
        float2  mm1_660 = *(bounds_30 + int(_S8979));
        longlong _S8980 = _S8977 / bounds_stride_30;
        float2  * _S8981 = bounds_30 + int(_S8980);
        float _S8982 = mm0_660.x;
        float _S8983 = _S8982 + (mm0_660.y - _S8982) * (float(*(packed_30 + _S8973)) * 0.00392156885936856f);
        float _S8984 = mm1_660.x;
        float _S8985 = _S8984 + (mm1_660.y - _S8984) * (float(*(packed_30 + _S8975)) * 0.00392156885936856f);
        float _S8986 = (*_S8981).x;
        float _S8987 = _S8986 + ((*_S8981).y - _S8986) * (float(*(packed_30 + _S8977)) * 0.00392156885936856f);
        int _S8988 = int(3) * (_S8971 + int(1));
        longlong _S8989 = base_30 + longlong(_S8988 >> pair_24) * pitch_24 + longlong(_S8988 & pair_24);
        int _S8990 = _S8988 + int(1);
        longlong _S8991 = base_30 + longlong(_S8990 >> pair_24) * pitch_24 + longlong(_S8990 & pair_24);
        int _S8992 = _S8988 + int(2);
        longlong _S8993 = base_30 + longlong(_S8992 >> pair_24) * pitch_24 + longlong(_S8992 & pair_24);
        longlong _S8994 = _S8989 / bounds_stride_30;
        float2  mm0_661 = *(bounds_30 + int(_S8994));
        longlong _S8995 = _S8991 / bounds_stride_30;
        float2  mm1_661 = *(bounds_30 + int(_S8995));
        longlong _S8996 = _S8993 / bounds_stride_30;
        float2  * _S8997 = bounds_30 + int(_S8996);
        float _S8998 = mm0_661.x;
        float _S8999 = _S8998 + (mm0_661.y - _S8998) * (float(*(packed_30 + _S8989)) * 0.00392156885936856f);
        float _S9000 = mm1_661.x;
        float _S9001 = _S9000 + (mm1_661.y - _S9000) * (float(*(packed_30 + _S8991)) * 0.00392156885936856f);
        float _S9002 = (*_S8997).x;
        float _S9003 = _S9002 + ((*_S8997).y - _S9002) * (float(*(packed_30 + _S8993)) * 0.00392156885936856f);
        for(;;)
        {
            float st_1 = (F32_sin((_S8999)));
            float d_1 = dot_0(_S8968, make_float3 (st_1 * (F32_cos((_S9001))), st_1 * (F32_sin((_S9001))), (F32_cos((_S8999)))));
            if(!(d_1 > 0.0f))
            {
                _S8970 = _S8969;
                break;
            }
            float bx_3 = 6.93147182464599609f * _S8983;
            float bx_4 = 6.93147182464599609f * _S8985;
            float bx_5 = 6.93147182464599609f * _S8987;
            _S8970 = make_float3 ((F32_pow((d_1), (4.0f * (F32_exp((_S9003))))))) * make_float3 (((F32_max((bx_3), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_3)))))))))) / 6.93147182464599609f, ((F32_max((bx_4), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_4)))))))))) / 6.93147182464599609f, ((F32_max((bx_5), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_5)))))))))) / 6.93147182464599609f);
            break;
        }
        float3  c_4 = c_3 + _S8970;
        l_1 = l_1 + int(1);
        c_3 = c_4;
    }
    return c_3;
}

inline __device__ float3  sb_lobes_to_color_q16(int lobes_2, int sb_base_2, float3  mean_62, Matrix<float, 3, 3>  R_62, float3  t_62, ushort * packed_31, float2  * bounds_31, longlong base_31, longlong bounds_stride_31, longlong pair_pitch_31)
{
    float3  _S9004 = normalize_0(mean_62 + mul_0(transpose_0(R_62), t_62));
    float3  _S9005 = make_float3 (0.0f);
    int l_2 = int(0);
    float3  c_5 = _S9005;
    for(;;)
    {
        if(l_2 < lobes_2)
        {
        }
        else
        {
            break;
        }
        float3  _S9006;
        int _S9007 = sb_base_2 + int(2) * l_2;
        int _S9008 = int(3) * _S9007;
        int pair_25 = int((I64_min((pair_pitch_31), (1LL))));
        longlong pitch_25 = pair_pitch_31 + longlong(int(1) - pair_25);
        longlong _S9009 = base_31 + longlong(_S9008 >> pair_25) * pitch_25 + longlong(_S9008 & pair_25);
        int _S9010 = _S9008 + int(1);
        longlong _S9011 = base_31 + longlong(_S9010 >> pair_25) * pitch_25 + longlong(_S9010 & pair_25);
        int _S9012 = _S9008 + int(2);
        longlong _S9013 = base_31 + longlong(_S9012 >> pair_25) * pitch_25 + longlong(_S9012 & pair_25);
        longlong _S9014 = _S9009 / bounds_stride_31;
        float2  mm0_662 = *(bounds_31 + int(_S9014));
        longlong _S9015 = _S9011 / bounds_stride_31;
        float2  mm1_662 = *(bounds_31 + int(_S9015));
        longlong _S9016 = _S9013 / bounds_stride_31;
        float2  * _S9017 = bounds_31 + int(_S9016);
        float _S9018 = mm0_662.x;
        float _S9019 = _S9018 + (mm0_662.y - _S9018) * (float(*(packed_31 + _S9009)) * 0.00001525902189314f);
        float _S9020 = mm1_662.x;
        float _S9021 = _S9020 + (mm1_662.y - _S9020) * (float(*(packed_31 + _S9011)) * 0.00001525902189314f);
        float _S9022 = (*_S9017).x;
        float _S9023 = _S9022 + ((*_S9017).y - _S9022) * (float(*(packed_31 + _S9013)) * 0.00001525902189314f);
        int _S9024 = int(3) * (_S9007 + int(1));
        longlong _S9025 = base_31 + longlong(_S9024 >> pair_25) * pitch_25 + longlong(_S9024 & pair_25);
        int _S9026 = _S9024 + int(1);
        longlong _S9027 = base_31 + longlong(_S9026 >> pair_25) * pitch_25 + longlong(_S9026 & pair_25);
        int _S9028 = _S9024 + int(2);
        longlong _S9029 = base_31 + longlong(_S9028 >> pair_25) * pitch_25 + longlong(_S9028 & pair_25);
        longlong _S9030 = _S9025 / bounds_stride_31;
        float2  mm0_663 = *(bounds_31 + int(_S9030));
        longlong _S9031 = _S9027 / bounds_stride_31;
        float2  mm1_663 = *(bounds_31 + int(_S9031));
        longlong _S9032 = _S9029 / bounds_stride_31;
        float2  * _S9033 = bounds_31 + int(_S9032);
        float _S9034 = mm0_663.x;
        float _S9035 = _S9034 + (mm0_663.y - _S9034) * (float(*(packed_31 + _S9025)) * 0.00001525902189314f);
        float _S9036 = mm1_663.x;
        float _S9037 = _S9036 + (mm1_663.y - _S9036) * (float(*(packed_31 + _S9027)) * 0.00001525902189314f);
        float _S9038 = (*_S9033).x;
        float _S9039 = _S9038 + ((*_S9033).y - _S9038) * (float(*(packed_31 + _S9029)) * 0.00001525902189314f);
        for(;;)
        {
            float st_2 = (F32_sin((_S9035)));
            float d_2 = dot_0(_S9004, make_float3 (st_2 * (F32_cos((_S9037))), st_2 * (F32_sin((_S9037))), (F32_cos((_S9035)))));
            if(!(d_2 > 0.0f))
            {
                _S9006 = _S9005;
                break;
            }
            float bx_6 = 6.93147182464599609f * _S9019;
            float bx_7 = 6.93147182464599609f * _S9021;
            float bx_8 = 6.93147182464599609f * _S9023;
            _S9006 = make_float3 ((F32_pow((d_2), (4.0f * (F32_exp((_S9039))))))) * make_float3 (((F32_max((bx_6), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_6)))))))))) / 6.93147182464599609f, ((F32_max((bx_7), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_7)))))))))) / 6.93147182464599609f, ((F32_max((bx_8), (0.0f))) + (F32_log((1.0f + (F32_exp((- (F32_abs((bx_8)))))))))) / 6.93147182464599609f);
            break;
        }
        float3  c_6 = c_5 + _S9006;
        l_2 = l_2 + int(1);
        c_5 = c_6;
    }
    return c_5;
}

