// Engine background blending: a base fill (black / color / SH or spherical
// Voronoi skybox) and an optional randomized draw, both through the appearance
// chain kernel. The fused path runs it with PPISP and the encode; the
// per-stage path runs it alone, out of place on fwd.renders.rgb, keeping the
// pre-blend buffer for a backward that rewrites v_render_rgb and ADDS into
// v_render_Ts. A skybox also accumulates the batch's gradient into its
// parameters; the rotation gradient is dropped (cameras are fixed here).

#include "engine/Engine.h"
#include "engine/EngineCommon.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include "kernels/background/BackgroundSphericalHarmonics.cuh"
#include "kernels/background/BackgroundSphericalVoronoi.cuh"
#include "core/ColorSpace.h"
#include "kernels/pixelwise/PixelWise.cuh"
#include "kernels/optim/Optimizer.cuh"

#include <algorithm>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>


// ============================================================================
// Init / setters
// ============================================================================

static void _bg_refresh_enabled(EngineBackground& bg) {
    bg.enabled = bg.mode != EngineBackground::Mode::None ||
                 bg.suppress != BackgroundSuppression::None;
}

void engine_init_background_suppression(BackgroundSuppression kind,
                                        int splat_transfer, bool splat_is_linear) {
    auto& bg = engine().background;
    bg.suppress = kind;
    bg.splat_transfer = splat_transfer;
    bg.splat_is_linear = splat_is_linear;
    _bg_refresh_enabled(bg);
}

void engine_background_view(bool active, bool show_draw, bool show_base) {
    auto& bg = engine().background;
    bg.view_active = active;
    bg.view_draw = active && show_draw;
    bg.view_base = active && show_base && !show_draw;
}

// `color` is display-referred (what the user picked); the blend needs it in
// the splat's working space, and it never changes, so convert once here.
void engine_init_background_color(const float color[3], int splat_transfer,
                                  bool splat_is_linear) {
    auto& bg = engine().background;
    bg.splat_transfer  = splat_transfer;
    bg.splat_is_linear = splat_is_linear;
    // Black is this blend's no-op, so leave the base OFF rather than add zero
    // per pixel: without a draw that saves the post-blend [C,H,W,3] buffer and
    // two kernels. (Filmic's 0.004 decode lift is what this rounds away.)
    bg.mode = color[0] == 0.0f && color[1] == 0.0f && color[2] == 0.0f
                  ? EngineBackground::Mode::None
                  : EngineBackground::Mode::Color;
    _bg_refresh_enabled(bg);
    if (bg.mode == EngineBackground::Mode::None) return;
    const auto t = (colorspace::Transfer)splat_transfer;
    bg.color = {colorspace::display_to_working(color[0], t, splat_is_linear),
                colorspace::display_to_working(color[1], t, splat_is_linear),
                colorspace::display_to_working(color[2], t, splat_is_linear)};
    bg.color_display = {color[0], color[1], color[2]};
}

// One skybox format at a time: the other's saved slots would go into the
// next checkpoint (a resume can switch formats after init).
static void _bg_drop_skybox(EngineBackground& bg, EngineBackground::Mode keep) {
    auto& pool = DevicePool::global();
    if (keep != EngineBackground::Mode::Sh) {
        for (PoolSlot slot : {PoolSlot::EngBgSkyShCoeffs, PoolSlot::EngBgSkyG1, PoolSlot::EngBgSkyG2})
            pool.free(slot);
        bg.sh_coeffs = DeviceVector<float3>{};
        bg.sh_g1 = bg.sh_g2 = DeviceVector<float3>{};
        bg.sh_optim_initialized = false;
    }
    if (keep != EngineBackground::Mode::Sv) {
        for (PoolSlot slot : {PoolSlot::EngBgSkySvParams, PoolSlot::EngBgSkySvG1, PoolSlot::EngBgSkySvG2})
            pool.free(slot);
        bg.sv_params = bg.sv_g1 = bg.sv_g2 = DeviceVector<float>{};
        bg.sv_cells = 0;
        bg.sv_optim_initialized = false;
    }
}

