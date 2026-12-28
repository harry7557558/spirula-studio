#pragma once

#include <array>
#include <memory>
#include <cstdint>

namespace spirula {
struct InstantWorld {
    float *xyz, *quats, *scales, *opacity, *dc, *sh;
};
struct InstantRefine {
    int start = 500, stop = INT32_MAX, lr_steps = 0;
    std::array<float,3> split_opacity = {.5f,.55f,15000.f};
    float min_opacity = .005f, min_split_opacity = .05f;
    float scale_lr = .02f, scale_end = .005f, dc_lr = .005f, opacity_lr = .025f;
    float rotation_lr = .0015f, sh_lr = .00025f;
    bool per_splat_bias = true;
    bool reg_rendered_only = true;
    int training_views = 0;
    float dead_epochs = 2.f, min_weight = .05f, max_dead_fraction = .02f;
    bool by_opacity = true, by_weight = true;
};
// Host arrays borrowed until initialization. Opacity is in logits, SH is coefficient-major RGB per splat.
struct InstantGaussianSeed {
    const float *quats = nullptr, *opacity = nullptr, *dc = nullptr, *sh = nullptr;
};
struct InstantOptions {
    int count, capacity, steps, degree;
    float extent;
    float scale_init, max_scale, screen_limit, screen_penalty;
    const float* initial_log_scales;
    const float* positions;
    const float* colors;
    uint64_t seed;
    // Training lens centres, borrowed only for initialization.
    const float* fisheye_centres = nullptr;
    int fisheye_count = 0;
    int refine_every = 100;
    float screen_clip_hardness = 1.5f;
    InstantRefine refine{};
    InstantGaussianSeed gaussians{};
    int rgb_views = 0;
    uint64_t rgb_cache_bytes = 0;
};
struct InstantLoss {
    float opacity, scale, ratio, shape, rank, rank3, quat, dc, sh;
    float mean_lr = -1.f;
    bool scale_agnostic = false;
    // Device values accumulated by auxiliary camera projections for this step.
    const float* radii = nullptr;
    float scale_lr = -1.f, rotation_lr = -1.f, opacity_lr = -1.f;
};
struct InstantFrame {
    float* rgb;
    float* transmission;
    float* depth;
};
struct InstantCore {
    virtual ~InstantCore() = default;
    // Null for pinhole, otherwise eight host coefficients per fisheye in ThinPrism order.
    virtual void cameras(int views, int w, int h, const float* view, const float* intrinsics,
                         const float* fisheye_coeffs = nullptr) = 0;
    virtual void views(const int32_t* ids, unsigned precompute, unsigned release,
                       int offset = 0, int total = 0) = 0;
    virtual void accumulate() = 0;
    virtual InstantWorld parameters() = 0;
    virtual void trim_for_checkpoint() = 0;
    virtual void snapshot(InstantWorld world) = 0;
    // A fused batch may borrow the FP32 SH snapshot until the optimizer finishes.
    virtual InstantFrame forward(int step, int degree, const void* target, int element_bytes,
                                 bool depth, bool alpha, float* sh_workspace = nullptr) = 0;
    virtual void rgb_loss(const void* pixels, int bytes, const uint8_t* target, float* gradient,
                          float l1, float l2, float ssim, float* metrics) = 0;
    virtual bool wants_error_map() const = 0;
    virtual void gradient(const float* rgb, const float* depth, const float* transmission,
                          const float* error_map = nullptr) = 0;
    virtual int update(InstantWorld gradients, const float* extra_opacity,
                       InstantLoss loss, InstantWorld world) = 0;
    virtual bool topology_changed() const = 0;
    // Camera records contain 16 view, 4 intrinsic and 8 distortion floats, then one int32 index per image.
    virtual bool stage_rgb(const uint8_t* host, uint8_t* device, const float* views,
                           const float* intrinsics, const float* distortion, float* cameras) = 0;
};
std::shared_ptr<InstantCore> make_instant_core(const InstantOptions& options, InstantWorld world);
}  // namespace spirula
