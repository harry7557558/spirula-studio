// Device scoring (engine/EngineEvalScore.cpp, kernels/pixelwise/EvalScore.cuh)
// against the host reference, app/EvalMetrics.cpp: the colour fit, L1 / PSNR /
// SSIM, masked and not, a uint8 reference as the staged ground truth is, and
// the mask resample. `./eval_score_parity bench W H` times one view's scoring.

#include <kernels/pixelwise/EvalScore.cuh>
#include "app/EvalMetrics.h"
#include "engine/Engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

using backend::MemcpyKind;

namespace {

int failures = 0;

void check(bool ok, const char* what, double got, double want, double tol) {
    std::printf("%-34s got %.8g want %.8g (|d| %.2e, tol %.0e)%s\n", what, got, want,
                std::abs(got - want), tol, ok ? "" : "  FAIL");
    if (!ok) ++failures;
}

void close(const char* what, double got, double want, double tol) {
    const bool ok = std::abs(got - want) <= tol || (std::isinf(got) && std::isinf(want));
    check(ok, what, got, want, tol);
}

template <typename T>
T* upload(const std::vector<T>& host) {
    T* d = (T*)backend::device_malloc(((host.size() * sizeof(T) + 15) / 16) * 16);
    backend::memcpy_sync(d, host.data(), host.size() * sizeof(T), MemcpyKind::HostToDevice);
    return d;
}

template <typename T>
std::vector<T> download(const T* d, size_t n) {
    std::vector<T> h(n);
    backend::memcpy_sync(h.data(), d, n * sizeof(T), MemcpyKind::DeviceToHost);
    return h;
}

TorchTensorView rgb(const void* p, int H, int W, uint32_t esize = 4) {
    return TorchTensorView((uint64_t)p, esize, {(int64_t)H, (int64_t)W, 3});
}

// A smooth photo-like image, a render of it off in colour and noise, some of
// both saturated, and an 8-bit copy of the photo.
struct Views {
    int H, W;
    std::vector<float> gt, pred;
    std::vector<uint8_t> gt8, mask;
};

Views make(int H, int W, uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> n(-0.04f, 0.04f);
    Views v{H, W, {}, {}, {}, {}};
    v.gt.resize((size_t)H * W * 3);
    v.pred.resize(v.gt.size());
    v.gt8.resize(v.gt.size());
    v.mask.resize((size_t)H * W);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const size_t p = (size_t)y * W + x;
            for (int c = 0; c < 3; ++c) {
                float g = 0.5f + 0.45f * std::sin(0.031f * x + 0.017f * y + 1.7f * c) *
                                     std::cos(0.023f * y - 0.011f * x + c);
                if ((x / 40 + y / 30) % 7 == 0) g = c == 1 ? 1.0f : g;   // saturated patches
                const uint8_t q = (uint8_t)std::lround(std::min(std::max(g, 0.0f), 1.0f) * 255.0f);
                v.gt8[3 * p + c] = q;
                v.gt[3 * p + c] = (float)q / 255.0f;
                const float r = 0.85f * v.gt[3 * p + c] * v.gt[3 * p + c] + 0.1f + 0.05f * c + n(rng);
                v.pred[3 * p + c] = std::min(std::max(r, 0.0f), 1.0f);
            }
            const float u = (x - 0.45f * W) / (0.4f * W), w = (y - 0.55f * H) / (0.45f * H);
            v.mask[p] = (u * u + w * w < 1.0f && (x % 23) != 0) ? 1 : 0;
        }
    return v;
}

void scores(const Views& v, bool masked) {
    const int H = v.H, W = v.W;
    const int64_t n = (int64_t)H * W * 3;
    const uint8_t* m = masked ? v.mask.data() : nullptr;
    uint8_t* gt8 = upload(v.gt8);
    float* pred = upload(v.pred);
    uint8_t* mask = upload(v.mask);
    const TorchTensorView mtv =
        masked ? TorchTensorView((uint64_t)mask, 1, {(int64_t)H, (int64_t)W}) : TorchTensorView(0, 0, {});
    const EngineImageScores d = engine_image_scores_device(rgb(gt8, H, W, 1), rgb(pred, H, W), mtv);
    std::string tag = masked ? "masked " : "";
    close((tag + "l1").c_str(), d.l1, spirula::image_l1(v.gt.data(), v.pred.data(), n, m, 3), 2e-6);
    close((tag + "psnr").c_str(), d.psnr, spirula::image_psnr(v.gt.data(), v.pred.data(), n, m, 3), 2e-4);
    close((tag + "ssim").c_str(), d.ssim, spirula::image_ssim(v.gt.data(), v.pred.data(), H, W, 3, m), 2e-5);

    // The colour fit: every pixel close, and the PSNR it scores the same.
    std::vector<float> host;
    spirula::color_correct_into(v.pred.data(), v.gt.data(), (int64_t)H * W, 3, host, 5,
                                0.5f / 255.0f, m);
    float* out = (float*)backend::device_malloc(n * sizeof(float));
    engine_color_correct_device(rgb(pred, H, W), rgb(gt8, H, W, 1), mtv, rgb(out, H, W));
    const std::vector<float> dev = download(out, (size_t)n);
    double worst = 0.0;
    for (int64_t i = 0; i < n; ++i)
        if (!m || m[i / 3]) worst = std::max(worst, (double)std::abs(dev[i] - host[i]));
    close((tag + "cc max |diff|").c_str(), worst, 0.0, 1e-4);
    close((tag + "cc psnr").c_str(), spirula::image_psnr(v.gt.data(), dev.data(), n, m, 3),
          spirula::image_psnr(v.gt.data(), host.data(), n, m, 3), 1e-4);
    for (void* p : {(void*)gt8, (void*)pred, (void*)mask, (void*)out}) backend::device_free(p);
}