// Allocates the SH parameter table; slot 0 is the DC colour.
void engine_init_background_sh(int sh_degree, int splat_transfer,
                               bool splat_is_linear) {
    if (sh_degree < 0 || sh_degree > 4)
        throw std::runtime_error("engine_init_background_sh: sh_degree must be in [0, 4]");
    auto& bg = engine().background;
    _bg_drop_skybox(bg, EngineBackground::Mode::Sh);
    bg.mode           = EngineBackground::Mode::Sh;
    bg.enabled        = true;
    bg.sh_degree      = sh_degree;
    bg.splat_transfer = splat_transfer;
    bg.splat_is_linear = splat_is_linear;

    // Layout: slot 0 = DC color, slots 1..(sh_degree+1)^2-1 = higher SH bands.
    // The kernel reads `sh_coeffs[0]` as DC and `sh_coeffs + 1` as the L1+
    // table, so we must allocate the full (sh_degree+1)^2 elements (NOT
    // sh_degree*(sh_degree+2), which is one short and produces an OOB read
    // on the last band).
    int64_t n = (int64_t)(sh_degree + 1) * (sh_degree + 1);
    bg.sh_coeffs.resize(PoolSlot::EngBgSkyShCoeffs, n);
    bg.sh_coeffs.zero();
    bg.sh_optim_initialized = false;
}

void engine_init_background_sv(int cells, int version, int splat_transfer,
                               bool splat_is_linear) {
    if (cells < 1 || cells > kSvMaxCells)
        throw std::runtime_error("engine_init_background_sv: cells must be in [1, " +
                                 std::to_string(kSvMaxCells) + "]");
    if (version != 0 && version != 1)
        throw std::runtime_error("engine_init_background_sv: unknown version");
    auto& bg = engine().background;
    _bg_drop_skybox(bg, EngineBackground::Mode::Sv);
    bg.mode            = EngineBackground::Mode::Sv;
    bg.enabled         = true;
    bg.sv_cells        = cells;
    bg.sv_version      = version;
    bg.splat_transfer  = splat_transfer;
    bg.splat_is_linear = splat_is_linear;
    const std::vector<float> host = sv_seed_params(cells);
    bg.sv_params.resize(PoolSlot::EngBgSkySvParams, (int64_t)host.size());
    backend::memcpy_sync(bg.sv_params.data_ptr(), host.data(), host.size() * sizeof(float),
                         backend::MemcpyKind::HostToDevice);
    bg.sv_optim_initialized = false;
}


// ============================================================================
// Helpers
// ============================================================================

// Side, in pixels, of the finest `pseudorandom` tile. Per-pixel noise is
// averaged back to flat grey by SSIM's 11x11 window and the loss pyramid,
// which is where the penalty should land; a tile this size survives both.
static constexpr unsigned kBgBlockPx = 64u;

// The cell side the randomized backgrounds draw at this step: the finest size
// scaled by a power of two drawn uniformly over the loss pyramid's levels, so
// whatever one level averages away still costs at the next. 0 = whole image.
static unsigned _bg_block_px(const EngineBackground& bg, int H, int W) {
    if (bg.suppress == BackgroundSuppression::Random) return 0u;
    const unsigned levels = (unsigned)std::max(engine_resolve_num_loss_scales(
        bg.cur_num_loss_scales, bg.cur_loss_scale_min_pixels, H, W), 1);
    const unsigned base =
        bg.suppress == BackgroundSuppression::Pseudorandom ? kBgBlockPx : 1u;
    // Seeded rather than hashed by hand: the step seed is sequential, and
    // walking the levels in order is not the uniform draw this wants.
    return base << (std::mt19937(bg.cur_seed)() % levels);
}

// The per-image power table for the blend kernels, or null for the plain
// draw. Decided by the forward and reused by the backward.
struct BgLumaViews {
    const float*   exponent = nullptr;
    const int32_t* cams = nullptr;
};

static BgLumaViews _bg_luma_views(const EngineBackground& bg) {
    BgLumaViews v;
    if (!bg.cur_match_luma) return v;
    v.exponent = bg.exponent_by_cam.data_ptr();
    v.cams = engine().bilagrid_cur_cam_indices.data_ptr();
    return v;
}

