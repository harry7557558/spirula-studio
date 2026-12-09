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

int64_t _batch_count(const TorchTensorView& t, int64_t per_item) {
    int64_t n = 1;
    for (auto s : std::get<2>(t)) n *= s;
    return n / per_item;
}

}  // namespace

/* API definitions matching kernels/background/BackgroundImage.cuh */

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
    TorchTensorView lut,
    const BackgroundImageFrame& frame,
    TorchTensorView out_color
) {
    if (img_w < 1 || img_h < 1)
        throw std::runtime_error("render_background_image_forward: empty image");

    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion, true);

    const int64_t b = _batch_count(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (_batch_count(viewmats, 16) != b || _batch_count(intrins, 4) != b)
        throw std::runtime_error(
            "viewmats/intrins must have batch dim matching out_color");
    if (_batch_count(image, 1) < (int64_t)img_w * img_h || _batch_count(lut, 1) < 256)
        throw std::runtime_error("render_background_image_forward: image or table too small");

    BackgroundImageFwdParams p{};
    p.viewmats = std::get<0>(viewmats);
    p.intrins = std::get<0>(intrins);
    p.dist_coeffs = vkk::or_fallback(std::get<0>(dist_coeffs));
    p.image = std::get<0>(image);
    p.lut = std::get<0>(lut);
    p.out_img = std::get<0>(out_color);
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
