#pragma once

#include "backend/api/BackendTypes.h"
#include <cstdint>

#include <core/Tensor.h>

#include <core/Common.cuh>
#include <core/ColorBasis.h>

#include "primitives/Primitive3DGS.cuh"
#include "primitives/Primitive3DGUT.cuh"
#include "primitives/Primitive2DGS.cuh"


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_3dgs_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string camera_model, const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // SH value-bounds cell stride. 0 = FPBO per-splat-block layout
    // (256 * 3 * num_sh_buffer cells/bound). 256 = non-FPBO per-cell-block
    // layout. Plumbed unchanged from EngineForward.cpp.
    const int64_t sh_bounds_stride
);


std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_mip_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string camera_model, const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // SH value-bounds cell stride. 0 = FPBO per-splat-block layout
    // (256 * 3 * num_sh_buffer cells/bound). 256 = non-FPBO per-cell-block
    // layout. Plumbed unchanged from EngineForward.cpp.
    const int64_t sh_bounds_stride
);


std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_3dgut_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string camera_model, const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // SH value-bounds cell stride. 0 = FPBO per-splat-block layout
    // (256 * 3 * num_sh_buffer cells/bound). 256 = non-FPBO per-cell-block
    // layout. Plumbed unchanged from EngineForward.cpp.
    const int64_t sh_bounds_stride
);


std::tuple<
    DeviceTensor2D<uint2>, DeviceTensor2D<float>, std::vector<DeviceTensorFloat2D>
> projection_2dgs_forward(
    const int64_t num_splats, const ColorBasis color,
    const std::vector<DeviceTensorFloat2D> &in_splats,
    const DeviceTensor2D<float4>& viewmats, const DeviceVector<float4>& intrins,
    const uint32_t image_width, const uint32_t image_height,
    const std::string camera_model, const std::string distortion,
    const DeviceTensor2D<float>& dist_coeffs,
    DeviceVector<float> radii,
    const std::optional<DeviceVector<uint8_t>>& sh_value_packed,
    const std::optional<DeviceVector<float2>>& sh_value_bounds,
    const uint32_t num_sh_buffer,
    const int sh_value_bits,
    // SH value-bounds cell stride. 0 = FPBO per-splat-block layout
    // (256 * 3 * num_sh_buffer cells/bound). 256 = non-FPBO per-cell-block
    // layout. Plumbed unchanged from EngineForward.cpp.
    const int64_t sh_bounds_stride
);