void _ensure_bg_skybox_optim_state() {
    auto& bg = engine().background;
    if (bg.mode == EngineBackground::Mode::Sv && !bg.sv_optim_initialized) {
        const int64_t n = bg.sv_params.size();
        if (n == 0) return;
        bg.sv_g1.resize(PoolSlot::EngBgSkySvG1, n); bg.sv_g1.zero();
        bg.sv_g2.resize(PoolSlot::EngBgSkySvG2, n); bg.sv_g2.zero();
        bg.sv_optim_initialized = true;
        return;
    }
    if (bg.sh_optim_initialized) return;
    if (bg.mode != EngineBackground::Mode::Sh) return;
    int64_t n = bg.sh_coeffs.size();
    if (n == 0) return;
    bg.sh_g1.resize(PoolSlot::EngBgSkyG1, n); bg.sh_g1.zero();
    bg.sh_g2.resize(PoolSlot::EngBgSkyG2, n); bg.sh_g2.zero();
    bg.sh_optim_initialized = true;
}

static inline DeviceTensorFloatND _sh_slice_fnd(float3* base, int64_t n) {
    // TorchTensorView convention: trailing dim is the per-cell element shape.
    // T=float so we need s.back()*element_size == sizeof(float) -> trailing 1.
    TorchTensorView tv((uint64_t)base, 4, {n, 3LL, 1LL});
    return DeviceTensorFloatND(tv);
}

static inline DeviceTensorFloatND _flat_fnd(float* base, int64_t n) {
    return DeviceTensorFloatND(TorchTensorView((uint64_t)base, 4, {n, 1LL}));
}

// Build the (viewmats, intrins, dist_coeffs, sh_coeffs) TorchTensorView pack
// used by render_background_sh_{forward,backward}. The engine's camera state
// already holds per-batch data (set_camera_params copies in one row per batch
// image), so we pass it as a flat [B, ...] tensor with no extra gather — the
// SH kernel does NOT use cam_indices, because that's a global-camera-id
// lookup that would index past the [B] buffer.
struct BgShViews {
    TorchTensorView viewmats, intrins, dist_coeffs, sh_coeffs;
};
static BgShViews _engine_bg_sh_views(int C_batch) {
    auto& bg = engine().background;
    BgShViews v;
    v.viewmats = TorchTensorView(
        (uint64_t)engine().camera.viewmats.data_ptr(), 4,
        {(int64_t)C_batch, 4LL, 4LL});
    v.intrins = TorchTensorView(
        (uint64_t)engine().camera.intrins.data_ptr(), 4,
        {(int64_t)C_batch, 4LL});
    if (engine().camera.dist_coeffs.data_ptr() != nullptr) {
        v.dist_coeffs = TorchTensorView(
            (uint64_t)engine().camera.dist_coeffs.data_ptr(), 4,
            {(int64_t)C_batch, (int64_t)kCameraDistortionParams});
    } else {
        v.dist_coeffs = TorchTensorView(0, 4, {0LL, (int64_t)kCameraDistortionParams});
    }
    v.sh_coeffs = _dv_tv(bg.sh_coeffs);
    return v;
}

static TorchTensorView _sv_lse_tv(int C_batch, int H, int W) {
    return TorchTensorView((uint64_t)engine().background.fwd_lse.data_ptr(), 4,
                           {(int64_t)C_batch, (int64_t)H, (int64_t)W});
}


// ============================================================================
// Setter: stash the per-iter values so the next forward_3dgs blend + later
// backward + optim see the same ones. The engine defaults of 0 give a
// uniform-gray blend, which is what keeps viewer renders from flickering.
// ============================================================================
void engine_set_background_step_params(uint32_t seed, float randomize_weight,
                                       int num_loss_scales,
                                       int loss_scale_min_pixels) {
    auto& bg = engine().background;
    bg.cur_seed             = seed;
    bg.cur_randomize_weight = randomize_weight;
    bg.cur_num_loss_scales      = num_loss_scales;
    bg.cur_loss_scale_min_pixels = loss_scale_min_pixels;
}


