// Engine Adam + per-splat regularization optimizer step.

#include "core/HardwareThreads.h"
#include "engine/Engine.h"
#include "backend/api/Optimizer.h"
#include "shaders/screen_layout.h"
#include "engine/EngineCommon.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <variant>
#include <vector>


// FPBO block granularity for SH-quant bounds: one float4 per kFpboBlock splats,
// covering all 3*K cells per splat. Mirrors the BLOCK_SIZE used inside the
// fused projection-bwd+optim kernel launcher.
static constexpr int64_t kFpboBlock = 256;


// Host-side through core/Tensor.h's codec, as checkpoint/Adapt.cpp
// re-encodes. Both layouts keep a bound's cells contiguous and inside 256
// splats, so a bound is the unit of work and a run of them is one upload.
template <int BITS>
static void encode_sh_rows_impl(QuantizedTensor<BITS, 256>& q,
                                const float* rows, int64_t N, int K,
                                bool fpbo, int64_t first, int64_t count) {
    using Q = QuantizedTensor<BITS, 256>;
    const int64_t end = first + count;
    if (first < 0 || count < 0 || end > N || first % 256 != 0 ||
        (end < N && end % 256 != 0))
        throw std::runtime_error("encode_sh_rows: a run must start on a 256-splat "
                                 "boundary and end on one or at the store's end");
    const ShQuantAddr a = sh_quant_addr((uint32_t)K, fpbo ? 0 : 256);
    const int64_t R = 3 * (int64_t)K;
    const int64_t span = a.bounds_stride;
    const int64_t span_bytes = span * Q::kBytesPerCell;
    const int64_t chunk = std::max<int64_t>(1, (int64_t(64) << 20) / span_bytes);
    const int64_t b_first = fpbo ? first / 256 : first * R / 256;
    const int64_t b_end = end == N ? q.n_bounds
                                   : (fpbo ? end / 256 : end * R / 256);
    std::vector<uint8_t> packed;
    std::vector<float2> mm;
    for (int64_t b0 = b_first; b0 < b_end; b0 += chunk) {
        const int64_t nb = std::min(chunk, b_end - b0);
        packed.assign((size_t)(nb * span_bytes), 0);
        mm.assign((size_t)nb, float2{0.0f, 0.0f});
#pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
        for (int64_t j = 0; j < nb; j++) {
            const int64_t b = b0 + j;
            auto each = [&](auto&& fn) {
                if (fpbo) {
                    for (int64_t i = b * 256; i < std::min(end, b * 256 + 256); i++)
                        for (int c = 0; c < R; c++)
                            fn(a.cell(a.base(i), c) - b * span, rows[(i - first) * R + c]);
                } else {
                    for (int64_t c = b * 256; c < std::min(end * R, b * 256 + 256); c++)
                        fn(c - b * 256, rows[c - first * R]);
                }
            };
            float2 m{1e30f, -1e30f};
            each([&](int64_t, float v) {
                m.x = std::min(m.x, v);
                m.y = std::max(m.y, v);
            });
            if (m.x > m.y) m = float2{0.0f, 0.0f};
            mm[(size_t)j] = m;
            uint8_t* dst = packed.data() + j * span_bytes;
            if (fpbo) {
                each([&](int64_t cell, float v) { Q::encode_v(dst, cell, v, m); });
                continue;
            }
            // The viewer's contiguous rows share one range per block. Round the
            // nonnegative fraction as encode_v does, without adding 0.5f to
            // values just below a tie and losing the last bit.
            const float range = std::fmax(m.y - m.x, 1e-30f);
            each([&](int64_t cell, float v) {
                const float scaled = Q::kQMax * (v - m.x) / range;
                const float qf = std::min(std::max(0.0f, scaled), Q::kQMax);
                const int whole = (int)qf;
                const int code = whole + (qf - (float)whole >= 0.5f);
                if constexpr (BITS == 8) dst[cell] = (uint8_t)code;
                else reinterpret_cast<uint16_t*>(dst)[cell] = (uint16_t)code;
            });
        }
        const int64_t off = b0 * span_bytes;
        backend::memcpy_sync(q.packed_ptr() + off, packed.data(),
                             (size_t)std::min<int64_t>(nb * span_bytes, q.packed_bytes() - off),
                             backend::MemcpyKind::HostToDevice);
        backend::memcpy_sync(q.bounds_ptr() + b0, mm.data(), (size_t)nb * sizeof(float2),
                             backend::MemcpyKind::HostToDevice);
    }
}

void encode_sh_rows(QuantizedTensor<8, 256>& q, const float* rows, int64_t N,
                    int K, bool fpbo, int64_t first, int64_t count) {
    encode_sh_rows_impl(q, rows, N, K, fpbo, first, count < 0 ? N - first : count);
}
void encode_sh_rows(QuantizedTensor<16, 256>& q, const float* rows, int64_t N,
                    int K, bool fpbo, int64_t first, int64_t count) {
    encode_sh_rows_impl(q, rows, N, K, fpbo, first, count < 0 ? N - first : count);
}

namespace {

template <int BITS>
struct ShValueCells {
    using Store = QuantizedTensor<BITS, 256>;
    using Bound = float2;
    static constexpr Bound kEmpty{1e30f, -1e30f};
    static float get(const uint8_t* p, int64_t i, Bound b) { return Store::decode_v(p, i, b); }
    static void put(uint8_t* p, int64_t i, float v, Bound b) { Store::encode_v(p, i, v, b); }
    static void widen(Bound& b, float v) { b = {std::min(b.x, v), std::max(b.y, v)}; }
};

template <int BITS>
struct ShAdamCells {
    using Store = QuantizedAdamState<BITS, 256>;
    using Bound = float4;
    static constexpr Bound kEmpty{1e30f, -1e30f, 1e30f, -1e30f};
    static float2 get(const uint8_t* p, int64_t i, Bound b) { return Store::decode_us(p, i, b); }
    static void put(uint8_t* p, int64_t i, float2 v, Bound b) { Store::encode_us(p, i, v.x, v.y, b); }
    static void widen(Bound& b, float2 v) {
        b = {std::min(b.x, v.x), std::max(b.y, v.x), std::min(b.z, v.y), std::max(b.w, v.y)};
    }
};

// FPBO's layout to per-cell blocks inside one device buffer, a run of 256-splat
// blocks at a time through host memory. A run never lands past where it was
// read, so what is still to be read is never overwritten.
template <class Cells>
void sh_blocks_to_cells(typename Cells::Store& from, PoolSlot from_slot,
                        typename Cells::Store& to, PoolSlot to_slot, int64_t N, int64_t K) {
    using Bound = typename Cells::Bound;
    if (!from.initialized()) return;
    const ShQuantAddr a = sh_quant_addr((uint32_t)K, 0);
    const int64_t R = 3 * K, width = Cells::Store::kBytesPerCell;
    const int64_t block_bytes = a.bounds_stride * width, packed_bytes = from.packed_bytes();
    const int64_t blocks = from.n_bounds;
    std::vector<Bound> old_bounds((size_t)blocks);
    backend::memcpy_sync(old_bounds.data(), from.bounds_ptr(), old_bounds.size() * sizeof(Bound),
                         backend::MemcpyKind::DeviceToHost);
    uint8_t* const device = from.packed_ptr();
    from = typename Cells::Store();
    DevicePool::global().hand_over(from_slot, to_slot);
    to.resize(to_slot, N * R, (N * R + 255) / 256);
    if (to.packed_ptr() != device)
        throw std::logic_error("sh_blocks_to_cells: the packed buffer moved");

    const int64_t run = std::max<int64_t>(1, (int64_t(32) << 20) / block_bytes);
    std::vector<uint8_t> in, out;
    std::vector<Bound> bounds;
    for (int64_t b0 = 0; b0 < blocks; b0 += run) {
        const int64_t nb = std::min(run, blocks - b0);
        const int64_t cells = (std::min(N, (b0 + nb) * 256) - b0 * 256) * R;
        const int64_t in_bytes = std::min(nb * block_bytes, packed_bytes - b0 * block_bytes);
        in.resize((size_t)in_bytes);
        out.resize((size_t)(cells * width));
        bounds.assign((size_t)((cells + 255) / 256), Cells::kEmpty);
        backend::memcpy_sync(in.data(), device + b0 * block_bytes, in.size(),
                             backend::MemcpyKind::DeviceToHost);
#pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
        for (int64_t j = 0; j < (int64_t)bounds.size(); j++) {
            const int64_t first = j * 256, last = std::min(cells, first + 256);
            auto read = [&](int64_t c) {
                const int64_t splat = c / R;
                return Cells::get(in.data(), a.cell(a.base(splat), (int)(c % R)),
                                  old_bounds[(size_t)(b0 + (splat >> 8))]);
            };
            Bound b = Cells::kEmpty;
            for (int64_t c = first; c < last; c++) Cells::widen(b, read(c));
            bounds[(size_t)j] = b;
            for (int64_t c = first; c < last; c++) Cells::put(out.data(), c, read(c), b);
        }
        backend::memcpy_sync(device + b0 * 256 * R * width, out.data(), out.size(),
                             backend::MemcpyKind::HostToDevice);
        backend::memcpy_sync(to.bounds_ptr() + b0 * R, bounds.data(), bounds.size() * sizeof(Bound),
                             backend::MemcpyKind::HostToDevice);
    }
}

}  // namespace

