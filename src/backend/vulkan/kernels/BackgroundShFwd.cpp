// Vulkan implementation of the background spherical-harmonics launch API
// (kernels/background/BackgroundSphericalHarmonics.cuh). Mirrors the host dispatcher in
// BackgroundSphericalHarmonics.cu; the device work runs
// shaders/background_sh.slang with the SH degree as a specialization
// constant.

#include <kernels/background/BackgroundSphericalHarmonics.cuh>
#include <core/Common.cuh>

#include "backend/vulkan/kernels/KernelCommon.h"

namespace {

// Mirrors BackgroundShFwdParams in shaders/background_sh.slang.
struct BackgroundShFwdParams {
    uint64_t viewmats, intrins, dist_coeffs, sh_coeffs, out_img;
    uint32_t width, height, B;
    int32_t camera_model;
};
static_assert(sizeof(BackgroundShFwdParams) == 5 * 8 + 4 * 4,
              "params layout must match the slang struct");

// Mirrors BackgroundShBwdParams in shaders/background_sh.slang.
struct BackgroundShBwdParams {
    uint64_t viewmats, intrins, dist_coeffs, out_color, v_render, transmittance,
        draw_mask, partials;
    uint32_t width, height, B;
    int32_t camera_model;
    uint32_t groups_x, draw, masked;
    int32_t mask_h, mask_w;
    uint32_t _pad0;
};
static_assert(sizeof(BackgroundShBwdParams) == 8 * 8 + 10 * 4,
              "params layout must match the slang struct");

// Mirrors BackgroundShBwdReduceParams.
struct BackgroundShBwdReduceParams {
    uint64_t partials, v_sh_coeffs;
    uint32_t k3, rows;
};
static_assert(sizeof(BackgroundShBwdReduceParams) == 2 * 8 + 2 * 4,
              "params layout must match the slang struct");

// Workgroups of the backward: enough that each thread takes at least
// kBwdPixelsPerThread pixels, kBwdMaxRows partial rows in all.
constexpr int64_t kBwdPixelsPerThread = 16;
constexpr int64_t kBwdMaxRows = 1024;

int64_t _batch_count(const TorchTensorView& t, int64_t per_item) {
    int64_t n = 1;
    for (auto s : std::get<2>(t)) n *= s;
    return n / per_item;
}

}  // namespace

/* API definitions matching kernels/background/BackgroundSphericalHarmonics.cuh */

void render_background_sh_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int sh_degree,
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs,
    TorchTensorView sh_coeffs,
    TorchTensorView out_color
) {
    if (sh_degree < 0 || sh_degree > 4)
        throw std::runtime_error(
            "render_background_sh_forward: sh_degree must be in [0, 4]");

    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion, true);

    int64_t b = _batch_count(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (_batch_count(viewmats, 16) != b || _batch_count(intrins, 4) != b)
        throw std::runtime_error(
            "viewmats/intrins must have batch dim matching out_color");

    BackgroundShFwdParams p{};
    p.viewmats = std::get<0>(viewmats);
    p.intrins = std::get<0>(intrins);
    p.dist_coeffs = vkk::or_fallback(std::get<0>(dist_coeffs));
    p.sh_coeffs = std::get<0>(sh_coeffs);
    p.out_img = std::get<0>(out_color);
    p.width = (uint32_t)w;
    p.height = (uint32_t)h;
    p.B = (uint32_t)b;
    p.camera_model = (int32_t)cd.cam;

    backend::vk::SpecList spec{(uint32_t)sh_degree, cd.dist};
    vkk::dispatch("background_sh.background_sh_fwd", spec,
                  (uint32_t)((w + 127) / 128), (uint32_t)h, (uint32_t)b, &p,
                  sizeof(p));
}

void render_background_sh_backward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int sh_degree,
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs,
    TorchTensorView out_color,
    const SkyboxImageGrad& grad,
    TorchTensorView v_sh_coeffs
) {
    if (sh_degree < 0 || sh_degree > 4)
        throw std::runtime_error(
            "render_background_sh_backward: sh_degree must be in [0, 4]");
    if (!grad.v_render || !grad.transmittance)
        throw std::runtime_error("render_background_sh_backward: no image gradient");
    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion);
    int64_t b = _batch_count(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (_batch_count(viewmats, 16) != b || _batch_count(intrins, 4) != b)
        throw std::runtime_error(
            "viewmats/intrins must have batch dim matching out_color");
    if (b > 65535)
        throw std::runtime_error("render_background_sh_backward: batch exceeds 65535");

    const int64_t per_wg = 256 * kBwdPixelsPerThread;
    const uint32_t groups_x = (uint32_t)std::max<int64_t>(
        1, std::min<int64_t>(((int64_t)w * h + per_wg - 1) / per_wg,
                             std::max<int64_t>(kBwdMaxRows / b, 1)));
    const uint32_t rows = groups_x * (uint32_t)b;
    const int K = (sh_degree + 1) * (sh_degree + 1);
    void* partials = DevicePool::global().acquire_dynamic(
        VramCategory::Appearance, "bg_sh.bwd_partials", (size_t)rows * K * 3 * sizeof(float));

    BackgroundShBwdParams p{};
    p.viewmats = std::get<0>(viewmats);
    p.intrins = std::get<0>(intrins);
    p.dist_coeffs = vkk::or_fallback(std::get<0>(dist_coeffs));
    p.out_color = std::get<0>(out_color);
    p.v_render = (uint64_t)grad.v_render;
    p.transmittance = (uint64_t)grad.transmittance;
    p.draw_mask = vkk::or_fallback(grad.draw_mask);
    p.partials = (uint64_t)partials;
    p.width = (uint32_t)w;
    p.height = (uint32_t)h;
    p.B = (uint32_t)b;
    p.camera_model = (int32_t)cd.cam;
    p.groups_x = groups_x;
    p.draw = grad.draw ? 1u : 0u;
    p.masked = grad.draw && grad.draw_mask ? 1u : 0u;
    p.mask_h = grad.mask_h;
    p.mask_w = grad.mask_w;
    vkk::dispatch("background_sh.background_sh_bwd",
                  backend::vk::SpecList{(uint32_t)sh_degree, cd.dist},
                  groups_x, (uint32_t)b, 1, &p, sizeof(p));

    BackgroundShBwdReduceParams r{};
    r.partials = (uint64_t)partials;
    r.v_sh_coeffs = std::get<0>(v_sh_coeffs);
    r.k3 = (uint32_t)(K * 3);
    r.rows = rows;
    vkk::dispatch("background_sh.background_sh_bwd_reduce",
                  backend::vk::SpecList{(uint32_t)sh_degree}, (uint32_t)(K * 3),
                  1, 1, &r, sizeof(r));
}