// ============================================================================
// The background's share of the appearance chain: the base, the draw, and the
// batch's mask when a training or eval batch is bound.
// ============================================================================
void _engine_background_chain_params(AppearanceChainParams& p) {
    auto& bg = engine().background;
    p.bg = AppearanceBg::None;
    p.bg_noise = 0;
    p.bg_mask = nullptr;
    if (!bg.enabled) return;

    const int C_batch = (int)engine().camera.num;
    const int H = engine().camera.height;
    const int W = engine().camera.width;
    // One-shot, so a viewer render between steps keeps the plain draw.
    bg.cur_match_luma = bg.match_luma_pending && !bg.view_active &&
                        bg.exponent_by_cam.size() > 0 &&
                        engine().bilagrid_cur_cam_indices.size() >= C_batch;
    bg.match_luma_pending = false;

    if (bg.mode == EngineBackground::Mode::Color) {
        p.bg = AppearanceBg::Color;
        p.bg_color[0] = bg.color.x;
        p.bg_color[1] = bg.color.y;
        p.bg_color[2] = bg.color.z;
    } else if (bg.mode == EngineBackground::Mode::Sh) {
        bg.fwd_background.resize(PoolSlot::EngBgSkyImage, C_batch, H, W);
        BgShViews vs = _engine_bg_sh_views(C_batch);
        render_background_sh_forward(
            W, H, engine().camera.model_str, engine().camera.distortion_str,
            bg.sh_degree, vs.viewmats, vs.intrins, vs.dist_coeffs,
            vs.sh_coeffs, _dt3d_tv(bg.fwd_background));
        p.bg = AppearanceBg::Image;
        p.bg_image = (const float*)bg.fwd_background.data_ptr();
    } else if (bg.mode == EngineBackground::Mode::Sv) {
        bg.fwd_background.resize(PoolSlot::EngBgSkyImage, C_batch, H, W);
        bg.fwd_lse.resize(PoolSlot::EngBgSkySvLse, (int64_t)C_batch * H * W);
        BgShViews vs = _engine_bg_sh_views(C_batch);
        render_background_sv_forward(
            W, H, engine().camera.model_str, engine().camera.distortion_str,
            bg.sv_cells, bg.sv_version, vs.viewmats, vs.intrins, vs.dist_coeffs,
            _dv_tv(bg.sv_params), _dt3d_tv(bg.fwd_background), _sv_lse_tv(C_batch, H, W));
        p.bg = AppearanceBg::Image;
        p.bg_image = (const float*)bg.fwd_background.data_ptr();
    }
    if (bg.suppress == BackgroundSuppression::None || bg.view_base) return;

    bg.cur_block_px = _bg_block_px(bg, H, W);
    p.bg_noise = 1;
    p.bg_transfer = bg.splat_transfer;
    p.bg_is_linear = bg.splat_is_linear ? 1 : 0;
    p.bg_blocky = bg.suppress == BackgroundSuppression::Pseudorandom ? 1 : 0;
    p.bg_block_px = bg.cur_block_px;
    p.bg_seed = bg.cur_seed;
    // A viewer frame shows the draw's mean, grey, rather than a new pattern
    // every step that reads as a rendering fault.
    p.bg_randomize_weight =
        bg.view_active && !bg.view_draw ? 0.0f : bg.cur_randomize_weight;
    p.bg_exponent_by_cam = _bg_luma_views(bg).exponent;
    const auto& mask = engine().gt.alpha;
    if (!bg.view_active && engine().gt.has_mask && mask.data_ptr() != nullptr &&
        mask.size<0>() == C_batch) {
        p.bg_mask = mask.data_ptr();
        p.bg_mask_h = (int)mask.size<1>();
        p.bg_mask_w = (int)mask.size<2>();
    }
}


// ============================================================================
// Per-stage forward: blend into engine().fwd.renders.rgb, out of place. Runs
// inside forward_3dgs, so viewer renders blend too.
// ============================================================================
void _engine_background_forward() {
    auto& bg = engine().background;
    if (!bg.enabled) return;
    StepTimingScope timing(StepPart::Background, StepScale::Pixels);

    const int C_batch = (int)engine().camera.num;
    const int H = engine().camera.height;
    const int W = engine().camera.width;
    if (C_batch <= 0) return;

    auto& fwd_rgb_tensor = std::get<0>(engine().fwd.renders);
    if (fwd_rgb_tensor.data_ptr() == nullptr || engine().fwd.render_Ts.data_ptr() == nullptr)
        throw std::runtime_error("engine_background_forward: forward_3dgs must run first");

    AppearanceChainParams p;
    p.cam_indices = engine().bilagrid_cur_cam_indices.data_ptr();
    _engine_background_chain_params(p);
    bg.fwd_params = p;

    // Pre-blend rgb is a pointer alias of the current renders.rgb (no copy).
    bg.fwd_pre_blend_rgb = fwd_rgb_tensor;
    DeviceTensor3D<float3> post_rgb;
    post_rgb.resize(PoolSlot::EngBgSkyRgbPost, C_batch, H, W);
    appearance_chain_forward(p, _engine_image_view(bg.fwd_pre_blend_rgb, PixelFormat::F32),
                             engine().fwd.render_Ts,
                             _engine_image_view(post_rgb, PixelFormat::F32), _tv_null());
    fwd_rgb_tensor = post_rgb;
}