// The rest of the optimizer state is stored the same way on both paths.
void engine_leave_fused_path() {
    auto& optim = engine().optim;
    auto& world = engine().world;
    if (!optim.initialized || !optim.fused_state_active) return;
    const int64_t N = engine().max_num_splats, K = engine().num_sh;
    sh_blocks_to_cells<ShValueCells<8>>(world.features_sh_quant8_fpbo, PoolSlot::EngWorldShVq8Fpbo,
                                        world.features_sh_quant8, PoolSlot::EngWorldShVq8, N, K);
    sh_blocks_to_cells<ShValueCells<16>>(world.features_sh_quant16_fpbo, PoolSlot::EngWorldShVq16Fpbo,
                                         world.features_sh_quant16, PoolSlot::EngWorldShVq16, N, K);
    sh_blocks_to_cells<ShAdamCells<8>>(optim.sh_quant_state_fpbo, PoolSlot::EngShQuantFpbo,
                                       optim.sh_quant_state, PoolSlot::EngShQuant, N, K);
    optim.use_fused_proj_bwd_optim = optim.fused_state_active = false;
}

static void _ensure_optim_state(int sh_optim_bits, int sh_value_bits,
                                int non_sh_optim_bits,
                                bool use_per_splat_bias_correction = false) {
    if (sh_optim_bits != 32 && sh_optim_bits != 8 && sh_optim_bits != 4) {
        throw std::runtime_error(
            "_ensure_optim_state: sh_optim_bits must be 32 (off), 4, or 8; got " +
            std::to_string(sh_optim_bits));
    }
    if (sh_value_bits != 32 && sh_value_bits != 8 && sh_value_bits != 16) {
        throw std::runtime_error(
            "_ensure_optim_state: sh_value_bits must be 32 (off), 8, or 16; got " +
            std::to_string(sh_value_bits));
    }
    if (non_sh_optim_bits != 32 && non_sh_optim_bits != 16) {
        throw std::runtime_error(
            "_ensure_optim_state: non_sh_optim_bits must be 32 (off) or 16; got " +
            std::to_string(non_sh_optim_bits));
    }
    bool quantize_sh = (sh_optim_bits != 32);
    bool quantize_sh_value = (sh_value_bits != 32);
    bool quantize_non_sh = (non_sh_optim_bits != 32);
    bool fused = engine().optim.use_fused_proj_bwd_optim;
    // Non-FPBO + value-quant: requires BOTH optim-state quant AND value quant
    // to be active (the kernel is a doubly-quantized Adam step that reads /
    // writes through both codecs in lockstep, indexed per cell-block). Plain
    // fp32 optim-state with quantized values isn't a supported combination.
    if (quantize_sh_value && !fused && !quantize_sh) {
        throw std::runtime_error(
            "_ensure_optim_state: non-FPBO sh_value_bits = " +
            std::to_string(sh_value_bits) +
            " requires sh_optim_bits != 32 as well (the doubly-quantized "
            "Adam kernel pairs the two codecs).");
    }
    // Non-SH Adam-state quantization is now supported on the non-FPBO path
    // via the doubly-quantized branch in fused_optim_3dgs_geometry_kernel
    // (per-splat-block bound layout matches the kernel's 256-thread launch
    // geometry). Both FPBO and non-FPBO use the same packed buffer layout
    // (engine().optim.*_quant_state_fpbo), so no separate allocation path
    // is needed; the kernel reads/writes through _OptimNonShQ when non_sh
    // is enabled, just like FPBO's _NonShQ.
    if (engine().optim.initialized && engine().optim.sh_optim_bits == sh_optim_bits
        && engine().world.sh_value_bits == sh_value_bits
        && engine().optim.non_sh_optim_bits == non_sh_optim_bits
        && engine().optim.use_per_splat_bias_correction == use_per_splat_bias_correction
        && engine().optim.fused_state_active == fused)
        return;

    int64_t N = engine().max_num_splats;
    int64_t K = engine().num_sh;
    engine().optim.sh_optim_bits = sh_optim_bits;
    engine().optim.non_sh_optim_bits = non_sh_optim_bits;
    engine().optim.fused_state_active = fused;
    engine().world.sh_value_bits = sh_value_bits;

    // SH VALUE-quant: canonical storage is the packed buffer below. Drop the
    // fp32 features_sh allocation (sized N*K*float3 = 12*N*K bytes -- the
    // largest world buffer on big scenes) and keep only its [N, K] shape
    // descriptor so downstream consumers that derive sh_degree from the
    // TensorArray stride still work. Re-alloc on flip back to fp32.
    std::vector<float> seeded_sh;
    if (quantize_sh_value) {
        if (engine().world.features_sh_seeded &&
            engine().world.features_sh.data_ptr() != nullptr) {
            seeded_sh.resize((size_t)(N * K * 3));
            backend::memcpy_sync(seeded_sh.data(),
                                 engine().world.features_sh.data_ptr(),
                                 seeded_sh.size() * sizeof(float),
                                 backend::MemcpyKind::DeviceToHost);
        }
        DevicePool::global().free(PoolSlot::WorldFeaturesSh);
        engine().world.features_sh.set_shape_no_alloc(N, K);
    } else if (engine().world.features_sh.data_ptr() == nullptr && N > 0 && K > 0) {
        engine().world.features_sh.resize(PoolSlot::WorldFeaturesSh, N, K);
    }

    // g1 (exp_avg) / g2 (exp_avg_sq): FP32 buffers per attribute. When
    // non_sh_optim_bits != 32 the canonical store is the per-attribute
    // QuantizedAdamState packed buffer below; free the fp32 buffers then.
    if (!quantize_non_sh) {
        engine().optim.g1_means.resize       (PoolSlot::EngG1Means,       N);
        engine().optim.g1_quats.resize       (PoolSlot::EngG1Quats,       N);
        engine().optim.g1_scales.resize      (PoolSlot::EngG1Scales,      N);
        engine().optim.g1_opacities.resize   (PoolSlot::EngG1Opacities,   N);
        engine().optim.g1_features_dc.resize (PoolSlot::EngG1FeaturesDc, N);
        engine().optim.g2_means.resize       (PoolSlot::EngG2Means,       N);
        engine().optim.g2_quats.resize       (PoolSlot::EngG2Quats,       N);
        engine().optim.g2_scales.resize      (PoolSlot::EngG2Scales,      N);
        engine().optim.g2_opacities.resize   (PoolSlot::EngG2Opacities,   N);
        engine().optim.g2_features_dc.resize (PoolSlot::EngG2FeaturesDc, N);
    } else {
        DevicePool::global().free(PoolSlot::EngG1Means);
        DevicePool::global().free(PoolSlot::EngG1Quats);
        DevicePool::global().free(PoolSlot::EngG1Scales);
        DevicePool::global().free(PoolSlot::EngG1Opacities);
        DevicePool::global().free(PoolSlot::EngG1FeaturesDc);
        DevicePool::global().free(PoolSlot::EngG2Means);
        DevicePool::global().free(PoolSlot::EngG2Quats);
        DevicePool::global().free(PoolSlot::EngG2Scales);
        DevicePool::global().free(PoolSlot::EngG2Opacities);
        DevicePool::global().free(PoolSlot::EngG2FeaturesDc);
        engine().optim.g1_means       = DeviceVector<float3>();
        engine().optim.g1_quats       = DeviceVector<float4>();
        engine().optim.g1_scales      = DeviceVector<float3>();
        engine().optim.g1_opacities   = DeviceVector<float>();
        engine().optim.g1_features_dc = DeviceVector<float3>();
        engine().optim.g2_means       = DeviceVector<float3>();
        engine().optim.g2_quats       = DeviceVector<float4>();
        engine().optim.g2_scales      = DeviceVector<float3>();
        engine().optim.g2_opacities   = DeviceVector<float>();
        engine().optim.g2_features_dc = DeviceVector<float3>();
    }
    if (!quantize_sh)
        engine().optim.g1_features_sh.resize(PoolSlot::EngG1FeaturesSh, N, K);
    else
        engine().optim.g1_features_sh = DeviceTensor2D<float3>();
    if (!quantize_sh)
        engine().optim.g2_features_sh.resize(PoolSlot::EngG2FeaturesSh, N, K);
    else
        engine().optim.g2_features_sh = DeviceTensor2D<float3>();

    // Non-SH Adam-state quant: per-attribute QuantizedAdamState<16, 256>.
    // Per-splat-block layout (one float4 bound per 256 splats, covering all
    // primitives of that attribute). The non-FPBO geometry kernel launches
    // the same 256-thread blocks, so it reads/writes the SAME layout via
    // _OptimNonShQ.
    if (quantize_non_sh) {
        int64_t n_bounds = (N + kFpboBlock - 1) / kFpboBlock;
        engine().optim.means_quant_state_fpbo       .resize(PoolSlot::EngMeansQfpbo,       (int64_t)N * 3, n_bounds);
        engine().optim.quats_quant_state_fpbo       .resize(PoolSlot::EngQuatsQfpbo,       (int64_t)N * 4, n_bounds);
        engine().optim.scales_quant_state_fpbo      .resize(PoolSlot::EngScalesQfpbo,      (int64_t)N * 3, n_bounds);
        engine().optim.opacities_quant_state_fpbo   .resize(PoolSlot::EngOpacitiesQfpbo,   (int64_t)N * 1, n_bounds);
        engine().optim.features_dc_quant_state_fpbo .resize(PoolSlot::EngFeaturesDcQfpbo, (int64_t)N * 3, n_bounds);
    } else {
        engine().optim.means_quant_state_fpbo       = QuantizedAdamState<16, 256>();
        engine().optim.quats_quant_state_fpbo       = QuantizedAdamState<16, 256>();
        engine().optim.scales_quant_state_fpbo      = QuantizedAdamState<16, 256>();
        engine().optim.opacities_quant_state_fpbo   = QuantizedAdamState<16, 256>();
        engine().optim.features_dc_quant_state_fpbo = QuantizedAdamState<16, 256>();
    }

    // radii [max_N]
    engine().optim.radii.resize(PoolSlot::EngRadii, N);

    // accum_buffer [max_N]
    engine().optim.accum_buffer.resize(PoolSlot::EngAccumBuffer, N);

    // Joint (u, sqrt(g2)) Adam state for SH features.
    //   Non-fused path: FusedAppearanceOptim.cu's fused_adam_with_steps_8bit_kernel
    //   launches one thread per cell (= per (splat, coef, channel)), grouped
    //   256 threads per CUDA block -- one float4 bounds slot per 256 cells.
    //   Fused path: FPBO launches one thread per SPLAT, grouped 256 splats
    //   per block, and the kernel writes one bounds slot per block. So same
    //   packed-cell count, but 3*K x fewer bounds slots.
    int64_t sh_cells = (int64_t)N * K * 3;
    // The FPBO layout addresses whole 256-splat blocks of whole u32 words, so
    // it needs the rounded-up cell count (docs/notes/sh-quant-layout.md).
    int64_t sh_cells_fpbo = sh_fpbo_cells(N, (uint32_t)K);
    if (quantize_sh && !fused) {
        constexpr int64_t BLOCK_SIZE = QuantizedAdamState<8, 256>::kBlockSize;
        int64_t sh_bounds = (sh_cells + BLOCK_SIZE - 1) / BLOCK_SIZE;
        engine().optim.sh_quant_state.resize(PoolSlot::EngShQuant, sh_cells, sh_bounds);
        engine().optim.sh_quant_state_fpbo = QuantizedAdamState<8, 256>();
    } else if (quantize_sh && fused) {
        int64_t sh_bounds = (N + kFpboBlock - 1) / kFpboBlock;
        engine().optim.sh_quant_state_fpbo.resize(PoolSlot::EngShQuantFpbo, sh_cells_fpbo, sh_bounds);
        engine().optim.sh_quant_state = QuantizedAdamState<8, 256>();
    } else {
        engine().optim.sh_quant_state      = QuantizedAdamState<8, 256>();
        engine().optim.sh_quant_state_fpbo = QuantizedAdamState<8, 256>();
    }

    // SH VALUE-quant storage. Mirror of the optim-state allocation above:
    //   non-FPBO uses the per-CELL-block layout (`features_sh_quant{8,16}`),
    //   FPBO uses the per-SPLAT-block layout (`features_sh_quant{8,16}_fpbo`).
    // Bounds count per layout:
    //   cell-block: ceil(sh_cells / 256)
    //   fpbo:       ceil(N / 256)
    // Only one of (cell-block, fpbo) is sized; the unused one is reset to an
    // empty (default-constructed) view. The pool keeps the unused slot's prior
    // allocation at zero cap.
    {
        constexpr int64_t BLOCK_SIZE = QuantizedTensor<8, 256>::kBlockSize;
        int64_t v_bounds_cell = (sh_cells + BLOCK_SIZE - 1) / BLOCK_SIZE;
        int64_t v_bounds_fpbo = (N + kFpboBlock - 1) / kFpboBlock;
        if (quantize_sh_value && sh_value_bits == 8 && !fused) {
            engine().world.features_sh_quant8.resize(PoolSlot::EngWorldShVq8, sh_cells, v_bounds_cell);
            engine().world.features_sh_quant16 = QuantizedTensor<16, 256>();
            engine().world.features_sh_quant8_fpbo  = QuantizedTensor<8,  256>();
            engine().world.features_sh_quant16_fpbo = QuantizedTensor<16, 256>();
        } else if (quantize_sh_value && sh_value_bits == 8 && fused) {
            engine().world.features_sh_quant8_fpbo.resize(PoolSlot::EngWorldShVq8Fpbo, sh_cells_fpbo, v_bounds_fpbo);
            engine().world.features_sh_quant16 = QuantizedTensor<16, 256>();
            engine().world.features_sh_quant8  = QuantizedTensor<8,  256>();
            engine().world.features_sh_quant16_fpbo = QuantizedTensor<16, 256>();
        } else if (quantize_sh_value && sh_value_bits == 16 && !fused) {
            engine().world.features_sh_quant16.resize(PoolSlot::EngWorldShVq16, sh_cells, v_bounds_cell);
            engine().world.features_sh_quant8  = QuantizedTensor<8,  256>();
            engine().world.features_sh_quant8_fpbo  = QuantizedTensor<8,  256>();
            engine().world.features_sh_quant16_fpbo = QuantizedTensor<16, 256>();
        } else if (quantize_sh_value && sh_value_bits == 16 && fused) {
            engine().world.features_sh_quant16_fpbo.resize(PoolSlot::EngWorldShVq16Fpbo, sh_cells_fpbo, v_bounds_fpbo);
            engine().world.features_sh_quant8  = QuantizedTensor<8,  256>();
            engine().world.features_sh_quant16 = QuantizedTensor<16, 256>();
            engine().world.features_sh_quant8_fpbo  = QuantizedTensor<8,  256>();
        } else {
            engine().world.features_sh_quant8       = QuantizedTensor<8,  256>();
            engine().world.features_sh_quant16      = QuantizedTensor<16, 256>();
            engine().world.features_sh_quant8_fpbo  = QuantizedTensor<8,  256>();
            engine().world.features_sh_quant16_fpbo = QuantizedTensor<16, 256>();
        }
    }

    // bias_correction_steps
    engine().optim.use_per_splat_bias_correction = use_per_splat_bias_correction;
    if (use_per_splat_bias_correction) {
        engine().optim.bias_correction_steps.resize(PoolSlot::EngBiasCorrectionSteps, N);
    } else {
        engine().optim.bias_correction_steps = DeviceVector<int32_t>();
    }
    engine().optim.visit_counters.resize(PoolSlot::EngVisitCounters, N);

    // Zero everything on first init. For the quantized non-SH path the codec's
    // (u=0, log_s=0) -> (g1=0, g2=0) fixed point makes zeroing the packed
    // bytes a valid init (no encode pass needed); bounds get re-reduced on
    // the first FPBO step.
    if (!quantize_non_sh) {
        engine().optim.g1_means.zero();       engine().optim.g2_means.zero();
        engine().optim.g1_quats.zero();       engine().optim.g2_quats.zero();
        engine().optim.g1_scales.zero();      engine().optim.g2_scales.zero();
        engine().optim.g1_opacities.zero();   engine().optim.g2_opacities.zero();
        engine().optim.g1_features_dc.zero(); engine().optim.g2_features_dc.zero();
    } else {
        engine().optim.means_quant_state_fpbo       .zero();
        engine().optim.quats_quant_state_fpbo       .zero();
        engine().optim.scales_quant_state_fpbo      .zero();
        engine().optim.opacities_quant_state_fpbo   .zero();
        engine().optim.features_dc_quant_state_fpbo .zero();
    }
    if (quantize_sh && !fused) {
        engine().optim.sh_quant_state.zero();
    } else if (quantize_sh && fused) {
        engine().optim.sh_quant_state_fpbo.zero();
    } else {
        engine().optim.g1_features_sh.zero();
        engine().optim.g2_features_sh.zero();
    }
    // SH VALUE-quant init: the codec decodes byte=0 against bound=(0,0) to
    // 0.0f, which is all-zero rows; seeded rows are encoded instead.
    if (engine().world.features_sh_quant8.initialized())       engine().world.features_sh_quant8.zero();
    if (engine().world.features_sh_quant16.initialized())      engine().world.features_sh_quant16.zero();
    if (engine().world.features_sh_quant8_fpbo.initialized())  engine().world.features_sh_quant8_fpbo.zero();
    if (engine().world.features_sh_quant16_fpbo.initialized()) engine().world.features_sh_quant16_fpbo.zero();
    if (!seeded_sh.empty()) {
        auto& w = engine().world;
        if (w.features_sh_quant8.initialized())       encode_sh_rows(w.features_sh_quant8, seeded_sh.data(), N, (int)K, false);
        if (w.features_sh_quant16.initialized())      encode_sh_rows(w.features_sh_quant16, seeded_sh.data(), N, (int)K, false);
        if (w.features_sh_quant8_fpbo.initialized())  encode_sh_rows(w.features_sh_quant8_fpbo, seeded_sh.data(), N, (int)K, true);
        if (w.features_sh_quant16_fpbo.initialized()) encode_sh_rows(w.features_sh_quant16_fpbo, seeded_sh.data(), N, (int)K, true);
        w.features_sh_seeded = false;
    }
    engine().optim.accum_buffer.zero();
    engine().optim.bias_correction_steps.zero();
    engine().optim.visit_counters.zero();

    engine().optim.initialized = true;
}


