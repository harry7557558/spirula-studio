// A split-batch step must train a skybox on every photo, as the same batch does unsplit.
#include "engine/Engine.h"
#include "engine/EngineState.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace {
constexpr int kCells = 32, kWidth = 40, kHeight = 32, kBatch = 3;

template <size_t R>
BufferView<(int)R> view(const void* p, const int64_t (&shape)[R]) {
    return BufferView<(int)R>(p, 4, shape);
}

enum class Mode { Whole, Split, Mixed };

// The skybox's gradient, as Adam's first moment holds it after one step of
// three cameras that look different ways.
std::vector<float> gradient(Mode mode, bool sh) {
    engine_reset();
    constexpr int n = 4;
    std::vector<float> means, quats, scales, opacities(n, 0.0f), dc(n * 3, 0.1f), rest(n * 9, 0);
    for (int i = 0; i < n; i++) {
        means.insert(means.end(), {0.5f * i - 0.75f, 0.0f, 3.0f});
        quats.insert(quats.end(), {1, 0, 0, 0});
        scales.insert(scales.end(), {-1.4f, -1.2f, -1.6f});
    }
    set_data_3dgs(n, view(means.data(), {n, 3}), view(quats.data(), {n, 4}),
        view(scales.data(), {n, 3}), view(opacities.data(), {n, 1}), view(dc.data(), {n, 3}),
        view(rest.data(), {n, 3, 3}), 0);
    if (sh) engine_init_background_sh(2, 0, false);
    else engine_init_background_sv(kCells, 1, 0, false);

    EngineStepConfig cfg{};
    cfg.optim.split_batch = mode != Mode::Whole;
    cfg.optim.use_fused_proj_bwd_optim = false;
    cfg.optim.keep_fp32_geometry_grad = true;
    cfg.optim.sh_value_bits = 32;
    cfg.optim.sh_optim_bits = 32;
    cfg.optim.non_sh_optim_bits = 32;
    cfg.loss.weights[(int)LossWeightIndex::RgbSupL1] = 1.0f;
    cfg.background.lr_dc = cfg.background.lr_sh = 0.001f;
    cfg.background.lr_sv_color = cfg.background.lr_sv_site = cfg.background.lr_sv_sharpness = 0.001f;
    cfg.densify.refine_start_iter = 10000;
    cfg.densify.refine_every = 100;
    cfg.densify.max_screen_size = std::numeric_limits<float>::infinity();
    cfg.densify.max_world_size = std::numeric_limits<float>::infinity();

    std::vector<float> cameras, intrinsics, distortion(kBatch * kCameraDistortionParams, 0);
    std::vector<float> rgb((size_t)kBatch * kHeight * kWidth * 3);
    for (int b = 0; b < kBatch; b++) {
        const float c = std::cos(2.0f * b), s = std::sin(2.0f * b);
        cameras.insert(cameras.end(), {c,0,s,0, 0,1,0,0, -s,0,c,0, 0,0,0,1});
        intrinsics.insert(intrinsics.end(), {40, 40, 20, 16});
        for (int i = 0; i < kHeight * kWidth * 3; i++)
            rgb[(size_t)b * kHeight * kWidth * 3 + i] = 0.5f + 0.4f * std::sin(0.01f * i * (b + 1) + b);
    }
    const BufferView<4> empty;
    auto part = [&](int first, int count) {
        HeteroSubBatch sub;
        sub.width = kWidth; sub.height = kHeight; sub.num = count;
        sub.camera_model = "PINHOLE"; sub.distortion = "NONE";
        sub.viewmats = view(cameras.data() + first * 16, {count, 4, 4});
        sub.intrins = view(intrinsics.data() + first * 4, {count, 4});
        sub.dist_coeffs = view(distortion.data() + first * kCameraDistortionParams,
                               {count, kCameraDistortionParams});
        sub.gt_rgb = view(rgb.data() + (size_t)first * kHeight * kWidth * 3,
                          {count, kHeight, kWidth, 3});
        sub.gt_depth = sub.gt_normal = sub.gt_alpha = empty;
        return sub;
    };
    const HeteroSubBatch all = part(0, kBatch);
    if (mode == Mode::Mixed)
        engine_train_step_hetero(1, 100, "3dgs", 0, false, {part(0, 2), part(2, 1)}, cfg);
    else
        engine_train_step(1, 100, "3dgs", 0, false, kWidth, kHeight, "PINHOLE", "NONE",
            all.viewmats, all.intrins, all.dist_coeffs, all.gt_rgb, empty, empty, empty,
            all.bilagrid_cam_indices, cfg);
    backend::device_synchronize();
    const auto& bg = engine().background;
    const float* from = sh ? (const float*)bg.sh_g1.data_ptr() : bg.sv_g1.data_ptr();
    std::vector<float> g((size_t)(sh ? bg.sh_g1.size() * 3 : bg.sv_g1.size()));
    backend::memcpy_sync(g.data(), from, g.size() * sizeof(float), backend::MemcpyKind::DeviceToHost);
    return g;
}

bool run(Mode mode, bool sh) {
    const std::vector<float> whole = gradient(Mode::Whole, sh), split = gradient(mode, sh);
    double size = 0, apart = 0;
    for (size_t i = 0; i < whole.size(); i++) {
        size += (double)whole[i] * whole[i];
        apart += ((double)whole[i] - split[i]) * ((double)whole[i] - split[i]);
    }
    const double relative = std::sqrt(apart / size);
    const bool ok = size > 0 && relative < 1e-3;
    std::printf("%s %s %s: gradient %.3g, %.2g of it off unsplit\n", ok ? "ok" : "FAIL",
                mode == Mode::Split ? "split" : "mixed", sh ? "sh" : "sv", std::sqrt(size), relative);
    return ok;
}
}  // namespace

int main() {
    bool ok = true;
    for (Mode mode : {Mode::Split, Mode::Mixed}) {
        ok &= run(mode, false);
        ok &= run(mode, true);
    }
    engine_reset();
    if (const char* error = backend::last_error()) { std::fprintf(stderr, "%s\n", error); ok = false; }
    return ok ? 0 : 1;
}
