#pragma once

#include <core/Tensor.h>

enum class RawLossIndex {
    RgbLoss,
    RgbL2,
    DepthSupX,
    DepthSupY,
    DepthSupXX,
    DepthSupYY,
    DepthSupXY,
    RenderNormalSup,
    DepthNormalSup,
    AlphaSup,
    AlphaSupUnder,
    NormalReg,
    AlphaReg,
    RgbDistReg,
    DepthDistReg,
    NormalDistReg,
    // median-depth losses (mirror per_pixel_losses.slang::RawLossIndex)
    MeanMedianDepthSup,
    MedianDepthNormalReg,
    MedianNormalSup,
    MedianRenderNormalReg,
    PixelsTotal,
    MaskTotal,
    DepthMaskTotal,
    RenderNormalMaskTotal,
    DepthNormalMaskTotal,
    NormalRegMaskTotal,
    AlphaOverTotal,
    AlphaUnderTotal,
    // median-depth mask totals
    MeanMedianDepthMaskTotal,
    MedianDepthNormalMaskTotal,
    MedianNormalMaskTotal,
    MedianRenderNormalMaskTotal,
    length
};

enum class LossWeightIndex {
    RgbSupL1,
    RgbSupL2,
    // YUV (BT.601) per-pixel supervision; folded into RgbLoss in the slang
    // kernel so it shares the MaskTotal divisor. Keep the order in sync with
    // per_pixel_losses.slang::LossWeightIndex.
    YSupL1,
    YSupL2,
    USupL2,
    VSupL2,
    DepthSup,
    NormalSup,
    AlphaSup,
    AlphaSupUnder,
    NormalReg,
    AlphaReg,
    RgbDistReg,
    DepthDistReg,
    NormalDistReg,
    // median-depth loss weights
    MeanMedianDepthSup,
    MedianDepthNormalReg,
    MedianNormalSup,
    MedianRenderNormalReg,
    length
};

enum class LossIndex {
    RgbLoss,
    RgbPSNR,
    DepthSup,
    NormalSup,
    AlphaSup,
    NormalReg,
    AlphaReg,
    RgbDistReg,
    DepthDistReg,
    NormalDistReg,
    MeanMedianDepthSup,
    MedianDepthNormalReg,
    MedianNormalSup,
    MedianRenderNormalReg,
    length
};

enum class PoolMaskClasses : uint32_t {
    Foreground = 1u << 1,
    Rgb = (1u << 1) | (1u << 3),
    Alpha = (1u << 1) | (1u << 2) | (1u << 3),
    All = (1u << 4) - 1
};

// Gradient outputs of the per-pixel loss; a null tensor skips its gradient.
struct PerPixelGrads {
    DeviceTensor3D<float3> v_render_rgb, v_ref_rgb;
    DeviceTensor3D<float> v_render_depth, v_ref_depth;
    DeviceTensor3D<float3> v_render_normal, v_depth_normal, v_ref_normal;
    DeviceTensor3D<float> v_render_Ts;
    DeviceTensor3D<float3> v_rgb_dist;
    DeviceTensor3D<float> v_depth_dist;
    DeviceTensor3D<float3> v_normal_dist;
    DeviceTensor3D<float> v_median_depth;
    DeviceTensor3D<float3> v_median_normal;
    int instant_pass = -1;  // Nonnegative passes normalize each view separately.
};

// The same outputs as the loss pyramid's own [B, H, W, C] views.
struct PerPixelGradViews {
    BufferView<4> v_render_rgb, v_ref_rgb, v_render_depth, v_ref_depth;
    BufferView<4> v_render_normal, v_depth_normal, v_ref_normal;
    BufferView<4> v_render_Ts, v_rgb_dist, v_depth_dist, v_normal_dist;
    BufferView<4> v_median_depth, v_median_normal;

    PerPixelGradViews() = default;
    explicit PerPixelGradViews(const PerPixelGrads& g)
        : v_render_rgb(as_view(g.v_render_rgb)), v_ref_rgb(as_view(g.v_ref_rgb)),
          v_render_depth(as_view(g.v_render_depth)), v_ref_depth(as_view(g.v_ref_depth)),
          v_render_normal(as_view(g.v_render_normal)),
          v_depth_normal(as_view(g.v_depth_normal)), v_ref_normal(as_view(g.v_ref_normal)),
          v_render_Ts(as_view(g.v_render_Ts)), v_rgb_dist(as_view(g.v_rgb_dist)),
          v_depth_dist(as_view(g.v_depth_dist)), v_normal_dist(as_view(g.v_normal_dist)),
          v_median_depth(as_view(g.v_median_depth)),
          v_median_normal(as_view(g.v_median_normal)) {}
};

