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
    TorchTensorView viewmats,            // [B, 4, 4] row-major world->camera
    TorchTensorView intrins,             // [B, 4]
    TorchTensorView dist_coeffs,         // [B, 8]; null/empty -> zeros
    TorchTensorView sv_params,           // [7 * num_cells], see spherical_voronoi.slang
    TorchTensorView out_color,           // [B, H, W, 3]
    TorchTensorView out_lse              // [B, H, W] log-sum-exp for the backward, or null
);


void render_background_sv_backward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int num_cells,
    int sv_version,
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs,
    TorchTensorView sv_params,
    TorchTensorView out_color,           // the forward's outputs
    TorchTensorView out_lse,
    const SkyboxImageGrad& grad,         // dL/d out_color
    TorchTensorView v_sv_params          // [7 * num_cells], accumulated into
);
