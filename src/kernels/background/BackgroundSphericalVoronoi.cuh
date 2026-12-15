#pragma once

#include "core/Tensor.h"

#include "backend/api/BackendTypes.h"
#include "kernels/background/SkyboxImageGrad.h"
#include "core/SphericalVoronoi.h"
#include <cstdint>
#include <string>


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void render_background_sv_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int num_cells,
    int sv_version,                      // 0 `sv`, 1 `sv_1`: core/SphericalVoronoi.h
    const DeviceTensor2D<float4>& viewmats,  // [B, 4] rows of world->camera
    const DeviceVector<float4>& intrins,     // [B]
    const DeviceTensor2D<float>& dist_coeffs,  // [B, 8]; null -> zeros
    const DeviceVector<float>& sv_params,    // [7 * num_cells], see spherical_voronoi.slang
    const DeviceTensor3D<float3>& out_color,  // [B, H, W]
    const DeviceTensor3D<float>& out_lse     // [B, H, W] log-sum-exp for the backward, or null
);


void render_background_sv_backward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int num_cells,
    int sv_version,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const DeviceTensor2D<float>& dist_coeffs,
    const DeviceVector<float>& sv_params,
    const DeviceTensor3D<float3>& out_color,  // the forward's outputs
    const DeviceTensor3D<float>& out_lse,
    const SkyboxImageGrad& grad,              // dL/d out_color
    const DeviceVector<float>& v_sv_params    // [7 * num_cells], accumulated into
);