// Public wrapper so the checkpoint loader can force-allocate optimizer state to
// a saved layout without running a training step. Reads engine().optim.
// use_fused_proj_bwd_optim (set by the loader from state.json) for the layout.
void engine_ensure_optim_state(int sh_optim_bits, int sh_value_bits,
                               int non_sh_optim_bits,
                               bool use_per_splat_bias_correction) {
    _ensure_optim_state(sh_optim_bits, sh_value_bits, non_sh_optim_bits,
                        use_per_splat_bias_correction);
}


// Build a [N, P]-shaped DeviceTensorFloat2D view over a raw float buffer used
// for the per-attribute Adam state (g1/g2). Mirrors the layout produced by
// `DeviceTensorFloat2D(DeviceVector<floatK>)`.
static inline DeviceTensorFloat2D _fnd_view(float* ptr, int64_t N, int64_t P) {
    return DeviceTensor2D<float>(ptr, N, P);
}


// The angular bound of a step that one backward covers (the fused path): a
// slice of that backward's arena phase rather than a buffer of its own.
static const char* const kProjectiveBoundStep = "eng.projective_angular_bound.step";

void engine_clear_projective_depth() {
    auto& s = engine();
    s.optim.observe_projective = {};
    s.projective_state = DeviceVector<float4>();
    s.projective_information = DeviceVector<float>();
    s.projective_angular_bound = DeviceVector<float>();
    s.projective_centers = DeviceVector<float4>();
    auto& pool = DevicePool::global();
    pool.free(PoolSlot::EngProjectiveState);
    pool.free(PoolSlot::EngProjectiveInformation);
    pool.free(PoolSlot::EngProjectiveAngularBound);
    pool.free_dynamic_prefix(kProjectiveBoundStep);
    pool.free(PoolSlot::EngProjectiveCenters);
}