static void _engine_background_sv_backward(const float* v_background) {
    auto& bg = engine().background;
    const int C_batch = (int)engine().camera.num;
    const int H = engine().camera.height;
    const int W = engine().camera.width;
    const int64_t n = bg.sv_params.size();
    float* v_sv = DevicePool::global().acquire<float>(PoolSlot::EngBgSkyVSv, (size_t)n);
    backend::memset_async(v_sv, 0, n * sizeof(float), backend::kDefaultStream);
    BgShViews vs = _engine_bg_sh_views(C_batch);
    render_background_sv_backward(
        W, H, engine().camera.model_str, engine().camera.distortion_str, bg.sv_cells,
        bg.sv_version, vs.viewmats, vs.intrins, vs.dist_coeffs, _dv_tv(bg.sv_params),
        _dt3d_tv(bg.fwd_background), _sv_lse_tv(C_batch, H, W),
        TorchTensorView((uint64_t)v_background, 4,
                        {(int64_t)C_batch, (int64_t)H, (int64_t)W, 3LL}),
        TorchTensorView((uint64_t)v_sv, 4, {n}));
}

void _engine_background_skybox_backward(const float* v_background) {
    auto& bg = engine().background;
    if (bg.mode == EngineBackground::Mode::Sv) {
        _engine_background_sv_backward(v_background);
        return;
    }
    const int C_batch = (int)engine().camera.num;
    const int H = engine().camera.height;
    const int W = engine().camera.width;
    const int64_t sh_n = bg.sh_coeffs.size();
    float* v_sh_dev = DevicePool::global().acquire<float>(
        PoolSlot::EngBgSkyVSh, (size_t)sh_n * 3);
    backend::memset_async(v_sh_dev, 0, sh_n * 3 * sizeof(float),
                          backend::kDefaultStream);
    BgShViews vs = _engine_bg_sh_views(C_batch);
    render_background_sh_backward(
        W, H, engine().camera.model_str, engine().camera.distortion_str,
        bg.sh_degree, vs.viewmats, vs.intrins, vs.dist_coeffs, vs.sh_coeffs,
        _dt3d_tv(bg.fwd_background),
        TorchTensorView((uint64_t)v_background, 4,
                        {(int64_t)C_batch, (int64_t)H, (int64_t)W, 3LL}),
        TorchTensorView((uint64_t)v_sh_dev, 4, {sh_n, 3LL}));
}


// ============================================================================
// Per-stage backward: v_render_rgb post-blend -> pre-blend, the blend's v_T
// added into v_render_Ts, overexposure_reg folded in on the composite.
// ============================================================================
void _engine_background_backward_hook(
    TorchTensorView v_render_rgb,   // [C, H, W, 3] in/out (post-blend in; pre-blend out)
    TorchTensorView v_render_Ts,    // [C, H, W, 1] in/out (accumulate blend's v_T)
    float overexposure_reg_weight
) {
    auto& bg = engine().background;
    if (!bg.enabled) return;
    if (std::get<0>(v_render_rgb) == 0 || std::get<0>(v_render_Ts) == 0) return;
    const int C_batch = (int)engine().camera.num;
    const int H = engine().camera.height;
    const int W = engine().camera.width;
    if (C_batch <= 0) return;

    // The forward hook must have run earlier this step; skip if it did not
    // (engine_compute_loss_backward called outside engine_train_step).
    if (bg.fwd_pre_blend_rgb.data_ptr() == nullptr) return;
    if (engine().fwd.render_Ts.data_ptr() == nullptr) return;

    AppearanceChainParams p = bg.fwd_params;
    p.overexposure_weight = overexposure_reg_weight;
    float* v_bg = nullptr;
    if (p.bg == AppearanceBg::Image) {
        v_bg = DevicePool::global().acquire<float>(
            PoolSlot::EngBgSkyVBg, (size_t)C_batch * H * W * 3);
        p.v_bg_image = v_bg;
    }
    appearance_chain_backward(p, _engine_image_view(bg.fwd_pre_blend_rgb, PixelFormat::F32),
                              engine().fwd.render_Ts, DeviceTensor3D<float3>(v_render_rgb),
                              DeviceTensor3D<float>(v_render_Ts));
    if (v_bg) _engine_background_skybox_backward(v_bg);
}


