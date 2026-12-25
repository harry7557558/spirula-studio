// A run that leaves FPBO keeps its SH and their Adam state: engine_leave_fused_path
// decodes to what FPBO's layout held, takes no second copy on the device, and a
// step of two images follows.
#include "engine/Engine.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

template <size_t R>
BufferView<(int)R> view(const std::vector<float>& d, const int64_t (&s)[R]) {
    return BufferView<(int)R>(d.data(), 4, s);
}

struct Decoded { std::vector<float> v, range; };   // per cell, and its block's span

template <class T>
std::vector<T> host(const T* device, int64_t n) {
    std::vector<T> out((size_t)n);
    backend::memcpy_sync(out.data(), device, out.size() * sizeof(T), backend::MemcpyKind::DeviceToHost);
    return out;
}

template <class Store>
Decoded decode_value(const Store& q, int64_t N, int K, bool fpbo) {
    const auto packed = host(q.packed_ptr(), q.packed_bytes());
    const auto bounds = host(q.bounds_ptr(), q.n_bounds);
    const ShQuantAddr a = sh_quant_addr((uint32_t)K, fpbo ? 0 : 256);
    Decoded d;
    for (int64_t i = 0; i < N; i++)
        for (int c = 0; c < 3 * K; c++) {
            const int64_t cell = a.cell(a.base(i), c);
            const float2 b = bounds[(size_t)(cell / a.bounds_stride)];
            d.v.push_back(Store::decode_v(packed.data(), cell, b));
            d.range.push_back(b.y - b.x);
        }
    return d;
}

// (u, log_s), one after the other.
Decoded decode_adam(const QuantizedAdamState<8, 256>& q, int64_t N, int K, bool fpbo) {
    const auto packed = host(q.packed_ptr(), q.packed_bytes());
    const auto bounds = host(q.bounds_ptr(), q.n_bounds);
    const ShQuantAddr a = sh_quant_addr((uint32_t)K, fpbo ? 0 : 256);
    Decoded d;
    for (int64_t i = 0; i < N; i++)
        for (int c = 0; c < 3 * K; c++) {
            const int64_t cell = a.cell(a.base(i), c);
            const float4 b = bounds[(size_t)(cell / a.bounds_stride)];
            const float2 us = QuantizedAdamState<8, 256>::decode_us(packed.data(), cell, b);
            d.v.insert(d.v.end(), {us.x, us.y});
            d.range.insert(d.range.end(), {b.y - b.x, b.w - b.z});
        }
    return d;
}

// Half a code of the new layout, whose blocks span no more than the old.
double worst(const Decoded& a, const Decoded& b, double levels) {
    double w = 0.0;
    for (size_t i = 0; i < a.v.size(); i++)
        w = std::max(w, std::fabs((double)a.v[i] - b.v[i]) /
                            (0.5 * b.range[i] / levels + 1e-6 * (std::fabs(a.v[i]) + 1.0)));
    return w;
}