static ProjectiveDepthOptim projective_depth_state(const OptimConfig& cfg) {
    auto& s = engine();
    ProjectiveDepthOptim depth;
    if (cfg.lr_projective_depth <= 0) {
        if (s.projective_state.data_ptr() || s.projective_information.data_ptr() || s.projective_centers.data_ptr())
            engine_clear_projective_depth();
        return depth;
    }
    if (!s.bilagrid_cur_cam_indices.data_ptr() || s.bilagrid_cur_cam_indices.size() == 0) return depth;
    if (!s.projective_centers.data_ptr()) {
        if (s.projective_centers_host.empty()) return depth;
        s.projective_centers.resize(PoolSlot::EngProjectiveCenters,s.projective_centers_host.size());
        backend::memcpy_sync(s.projective_centers.data_ptr(),s.projective_centers_host.data(),
            s.projective_centers_host.size()*sizeof(float4),backend::MemcpyKind::HostToDevice);
    }
    if (!s.projective_state.data_ptr()) {
        s.projective_state.resize(PoolSlot::EngProjectiveState,s.max_num_splats);
        s.projective_state.zero();
        s.projective_information.resize(PoolSlot::EngProjectiveInformation,s.max_num_splats);
        s.projective_information.zero();
    }
    depth.angular_bound = s.projective_angular_bound.data_ptr();
    depth.states = s.projective_state.data_ptr();
    depth.information = s.projective_information.data_ptr();
    depth.centers = s.projective_centers.data_ptr();
    depth.camera_indices = s.bilagrid_cur_cam_indices.data_ptr();
    depth.lr = cfg.lr_projective_depth;
    depth.angular_lr = 3.333333f*cfg.lr_means;
    depth.angular_relative = cfg.use_scale_agnostic_mean;
    depth.single_observation = s.bilagrid_cur_cam_indices.size() == 1;
    bool photometric = cfg.projective_photometric && !s.gt.depth.data_ptr() && !s.gt.normal.data_ptr();
    depth.single_photometric = s.optim.zero_grad_in_optim
        ? cfg.projective_photometric && s.optim.projective_step_photometric && s.optim.projective_step_one_center
        : photometric && (depth.single_observation || s.optim.projective_one_center);
    return depth;
}

