// Held-out view scoring on the device: the colour fit (sums on the device,
// 10x10 solves on the host), the alignment, and L1 / PSNR / SSIM, so a view's
// images stay on the GPU unless LPIPS or a PNG wants them. The host path,
// app/EvalMetrics.cpp, computes the same in double (docs: src/app/README.md).

#include "engine/Engine.h"
#include "engine/EngineCommon.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include "core/ColorFit.h"
#include "core/HalfFloat.h"
#include "core/PixelFormat.h"
#include "kernels/pixelwise/EvalScore.cuh"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace colorfit = spirula::colorfit;

namespace {

// Rows of the colour less this, so the float sums stay well conditioned: off
// the double fit by under 2e-5 a pixel where uncentred sums drift 1e-4.
constexpr float kCenter = 0.5f;

TorchTensorView rgb_view(uint64_t ptr, uint32_t elem, int64_t H, int64_t W) {
    return TorchTensorView(ptr, elem, {H, W, 3});
}

TorchTensorView mask_view(uint64_t ptr, int64_t H, int64_t W) {
    return ptr ? TorchTensorView(ptr, 1, {H, W}) : _tv_null();
}

// Read back every call, so one owned buffer serves each kind of sum in turn.
float* partials(size_t floats) {
    return (float*)DevicePool::global().acquire_dynamic(
        VramCategory::Other, "eng.eval_score.partials", std::max<size_t>(floats, 1) * sizeof(float));
}

std::vector<float> download_f32(uint64_t ptr, size_t n) {
    std::vector<float> h(n);
    backend::memcpy_sync(h.data(), (const void*)ptr, n * sizeof(float),
                         backend::MemcpyKind::DeviceToHost);
    return h;
}

// A ground-truth view in its stored format, as floats; uint8 as engine_copy_gt_rgb_to_host reads it.
std::vector<float> download_gt(uint64_t ptr, uint32_t elem, size_t n) {
    std::vector<float> out(n);
    if (elem == 4) {
        backend::memcpy_sync(out.data(), (const void*)ptr, n * sizeof(float),
                             backend::MemcpyKind::DeviceToHost);
    } else if (elem == 2) {
        std::vector<uint16_t> h(n);
        backend::memcpy_sync(h.data(), (const void*)ptr, n * 2, backend::MemcpyKind::DeviceToHost);
        const float* table = spirula::half_to_float_table();
        for (size_t i = 0; i < n; ++i) out[i] = table[h[i]];
    } else {
        std::vector<uint8_t> h(n);
        backend::memcpy_sync(h.data(), (const void*)ptr, n, backend::MemcpyKind::DeviceToHost);
        for (size_t i = 0; i < n; ++i) out[i] = (float)h[i] / 255.0f;
    }
    return out;
}

bool wants(const EngineScoreConfig& cfg, const char* prefix) {
    return std::find(cfg.variants.begin(), cfg.variants.end(), prefix) != cfg.variants.end();
}

bool aligns(const EngineScoreConfig& cfg) { return wants(cfg, "al_") || wants(cfg, "alcc_"); }

// The arena bytes engine_score_views carves for views of H x W.
size_t score_reserve(int64_t H, int64_t W, bool mask, const EngineScoreConfig& cfg) {
    const size_t img = (size_t)(H * W * 3) * sizeof(float);
    const bool align = aligns(cfg), fit = align || wants(cfg, "cc_");
    size_t bytes = mask ? DevicePool::arena_span({(size_t)(H * W)}) : 0;
    if (fit) bytes += DevicePool::arena_span({img});                    // cc
    if (fit && mask) bytes += DevicePool::arena_span({img});            // cc over the mask
    if (align) bytes += DevicePool::arena_span({img, img}) + _engine_calib_align_scratch(H, W);
    if (align && mask) bytes += DevicePool::arena_span({img});          // alcc over the mask
    return bytes;
}

}  // namespace

