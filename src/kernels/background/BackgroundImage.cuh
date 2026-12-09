#pragma once

#include "core/Tensor.h"

#include "backend/api/BackendTypes.h"
#include <cstdint>
#include <string>

// Rows take a world ray into the picture's frame: +Z at its top row, +X at
// its middle column and longitude growing to the right, towards -Y.
struct BackgroundImageFrame {
    float rot[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
};


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void render_background_image_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int img_w,
    int img_h,
    TorchTensorView viewmats,            // [B, 4, 4] row-major world->camera (per-batch)
    TorchTensorView intrins,             // [B, 4]
    TorchTensorView dist_coeffs,         // [B, 8]; null/empty -> zeros
    TorchTensorView image,               // [img_h * img_w] uint32 RGBA8 code values
    TorchTensorView lut,                 // [256] code value -> working value
    const BackgroundImageFrame& frame,
    TorchTensorView out_color            // [B, H, W, 3]  pre-allocated
);
