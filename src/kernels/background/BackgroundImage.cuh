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
    const DeviceTensor2D<float4>& viewmats,  // [B, 4] rows of world->camera
    const DeviceVector<float4>& intrins,     // [B]
    const DeviceTensor2D<float>& dist_coeffs,  // [B, 8]; null -> zeros
    const DeviceVector<uint32_t>& image,     // [img_h * img_w] RGBA8 code values
    const DeviceVector<float>& lut,          // [256] code value -> working value
    const BackgroundImageFrame& frame,
    const DeviceTensor3D<float3>& out_color  // [B, H, W]  pre-allocated
);