namespace {

// Float sums are good to ~1e-7 of their scale; a solve that leaves a column
// less of its norm than this (real views: 6e-4 to 3e-3) redoes them in double,
// as does a view of one or a few workgroups, whose sums never reach double.
constexpr double kFloatConditioning = 1e-5;
constexpr int64_t kFloatPixels = 16384;

// One iteration's sums for channel c on the host, in double, as the device forms them.
void host_sums(const std::vector<float>& cur, const std::vector<float>& img,
               const std::vector<float>& ref, const std::vector<uint8_t>& mask, int c, float eps,
               double* total) {
    constexpr colorfit::Monomials mt = colorfit::monomials();
    const int64_t n = (int64_t)cur.size() / 3;
    auto live = [&](float t) { return t >= eps && t <= 1.0f - eps; };
    std::fill(total, total + kEvalCcSums, 0.0);
    for (int64_t q = 0; q < n; ++q) {
        if ((!mask.empty() && !(mask[q] & 1)) || !live(img[q * 3 + c]) ||
            !live(cur[q * 3 + c]) || !live(ref[q * 3 + c]))
            continue;
        const double u = (double)cur[q * 3] - kCenter, v = (double)cur[q * 3 + 1] - kCenter,
                     w = (double)cur[q * 3 + 2] - kCenter;
        const double r[colorfit::kCols] = {u * u, u * v, u * w, v * v, v * w, w * w, u, v, w, 1.0};
        for (int m = 0; m < colorfit::kMonos; ++m) total[m] += r[mt.a[m]] * r[mt.b[m]];
        for (int j = 0; j < colorfit::kCols; ++j)
            total[colorfit::kMonos + j] += r[j] * (double)ref[q * 3 + c];
    }
}

}  // namespace

void engine_color_correct_device(TorchTensorView img, TorchTensorView ref, TorchTensorView mask,
                                 TorchTensorView out, int iters, float eps) {
    using colorfit::kCols;
    using colorfit::kMonos;
    const auto& s = std::get<2>(img);
    const int64_t n = s[0] * s[1];
    backend::memcpy_async((void*)std::get<0>(out), (const void*)std::get<0>(img),
                          (size_t)n * 3 * sizeof(float), backend::MemcpyKind::DeviceToDevice);
    const size_t groups = (size_t)eval_score_groups(n);
    float* sums = partials(3 * groups * kEvalCcSums);
    float* warp_dev = (float*)DevicePool::global().acquire_dynamic(
        VramCategory::Other, "eng.eval_score.warp", 3 * kCols * sizeof(float));
    const TorchTensorView sums_tv((uint64_t)sums, 4, {3, (int64_t)groups, kEvalCcSums});
    const TorchTensorView warp_tv((uint64_t)warp_dev, 4, {3 * kCols});
    // The fallback's host copies, fetched once per fit if it needs them.
    std::vector<float> h_img, h_ref;
    std::vector<uint8_t> h_mask;
    for (int it = 0; it < iters; ++it) {
        eval_cc_sums(out, img, ref, mask, eps, 1.0f - eps, kCenter, sums_tv);
        const std::vector<float> host = download_f32((uint64_t)sums, 3 * groups * kEvalCcSums);
        std::vector<float> h_cur;
        float warp[3 * kCols];
        for (int c = 0; c < 3; ++c) {
            // Channel-major: `groups` rows of 45 a channel, added up in double.
            double total[kEvalCcSums] = {};
            for (size_t g = 0; g < groups; ++g) {
                const float* row = host.data() + ((size_t)c * groups + g) * kEvalCcSums;
                for (int i = 0; i < kEvalCcSums; ++i) total[i] += row[i];
            }
            double w[kCols], conditioning = 0.0;
            bool solved = colorfit::solve_channel(total, total + kMonos, w, &conditioning);
            if (!solved || conditioning < kFloatConditioning || n < kFloatPixels) {
                if (h_cur.empty()) h_cur = download_f32(std::get<0>(out), (size_t)n * 3);
                if (h_img.empty()) {
                    h_img = download_f32(std::get<0>(img), (size_t)n * 3);
                    h_ref = download_gt(std::get<0>(ref), std::get<1>(ref), (size_t)n * 3);
                    if (std::get<0>(mask) != 0) {
                        h_mask.resize((size_t)n);
                        backend::memcpy_sync(h_mask.data(), (const void*)std::get<0>(mask),
                                             h_mask.size(), backend::MemcpyKind::DeviceToHost);
                    }
                }
                host_sums(h_cur, h_img, h_ref, h_mask, c, eps, total);
                solved = colorfit::solve_channel(total, total + kMonos, w);
            }
            if (!solved) colorfit::identity(c, kCenter, w);
            for (int i = 0; i < kCols; ++i) warp[i * 3 + c] = (float)w[i];
        }
        backend::memcpy_sync(warp_dev, warp, sizeof(warp), backend::MemcpyKind::HostToDevice);
        eval_cc_apply(out, warp_tv, kCenter);
    }
}

namespace {

// L1 / PSNR / SSIM of several images launched together and read back at once,
// so a view costs one wait on the device however many variants it scores.
struct MetricBatch {
    struct Job {
        TorchTensorView ref, pred, mask;
        EngineImageScores* out;
        size_t diff_at, ssim_at, groups, tiles;
    };
    std::vector<Job> jobs;
    size_t floats = 0;