void engine_prepare_projective_depth(const OptimConfig& cfg) {
    auto& s = engine(); auto& opt = s.optim;
    if (cfg.lr_projective_depth <= 0) { opt.observe_projective = projective_depth_state(cfg); return; }
    if (!opt.zero_grad_in_optim) {
        bool photometric = cfg.projective_photometric && !s.gt.depth.data_ptr() && !s.gt.normal.data_ptr();
        bool one_center = opt.projective_one_center && opt.projective_center_id >= 0;
        if (!opt.skip_grad_zero) {
            opt.projective_step_one_center = one_center;
            opt.projective_step_photometric = photometric;
            opt.projective_step_center_id = opt.projective_center_id;
        } else {
            opt.projective_step_photometric &= photometric;
            if (opt.projective_step_one_center && one_center) {
                const float4 a = s.projective_centers_host[opt.projective_step_center_id];
                const float4 b = s.projective_centers_host[opt.projective_center_id];
                one_center = a.x == b.x && a.y == b.y && a.z == b.z;
            }
            opt.projective_step_one_center &= one_center;
        }
    }
    opt.observe_projective = projective_depth_state(cfg);
    if (opt.observe_projective.states && opt.use_fused_proj_bwd_optim) {
        // Carved by engine_observe_projective_depth, once the phase is open.
        if (s.projective_angular_bound.data_ptr() && DevicePool::global().phase() != PoolPhase::RasterBwd)
            DevicePool::global().free(PoolSlot::EngProjectiveAngularBound);
        s.projective_angular_bound = DeviceVector<float>();
        opt.observe_projective.angular_bound = nullptr;
    } else if (opt.observe_projective.states) {
        s.projective_angular_bound.resize(PoolSlot::EngProjectiveAngularBound,s.max_num_splats);
        opt.observe_projective.angular_bound = s.projective_angular_bound.data_ptr();
        if (!opt.skip_grad_zero && !opt.zero_grad_in_optim)
            backend::memset_async(opt.observe_projective.angular_bound,0,s.cur_num_splats*sizeof(float));
    }
}

void engine_observe_projective_depth() {
    auto& s = engine();
    auto depth = s.optim.observe_projective;
    s.optim.observe_projective = {};
    if (!depth.states || s.fwd.v_splats_s.empty()) return;
    if (s.optim.use_fused_proj_bwd_optim) {
        float* bound = (float*)DevicePool::global().acquire_dynamic(
            VramCategory::Splat, kProjectiveBoundStep,
            (size_t)s.cur_num_splats * sizeof(float), PoolPhase::RasterBwd);
        backend::memset_async(bound, 0, s.cur_num_splats * sizeof(float));
        s.projective_angular_bound = DeviceVector<float>((float*)bound, s.cur_num_splats);
        depth.angular_bound = bound;
    }
    bool gut = engine_primitive_eval3d(s.primitive);
    int stride = gut ? SCRG_STRIDE : SCR2_STRIDE;
    int offset = gut ? SCRG_OPAC : SCR2_OPAC;
    int64_t count = s.packed ? s.fwd.gaussian_ids.size()
        : s.cur_num_splats*s.bilagrid_cur_cam_indices.size();
    projective_depth_observe_tensor(count,s.cur_num_splats,s.packed,
        s.fwd.camera_ids,s.fwd.gaussian_ids,s.fwd.v_splats_s[0],stride,offset,
        s.world.means,s.world.scales,s.world.quats,depth);
}