// Adam over the three SV parameter ranges, each at its own rate.
static void _engine_background_sv_optim_step(int step, const BackgroundStepConfig& cfg) {
    auto& bg = engine().background;
    _ensure_bg_skybox_optim_state();
    const int64_t K = bg.sv_cells;
    if (K == 0 || bg.sv_params.size() != 7 * K) return;
    float* v_sv = DevicePool::global().acquire<float>(PoolSlot::EngBgSkyVSv, (size_t)(7 * K));
    DeviceVector<int32_t> no_per_splat_steps;
    const struct { int64_t first, count; float lr; } ranges[] = {
        {0, 3 * K, cfg.lr_sv_site},
        {3 * K, K, cfg.lr_sv_sharpness},
        {4 * K, 3 * K, cfg.lr_sv_color},
    };
    for (const auto& r : ranges) {
        if (r.lr <= 0.0f) continue;
        fused_adam_step(
            r.count, _flat_fnd(bg.sv_params.data_ptr() + r.first, r.count),
            _flat_fnd(v_sv + r.first, r.count), _flat_fnd(bg.sv_g1.data_ptr() + r.first, r.count),
            _flat_fnd(bg.sv_g2.data_ptr() + r.first, r.count), r.lr, step + 1, no_per_splat_steps,
            /*l2_reg=*/0.0f, /*l2_reg_offset=*/0.0f, SbOptimCells{},
            /*grad_scale=*/1.0f, /*zero_grad=*/false);
    }
}

// ============================================================================
// Optimizer step: Adam over the skybox. SH: the DC slot uses lr_dc, slots 1+
// lr_sh, reading the `eng.bg_sky.v_sh` gradient the backward hook filled.
// ============================================================================
void engine_background_optim_step(int step, const BackgroundStepConfig& cfg) {
    auto& bg = engine().background;
    if (!bg.enabled) return;
    StepTimingScope timing(StepPart::Background, StepScale::Fixed);
    if (bg.mode == EngineBackground::Mode::Sv) {
        _engine_background_sv_optim_step(step, cfg);
        return;
    }
    if (bg.mode != EngineBackground::Mode::Sh) return;

    _ensure_bg_skybox_optim_state();
    int64_t n = bg.sh_coeffs.size();
    if (n == 0) return;

    float* v_sh_dev = DevicePool::global().acquire<float>(
        PoolSlot::EngBgSkyVSh, (size_t)n * 3);

    DeviceVector<int32_t> no_per_splat_steps;
    int32_t adam_step = step + 1;

    if (cfg.lr_dc > 0.0f) {
        fused_adam_step(
            1,
            _sh_slice_fnd(bg.sh_coeffs.data_ptr(),       1),
            _sh_slice_fnd((float3*)v_sh_dev,             1),
            _sh_slice_fnd(bg.sh_g1.data_ptr(),           1),
            _sh_slice_fnd(bg.sh_g2.data_ptr(),           1),
            cfg.lr_dc, adam_step, no_per_splat_steps,
            /*l2_reg=*/0.0f, /*l2_reg_offset=*/0.0f, SbOptimCells{},
            /*grad_scale=*/1.0f, /*zero_grad=*/false);
    }
    if (n > 1 && cfg.lr_sh > 0.0f) {
        fused_adam_step(
            n - 1,
            _sh_slice_fnd(bg.sh_coeffs.data_ptr() + 1,   n - 1),
            _sh_slice_fnd((float3*)v_sh_dev + 1,         n - 1),
            _sh_slice_fnd(bg.sh_g1.data_ptr() + 1,       n - 1),
            _sh_slice_fnd(bg.sh_g2.data_ptr() + 1,       n - 1),
            cfg.lr_sh, adam_step, no_per_splat_steps,
            /*l2_reg=*/0.0f, /*l2_reg_offset=*/0.0f, SbOptimCells{},
            /*grad_scale=*/1.0f, /*zero_grad=*/false);
    }
}


