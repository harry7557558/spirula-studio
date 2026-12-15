// Vulkan implementations of the held-out scoring launch APIs
// (kernels/pixelwise/EvalScore.cuh). Device work: shaders/eval_score.slang.

#include <kernels/pixelwise/EvalScore.cuh>
#include <core/PixelFormat.h>
#include <core/Tensor.h>

#include "backend/vulkan/kernels/KernelCommon.h"

namespace {

// Mirrors EvalScoreParams in shaders/eval_score.slang.
struct EvalScoreParams {
    uint64_t cur, img, ref, mask, warp, partials, dst;
    int32_t H, W, Hm, Wm;
    uint32_t ref_fmt, has_mask;
    float lo, hi, center;
    uint32_t n;
    uint32_t wgs_per_row;
};
static_assert(sizeof(EvalScoreParams) == 7 * 8 + 11 * 4 + 4, "layout");

uint64_t ptr(const BufferView<3>& t) { return (uint64_t)t.data; }
template <typename Tensor> uint64_t ptr(const Tensor& t) { return (uint64_t)t.data_ptr(); }

EvalScoreParams base() {
    EvalScoreParams p{};
    p.cur = p.img = p.ref = p.mask = p.warp = p.partials = p.dst = vkk::or_fallback(nullptr);
    return p;
}

void set_mask(EvalScoreParams& p, const DeviceTensor2D<uint8_t>& mask, int64_t H, int64_t W) {
    if (ptr(mask) == 0) return;
    if (mask.size<0>() != H || mask.size<1>() != W)
        throw std::runtime_error("eval score: the mask must be [H, W] at the image's size");
    p.mask = ptr(mask);
    p.has_mask = 1;
}

void check_pixels(int64_t n) {
    if (n * 3 >= (int64_t)UINT32_MAX)
        throw std::runtime_error("eval score: a view of more than 1.4 billion pixels");
}

}  // namespace

void eval_mask_bit0(const DeviceTensor2D<uint8_t>& src, const DeviceTensor2D<uint8_t>& dst,
                    const DeviceVector<float>& counts) {
    const int H = (int)dst.size<0>(), W = (int)dst.size<1>();
    EvalScoreParams p = base();
    p.Hm = (int32_t)src.size<0>();
    p.Wm = (int32_t)src.size<1>();
    p.H = H;
    p.W = W;
    if (H <= 0 || W <= 0 || p.Hm <= 0 || p.Wm <= 0) return;
    check_pixels((int64_t)H * W);
    p.mask = ptr(src);
    p.dst = ptr(dst);
    p.partials = ptr(counts);
    p.n = (uint32_t)((int64_t)H * W);
    const int64_t groups = eval_score_groups(p.n);
    if (groups > 65535) throw std::runtime_error("eval score: grid dimension exceeds 65535");
    vkk::dispatch_ring("eval_score.eval_mask_bit0", {}, (uint32_t)groups, 1, 1, &p, sizeof(p));
}

void eval_clamp(const DeviceTensor2D<float3>& rgb) {
    const int64_t H = rgb.size<0>(), W = rgb.size<1>();
    check_pixels(H * W);
    EvalScoreParams p = base();
    p.cur = ptr(rgb);
    p.n = (uint32_t)(H * W * 3);
    if (p.n == 0) return;
    vkk::Fold f = vkk::fold_1d(p.n, kEvalScoreBlock);
    p.wgs_per_row = f.per_row;
    if (f.rows > 65535) throw std::runtime_error("eval score: grid dimension exceeds 65535");
    vkk::dispatch_ring("eval_score.eval_clamp", {}, f.per_row, f.rows, 1, &p, sizeof(p));
}

void eval_cc_sums(const DeviceTensor2D<float3>& cur, const DeviceTensor2D<float3>& img,
                  const BufferView<3>& ref, const DeviceTensor2D<uint8_t>& mask, float lo,
                  float hi, float center, const DeviceTensor3D<float>& partials) {
    const int64_t H = cur.size<0>(), W = cur.size<1>();
    check_pixels(H * W);
    EvalScoreParams p = base();
    p.cur = ptr(cur);
    p.img = ptr(img);
    p.ref = ptr(ref);
    p.ref_fmt = (uint32_t)pixel_format(ref);
    set_mask(p, mask, H, W);
    p.partials = ptr(partials);
    p.lo = lo;
    p.hi = hi;
    p.center = center;
    p.n = (uint32_t)(H * W);
    if (p.n == 0) return;
    const int64_t groups = eval_score_groups(p.n);
    if (groups > 65535) throw std::runtime_error("eval score: grid dimension exceeds 65535");
    vkk::dispatch_ring("eval_score.eval_cc_sums", {}, (uint32_t)groups, 3, 1, &p, sizeof(p));
}

void eval_cc_apply(const DeviceTensor2D<float3>& cur, const DeviceVector<float>& warp,
                   float center) {
    const int64_t H = cur.size<0>(), W = cur.size<1>();
    check_pixels(H * W);
    EvalScoreParams p = base();
    p.cur = ptr(cur);
    p.warp = ptr(warp);
    p.center = center;
    p.n = (uint32_t)(H * W);
    if (p.n == 0) return;
    vkk::Fold f = vkk::fold_1d(p.n, kEvalScoreBlock);
    p.wgs_per_row = f.per_row;
    if (f.rows > 65535) throw std::runtime_error("eval score: grid dimension exceeds 65535");
    vkk::dispatch_ring("eval_score.eval_cc_apply", {}, f.per_row, f.rows, 1, &p, sizeof(p));
}

void eval_diff_sums(const BufferView<3>& ref, const DeviceTensor2D<float3>& pred,
                    const DeviceTensor2D<uint8_t>& mask, const DeviceTensor2D<float>& partials) {
    const int64_t H = pred.size<0>(), W = pred.size<1>();
    check_pixels(H * W);
    EvalScoreParams p = base();
    p.cur = ptr(pred);
    p.ref = ptr(ref);
    p.ref_fmt = (uint32_t)pixel_format(ref);
    set_mask(p, mask, H, W);
    p.partials = ptr(partials);
    p.n = (uint32_t)(H * W);
    if (p.n == 0) return;
    const int64_t groups = eval_score_groups(p.n);
    if (groups > 65535) throw std::runtime_error("eval score: grid dimension exceeds 65535");
    vkk::dispatch_ring("eval_score.eval_diff_sums", {}, (uint32_t)groups, 1, 1, &p, sizeof(p));
}

void eval_ssim(const BufferView<3>& ref, const DeviceTensor2D<float3>& pred,
               const DeviceTensor2D<uint8_t>& mask, const DeviceVector<float>& partials) {
    const int64_t H = pred.size<0>(), W = pred.size<1>();
    if (H < 11 || W < 11) throw std::runtime_error("eval_ssim: image smaller than the 11x11 window");
    check_pixels(H * W);
    EvalScoreParams p = base();
    p.cur = ptr(pred);
    p.ref = ptr(ref);
    p.ref_fmt = (uint32_t)pixel_format(ref);
    set_mask(p, mask, H, W);
    p.partials = ptr(partials);
    p.H = (int32_t)H;
    p.W = (int32_t)W;
    const int64_t tx = (W + kEvalSsimTile - 1) / kEvalSsimTile, ty = (H + kEvalSsimTile - 1) / kEvalSsimTile;
    if (tx > 65535 || ty > 65535) throw std::runtime_error("eval score: grid dimension exceeds 65535");
    vkk::dispatch_ring("eval_score.eval_ssim", {}, (uint32_t)tx, (uint32_t)ty, 1, &p, sizeof(p));
}