void engine_fused_proj_bwd_optim_step(int step, const OptimConfig& cfg) {
    _ensure_optim_state(cfg.sh_optim_bits, cfg.sh_value_bits,
                        cfg.non_sh_optim_bits,
                        cfg.use_per_splat_bias_correction);

    int64_t N = engine().cur_num_splats;
    if (engine().fwd.v_splats_s.empty())
        throw std::runtime_error(
            "engine_fused_proj_bwd_optim_step: v_splats_s not stashed; "
            "engine_compute_loss_backward must run first");

    // 3DGUT adds raster world gradients; 3DGS/Mip receive only projection
    // gradients, plus the PCA regularizer's when it ran. Null channels are
    // guarded by both raster stores and fused projection loads.
    std::vector<DeviceTensorFloat2D> v_splats_w;
    const auto& pca = engine().pca_reg;
    if (engine().grad.means.data_ptr() != nullptr) {
        v_splats_w = {
            DeviceTensorFloat2D(engine().grad.means),         // [N, 3]
            DeviceTensorFloat2D(engine().grad.quats),         // [N, 4]
            DeviceTensorFloat2D(engine().grad.scales),        // [N, 3]
            pca.v_opacities.data_ptr() ? DeviceTensorFloat2D(pca.v_opacities) : DeviceTensorFloat2D(),
            DeviceTensorFloat2D(),                            // features_dc -- null
            DeviceTensorFloat2D(),                            // features_sh -- null
        };
    } else if (pca.v_means.data_ptr() != nullptr) {
        v_splats_w = {
            DeviceTensorFloat2D(pca.v_means),
            pca.v_quats.data_ptr() ? DeviceTensorFloat2D(pca.v_quats) : DeviceTensorFloat2D(),
            pca.v_scales.data_ptr() ? DeviceTensorFloat2D(pca.v_scales) : DeviceTensorFloat2D(),
            pca.v_opacities.data_ptr() ? DeviceTensorFloat2D(pca.v_opacities) : DeviceTensorFloat2D(),
            DeviceTensorFloat2D(),
            DeviceTensorFloat2D(),
        };
    }

    // Adam state. For SH, fp32 g1/g2 OR quantized packed-bytes -- never both.
    int64_t M  = engine().max_num_splats;
    int64_t K3 = (int64_t)engine().num_sh * 3;

    // SH g1/g2 view: zero-shaped empty view when quantized SH is active so
    // the kernel takes its quant path (driven by sh_packed != nullptr).
    const bool quantize_sh = (cfg.sh_optim_bits != 32);
    DeviceTensorFloat2D g1_sh = quantize_sh
        ? DeviceTensorFloat2D()
        : _fnd_view((float*)engine().optim.g1_features_sh.data_ptr(), M, K3);
    DeviceTensorFloat2D g2_sh = quantize_sh
        ? DeviceTensorFloat2D()
        : _fnd_view((float*)engine().optim.g2_features_sh.data_ptr(), M, K3);

    std::vector<DeviceTensorFloat2D> g1 = {
        _fnd_view((float*)engine().optim.g1_means.data_ptr(),       M, 3),
        _fnd_view((float*)engine().optim.g1_quats.data_ptr(),       M, 4),
        _fnd_view((float*)engine().optim.g1_scales.data_ptr(),      M, 3),
        _fnd_view((float*)engine().optim.g1_opacities.data_ptr(),   M, 1),
        _fnd_view((float*)engine().optim.g1_features_dc.data_ptr(), M, 3),
        g1_sh,
    };
    std::vector<DeviceTensorFloat2D> g2 = {
        _fnd_view((float*)engine().optim.g2_means.data_ptr(),       M, 3),
        _fnd_view((float*)engine().optim.g2_quats.data_ptr(),       M, 4),
        _fnd_view((float*)engine().optim.g2_scales.data_ptr(),      M, 3),
        _fnd_view((float*)engine().optim.g2_opacities.data_ptr(),   M, 1),
        _fnd_view((float*)engine().optim.g2_features_dc.data_ptr(), M, 3),
        g2_sh,
    };

    // SH quantization: pass packed-byte + per-block bounds when active.
    std::optional<DeviceVector<uint8_t>> sh_packed_opt   = std::nullopt;
    std::optional<DeviceVector<float4>> sh_bounds_opt   = std::nullopt;
    if (quantize_sh && engine().optim.sh_quant_state_fpbo.initialized()) {
        auto& qs = engine().optim.sh_quant_state_fpbo;
        sh_packed_opt = DeviceVector<uint8_t>(qs.packed_ptr(), qs.packed_bytes());
        sh_bounds_opt = DeviceVector<float4>(qs.bounds_ptr(), qs.n_bounds);
    }

    // Per-splat bias correction: increment all steps by 1 before use.
    std::variant<int32_t, DeviceVector<int32_t>> step_arg;
    if (cfg.use_per_splat_bias_correction) {
        increment_int32_inplace(engine().optim.bias_correction_steps,
                                engine().max_num_splats);
        step_arg = engine().optim.bias_correction_steps;
    } else {
        step_arg = (int32_t)(step + 1);
    }

    // World-splat tensors come straight from fwd cache; they alias the
    // engine's mutable world params, which the fused kernel updates in place.
    auto& splats_w = engine().fwd.splats_w;

    auto& aabb_q = engine().fwd.aabb;

    // The warmup's SH degree, as the forward used: gradients on unused bands
    // would contaminate v_mean through the viewdir chain.
    const ColorBasis color = engine_color();
    // SH VALUE-quant: pass packed + per-splat-block bounds when active. The
    // FPBO kernel expects the per-splat-block layout (1 float2 per 256 splats)
    // -- the allocation in _ensure_optim_state above set that up in
    // engine().world.features_sh_quant{8,16}_fpbo.
    std::optional<DeviceVector<uint8_t>> sh_value_packed_opt = std::nullopt;
    std::optional<DeviceVector<float2>> sh_value_bounds_opt = std::nullopt;
    if (cfg.sh_value_bits == 8 && engine().world.features_sh_quant8_fpbo.initialized()) {
        auto& vq = engine().world.features_sh_quant8_fpbo;
        sh_value_packed_opt = DeviceVector<uint8_t>(vq.packed_ptr(), vq.packed_bytes());
        sh_value_bounds_opt = DeviceVector<float2>(vq.bounds_ptr(), vq.n_bounds);
    } else if (cfg.sh_value_bits == 16 && engine().world.features_sh_quant16_fpbo.initialized()) {
        auto& vq = engine().world.features_sh_quant16_fpbo;
        sh_value_packed_opt = DeviceVector<uint8_t>(vq.packed_ptr(), vq.packed_bytes());
        sh_value_bounds_opt = DeviceVector<float2>(vq.bounds_ptr(), vq.n_bounds);
    }

    // Densification world-grad score output. Allocated (pool-backed) only
    // when the score blend is enabled; a null buffer makes the kernel skip
    // the per-splat store. Consumed by engine_densify_step, which runs after
    // this optim step within the same training step.
    DeviceVector<float> densify_score;
    if (cfg.write_densify_world_grad_score) {
        engine().fwd.world_grad_score.resize(
            PoolSlot::EngDensifyWorldGradScore, engine().max_num_splats);
        densify_score = engine().fwd.world_grad_score;
    } else {
        engine().fwd.world_grad_score = DeviceVector<float>();
    }

    // Non-SH Adam-state quant bundle. Pointers all populated when 16-bit
    // quant is on (FPBO-only, enforced in _ensure_optim_state above).
    NonShQuantState non_sh;
    if (cfg.non_sh_optim_bits == 16
        && engine().optim.means_quant_state_fpbo.initialized()) {
        non_sh.enabled            = true;
        non_sh.means_packed       = engine().optim.means_quant_state_fpbo.packed_ptr();
        non_sh.quats_packed       = engine().optim.quats_quant_state_fpbo.packed_ptr();
        non_sh.scales_packed      = engine().optim.scales_quant_state_fpbo.packed_ptr();
        non_sh.opacities_packed   = engine().optim.opacities_quant_state_fpbo.packed_ptr();
        non_sh.features_dc_packed = engine().optim.features_dc_quant_state_fpbo.packed_ptr();
        non_sh.means_bounds       = engine().optim.means_quant_state_fpbo.bounds_ptr();
        non_sh.quats_bounds       = engine().optim.quats_quant_state_fpbo.bounds_ptr();
        non_sh.scales_bounds      = engine().optim.scales_quant_state_fpbo.bounds_ptr();
        non_sh.opacities_bounds   = engine().optim.opacities_quant_state_fpbo.bounds_ptr();
        non_sh.features_dc_bounds = engine().optim.features_dc_quant_state_fpbo.bounds_ptr();
    }

    SplatVisitState visit;
    visit.counters = engine().optim.visit_counters.data_ptr();
    visit.skip_unrendered_reg = cfg.reg_rendered_only;

    auto call_dispatch = [&](auto fn) {
        fn(
            N, color, splats_w,
            engine().camera.viewmats,
            engine().camera.intrins,
            (uint32_t)engine().camera.width,
            (uint32_t)engine().camera.height,
            engine().camera.model_str,
        engine().camera.distortion_str,
            engine().camera.dist_coeffs,
            engine().fwd.camera_ids,
            engine().fwd.gaussian_ids,
            aabb_q,
            v_splats_w,
            engine().fwd.v_splats_s,
            g1, g2,
            sh_packed_opt, sh_bounds_opt,
            sh_value_packed_opt, sh_value_bounds_opt,
            non_sh, visit, projective_depth_state(cfg),
            engine().optim.radii,
            densify_score,
            cfg.lr_means, cfg.lr_quats, cfg.lr_scales,
            cfg.lr_opacities, cfg.lr_features_dc, cfg.lr_features_sh,
            cfg.lr_features_sb,
            cfg.max_gauss_ratio, cfg.scale_regularization_weight,
            cfg.mcmc_opacity_reg_weight, cfg.mcmc_scale_reg_weight,
            cfg.erank_reg_weight, cfg.erank_reg_weight_s3,
            cfg.quat_norm_reg_weight, engine().primitive == "2dgs",
            cfg.dc_reg_weight, cfg.sh_reg_weight, cfg.sb_reg_weight,
            cfg.max_screen_size, cfg.max_screen_size_penalty,
            cfg.use_scale_agnostic_mean,
            // Both are set from the same resolved flag (a linear splat
            // working space); collapse to one to halve the FPBO axis.
            cfg.use_color_trust_region || cfg.color_is_linear,
            cfg.eps_tr, cfg.sh_relative_step,
            step_arg,
            cfg.quantization_level
        );
    };

    if (engine().primitive == "3dgs") {
        call_dispatch(&fused_projection_bwd_optimizer_3dgs);
    } else if (engine().primitive == "mip") {
        call_dispatch(&fused_projection_bwd_optimizer_mip);
    } else if (engine_primitive_eval3d(engine().primitive)) {
        call_dispatch(&fused_projection_bwd_optimizer_3dgut);
    } else {
        throw std::runtime_error(
            "engine_fused_proj_bwd_optim_step: unsupported primitive: " +
            engine().primitive);
    }
}


