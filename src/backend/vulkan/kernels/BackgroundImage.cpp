// Vulkan implementation of a viewer's equirectangular background picture
// (kernels/background/BackgroundImage.cuh), mirroring BackgroundImage.cu; the
// device work runs shaders/background_image.slang.

#include <kernels/background/BackgroundImage.cuh>
#include <core/Common.cuh>

#include "backend/vulkan/kernels/KernelCommon.h"

namespace {

// Mirrors BackgroundImageFwdParams in shaders/background_image.slang.
struct BackgroundImageFwdParams {
    uint64_t viewmats, intrins, dist_coeffs, image, lut, out_img;
    uint32_t width, height, B;
    int32_t camera_model;
    uint32_t img_w, img_h;
    float rot[9];
};
static_assert(sizeof(BackgroundImageFwdParams) == 6 * 8 + 6 * 4 + 9 * 4 + 4,
              "params layout must match the slang struct (tail padded to 8)");

}  // namespace

/* API definitions matching kernels/background/BackgroundImage.cuh */

void render_background_image_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int img_w,
    int img_h,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const DeviceTensor2D<float>& dist_coeffs,
    const DeviceVector<uint32_t>& image,
    const DeviceVector<float>& lut,
    const BackgroundImageFrame& frame,
    const DeviceTensor3D<float3>& out_color
) {
    if (img_w < 1 || img_h < 1)
        throw std::runtime_error("render_background_image_forward: empty image");

    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion, true);

    const int64_t b = out_color.numel() / ((int64_t)h * w);
    if (b * h * w == 0) return;
    if (viewmats.numel() != 4 * b || intrins.size() != b)
        throw std::runtime_error(
            "viewmats/intrins must have batch dim matching out_color");
    if (image.size() < (int64_t)img_w * img_h || lut.size() < 256)
        throw std::runtime_error("render_background_image_forward: image or table too small");

    BackgroundImageFwdParams p{};
    p.viewmats = (uint64_t)viewmats.data_ptr();
    p.intrins = (uint64_t)intrins.data_ptr();
    p.dist_coeffs = vkk::or_fallback(dist_coeffs.data_ptr());
    p.image = (uint64_t)image.data_ptr();
    p.lut = (uint64_t)lut.data_ptr();
    p.out_img = (uint64_t)out_color.data_ptr();
    p.width = (uint32_t)w;
    p.height = (uint32_t)h;
    p.B = (uint32_t)b;
    p.camera_model = (int32_t)cd.cam;
    p.img_w = (uint32_t)img_w;
    p.img_h = (uint32_t)img_h;
    for (int i = 0; i < 9; i++) p.rot[i] = frame.rot[i];

    vkk::dispatch("background_image.background_image_fwd", backend::vk::SpecList{cd.dist},
                  (uint32_t)((w + 127) / 128), (uint32_t)h, (uint32_t)b, &p, sizeof(p));
}
