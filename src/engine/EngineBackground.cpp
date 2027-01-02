// Engine background blending: a base fill (black / color / SH or spherical
// Voronoi skybox) and an optional randomized draw, both through the appearance
// chain kernel. The fused path runs it with PPISP and the encode; the
// per-stage path runs it alone, out of place on fwd.renders.rgb, keeping the
// pre-blend buffer for a backward that rewrites v_render_rgb and ADDS into
// v_render_Ts. A skybox image lives in the alias arena, rendered once per
// direction, and its parameter gradient is rebuilt from the chain's
// (SkyboxImageGrad.h); the rotation gradient is dropped (cameras are fixed).

#include "engine/Engine.h"
#include "engine/EngineCommon.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include "kernels/background/BackgroundImage.cuh"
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
                               bool splat_is_linear, const float* colors) {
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
    std::vector<float> host = sv_seed_params(cells);
    if (colors) std::copy_n(colors, 3 * (size_t)cells, host.begin() + 4 * (size_t)cells);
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

static inline DeviceTensorFloat2D _sh_slice_fnd(float3* base, int64_t n) {
    return DeviceVector<float3>(base, n);
}

static inline DeviceTensorFloat2D _flat_fnd(float* base, int64_t n) {
    return DeviceVector<float>(base, n);
}

// The first C_batch rows of the engine's camera tables, as the skybox
// launchers take them. set_camera_params copies one row per batch image, so
// there is no gather: the kernels index [B] directly, not by camera id.
struct BgCamViews {
    DeviceTensor2D<float4> viewmats;
    DeviceVector<float4> intrins;
    DeviceTensor2D<float> dist_coeffs;
};
static BgCamViews _engine_bg_cam_views(int C_batch) {
    const auto& cam = engine().camera;
    float* dist = cam.dist_coeffs.data_ptr();
    return {DeviceTensor2D<float4>(cam.viewmats.data_ptr(), C_batch, 4),
            DeviceVector<float4>(cam.intrins.data_ptr(), C_batch),
            DeviceTensor2D<float>(dist, dist ? C_batch : 0, kCameraDistortionParams)};
}

static DeviceTensor3D<float> _sv_lse(const DeviceVector<float>& lse, int C_batch, int H, int W) {
    return DeviceTensor3D<float>(lse.data_ptr(), C_batch, H, W);
}

// The skybox for the bound cameras into `img` (slot's phase), and for the
// backward SV's per-pixel log-sum-exp into bg.bwd_lse.
static void _bg_render_skybox(DeviceTensor3D<float3>& img, PoolSlot slot, bool with_lse) {
    auto& bg = engine().background;
    const int C_batch = (int)engine().camera.num;
    const int H = engine().camera.height;
    const int W = engine().camera.width;
    img.resize(slot, C_batch, H, W);
    BgCamViews vs = _engine_bg_cam_views(C_batch);
    if (bg.mode == EngineBackground::Mode::Image) {
        BackgroundImageFrame frame;
        std::copy(bg.image_rot, bg.image_rot + 9, frame.rot);
        render_background_image_forward(
            W, H, engine().camera.model_str, engine().camera.distortion_str,
            bg.image_w, bg.image_h, vs.viewmats, vs.intrins, vs.dist_coeffs,
            bg.image, bg.image_lut, frame, img);
        return;
    }
    if (bg.mode == EngineBackground::Mode::Sh) {
        render_background_sh_forward(
            W, H, engine().camera.model_str, engine().camera.distortion_str,
            bg.sh_degree, vs.viewmats, vs.intrins, vs.dist_coeffs, bg.sh_coeffs, img);
        return;
    }
    DeviceTensor3D<float> lse;
    if (with_lse) {
        bg.bwd_lse.resize(PoolSlot::EngBgSkySvLse, (int64_t)C_batch * H * W);
        lse = _sv_lse(bg.bwd_lse, C_batch, H, W);
    }
    render_background_sv_forward(
        W, H, engine().camera.model_str, engine().camera.distortion_str,
        bg.sv_cells, bg.sv_version, vs.viewmats, vs.intrins, vs.dist_coeffs,
        bg.sv_params, img, lse);
}

// The forward's image was a slice of the intersect phase, dead since the
// loss, so the backward renders it again into the image-backward phase: the
// same kernel on the same inputs, so the same bits.
const float* _engine_background_bwd_image() {
    auto& bg = engine().background;
    auto& pool = DevicePool::global();
    if (pool.phase() == PoolPhase::ImageBwd && bg.bwd_epoch == pool.phase_epoch())
        return (const float*)bg.bwd_background.data_ptr();
    if (pool.phase() != PoolPhase::ImageBwd) pool_begin_phase(PoolPhase::ImageBwd);
    StepTimingScope timing(StepPart::Background, StepScale::Pixels);
    _bg_render_skybox(bg.bwd_background, PoolSlot::EngBgSkyImageBwd,
                      bg.mode == EngineBackground::Mode::Sv);
    bg.bwd_epoch = pool.phase_epoch();
    return (const float*)bg.bwd_background.data_ptr();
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
    bg.bwd_epoch = 0;

    const bool draw = bg.suppress != BackgroundSuppression::None && !bg.view_base;
    const auto& mask = engine().gt.alpha;
    if (draw && !bg.view_active && engine().gt.has_mask && mask.data_ptr() != nullptr &&
        mask.size<0>() == C_batch) {
        p.bg_mask = mask.data_ptr();
        p.bg_mask_h = (int)mask.size<1>();
        p.bg_mask_w = (int)mask.size<2>();
    }

    if (bg.mode == EngineBackground::Mode::Color) {
        p.bg = AppearanceBg::Color;
        p.bg_color[0] = bg.color.x;
        p.bg_color[1] = bg.color.y;
        p.bg_color[2] = bg.color.z;
    } else if ((bg.mode == EngineBackground::Mode::Sh ||
                bg.mode == EngineBackground::Mode::Sv ||
                bg.mode == EngineBackground::Mode::Image) && !(draw && !p.bg_mask)) {
        // A draw with no mask to keep it out covers every pixel, so the skybox
        // shows nowhere and gets no gradient. Read by this forward's chain only.
        _bg_render_skybox(bg.fwd_background, PoolSlot::EngBgSkyImage, false);
        p.bg = AppearanceBg::Image;
        p.bg_image = (const float*)bg.fwd_background.data_ptr();
    }
    if (!draw) return;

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
                             _engine_image_view(post_rgb, PixelFormat::F32), {});
    fwd_rgb_tensor = post_rgb;
}

