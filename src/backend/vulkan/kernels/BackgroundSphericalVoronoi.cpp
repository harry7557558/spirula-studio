// Vulkan implementation of the spherical Voronoi skybox launch API
// (kernels/background/BackgroundSphericalVoronoi.cuh), mirroring the CUDA
// host code: per-cell rows rebuilt each launch, then one workgroup per pixel
// tile (shaders/background_sv.slang).

#include <kernels/background/BackgroundSphericalVoronoi.cuh>
#include <core/Common.cuh>

#include "backend/vulkan/kernels/KernelCommon.h"

namespace {

constexpr uint32_t kSvThreads = 256;
constexpr uint32_t kSvTileW = 32;       // matches background_sv.slang
constexpr uint32_t kSvFwdPerThread = 4;
constexpr uint32_t kSvBwdPerThread = 2;

// Mirrors SvPrepareParams in shaders/background_sv.slang.
struct SvPrepareParams {
    uint64_t params, sites, colors;
    uint32_t K, pad;
};
static_assert(sizeof(SvPrepareParams) == 32, "params layout must match the slang struct");

// Mirrors SvFwdParams.
struct SvFwdParams {
    uint64_t viewmats, intrins, dist_coeffs, sites, colors, out_img, out_lse;
    uint32_t width, height, K;
    int32_t camera_model;
    uint32_t tiles_x;
    float shift;
    uint32_t tiles_per_row, lse_on;
};
static_assert(sizeof(SvFwdParams) == 7 * 8 + 8 * 4, "params layout must match the slang struct");

// Mirrors SvBwdParams.
struct SvBwdParams {
    uint64_t viewmats, intrins, dist_coeffs, sites, colors, params, out_img, out_lse,
        v_render, transmittance, draw_mask, v_params;
    uint32_t width, height, K;
    int32_t camera_model;
    uint32_t tiles_x;
    float shift;
    uint32_t tiles_per_row, draw, masked;
    int32_t mask_h, mask_w;
    uint32_t _pad0;
};
static_assert(sizeof(SvBwdParams) == 12 * 8 + 12 * 4, "params layout must match the slang struct");

void _check_params(int K, int version, const DeviceVector<float>& params, const char* who) {
    if (K < 1 || K > kSvMaxCells || params.size() != (int64_t)kSvFloatsPerCell * K)
        throw std::runtime_error(std::string(who) + ": params must hold 7 floats per cell");
    if (version != 0 && version != 1)
        throw std::runtime_error(std::string(who) + ": unknown skybox version");
}

// The per-cell rows: (tau * s_hat, tau) then (color, 1/|raw site|).
uint64_t _prepare(int K, uint64_t params) {
    void* rows = DevicePool::global().acquire_dynamic(
        VramCategory::Appearance, "bg_sv.rows", (size_t)K * 2 * 4 * sizeof(float));
    SvPrepareParams p{};
    p.params = params;
    p.sites = (uint64_t)rows;
    p.colors = p.sites + (uint64_t)K * 4 * sizeof(float);
    p.K = (uint32_t)K;
    vkk::dispatch("background_sv.background_sv_prepare", backend::vk::SpecList{},
                  ((uint32_t)K + kSvThreads - 1) / kSvThreads, 1, 1, &p, sizeof(p));
    return p.sites;
}

uint32_t _tiles_x(int w) { return ((uint32_t)w + kSvTileW - 1) / kSvTileW; }

// The tiles folded into (per_row, rows) workgroups under the 65535 limit.
vkk::Fold _tiles(int w, int h, uint32_t per_thread) {
    const uint32_t tile_h = kSvThreads * per_thread / kSvTileW;
    return vkk::fold_1d((int64_t)_tiles_x(w) * (((uint32_t)h + tile_h - 1) / tile_h), 1);
}

}  // namespace

/* API definitions matching kernels/background/BackgroundSphericalVoronoi.cuh */

