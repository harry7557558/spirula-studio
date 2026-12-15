#pragma once

#include "backend/api/BackendTypes.h"
#include <cstdint>

#include <core/Tensor.h>

#include <core/Common.cuh>
#include <core/ColorBasis.h>

#include "primitives/Primitive3DGS.cuh"
#include "primitives/Primitive3DGUT.cuh"


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void projection_3dgs_backward(
    // fwd inputs
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &splats_world,
    const DeviceTensor2D<float4>& viewmats,  // [C, 4, 4]
    const DeviceVector<float4>& intrins,   // [C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,  // [nnz] or null
    const DeviceVector<int32_t> gaussian_ids,  // [nnz] or null
    const DeviceTensor2D<uint2> aabb,  // [C, N]
    // grad outputs
    const std::vector<DeviceTensorFloat2D> &v_splats_screen,
    // returns
    const std::vector<DeviceTensorFloat2D> &v_splats_world,
    DeviceTensor2D<float>* v_viewmats,
    // SH VALUE-quant. Nulls + sh_value_bits=32 leaves the bwd on the fp32
    // SH path (callers without value-quant active pass std::nullopt + 32).
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
);


void projection_mip_backward(
    // fwd inputs
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &splats_world,
    const DeviceTensor2D<float4>& viewmats,  // [C, 4, 4]
    const DeviceVector<float4>& intrins,   // [C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,  // [nnz] or null
    const DeviceVector<int32_t> gaussian_ids,  // [nnz] or null
    const DeviceTensor2D<uint2> aabb,  // [C, N]
    // grad outputs
    const std::vector<DeviceTensorFloat2D> &v_splats_screen,
    // returns
    const std::vector<DeviceTensorFloat2D> &v_splats_world,
    DeviceTensor2D<float>* v_viewmats,
    // SH VALUE-quant. Nulls + sh_value_bits=32 leaves the bwd on the fp32
    // SH path (callers without value-quant active pass std::nullopt + 32).
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
);


void projection_3dgut_backward(
    // fwd inputs
    const int64_t num_splats,
    const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &splats_world,
    const DeviceTensor2D<float4>& viewmats,  // [C, 4, 4]
    const DeviceVector<float4>& intrins,   // [C, 4], fx, fy, cx, cy
    const uint32_t image_width,
    const uint32_t image_height,
    const std::string camera_model,
    const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    // fwd outputs
    const DeviceVector<int32_t> camera_ids,  // [nnz] or null
    const DeviceVector<int32_t> gaussian_ids,  // [nnz] or null
    const DeviceTensor2D<uint2> aabb,  // [C, N]
    // grad outputs
    const std::vector<DeviceTensorFloat2D> &v_splats_screen,
    // returns
    const std::vector<DeviceTensorFloat2D> &v_splats_world,
    DeviceTensor2D<float>* v_viewmats,
    // SH VALUE-quant. Nulls + sh_value_bits=32 leaves the bwd on the fp32
    // SH path (callers without value-quant active pass std::nullopt + 32).
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    const int64_t sh_bounds_stride
);