void _engine_background_skybox_backward(const AppearanceChainParams& p,
                                        const float* v_render_rgb) {
    auto& bg = engine().background;
    const bool sv = bg.mode == EngineBackground::Mode::Sv;
    if (!sv && bg.mode != EngineBackground::Mode::Sh) return;
    // Zeroed even when the forward left the skybox out: the optimizer reads it.
    const int64_t n = sv ? bg.sv_params.size() : bg.sh_coeffs.size() * 3;
    if (n == 0) return;
    float* v_params = DevicePool::global().acquire<float>(
        sv ? PoolSlot::EngBgSkyVSv : PoolSlot::EngBgSkyVSh, (size_t)n);
    // Once a step: split_batch runs its photos one at a time and adds them up.
    if (!engine().optim.skip_grad_zero)
        backend::memset_async(v_params, 0, n * sizeof(float), backend::kDefaultStream);
    if (p.bg != AppearanceBg::Image) return;

    const int C_batch = (int)engine().camera.num;
    const int H = engine().camera.height;
    const int W = engine().camera.width;
    StepTimingScope timing(StepPart::Background, StepScale::Pixels);
    SkyboxImageGrad grad;
    grad.v_render = v_render_rgb;
    grad.transmittance = engine().fwd.render_Ts.data_ptr();
    grad.draw = p.bg_noise;
    grad.draw_mask = p.bg_mask;
    grad.mask_h = p.bg_mask_h;
    grad.mask_w = p.bg_mask_w;
    BgCamViews vs = _engine_bg_cam_views(C_batch);
    if (sv) {
        render_background_sv_backward(
            W, H, engine().camera.model_str, engine().camera.distortion_str, bg.sv_cells,
            bg.sv_version, vs.viewmats, vs.intrins, vs.dist_coeffs, bg.sv_params,
            bg.bwd_background, _sv_lse(bg.bwd_lse, C_batch, H, W), grad,
            DeviceVector<float>(v_params, n));
        return;
    }
    render_background_sh_backward(
        W, H, engine().camera.model_str, engine().camera.distortion_str,
        bg.sh_degree, vs.viewmats, vs.intrins, vs.dist_coeffs, bg.bwd_background, grad,
        DeviceVector<float3>((float3*)v_params, n / 3));
}


// ============================================================================
// Per-stage backward: v_render_rgb post-blend -> pre-blend, the blend's v_T
// added into v_render_Ts, overexposure_reg folded in on the composite.
// ============================================================================
void _engine_background_backward_hook(
    const DeviceTensor3D<float3>& v_render_rgb,  // [C, H, W] in/out (post-blend in; pre-blend out)
    const DeviceTensor3D<float>& v_render_Ts,    // [C, H, W] in/out (accumulate blend's v_T)
    float overexposure_reg_weight
) {
    auto& bg = engine().background;
    if (!bg.enabled) return;
    if (v_render_rgb.data_ptr() == nullptr || v_render_Ts.data_ptr() == nullptr) return;
    if (engine().camera.num <= 0) return;

    // The forward hook must have run earlier this step; skip if it did not
    // (engine_compute_loss_backward called outside engine_train_step).
    if (bg.fwd_pre_blend_rgb.data_ptr() == nullptr) return;
    if (engine().fwd.render_Ts.data_ptr() == nullptr) return;

    AppearanceChainParams p = bg.fwd_params;
    p.overexposure_weight = overexposure_reg_weight;
    if (p.bg == AppearanceBg::Image) p.bg_image = _engine_background_bwd_image();
    appearance_chain_backward(p, _engine_image_view(bg.fwd_pre_blend_rgb, PixelFormat::F32),
                              engine().fwd.render_Ts, v_render_rgb, v_render_Ts);
    _engine_background_skybox_backward(p, (const float*)v_render_rgb.data_ptr());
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
            engine().optim.grad_scale, /*zero_grad=*/false);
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
            engine().optim.grad_scale, /*zero_grad=*/false);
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
            engine().optim.grad_scale, /*zero_grad=*/false);
    }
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