// Numeric values are shared with the `densify_loss_map_mode` config flag, and
// the per-mode meanings with its help text in i18n/catalog/TrainFields.h.
// EdgeAware is Plenoxels' edge guidance (https://arxiv.org/abs/2603.08661).
enum class DensifyLossMapMode : int {
    None = 0,
    LossFull = 1,
    SsimFull = 2,
    SsimContrastStruct = 3,
    SsimStructure = 4,
    EdgeAware = 5,
    RobustEdgeAware = 6,
    LossFullNms = 7,
    SsimFullNms = 8,
    SsimContrastStructNms = 9,
    SsimStructureNms = 10,
    SCielab = 11,
    SCielabNms = 12,
    Flip = 13,
    FlipNms = 14,
    FlipFeature = 15,
    FlipFeatureNms = 16,
};

// A *Nms mode is its base plus canny's non-maximum-suppression step (see
// loss_map_nms in PerPixelLoss.cu), so everything upstream switches on base.
constexpr bool densify_loss_map_has_nms(DensifyLossMapMode m) {
    return (m >= DensifyLossMapMode::LossFullNms &&
            m <= DensifyLossMapMode::SsimStructureNms) ||
           m == DensifyLossMapMode::SCielabNms || m == DensifyLossMapMode::FlipNms ||
           m == DensifyLossMapMode::FlipFeatureNms;
}
constexpr DensifyLossMapMode densify_loss_map_base(DensifyLossMapMode m) {
    if (m >= DensifyLossMapMode::SCielab)
        return densify_loss_map_has_nms(m) ? (DensifyLossMapMode)((int)m - 1) : m;
    return densify_loss_map_has_nms(m)
        ? (DensifyLossMapMode)((int)m - (int)DensifyLossMapMode::LossFullNms + 1)
        : m;
}

// What ssim_lambda weights: the `perceptual_loss` flag.
enum class PerceptualLoss : int {
    Ssim = 0,
    SCielab = 1,
    Flip = 2,
    SsimBlurTolerant = 3,
    InstantSsim3 = 4,  // Internal training stage only.
};

// SsimBlurTolerant's blur sigma in full-resolution pixels; each coarser loss
// scale halves it (docs/notes/ssim-blur-tolerance.md).
constexpr float kSsimBlurTolerance = 1.5f;

// The S-CIELAB term is mean dE*ab / 100, so L* spans [0, 1] as the image does.
constexpr float kScielabLossPerDeltaE = 0.01f;

// Mode dispatched to the SSIM kernel (the SSIM kernel doesn't need to know
// about per-pixel L1/L2 or edge-aware; those are handled outside it).
//   SsimNone  -> skip SSIM loss_map write.
//   SsimFull  -> full SSIM(LCS).
//   SsimCs    -> SSIM contrast*structure.
//   SsimStr   -> SSIM structure only.
enum class SsimLossMapMode : int {
    SsimNone = 0,
    SsimFull = 1,
    SsimCs   = 2,
    SsimStr  = 3,
};

// Per-step loss values returned by compute_multi_scale_per_pixel_losses.
// Fields mirror LossIndex (raw weighted sums) plus the perceptual term: ssim,
// delta_e (mean S-CIELAB dE*ab) or flip (mean FLIP) -- whichever was trained.
struct LossValues {
    float rgb_loss;
    float rgb_psnr;
    float depth_sup;
    float normal_sup;
    float alpha_sup;
    float normal_reg;
    float alpha_reg;
    float rgb_dist_reg;
    float depth_dist_reg;
    float normal_dist_reg;
    float mean_median_depth_sup;
    float median_depth_normal_reg;
    float median_normal_sup;
    float median_render_normal_reg;
    float ssim;
    float delta_e;
    float flip;
};


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



LossValues compute_multi_scale_per_pixel_losses(
    int num_loss_scales,
    BufferView<4> render_rgb,           // F32 or F16
    BufferView<4> ref_rgb,              // any PixelFormat
    const DeviceTensor3D<float>& render_depth,
    const DeviceTensor3D<float>& ref_depth,
    const DeviceTensor3D<float3>& render_normal,
    const DeviceTensor3D<float3>& depth_normal,
    const DeviceTensor3D<float3>& ref_normal,
    const DeviceTensor3D<float>& render_Ts,
    const DeviceTensor3D<float3>& rgb_dist,
    const DeviceTensor3D<float>& depth_dist,
    const DeviceTensor3D<float3>& normal_dist,
    const DeviceTensor3D<float>& median_depth,
    const DeviceTensor3D<float3>& median_normal,
    const DeviceTensor3D<uint8_t>& ref_alpha,
    bool has_mask,
    const std::array<float, (int)LossWeightIndex::length> loss_weights_0,
    const float w_ssim,
    // PerceptualLoss: what w_ssim weights.
    const int perceptual_loss,
    // Positive: a pixel whose render and reference are both above it in every
    // channel leaves the loss entirely -- value, map and gradient. Both are
    // clipped there, so no colour error at that pixel is recoverable.
    const float saturation_threshold,
    const DeviceVector<float>& v_losses,
    std::vector<bool> needs_input_grad,
    long num_train_images,
    const DeviceVector<int64_t>& camera_indices,
    const DeviceTensor3D<float>& loss_map_out,
    int loss_map_mode,
    float robust_edge_aware_quantile,
    float nms_falloff,
    const PerPixelGrads& grads_out,
    bool segment_and_ignore_mask
);