// A class-coded mask at another size, taken to bit 0 at the render's.
void mask_resample(int H, int W, int Hm, int Wm) {
    std::vector<uint8_t> src((size_t)Hm * Wm);
    for (size_t i = 0; i < src.size(); ++i) src[i] = (uint8_t)((i * 7 + i / 13) % 4);
    std::vector<uint8_t> want((size_t)H * W);
    double kept = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int64_t sy = std::min((int64_t)(2 * y + 1) * Hm / (2 * H), (int64_t)Hm - 1);
            const int64_t sx = std::min((int64_t)(2 * x + 1) * Wm / (2 * W), (int64_t)Wm - 1);
            want[(size_t)y * W + x] = src[(size_t)(sy * Wm + sx)] & 1;
            kept += want[(size_t)y * W + x];
        }
    uint8_t* s = upload(src);
    uint8_t* d = (uint8_t*)backend::device_malloc(((size_t)H * W + 15) / 16 * 16);
    const int64_t groups = eval_score_groups((int64_t)H * W);
    float* counts = (float*)backend::device_malloc(groups * sizeof(float));
    eval_mask_bit0(TorchTensorView((uint64_t)s, 1, {(int64_t)Hm, (int64_t)Wm}), H, W,
                   TorchTensorView((uint64_t)d, 1, {(int64_t)H, (int64_t)W}),
                   TorchTensorView((uint64_t)counts, 4, {groups}));
    const std::vector<uint8_t> got = download(d, (size_t)H * W);
    double total = 0;
    for (float c : download(counts, (size_t)groups)) total += c;
    int wrong = 0;
    for (size_t i = 0; i < got.size(); ++i) wrong += got[i] != want[i];
    close("mask pixels differing", wrong, 0, 0);
    close("mask kept", total, kept, 0);
    for (void* p : {(void*)s, (void*)d, (void*)counts}) backend::device_free(p);
}

int bench(int W, int H) {
    const Views v = make(H, W, 3);
    uint8_t* gt8 = upload(v.gt8);
    float* pred = upload(v.pred);
    float* out = (float*)backend::device_malloc((size_t)H * W * 3 * sizeof(float));
    const TorchTensorView none(0, 0, {});
    for (int rep = 0; rep < 4; ++rep) {
        backend::device_synchronize();
        auto t0 = std::chrono::steady_clock::now();
        engine_color_correct_device(rgb(pred, H, W), rgb(gt8, H, W, 1), none, rgb(out, H, W));
        backend::device_synchronize();
        auto t1 = std::chrono::steady_clock::now();
        const EngineImageScores s = engine_image_scores_device(rgb(gt8, H, W, 1), rgb(out, H, W), none);
        backend::device_synchronize();
        auto t2 = std::chrono::steady_clock::now();
        std::printf("%dx%d: cc fit %.2f ms, l1/psnr/ssim %.2f ms (psnr %.3f)\n", W, H,
                    std::chrono::duration<double, std::milli>(t1 - t0).count(),
                    std::chrono::duration<double, std::milli>(t2 - t1).count(), s.psnr);
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "bench")
        return bench(argc > 2 ? std::atoi(argv[2]) : 1920, argc > 3 ? std::atoi(argv[3]) : 1080);
    std::vector<std::pair<int, int>> sizes{{217, 301}, {64, 4100}, {48, 64}, {11, 11}};
    if (argc > 2) sizes = {{std::atoi(argv[1]), std::atoi(argv[2])}};
    for (auto [H, W] : sizes) {
        std::printf("== %dx%d\n", W, H);
        const Views v = make(H, W, (uint32_t)(H * 31 + W));
        scores(v, false);
        scores(v, true);
    }
    mask_resample(217, 301, 100, 151);
    mask_resample(300, 200, 600, 400);
    mask_resample(97, 131, 97, 131);
    if (failures) {
        std::printf("eval_score_parity: %d FAILED\n", failures);
        return 1;
    }
    std::puts("eval_score_parity: OK");
    return 0;
}