void engine_optim_step(int step, const OptimConfig& cfg) {
    StepTimingScope timing(StepPart::Optimizer, StepScale::Splats);
    if (engine().optim.use_fused_proj_bwd_optim) {
        engine_fused_proj_bwd_optim_step(step, cfg);
        return;
    }

    _ensure_optim_state(cfg.sh_optim_bits, cfg.sh_value_bits,
                        cfg.non_sh_optim_bits, cfg.use_per_splat_bias_correction);

    int64_t N = engine().cur_num_splats;

    // Per-splat bias correction: increment all steps by 1 before use
    DeviceVector<int32_t> per_splat_steps;
    if (cfg.use_per_splat_bias_correction) {
        increment_int32_inplace(engine().optim.bias_correction_steps, engine().max_num_splats);
        per_splat_steps = engine().optim.bias_correction_steps;
    }

    // Sub-batched training: grad_scale = 1/B and zero_grad_in_optim = true
    // are stashed by engine_train_step's sub-batch dispatcher. When the
    // dispatcher isn't active (single-batch training) these stay at the
    // defaults (1.0f, false) and the kernels behave exactly as before.
    const float grad_scale = engine().optim.grad_scale;
    const bool  zero_grad  = engine().optim.zero_grad_in_optim;

    // Same collapse of the two flags FPBO makes, so the DC/SH kernels below
    // move colour exactly the way the fused path does.
    ColorTrustState color_trust;
    color_trust.enabled     = cfg.use_color_trust_region || cfg.color_is_linear;
    color_trust.eps_tr      = cfg.eps_tr;
    color_trust.features_dc = (const float*)engine().world.features_dc.data_ptr();
    color_trust.opacities   = engine().world.opacities.data_ptr();

    // Non-SH Adam-state quant bundle. Same struct as FPBO consumes; when
    // enabled, the geometry kernel reads/writes the 5 non-SH attrs (means,
    // quats, scales, opacities, features_dc) through the codec instead of
    // the fp32 g1_*/g2_* DeviceVectors (which are freed in this mode).
    NonShQuantState non_sh_optim;
    if (cfg.non_sh_optim_bits == 16
        && engine().optim.means_quant_state_fpbo.initialized()) {
        non_sh_optim.enabled            = true;
        non_sh_optim.means_packed       = engine().optim.means_quant_state_fpbo.packed_ptr();
        non_sh_optim.quats_packed       = engine().optim.quats_quant_state_fpbo.packed_ptr();
        non_sh_optim.scales_packed      = engine().optim.scales_quant_state_fpbo.packed_ptr();
        non_sh_optim.opacities_packed   = engine().optim.opacities_quant_state_fpbo.packed_ptr();
        non_sh_optim.features_dc_packed = engine().optim.features_dc_quant_state_fpbo.packed_ptr();
        non_sh_optim.means_bounds       = engine().optim.means_quant_state_fpbo.bounds_ptr();
        non_sh_optim.quats_bounds       = engine().optim.quats_quant_state_fpbo.bounds_ptr();
        non_sh_optim.scales_bounds      = engine().optim.scales_quant_state_fpbo.bounds_ptr();
        non_sh_optim.opacities_bounds   = engine().optim.opacities_quant_state_fpbo.bounds_ptr();
        non_sh_optim.features_dc_bounds = engine().optim.features_dc_quant_state_fpbo.bounds_ptr();
    }

    // Densification world-grad score output. Allocated (pool-backed) only
    // when the score blend is enabled; a null buffer makes the kernel skip
    // the per-splat store. Must be written here (not read from grad.means at
    // densify time): the geometry kernel consumes the batch-accumulated mean
    // gradient this step and zeroes it as a fused side effect in split-batch
    // mode.
    DeviceVector<float> densify_score;
    if (cfg.write_densify_world_grad_score) {
        engine().fwd.world_grad_score.resize(
            PoolSlot::EngDensifyWorldGradScore, engine().max_num_splats);
        densify_score = engine().fwd.world_grad_score;
    } else {
        engine().fwd.world_grad_score = DeviceVector<float>();
    }

    // Block-wise quantized gradient input (non-FPBO grad-quant path). Populated
    // per attribute from engine().grad.*_q; a null *_packed makes the geometry
    // kernel read the fp32 v_* buffer for that attribute (3dgut means/quats/
    // scales, or grad-quant off).
    GradQuantBuffers grad_q;
    {
        auto& g = engine().grad;
        if (g.means_q.initialized())       { grad_q.means_packed  = g.means_q.packed_ptr();       grad_q.means_bounds  = g.means_q.bounds_ptr(); }
        if (g.quats_q.initialized())       { grad_q.quats_packed  = g.quats_q.packed_ptr();       grad_q.quats_bounds  = g.quats_q.bounds_ptr(); }
        if (g.scales_q.initialized())      { grad_q.scales_packed = g.scales_q.packed_ptr();      grad_q.scales_bounds = g.scales_q.bounds_ptr(); }
        if (g.opacities_q.initialized())   { grad_q.opac_packed   = g.opacities_q.packed_ptr();   grad_q.opac_bounds   = g.opacities_q.bounds_ptr(); }
        if (g.features_dc_q.initialized()) { grad_q.dc_packed     = g.features_dc_q.packed_ptr(); grad_q.dc_bounds     = g.features_dc_q.bounds_ptr(); }
    }

    SplatVisitState visit;
    visit.counters = engine().optim.visit_counters.data_ptr();
    visit.skip_unrendered_reg = cfg.reg_rendered_only;

    fused_optim_3dgs_geometry(
        N,
        engine().world.means,     engine().grad.means,     engine().optim.g1_means,     engine().optim.g2_means,
        engine().world.quats,     engine().grad.quats,     engine().optim.g1_quats,     engine().optim.g2_quats,
        engine().world.scales,    engine().grad.scales,    engine().optim.g1_scales,    engine().optim.g2_scales,
        engine().world.opacities, engine().grad.opacities, engine().optim.g1_opacities, engine().optim.g2_opacities,
        engine().world.features_dc, engine().grad.features_dc,
        engine().optim.radii,
        densify_score,
        cfg.lr_means, cfg.lr_quats, cfg.lr_scales, cfg.lr_opacities,
        cfg.lr_features_dc,
        cfg.max_gauss_ratio, cfg.scale_regularization_weight,
        cfg.mcmc_opacity_reg_weight, cfg.mcmc_scale_reg_weight,
        cfg.erank_reg_weight, cfg.erank_reg_weight_s3, cfg.quat_norm_reg_weight,
        engine().primitive == "2dgs",
        cfg.dc_reg_weight, cfg.sh_reg_weight,
        cfg.max_screen_size, cfg.max_screen_size_penalty,
        cfg.use_scale_agnostic_mean,
        color_trust,
        non_sh_optim,
        visit,
        grad_q, projective_depth_state(cfg),
        step + 1, per_splat_steps,
        grad_scale, zero_grad, engine().pca_reg.v_opacities
    );

    // DC color update path. When non-SH quant is on the geometry kernel
    // already updated features_dc through the codec; skip the separate
    // launch. Otherwise: trust-region Adam (linear/sRGB color space) or
    // plain fused Adam, mirroring the previous behavior.
    if (!non_sh_optim.enabled) {
        if (cfg.use_color_trust_region) {
            const int s1 = step + 1;
            const float beta1 = 0.9f, beta2 = 0.999f, eps = 1e-15f;
            (cfg.color_is_linear ? fused_adamtr_linear_rgb_optim : fused_adamtr_rgb_optim)(
                engine().world.features_dc,
                engine().grad.features_dc,
                engine().optim.g1_features_dc,
                engine().optim.g2_features_dc,
                engine().world.opacities,
                cfg.lr_features_dc,
                beta1, beta2, eps, cfg.eps_tr,
                cfg.dc_reg_weight, cfg.sh_reg_weight, s1,
                grad_scale, zero_grad
            );
        } else {
            fused_adam_step(N,
                DeviceTensorFloat2D(engine().world.features_dc),
                DeviceTensorFloat2D(engine().grad.features_dc),
                DeviceTensorFloat2D(engine().optim.g1_features_dc),
                DeviceTensorFloat2D(engine().optim.g2_features_dc),
                cfg.lr_features_dc, step + 1, per_splat_steps,
                // fused_adam_step divides l2_reg by the parameter count;
                // FPBO applies 2*dc_reg/3 per splat, so pre-multiply by N.
                cfg.dc_reg_weight * (float)N, 0.5f / 0.28209479177387814f,
                SbOptimCells{}, grad_scale, zero_grad);
        }
    }

    SbOptimCells sb;
    if (engine().sb_lobes > 0) {
        sb.first_cell = 3 * (engine().num_sh - 2 * engine().sb_lobes);
        sb.lr = cfg.lr_features_sb;
        sb.reg = cfg.sb_reg_weight;
    }
    const ColorTrustState sh_trust = color_trust.for_sh(
        cfg.sh_relative_step, cfg.lr_features_sh, cfg.lr_features_dc);

    // SH update: pick the right kernel based on (quant value, quant optim,
    // trust region). FPBO is handled by engine_fused_proj_bwd_optim_step
    // above; everything below is the non-FPBO path.
    //
    //   (value-quant on  + optim-quant on)  -> doubly-quantized kernel
    //   (value-quant off + optim-quant on)  -> singly-quantized (optim) kernel
    //   (value-quant off + optim-quant off + TR)  -> TR Adam (fp32)
    //   (value-quant off + optim-quant off)  -> plain fused Adam (fp32)
    //
    // Value-quant + optim-fp32 is rejected at _ensure_optim_state.
    // Block-wise quantized SH grad (non-FPBO grad-quant path). Null keeps the
    // fp32 grad read; when set, the doubly-quantized kernel decodes SH grad
    // from the 8-bit codec (per-splat-block bound) instead of dense features_sh.
    const uint8_t* sh_grad_q_packed = nullptr;
    const float2*  sh_grad_q_bounds = nullptr;
    if (engine().grad.quantize_grad && engine().grad.features_sh_q.initialized()) {
        sh_grad_q_packed = engine().grad.features_sh_q.packed_ptr();
        sh_grad_q_bounds = engine().grad.features_sh_q.bounds_ptr();
    }
    if (cfg.sh_value_bits != 32
        && engine().world.features_sh_quant8.initialized()) {
        // 8-bit value + (4 or 8)-bit optim; canonical SH value lives in the
        // packed buffer (engine().world.features_sh is unallocated here).
        fused_adam_step_quantized_value(
            N,
            (int64_t)N * (int64_t)engine().num_sh * 3LL,
            DeviceTensorFloat2D(engine().grad.features_sh),
            sh_grad_q_packed, sh_grad_q_bounds,
            engine().optim.sh_quant_state.packed_ptr(),
            engine().optim.sh_quant_state.bounds_ptr(),
            engine().world.features_sh_quant8.packed_ptr(),
            engine().world.features_sh_quant8.bounds_ptr(),
            cfg.lr_features_sh, step + 1, per_splat_steps,
            cfg.sh_reg_weight, 0.0f,
            cfg.sh_optim_bits, /*value_bits=*/8, sh_trust, sb,
            grad_scale, zero_grad);
    } else if (cfg.sh_value_bits != 32
               && engine().world.features_sh_quant16.initialized()) {
        // 16-bit value + (4 or 8)-bit optim.
        fused_adam_step_quantized_value(
            N,
            (int64_t)N * (int64_t)engine().num_sh * 3LL,
            DeviceTensorFloat2D(engine().grad.features_sh),
            sh_grad_q_packed, sh_grad_q_bounds,
            engine().optim.sh_quant_state.packed_ptr(),
            engine().optim.sh_quant_state.bounds_ptr(),
            engine().world.features_sh_quant16.packed_ptr(),
            engine().world.features_sh_quant16.bounds_ptr(),
            cfg.lr_features_sh, step + 1, per_splat_steps,
            cfg.sh_reg_weight, 0.0f,
            cfg.sh_optim_bits, /*value_bits=*/16, sh_trust, sb,
            grad_scale, zero_grad);
    } else if (cfg.sh_optim_bits != 32 && engine().optim.sh_quant_state.initialized()) {
        // SH-quant (optim) only -- fp32 SH values.
        fused_adam_step_quantized(N,
            DeviceTensorFloat2D(engine().world.features_sh),
            DeviceTensorFloat2D(engine().grad.features_sh),
            engine().optim.sh_quant_state.packed_ptr(),
            engine().optim.sh_quant_state.bounds_ptr(),
            cfg.lr_features_sh, step + 1, per_splat_steps,
            cfg.sh_reg_weight, 0.0f,
            cfg.sh_optim_bits, sh_trust, sb,
            grad_scale, zero_grad);
    } else if (cfg.use_color_trust_region) {
        const int s1 = step + 1;
        const float beta1 = 0.9f, beta2 = 0.999f, eps = 1e-15f;
        (cfg.color_is_linear ? fused_adamtr_linear_rgb_sh_optim : fused_adamtr_rgb_sh_optim)(
            engine().world.features_sh,
            engine().grad.features_sh,
            engine().optim.g1_features_sh,
            engine().optim.g2_features_sh,
            engine().world.features_dc,
            engine().world.opacities,
            cfg.lr_features_sh,
            beta1, beta2, eps, sh_trust.eps_tr, sh_trust.sh_relative,
            cfg.sh_reg_weight, s1, sb,
            grad_scale, zero_grad
        );
    } else {
        fused_adam_step(N,
            DeviceTensorFloat2D(engine().world.features_sh),
            DeviceTensorFloat2D(engine().grad.features_sh),
            DeviceTensorFloat2D(engine().optim.g1_features_sh),
            DeviceTensorFloat2D(engine().optim.g2_features_sh),
            cfg.lr_features_sh, step + 1, per_splat_steps,
            cfg.sh_reg_weight, 0.0f, sb,
            grad_scale, zero_grad);
    }
}
