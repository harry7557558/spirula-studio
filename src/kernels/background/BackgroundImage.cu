// CUDA side of the equirectangular image background. The Vulkan implementation
// is backend/vulkan/kernels/BackgroundImage.cpp; this backend has no image
// kernel yet, so a launch fails loudly rather than drawing a black sky.

#include <kernels/background/BackgroundImage.cuh>

#include <stdexcept>

void render_background_image_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int img_w,
    int img_h,
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs,
    TorchTensorView image,
    float heading,
    TorchTensorView out_color
) {
    (void)w; (void)h; (void)camera_model; (void)distortion; (void)img_w; (void)img_h;
    (void)viewmats; (void)intrins; (void)dist_coeffs; (void)image; (void)heading;
    (void)out_color;
    throw std::runtime_error(
        "render_background_image_forward: not implemented on the CUDA backend yet");
}