// ============================================================================
// Copy the current background image to a host [C, H, W, 3] buffer.
// The randomized modes return their MEAN color, not the draw: the blend never
// materializes one, and a per-frame image would flicker in the viewer.
// ============================================================================
int engine_copy_background_to_host(TorchTensorView out_image) {
    auto& bg = engine().background;
    if (!bg.enabled) return 0;

    int C_batch = (int)engine().camera.num;
    int H       = engine().camera.height;
    int W       = engine().camera.width;
    if (C_batch <= 0 || H <= 0 || W <= 0) return 0;

    // Validate the output shape: expect (..., H, W, 3) and at least C_batch
    // batch items worth of data.
    const auto& s = std::get<2>(out_image);
    if (s.size() < 3 || s[s.size() - 1] != 3 ||
        s[s.size() - 2] != (int64_t)W || s[s.size() - 3] != (int64_t)H) return 0;
    if (std::get<0>(out_image) == 0) return 0;
    size_t nbytes = (size_t)C_batch * H * W * sizeof(float3);

    auto& cs = engine().color_space;

    if (bg.mode == EngineBackground::Mode::Sh || bg.mode == EngineBackground::Mode::Sv) {
        if (bg.fwd_background.data_ptr() == nullptr) return 0;

        // When the splat works in a non-sRGB color space, the rendered
        // skybox is in that working color space. Convert through a scratch
        // device buffer so the host gets sRGB without mutating fwd_background.
        const float3* src = bg.fwd_background.data_ptr();
        if (cs.splat_enabled) {
            float3* scratch = DevicePool::global().acquire<float3>(
                PoolSlot::ColorSpaceBgSrgb, (size_t)C_batch * H * W);
            DeviceTensor3D<float3> in_view(TorchTensorView(
                (uint64_t)src, 4,
                {(int64_t)C_batch, (int64_t)H, (int64_t)W, 3LL}));
            DeviceTensor3D<float3> out_view(TorchTensorView(
                (uint64_t)scratch, 4,
                {(int64_t)C_batch, (int64_t)H, (int64_t)W, 3LL}));
            working_to_display_forward(cs.splat_transfer, cs.splat_is_linear,
                                       in_view, cs.splat_color_matrix, out_view);
            src = scratch;
        }
        backend::memcpy_sync((void*)std::get<0>(out_image), src, nbytes,
                             backend::MemcpyKind::DeviceToHost);
        return 1;
    }

    float* h = (float*)std::get<0>(out_image);
    int64_t n = (int64_t)C_batch * H * W * 3;

    if (bg.mode == EngineBackground::Mode::Color) {
        const float3 c = bg.color_display;
        for (int64_t i = 0; i < n; i += 3) {
            h[i] = c.x; h[i + 1] = c.y; h[i + 2] = c.z;
        }
        return 1;
    }

    // Black under a draw: the draw's mean, a uniform mid-grey.
    float fill = colorspace::display_to_working(
        0.5f, (colorspace::Transfer)bg.splat_transfer, bg.splat_is_linear);
    for (int64_t i = 0; i < n; ++i) h[i] = fill;
    return 1;
}


bool engine_has_background_sh(int* out_degree) {
    if (engine().background.enabled && engine().background.mode == EngineBackground::Mode::Sh) {
        if (out_degree) *out_degree = engine().background.sh_degree;
        return true;
    }
    return false;
}

bool engine_has_background_sv(int* out_cells, int* out_version) {
    if (engine().background.enabled && engine().background.mode == EngineBackground::Mode::Sv) {
        if (out_cells) *out_cells = engine().background.sv_cells;
        if (out_version) *out_version = engine().background.sv_version;
        return true;
    }
    return false;
}
