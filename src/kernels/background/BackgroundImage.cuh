#include "core/Tensor.h"

#include "backend/api/BackendTypes.h"
#include <cstdint>
#include <string>


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void render_background_image_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int img_w,                            // equirect image width, 2x its height
    int img_h,
    TorchTensorView viewmats,            // [B, 4, 4] row-major world->camera (per-batch)
    TorchTensorView intrins,             // [B, 4]
    TorchTensorView dist_coeffs,         // [B, 8]; null/empty -> zeros
    TorchTensorView image,               // [img_h, img_w, 3] equirect, working space
    float heading,                       // degrees about the pole
    TorchTensorView out_color            // [B, H, W, 3]  pre-allocated
);