void render_background_sv_forward(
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
    const DeviceTensor3D<float3>& out_color,
    const DeviceTensor3D<float>& out_lse
) {
    _check_params(num_cells, sv_version, sv_params, "render_background_sv_forward");
    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion, true);
    const int64_t b = out_color.numel() / ((int64_t)h * w);
    if (b * h * w == 0) return;
    const bool lse_on = out_lse.data_ptr() != nullptr;
    if (viewmats.numel() != 4 * b || intrins.size() != b ||
        (lse_on && out_lse.numel() / ((int64_t)h * w) != b))
        throw std::runtime_error("render_background_sv_forward: batch dims disagree");
    if (b > 65535) throw std::runtime_error("render_background_sv_forward: batch exceeds 65535");

    SvFwdParams p{};
    p.viewmats = (uint64_t)viewmats.data_ptr();
    p.intrins = (uint64_t)intrins.data_ptr();
    p.dist_coeffs = vkk::or_fallback(dist_coeffs.data_ptr());
    p.sites = _prepare(num_cells, (uint64_t)sv_params.data_ptr());
    p.colors = p.sites + (uint64_t)num_cells * 4 * sizeof(float);
    p.out_img = (uint64_t)out_color.data_ptr();
    p.out_lse = vkk::or_fallback(out_lse.data_ptr());
    p.lse_on = lse_on ? 1u : 0u;
    p.width = (uint32_t)w;
    p.height = (uint32_t)h;
    p.K = (uint32_t)num_cells;
    p.camera_model = (int32_t)cd.cam;
    p.tiles_x = _tiles_x(w);
    p.shift = sv_logit_shift(sv_version);
    const vkk::Fold f = _tiles(w, h, kSvFwdPerThread);
    p.tiles_per_row = f.per_row;
    vkk::dispatch("background_sv.background_sv_fwd", backend::vk::SpecList{cd.dist},
                  f.per_row, f.rows, (uint32_t)b, &p, sizeof(p));
}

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
    const DeviceTensor3D<float3>& out_color,
    const DeviceTensor3D<float>& out_lse,
    const SkyboxImageGrad& grad,
    const DeviceVector<float>& v_sv_params
) {
    _check_params(num_cells, sv_version, sv_params, "render_background_sv_backward");
    _check_params(num_cells, sv_version, v_sv_params, "render_background_sv_backward");
    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion);
    const int64_t b = out_color.numel() / ((int64_t)h * w);
    if (b * h * w == 0) return;
    if (viewmats.numel() != 4 * b || intrins.size() != b ||
        out_lse.numel() / ((int64_t)h * w) != b)
        throw std::runtime_error("render_background_sv_backward: batch dims disagree");
    if (!grad.v_render || !grad.transmittance)
        throw std::runtime_error("render_background_sv_backward: no image gradient");
    if (b > 65535) throw std::runtime_error("render_background_sv_backward: batch exceeds 65535");

    SvBwdParams p{};
    p.viewmats = (uint64_t)viewmats.data_ptr();
    p.intrins = (uint64_t)intrins.data_ptr();
    p.dist_coeffs = vkk::or_fallback(dist_coeffs.data_ptr());
    p.params = (uint64_t)sv_params.data_ptr();
    p.sites = _prepare(num_cells, p.params);
    p.colors = p.sites + (uint64_t)num_cells * 4 * sizeof(float);
    p.out_img = (uint64_t)out_color.data_ptr();
    p.out_lse = (uint64_t)out_lse.data_ptr();
    p.v_render = (uint64_t)grad.v_render;
    p.transmittance = (uint64_t)grad.transmittance;
    p.draw_mask = vkk::or_fallback(grad.draw_mask);
    p.draw = grad.draw ? 1u : 0u;
    p.masked = grad.draw && grad.draw_mask ? 1u : 0u;
    p.mask_h = grad.mask_h;
    p.mask_w = grad.mask_w;
    p.v_params = (uint64_t)v_sv_params.data_ptr();
    p.width = (uint32_t)w;
    p.height = (uint32_t)h;
    p.K = (uint32_t)num_cells;
    p.camera_model = (int32_t)cd.cam;
    p.tiles_x = _tiles_x(w);
    p.shift = sv_logit_shift(sv_version);
    const vkk::Fold f = _tiles(w, h, kSvBwdPerThread);
    p.tiles_per_row = f.per_row;
    vkk::dispatch_ring("background_sv.background_sv_bwd", backend::vk::SpecList{cd.dist},
                       f.per_row, f.rows, (uint32_t)b, &p, sizeof(p));
}
