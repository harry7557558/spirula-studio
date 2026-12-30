// Where the calibration warp runs off the photo there is no ground truth: the
// loss must ignore the strip in every mask mode, never read it as "should be
// empty", and the compare view must mark it, masks or not.

#include <engine/Engine.h>
#include <engine/EngineInternal.h>
#include <engine/EngineState.h>

#include <cstdio>
#include <limits>
#include <random>
#include <vector>

using backend::MemcpyKind;

namespace {

constexpr int H = 48, W = 64, kShift = 6;   // the warp samples kShift px to the right
constexpr int64_t N = 2000;
int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-66s %s\n", what, ok ? "ok" : "FAILED");
    g_failures += !ok;
}

template <size_t R>
BufferView<(int)R> view(const void* p, uint32_t elem, const int64_t (&shape)[R]) {
    return BufferView<(int)R>(p, elem, shape);
}

std::vector<uint8_t> shown_mask() {
    const auto& a = engine().gt.alpha;
    std::vector<uint8_t> m((size_t)a.numel());
    if (!m.empty()) backend::memcpy_sync(m.data(), a.data_ptr(), m.size(), MemcpyKind::DeviceToHost);
    return m;
}

// `inside` where the shifted photo has a sample, 0 in the strip.
bool strip_is_cut(const std::vector<uint8_t>& m, uint8_t inside) {
    if (m.size() != (size_t)H * W) return false;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            if (m[(size_t)y * W + x] != (x + kShift <= W - 1 ? inside : 0)) return false;
    return true;
}

}  // namespace

int main() {
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> u(0.0f, 1.0f);
    std::vector<float> means, quats, scales, opac, dc;
    for (int64_t i = 0; i < N; ++i) {
        means.insert(means.end(), {4 * u(rng) - 2, 4 * u(rng) - 2, u(rng)});
        quats.insert(quats.end(), {1.0f, 0.0f, 0.0f, 0.0f});
        scales.insert(scales.end(), {-2.5f, -2.5f, -2.5f});
        opac.push_back(0.0f);
        for (int c = 0; c < 3; ++c) dc.push_back(u(rng));
    }
    const std::vector<float> sh((size_t)N * 15 * 3, 0.0f);
    set_data_3dgs(N, view(means.data(), 4, {N, 3}), view(quats.data(), 4, {N, 4}),
                  view(scales.data(), 4, {N, 3}), view(opac.data(), 4, {N, 1}),
                  view(dc.data(), 4, {N, 3}), view(sh.data(), 4, {N, 15, 3}), 0);

    EngineStepConfig cfg{};
    cfg.loss.weights[(int)LossWeightIndex::RgbSupL1] = 0.8f;
    cfg.loss.weights[(int)LossWeightIndex::AlphaSup] = 0.5f;
    cfg.loss.weights[(int)LossWeightIndex::AlphaSupUnder] = 0.5f;
    cfg.loss.w_ssim = 0.2f;
    cfg.loss.num_loss_scales = 2;
    cfg.loss.compute_loss_map = true;
    cfg.loss.loss_map_mode = 1;  // LossFull
    cfg.optim.sh_value_bits = 32;
    cfg.densify.refine_start_iter = cfg.densify.refine_every = 1 << 20;
    cfg.densify.max_screen_size = cfg.densify.max_world_size =
        std::numeric_limits<float>::infinity();

    const std::vector<float> vm = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 3, 0, 0, 0, 1};
    const std::vector<float> intr = {60, 60, W * 0.5f, H * 0.5f};
    const std::vector<float> dist((size_t)kCameraDistortionParams, 0.0f);
    std::vector<uint8_t> rgb((size_t)H * W * 3);
    for (auto& v : rgb) v = (uint8_t)(255 * u(rng));

    CalibWarpConfig warp;
    warp.grid = 5;
    warp.start_step = 0;
    warp.step = 0.0f;   // the planted table stays
    engine_init_calib_warp(1, warp);
    std::vector<float> table;
    for (int k = 0; k < warp.grid * warp.grid; ++k)
        table.insert(table.end(), {1000.0f * kShift / 60.0f, 0.0f});
    backend::memcpy_sync(engine().calib_warp.params.data_ptr(), table.data(),
                         table.size() * sizeof(float), MemcpyKind::HostToDevice);

    int step = 1;
    auto train = [&](const std::vector<uint8_t>& mask) {
        std::map<std::string, float> losses;
        for (int i = 0; i < 2; ++i, ++step)   // the scalars are read one step behind
            losses = engine_train_step(
                step, 100, "3dgs", 0, false, W, H, "PINHOLE", "NONE", view(vm.data(), 4, {1, 4, 4}),
                view(intr.data(), 4, {1, 4}), view(dist.data(), 4, {1, kCameraDistortionParams}),
                view(rgb.data(), 1, {1, H, W, 3}), {}, {},
                mask.empty() ? BufferView<4>{} : view(mask.data(), 1, {1, H, W, 1}), {}, cfg);
        return losses;
    };

    // Everything kept: nothing is labelled empty, so only a strip read as
    // empty could add to the pull towards transparent.
    cfg.loss.weights[(int)LossWeightIndex::AlphaSupUnder] = 0.0f;
    const float pull = train(std::vector<uint8_t>((size_t)H * W, 1))["alpha_loss"];
    check(pull == 0.0f, "cut-out: the strip is not trained towards empty");
    cfg.loss.weights[(int)LossWeightIndex::AlphaSupUnder] = 0.5f;

    train(std::vector<uint8_t>((size_t)H * W, 1));
    _engine_calib_warp_preview();
    check(strip_is_cut(shown_mask(), 1), "kept image: the compare view's mask is 0 in the strip");
    std::vector<float> map((size_t)H * W);
    engine_preview_loss_map(cfg.loss, map.data());
    bool strip_zero = true, inside_scored = false;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float v = map[(size_t)y * W + x];
            if (x + kShift > W - 1) strip_zero &= v == 0.0f;
            else inside_scored |= v > 0.0f;
        }
    check(strip_zero && inside_scored, "no loss term lands in the strip");

    train(std::vector<uint8_t>((size_t)H * W, 2));
    _engine_calib_warp_preview();
    check(strip_is_cut(shown_mask(), 2), "segmented image: the strip is ignored, not segment");

    train({});
    check(engine().gt.alpha.data_ptr() == nullptr, "no masks: a training step makes none");
    _engine_calib_warp_preview();
    check(strip_is_cut(shown_mask(), 1), "no masks: the compare view still marks the strip");

    std::printf("%s\n", g_failures ? "FAILED" : "all ok");
    return g_failures != 0;
}
