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
};
static_assert(sizeof(SvFwdParams) == 7 * 8 + 6 * 4, "params layout must match the slang struct");

// Mirrors SvBwdParams.
struct SvBwdParams {
    uint64_t viewmats, intrins, dist_coeffs, sites, colors, params, out_img, out_lse,
        v_out_img, v_params;
    uint32_t width, height, K;
    int32_t camera_model;
    uint32_t tiles_x;
    float shift;
};
static_assert(sizeof(SvBwdParams) == 10 * 8 + 6 * 4, "params layout must match the slang struct");

int64_t _batch_count(const TorchTensorView& t, int64_t per_item) {
    int64_t n = 1;
    for (auto s : std::get<2>(t)) n *= s;
    return n / per_item;
}

void _check_params(int K, int version, const TorchTensorView& params, const char* who) {
    if (K < 1 || K > kSvMaxCells || _batch_count(params, 1) != (int64_t)kSvFloatsPerCell * K)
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

uint32_t _tiles(int w, int h, uint32_t per_thread) {
    const uint32_t tile_h = kSvThreads * per_thread / kSvTileW;
    return _tiles_x(w) * (((uint32_t)h + tile_h - 1) / tile_h);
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
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs,
    TorchTensorView sv_params,
    TorchTensorView out_color,
    TorchTensorView out_lse
) {
    _check_params(num_cells, sv_version, sv_params, "render_background_sv_forward");
    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion, true);
    const int64_t b = _batch_count(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (_batch_count(viewmats, 16) != b || _batch_count(intrins, 4) != b ||
        _batch_count(out_lse, (int64_t)h * w) != b)
        throw std::runtime_error("render_background_sv_forward: batch dims disagree");

    SvFwdParams p{};
    p.viewmats = std::get<0>(viewmats);
    p.intrins = std::get<0>(intrins);
    p.dist_coeffs = vkk::or_fallback(std::get<0>(dist_coeffs));
    p.sites = _prepare(num_cells, std::get<0>(sv_params));
    p.colors = p.sites + (uint64_t)num_cells * 4 * sizeof(float);
    p.out_img = std::get<0>(out_color);
    p.out_lse = std::get<0>(out_lse);
    p.width = (uint32_t)w;
    p.height = (uint32_t)h;
    p.K = (uint32_t)num_cells;
    p.camera_model = (int32_t)cd.cam;
    p.tiles_x = _tiles_x(w);
    p.shift = sv_logit_shift(sv_version);
    vkk::dispatch("background_sv.background_sv_fwd", backend::vk::SpecList{cd.dist},
                  _tiles(w, h, kSvFwdPerThread), (uint32_t)b, 1, &p, sizeof(p));
}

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
    TorchTensorView out_color,
    TorchTensorView out_lse,
    TorchTensorView v_out_color,
    TorchTensorView v_sv_params
) {
    _check_params(num_cells, sv_version, sv_params, "render_background_sv_backward");
    _check_params(num_cells, sv_version, v_sv_params, "render_background_sv_backward");
    const vkk::CamDistSpec cd = vkk::cam_dist_spec(camera_model, distortion);
    const int64_t b = _batch_count(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (_batch_count(viewmats, 16) != b || _batch_count(intrins, 4) != b ||
        _batch_count(out_lse, (int64_t)h * w) != b ||
        _batch_count(v_out_color, (int64_t)h * w * 3) != b)
        throw std::runtime_error("render_background_sv_backward: batch dims disagree");

    SvBwdParams p{};
    p.viewmats = std::get<0>(viewmats);
    p.intrins = std::get<0>(intrins);
    p.dist_coeffs = vkk::or_fallback(std::get<0>(dist_coeffs));
    p.params = std::get<0>(sv_params);
    p.sites = _prepare(num_cells, p.params);
    p.colors = p.sites + (uint64_t)num_cells * 4 * sizeof(float);
    p.out_img = std::get<0>(out_color);
    p.out_lse = std::get<0>(out_lse);
    p.v_out_img = std::get<0>(v_out_color);
    p.v_params = std::get<0>(v_sv_params);
    p.width = (uint32_t)w;
    p.height = (uint32_t)h;
    p.K = (uint32_t)num_cells;
    p.camera_model = (int32_t)cd.cam;
    p.tiles_x = _tiles_x(w);
    p.shift = sv_logit_shift(sv_version);
    vkk::dispatch("background_sv.background_sv_bwd", backend::vk::SpecList{cd.dist},
                  _tiles(w, h, kSvBwdPerThread), (uint32_t)b, 1, &p, sizeof(p));
}