    void add(TorchTensorView ref, TorchTensorView pred, TorchTensorView mask, EngineImageScores* out) {
        const auto& s = std::get<2>(pred);
        const size_t groups = (size_t)eval_score_groups(s[0] * s[1]);
        const size_t tiles = (size_t)eval_ssim_tiles(s[0], s[1]);
        jobs.push_back({ref, pred, mask, out, floats, floats + groups * 3, groups, tiles});
        floats += groups * 3 + tiles;
    }

    void run() {
        if (jobs.empty()) return;
        float* buf = partials(floats);
        for (const Job& j : jobs) {
            eval_diff_sums(j.ref, j.pred, j.mask,
                           TorchTensorView((uint64_t)(buf + j.diff_at), 4, {(int64_t)j.groups, 3}));
            eval_ssim(j.ref, j.pred, j.mask,
                      TorchTensorView((uint64_t)(buf + j.ssim_at), 4, {(int64_t)j.tiles}));
        }
        const std::vector<float> host = download_f32((uint64_t)buf, floats);
        for (const Job& j : jobs) {
            double l1 = 0.0, sq = 0.0, valid = 0.0, ssim = 0.0;
            for (size_t g = 0; g < j.groups; ++g) {
                l1 += host[j.diff_at + g * 3];
                sq += host[j.diff_at + g * 3 + 1];
                valid += host[j.diff_at + g * 3 + 2];
            }
            for (size_t t = 0; t < j.tiles; ++t) ssim += host[j.ssim_at + t];
            const double elems = std::max(valid * 3.0, 1.0), mse = sq / elems;
            j.out->l1 = (float)(l1 / elems);
            j.out->psnr = mse <= 0.0 ? std::numeric_limits<float>::infinity()
                                     : (float)(10.0 * std::log10(1.0 / mse));
            j.out->ssim = (float)(ssim / std::max(valid, 1.0) / 3.0);
        }
        jobs.clear();
        floats = 0;
    }
};

}  // namespace

EngineImageScores engine_image_scores_device(TorchTensorView ref, TorchTensorView pred,
                                             TorchTensorView mask) {
    EngineImageScores out;
    MetricBatch batch;
    batch.add(ref, pred, mask, &out);
    batch.run();
    return out;
}

size_t engine_score_extra_bytes(int64_t pixels, bool mask, const EngineScoreConfig& cfg) {
    // As a square view: the pyramid's levels scale with the pixels either way.
    const int64_t side = std::max<int64_t>(1, (int64_t)std::ceil(std::sqrt((double)pixels)));
    const size_t need = score_reserve(side, side, mask, cfg);
    const size_t cap = DevicePool::global().arenaStats().cap_bytes;
    return need > cap ? need - cap : 0;
}