void run(int64_t n, int degree, int value_bits, const char* primitive) {
    engine_reset();
    const int K = (degree + 1) * (degree + 1) - 1;
    std::mt19937 rng(7);
    std::normal_distribution<float> g(0.f, 0.3f);
    std::vector<float> means, quats, scales, op((size_t)n, 0.5f), dc, sh((size_t)(n * K * 3));
    for (int64_t i = 0; i < n; i++) {
        means.insert(means.end(), {g(rng), g(rng), 3.0f + g(rng)});
        quats.insert(quats.end(), {1, 0, 0, 0});
        scales.insert(scales.end(), {-3.5f, -3.5f, -3.5f});
        dc.insert(dc.end(), {g(rng), g(rng), g(rng)});
    }
    for (auto& v : sh) v = g(rng);
    set_data_3dgs(n, view(means, {n, 3}), view(quats, {n, 4}), view(scales, {n, 3}), view(op, {n, 1}),
                  view(dc, {n, 3}), view(sh, {n, K, 3}), 0);

    constexpr int W = 64, H = 48, V = 2;
    EngineStepConfig cfg{};
    cfg.optim.quantization_level = value_bits == 32 ? 0 : 1;
    cfg.optim.sh_value_bits = value_bits;
    cfg.optim.sh_optim_bits = value_bits == 32 ? 32 : 8;
    cfg.optim.non_sh_optim_bits = value_bits == 32 ? 32 : 16;
    cfg.optim.lr_features_sh = 1e-3f;
    cfg.optim.lr_features_dc = 1e-3f;
    cfg.loss.weights[(int)LossWeightIndex::RgbSupL1] = 1.0f;
    cfg.densify.refine_start_iter = 10000;
    cfg.densify.refine_every = 100;
    cfg.densify.max_screen_size = cfg.densify.max_world_size = std::numeric_limits<float>::infinity();
    std::vector<float> cams, intr, dist((size_t)V * kCameraDistortionParams, 0.0f), rgb;
    for (int c = 0; c < V; c++) {
        cams.insert(cams.end(), {1,0,0,0.1f * c, 0,1,0,0, 0,0,1,0, 0,0,0,1});
        intr.insert(intr.end(), {60, 60, W / 2, H / 2});
    }
    for (int i = 0; i < V * W * H * 3; i++) rgb.push_back(0.5f + 0.5f * std::sin(0.01f * (float)i));
    const BufferView<4> none;
    auto step = [&](int s, int images, bool fused) {
        cfg.optim.use_fused_proj_bwd_optim = fused;
        cfg.optim.split_batch = !fused;
        const int64_t B = images;
        auto args = [&](auto&& fn) {
            return fn(s, 100, primitive, degree, false, W, H, "PINHOLE", "NONE", view(cams, {B, 4, 4}),
                      view(intr, {B, 4}), view(dist, {B, kCameraDistortionParams}),
                      view(rgb, {B, H, W, 3}), none, none, none, BufferView<1>(), cfg);
        };
        return args([](auto&&... a) { return engine_train_step(a...); });
    };
    for (int s = 1; s <= 4; s++) step(s, 1, true);
    backend::device_synchronize();
    require(engine().optim.fused_state_active, "did not start on FPBO");

    auto& w = engine().world;
    auto& o = engine().optim;
    const int64_t N = engine().max_num_splats;
    auto value = [&](bool fpbo) {
        return value_bits == 16 ? decode_value(fpbo ? w.features_sh_quant16_fpbo : w.features_sh_quant16, N, K, fpbo)
                                : decode_value(fpbo ? w.features_sh_quant8_fpbo : w.features_sh_quant8, N, K, fpbo);
    };
    const bool packed = value_bits != 32;
    Decoded v0, a0;
    if (packed) { v0 = value(true); a0 = decode_adam(o.sh_quant_state_fpbo, N, K, true); }
    const std::vector<float> rows0 =
        packed ? std::vector<float>() : host((const float*)w.features_sh.data_ptr(), N * K * 3);
    const size_t before = DevicePool::global().totalAllocBytes();
    backend::memory_peak_reset();
    const uint64_t held = backend::memory_usage().process_bytes;
    engine_leave_fused_path();
    const size_t after = DevicePool::global().totalAllocBytes();
    const uint64_t peak = backend::memory_usage().process_peak_bytes;
    require(!engine().optim.fused_state_active, "still on FPBO");
    double value_error = 0.0, adam_error = 0.0;
    if (packed) {
        value_error = worst(v0, value(false), value_bits == 16 ? 65535.0 : 255.0);
        adam_error = worst(a0, decode_adam(o.sh_quant_state, N, K, false), 255.0);
        const auto moved = std::any_of(a0.v.begin(), a0.v.end(), [](float x) { return x != 0.0f; });
        require(moved, "the Adam state was still empty: nothing was tested");
        const size_t bounds = (size_t)((N * K * 3 + 255) / 256) * (sizeof(float2) + sizeof(float4));
        require(after <= before + bounds, "a second copy stayed on the device");
        if (N > 100000)   // small stores hide in the allocator's own granularity
            require(peak <= held + bounds + (4 << 20), "the switch peaked " +
                    std::to_string((peak - held) >> 20) + " MiB over what was held");
    } else {
        require(host((const float*)w.features_sh.data_ptr(), N * K * 3) == rows0, "fp32 rows changed");
    }
    require(value_error <= 1.01 && adam_error <= 1.01, "the SH or their Adam state changed");

    for (int s = 5; s <= 7; s++) step(s, 2, false);
    backend::device_synchronize();
    require(!engine().optim.fused_state_active, "went back to FPBO");
    float drift = 0.0f;
    if (packed) {
        const Decoded v1 = value(false);
        for (size_t i = 0; i < v0.v.size(); i++) drift = std::max(drift, std::fabs(v1.v[i] - v0.v[i]));
    } else {
        const auto rows1 = host((const float*)w.features_sh.data_ptr(), N * K * 3);
        for (size_t i = 0; i < rows1.size(); i++) drift = std::max(drift, std::fabs(rows1[i] - rows0[i]));
    }
    require(std::isfinite(drift) && drift > 0.0f && drift < 0.05f,
            "two-image steps after the switch moved the SH by " + std::to_string(drift));
    std::printf("ok %s n=%lld degree=%d value_bits=%d: value %.2f, adam %.2f of half a code; drift %.4f\n",
                primitive, (long long)n, degree, value_bits, value_error, adam_error, drift);
}
}  // namespace

int main() try {
    run(1000, 3, 16, "3dgs");     // a tail block, an odd cell count
    run(20000, 2, 16, "mip");     // even
    run(200000, 3, 16, "3dgs");   // more than one 32 MiB run
    run(777, 1, 8, "3dgs");
    run(1000, 3, 16, "3dgut");
    run(1000, 3, 32, "3dgs");
    engine_reset();
    if (const char* e = backend::last_error()) throw std::runtime_error(e);
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "fused_to_split: %s\n", e.what());
    return 1;
}