std::vector<EngineScoredView> engine_score_views(const EngineScoreConfig& cfg) {
    auto& e = engine();
    const int64_t B = e.camera.num, H = e.camera.height, W = e.camera.width;
    const TorchTensorView render = _engine_image_view(std::get<0>(e.fwd.renders), e.fwd.rgb_fmt);
    const TorchTensorView gt = e.gt.rgb;
    const auto& gs = std::get<2>(gt);
    if (B <= 0 || e.fwd.rgb_fmt != PixelFormat::F32 || std::get<0>(render) == 0 ||
        gs.size() < 3 || gs[0] != B || gs[1] != H || gs[2] != W)
        throw std::runtime_error("engine_score_views: no float render with its ground truth staged");
    const auto& alpha = e.gt.alpha;
    const bool has_mask = e.gt.has_mask && alpha.data_ptr() != nullptr && alpha.size<0>() == B;
    const int64_t Hm = has_mask ? alpha.size<1>() : 0, Wm = has_mask ? alpha.size<2>() : 0;
    const bool align = aligns(cfg), fit = align || wants(cfg, "cc_");

    DevicePool& pool = DevicePool::global();
    pool.begin_phase(PoolPhase::Loss, score_reserve(H, W, has_mask, cfg));
    const size_t img_bytes = (size_t)(H * W * 3) * sizeof(float);
    auto buffer = [&](const char* key, size_t size) {
        return (uint64_t)pool.acquire_dynamic(VramCategory::Pixel, std::string("eng.eval_score.") + key,
                                              size, PoolPhase::Loss);
    };
    const uint64_t mask01 = has_mask ? buffer("mask", (size_t)(H * W)) : 0;
    const uint64_t cc = fit ? buffer("cc", img_bytes) : 0;
    const uint64_t cc_m = fit && has_mask ? buffer("cc_m", img_bytes) : 0;
    const uint64_t al = align ? buffer("al", img_bytes) : 0;
    const uint64_t alcc = align ? buffer("alcc", img_bytes) : 0;
    const uint64_t alcc_m = align && has_mask ? buffer("alcc_m", img_bytes) : 0;
    const uint32_t gt_elem = std::get<1>(gt);
    const auto* intrins = (const float4*)e.camera.intrins.data_ptr();

    std::vector<EngineScoredView> views((size_t)B);
    for (int64_t b = 0; b < B; ++b) {
        EngineScoredView& v = views[(size_t)b];
        v.H = (int)H;
        v.W = (int)W;
        const uint64_t pred = std::get<0>(render) + (uint64_t)(b * H * W * 3) * sizeof(float);
        const TorchTensorView pred_tv = rgb_view(pred, 4, H, W);
        const TorchTensorView ref = rgb_view(std::get<0>(gt) + (uint64_t)(b * H * W * 3) * gt_elem,
                                             gt_elem, H, W);
        eval_clamp(pred_tv);
        uint64_t m = 0;
        if (has_mask) {
            const size_t groups = (size_t)eval_score_groups(H * W);
            float* counts = partials(groups);
            eval_mask_bit0(TorchTensorView((uint64_t)alpha.data_ptr() + (uint64_t)(b * Hm * Wm), 1,
                                           {Hm, Wm}),
                           (int)H, (int)W, mask_view(mask01, H, W),
                           TorchTensorView((uint64_t)counts, 4, {(int64_t)groups}));
            double kept = 0.0;
            for (float c : download_f32((uint64_t)counts, groups)) kept += c;
            if (kept == 0.0) {
                v.skip = true;
                continue;
            }
            v.full_mask = kept == (double)(H * W);
            v.masked = !v.full_mask;
            if (v.masked) m = mask01;
        }
        const TorchTensorView mtv = mask_view(m, H, W);
        // The alignment's flow is fitted on the colour-corrected render, the
        // fit that leaves the mask out when the view has one.
        if (fit && (wants(cfg, "cc_") || (align && !m)))
            engine_color_correct_device(pred_tv, ref, _tv_null(), rgb_view(cc, 4, H, W));
        if (fit && m) engine_color_correct_device(pred_tv, ref, mtv, rgb_view(cc_m, 4, H, W));
        if (align) {
            const std::vector<int64_t> s4{1, H, W, 3};
            _engine_calib_align_device(
                TorchTensorView(m ? cc_m : cc, 4, s4), TorchTensorView(std::get<0>(ref), gt_elem, s4),
                TorchTensorView(pred, 4, s4),
                m ? TorchTensorView(m, 1, {1, H, W, 1}) : _tv_null(),
                TorchTensorView((uint64_t)(intrins + b), 4, {1, 4}), (int)H, (int)W,
                TorchTensorView(al, 4, s4));
            eval_clamp(rgb_view(al, 4, H, W));
            if (wants(cfg, "alcc_")) {
                engine_color_correct_device(rgb_view(al, 4, H, W), ref, _tv_null(),
                                            rgb_view(alcc, 4, H, W));
                if (m) engine_color_correct_device(rgb_view(al, 4, H, W), ref, mtv,
                                                   rgb_view(alcc_m, 4, H, W));
            }
        }
        MetricBatch batch;
        v.variants.reserve(cfg.variants.size());
        for (const std::string& prefix : cfg.variants) {
            uint64_t whole = pred, masked = pred;
            if (prefix == "cc_") whole = cc, masked = cc_m;
            else if (prefix == "al_") whole = masked = al;
            else if (prefix == "alcc_") whole = alcc, masked = alcc_m;
            else if (!prefix.empty()) continue;
            v.variants.push_back({prefix, {}, {}});
            EngineScoredView::Variant& var = v.variants.back();
            batch.add(ref, rgb_view(whole, 4, H, W), _tv_null(), &var.whole);
            if (m) batch.add(ref, rgb_view(masked, 4, H, W), mtv, &var.masked);
        }
        batch.run();
        if (cfg.images) {
            const size_t n3 = (size_t)(H * W * 3);
            v.pred = download_f32(pred, n3);
            if (align) v.al = download_f32(al, n3);
            v.gt = download_gt(std::get<0>(ref), gt_elem, n3);
            if (has_mask) {
                v.mask.resize((size_t)(H * W));
                backend::memcpy_sync(v.mask.data(), (const void*)mask01, v.mask.size(),
                                     backend::MemcpyKind::DeviceToHost);
            }
        }
    }
    return views;
}
