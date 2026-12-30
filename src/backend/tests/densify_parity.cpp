// Densification parity: dump a CUDA reference, compare it on Vulkan.
// Ref format: tight floats, loose floats, integer codes.
// Integer noise keys match exactly; transcendental functions allow small
// numerical differences in the loose channel.
// Relocation uses one destination per fixture because atomic compaction makes
// source/destination pairing schedule-dependent. Addition tests concurrent
// destinations, including masked stores to shared quantization words.

#include <kernels/densify/Densify.cuh>
#include <kernels/tile/IntersectTile.cuh>
#include "shaders/aabb16.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

using backend::MemcpyKind;

template <typename T>
T* upload(const std::vector<T>& host) {
    T* d = (T*)backend::device_malloc(host.size() * sizeof(T));
    backend::memcpy_sync(d, host.data(), host.size() * sizeof(T),
                         MemcpyKind::HostToDevice);
    return d;
}

template <typename T>
DeviceVector<T> dv(const void* p, int64_t n) {
    return DeviceVector<T>((T*)p, n);
}

void readback_f(std::vector<float>& acc, const float* d, int64_t n) {
    size_t off = acc.size();
    acc.resize(off + n);
    backend::memcpy_sync(acc.data() + off, d, n * sizeof(float),
                         MemcpyKind::DeviceToHost);
}

void readback_i(std::vector<int32_t>& acc, const int32_t* d, int64_t n) {
    size_t off = acc.size();
    acc.resize(off + n);
    backend::memcpy_sync(acc.data() + off, d, n * sizeof(int32_t),
                         MemcpyKind::DeviceToHost);
}

// Packed cells -> integer codes at CODE granularity (so the +-1 allowance
// applies per quantization step, not per raw byte): code_bits selects the
// element width (16 -> u16 halfwords, 8 -> bytes, 4 -> nibbles).
void readback_codes(std::vector<int32_t>& codes, const uint8_t* d,
                    int64_t n_bytes, int code_bits) {
    std::vector<uint8_t> h(n_bytes);
    backend::memcpy_sync(h.data(), d, n_bytes, MemcpyKind::DeviceToHost);
    if (code_bits == 16) {
        for (int64_t i = 0; i < n_bytes / 2; i++)
            codes.push_back(((const uint16_t*)h.data())[i]);
    } else if (code_bits == 8) {
        for (auto v : h) codes.push_back(v);
    } else {  // 4
        for (auto v : h) {
            codes.push_back(v & 0xf);
            codes.push_back((v >> 4) & 0xf);
        }
    }
}

static bool check_masked_radii() {
    const float scale = -0.5f * std::log(2.0f * std::log(127.5f));
    auto means = dv<float3>(upload(std::vector<float>(6, 0)), 2);
    auto scales = dv<float3>(upload(std::vector<float>(6, scale)), 2);
    auto opac = dv<float>(upload(std::vector<float>(2, 0)), 2);
    auto radii = dv<float>(upload(std::vector<float>(2, 0)), 2);
    auto* vm = upload<float>({1,0,0,0, 0,1,0,0, 0,0,1,0.5f, 0,0,0,1,
                              1,0,0,0, 0,1,0,0, 0,0,1,2,    0,0,0,1});
    auto* tiles = upload<int32_t>({0, 0, 1, 0});
    const unsigned full = SS_AABB16_PACK(0u, 65535u);
    const uint2 wide{full, full}, right{SS_AABB16_PACK(46000u, 65000u), full};
    auto cams = dv<int32_t>(upload<int32_t>({1, 0, 1, 0}), 4);
    auto ids = dv<int32_t>(upload<int32_t>({1, 1, 0, 0}), 4);

    for (bool packed : {false, true}) {
        auto* boxes = packed ? upload<uint2>({right, right, wide, wide}) :
                               upload<uint2>({wide, right, wide, right});
        DeviceTensor2D<uint2> aabb(boxes, packed ? 4 : 2, packed ? 1 : 2);
        radii.zero();
        accumulate_active_radii(2, 2, means, scales, opac, DeviceTensor2D<float4>((float4*)vm, 2, 4),
                                aabb, 16, 8, packed ? &cams : nullptr, packed ? &ids : nullptr,
                                tiles, 0, radii);
        std::vector<float> got;
        readback_f(got, radii.data_ptr(), 2);
        backend::device_free(boxes);
        // Unit sphere at distance two in the active view. The nearer view is masked.
        if (!(std::fabs(got[0] - (2 - std::sqrt(3.0f))) < 1e-5f && got[1] == 0))
            return false;
    }

    auto visits = dv<uint32_t>(upload<uint32_t>({visit_step(0, false), visit_step(0, true)}), 2);
    auto large = dv<float>(upload<float>({2, 2}), 2);
    const float inf = std::numeric_limits<float>::infinity();
    densify_clip_scale_tensor(2, large, scales, nullptr, visits, 1, inf, inf);
    std::vector<float> clipped;
    readback_f(clipped, (float*)scales.data_ptr(), 6);
    return clipped[0] == scale && std::fabs(clipped[3] - (scale - std::log(2.0f))) < 1e-5f;
}

int main(int argc, char** argv) {
    if (argc != 3 ||
        (std::strcmp(argv[1], "dump") && std::strcmp(argv[1], "compare"))) {
        std::fprintf(stderr, "usage: %s dump|compare <ref.bin>\n", argv[0]);
        return 2;
    }
    if (!check_masked_radii()) {
        std::fprintf(stderr, "masked camera radius or visit-gated clipping failed\n");
        return 1;
    }
    const bool dumping = std::strcmp(argv[1], "dump") == 0;

    std::mt19937 rng(260716u);
    auto uf = [&](float lo, float hi) {
        return lo + (hi - lo) * (float)(rng() & 0xffffff) / 16777215.0f;
    };

    static constexpr int64_t N = 3000;      // current splats
    static constexpr int64_t MAX_ADD = 600; // append headroom
    static constexpr int64_t CAP = N + MAX_ADD;

    std::vector<float> acc;    // tight floats
    std::vector<float> lacc;   // loose floats (sampling/noise downstream)
    std::vector<int32_t> codes;

    // ---- densify_clip_scale (tight) ----
    {
        std::vector<float> radii(N), scales(3 * N), opacs(N);
        for (auto& v : radii) v = uf(0.f, 60.f);
        for (auto& v : scales) v = uf(-4.f, 1.f);
        for (auto& v : opacs) v = uf(-4.f, 4.f);
        const float inf = std::numeric_limits<float>::infinity();
        // (max2d, hardness, max3d, clip opacs)
        const float ccfg[2][4] = {{25.f, 8.f, inf, 1.f},
                                  {inf, inf, 0.8f, 0.f}};
        for (auto& c : ccfg) {
            float* d_radii = upload(radii);
            float* d_scales = upload(scales);
            float* d_opacs = upload(opacs);
            densify_clip_scale_tensor(N, dv<float>(d_radii, N),
                                      dv<float3>(d_scales, N),
                                      c[3] != 0.f ? d_opacs : nullptr,
                                      DeviceVector<uint32_t>(), c[0],
                                      c[1], c[2]);
            backend::device_synchronize();
            readback_f(acc, d_scales, 3 * N);
            readback_f(acc, d_opacs, N);
        }
    }

    // ---- exploration noise (loose: randn3 float hashing) ----
    {
        std::vector<float> means(3 * N), scales(3 * N), quats(4 * N),
            opacs(N), radii(N);
        for (auto& v : means) v = uf(-2.f, 2.f);
        for (auto& v : scales) v = uf(-5.f, -1.f);
        for (auto& v : quats) v = uf(-1.f, 1.f);
        for (auto& v : opacs) v = uf(-4.f, 4.f);
        for (int64_t i = 0; i < N; i++)
            radii[i] = (i % 7 == 0) ? 0.f : uf(0.5f, 40.f);

        float* d_scales = upload(scales);
        float* d_quats = upload(quats);
        float* d_opacs = upload(opacs);
        float* d_means2 = upload(means);
        float* d_radii = upload(radii);
        revised_add_noise_tensor(N, 5e-2f, dv<float>(d_radii, N),
                                 dv<float3>(d_means2, N),
                                 dv<float3>(d_scales, N),
                                 dv<float4>(d_quats, N),
                                 dv<float>(d_opacs, N),
                                 DeviceVector<float>(), 1.0f, 27);
        backend::device_synchronize();
        readback_f(lacc, d_means2, 3 * N);

        // gated on the peak weight: half the splats look hidden (peak far under opacity)
        std::vector<float> peak(N);
        for (int64_t i = 0; i < N; ++i) peak[i] = (i % 2) ? 0.5f : 2e-3f;
        float* d_means3 = upload(means);
        float* d_peak = upload(peak);
        revised_add_noise_tensor(N, 5e-2f, dv<float>(d_radii, N),
                                 dv<float3>(d_means3, N),
                                 dv<float3>(d_scales, N),
                                 dv<float4>(d_quats, N),
                                 dv<float>(d_opacs, N),
                                 dv<float>(d_peak, N), 0.5f, 27);
        backend::device_synchronize();
        readback_f(lacc, d_means3, 3 * N);
    }

    // ---- long-axis-split relocate/add ----
    // Shared per-config splat-model construction. sh_optim_bits in
    // {32, 8, 4}; sh_value_bits in {32, 8, 16}.
    struct Model {
        int64_t num_sh, num_sh_buffer;
        int sh_optim_bits, sh_value_bits;
        bool bounds_per_splat, non_sh;
        // device buffers
        float *means, *quats, *scales, *opacs, *dc, *sh;
        float *g1[5], *g2[5];           // means/quats/scales/opacs/dc
        float *g1_sh, *g2_sh;           // fp32 SH state
        uint8_t* sh_state_packed;       // quantized SH state (aliased g1/g2)
        float* sh_state_bounds;         // float4 blocks
        uint8_t* sh_value_packed;
        float* sh_value_bounds;         // float2 blocks
        uint8_t* nq_packed[5];
        float* nq_bounds[5];
        float* projective_state;
        float* projective_information;
        float* accum;                   // float2 [CAP]
        int32_t* bias_steps;
        uint32_t* visit;                // core/SplatVisitState.h counters
        int64_t sh_state_bytes, sh_value_bytes;
        int64_t sh_state_bound_f, sh_value_bound_f;
        NonShQuantState nq{};
    };
    const int prims[5] = {3, 4, 3, 1, 3};

    auto build_model = [&](int sh_optim_bits, int sh_value_bits,
                           bool bounds_per_splat, bool non_sh,
                           int64_t num_sh, int64_t num_sh_buffer,
                           int64_t special_lowopac,
                           int64_t special_nan,
                           int64_t special_dead_scale) -> Model {
        Model m{};
        m.num_sh = num_sh;
        m.num_sh_buffer = num_sh_buffer;
        m.sh_optim_bits = sh_optim_bits;
        m.sh_value_bits = sh_value_bits;
        m.bounds_per_splat = bounds_per_splat;
        m.non_sh = non_sh;

        std::vector<float> means(3 * CAP), quats(4 * CAP), scales(3 * CAP),
            opacs(CAP), dc(3 * CAP);
        for (auto& v : means) v = uf(-2.f, 2.f);
        for (auto& v : quats) v = uf(-1.f, 1.f);
        for (auto& v : scales) v = uf(-4.f, 0.f);
        for (auto& v : dc) v = uf(-1.5f, 1.5f);
        // opacities: all clearly above the relocation threshold except the
        // designated low-opacity splat
        for (auto& v : opacs) v = uf(0.5f, 4.f);
        if (special_lowopac >= 0) opacs[special_lowopac] = -8.f;
        if (special_nan >= 0)
            means[3 * special_nan] = std::numeric_limits<float>::quiet_NaN();
        // exp() of this is not a positive normal float: the splat is gone
        // for good, and relocation has to recycle it.
        if (special_dead_scale >= 0)
            for (int k = 0; k < 3; k++)
                scales[3 * special_dead_scale + k] = -90.f;
        m.means = upload(means);
        m.quats = upload(quats);
        m.scales = upload(scales);
        m.opacs = upload(opacs);
        m.dc = upload(dc);
        std::vector<float> depth_state(4*CAP);
        for (int64_t i = 0; i < CAP; ++i) {
            for (int k = 0; k < 3; ++k) depth_state[4*i+k] = dc[3*i+k];
            depth_state[4*i+3] = 42;
        }
        m.projective_state = upload(depth_state);
        std::vector<float> information(CAP);
        for (int64_t i = 0; i < CAP; ++i) information[i] = dc[3*i]*dc[3*i]+1;
        m.projective_information = upload(information);

        if (sh_value_bits == 32) {
            std::vector<float> sh(3 * num_sh * CAP);
            for (auto& v : sh) v = uf(-0.5f, 0.5f);
            m.sh = upload(sh);
        } else {
            // The FPBO layout (bounds_per_splat) addresses whole 256-splat
            // blocks of whole words -- see docs/notes/sh-quant-layout.md.
            int64_t cells = bounds_per_splat
                ? sh_fpbo_cells(CAP, (uint32_t)num_sh_buffer)
                : 3 * num_sh_buffer * CAP;
            m.sh_value_bytes = cells * (sh_value_bits == 16 ? 2 : 1);
            std::vector<uint8_t> pk(m.sh_value_bytes);
            for (auto& v : pk) v = (uint8_t)(rng() & 0xff);
            m.sh_value_packed = upload(pk);
            m.sh_value_bound_f =
                2 * (bounds_per_splat ? (CAP + 255) / 256
                                      : (cells + 255) / 256);
            std::vector<float> bd(m.sh_value_bound_f);
            for (int64_t b = 0; b < m.sh_value_bound_f / 2; b++) {
                bd[2 * b] = uf(-1.f, -0.1f);
                bd[2 * b + 1] = uf(0.1f, 1.f);
            }
            m.sh_value_bounds = upload(bd);
        }

        if (sh_optim_bits == 32) {
            std::vector<float> g(3 * num_sh * CAP);
            for (auto& v : g) v = uf(-0.02f, 0.02f);
            m.g1_sh = upload(g);
            for (auto& v : g) v = uf(0.f, 4e-4f);
            m.g2_sh = upload(g);
        } else {
            // state stride is 3 * num_sh cells per splat (see FusedAppearanceOptim.cu)
            int64_t cells = bounds_per_splat
                ? sh_fpbo_cells(CAP, (uint32_t)num_sh)
                : 3 * num_sh * CAP;
            m.sh_state_bytes = cells * (sh_optim_bits == 8 ? 2 : 1);
            std::vector<uint8_t> pk(m.sh_state_bytes);
            for (auto& v : pk) v = (uint8_t)(rng() & 0xff);
            m.sh_state_packed = upload(pk);
            m.sh_state_bound_f =
                4 * (bounds_per_splat ? (CAP + 255) / 256
                                      : (cells + 255) / 256);
            std::vector<float> bd(m.sh_state_bound_f);
            for (int64_t b = 0; b < m.sh_state_bound_f / 4; b++) {
                bd[4 * b] = uf(-2.f, -0.5f);
                bd[4 * b + 1] = uf(0.5f, 2.f);
                bd[4 * b + 2] = uf(0.f, 5.f);
                bd[4 * b + 3] = uf(20.f, 30.f);
            }
            m.sh_state_bounds = upload(bd);
        }

        if (non_sh) {
            const int64_t nb = (CAP + 255) / 256;
            for (int a = 0; a < 5; a++) {
                std::vector<uint8_t> pk(prims[a] * CAP * 4);
                for (auto& v : pk) v = (uint8_t)(rng() & 0xff);
                m.nq_packed[a] = upload(pk);
                std::vector<float> bd(nb * 4);
                for (int64_t b = 0; b < nb; b++) {
                    bd[4 * b] = uf(-2.f, -0.5f);
                    bd[4 * b + 1] = uf(0.5f, 2.f);
                    bd[4 * b + 2] = uf(0.f, 5.f);
                    bd[4 * b + 3] = uf(20.f, 30.f);
                }
                m.nq_bounds[a] = upload(bd);
            }
            m.nq.enabled = true;
            m.nq.means_packed = m.nq_packed[0];
            m.nq.quats_packed = m.nq_packed[1];
            m.nq.scales_packed = m.nq_packed[2];
            m.nq.opacities_packed = m.nq_packed[3];
            m.nq.features_dc_packed = m.nq_packed[4];
            m.nq.means_bounds = (float4*)m.nq_bounds[0];
            m.nq.quats_bounds = (float4*)m.nq_bounds[1];
            m.nq.scales_bounds = (float4*)m.nq_bounds[2];
            m.nq.opacities_bounds = (float4*)m.nq_bounds[3];
            m.nq.features_dc_bounds = (float4*)m.nq_bounds[4];
        } else {
            for (int a = 0; a < 5; a++) {
                std::vector<float> g(prims[a] * CAP);
                for (auto& v : g) v = uf(-0.02f, 0.02f);
                m.g1[a] = upload(g);
                for (auto& v : g) v = uf(0.f, 4e-4f);
                m.g2[a] = upload(g);
            }
        }

        // accum weights: wide multiplicative spread so sort-key near-ties
        // (the cross-backend flip risk) are rare
        std::vector<float> accum(2 * CAP);
        for (int64_t i = 0; i < CAP; i++) {
            accum[2 * i] = std::exp(uf(-3.f, 3.f));
            accum[2 * i + 1] = (float)(int)uf(0.f, 3.f);
        }
        m.accum = upload(accum);

        std::vector<int32_t> steps(CAP);
        for (auto& v : steps) v = 1 + (int32_t)(rng() % 40);
        m.bias_steps = upload(steps);
        // renders 0..99 | unrendered 0..59, all under the stale threshold
        std::vector<int32_t> visit(CAP);
        for (auto& v : visit)
            v = (int32_t)((rng() % 100u) | ((rng() % 60u) << 16));
        m.visit = (uint32_t*)upload(visit);
        return m;
    };
    auto set_visit = [&](Model& m, int64_t idx, uint32_t renders, uint32_t streak) {
        uint32_t v = renders | (streak << 16);
        backend::memcpy_sync(m.visit + idx, &v, sizeof v, MemcpyKind::HostToDevice);
    };

    auto readback_model = [&](const Model& m) {
        readback_f(lacc, m.means, 3 * CAP);
        readback_f(lacc, m.quats, 4 * CAP);
        readback_f(lacc, m.scales, 3 * CAP);
        readback_f(lacc, m.opacs, CAP);
        readback_f(lacc, m.dc, 3 * CAP);
        readback_f(lacc, (const float*)m.accum, 2 * CAP);
        readback_i(codes, m.bias_steps, CAP);
        readback_i(codes, (const int32_t*)m.visit, CAP);
        if (m.sh_value_bits == 32)
            readback_f(lacc, m.sh, 3 * m.num_sh * CAP);
        else
            readback_codes(codes, m.sh_value_packed, m.sh_value_bytes,
                           m.sh_value_bits);
        if (m.sh_optim_bits == 32) {
            readback_f(lacc, m.g1_sh, 3 * m.num_sh * CAP);
            readback_f(lacc, m.g2_sh, 3 * m.num_sh * CAP);
        } else {
            // 8-bit cells hold (u_q, log_s_q) byte pairs; 4-bit cells hold
            // the joint nibbles — both split into per-code elements.
            readback_codes(codes, m.sh_state_packed, m.sh_state_bytes,
                           m.sh_optim_bits);
        }
        for (int a = 0; a < 5; a++) {
            if (m.non_sh) {
                readback_codes(codes, m.nq_packed[a], prims[a] * CAP * 4,
                               16);
            } else {
                readback_f(lacc, m.g1[a], prims[a] * CAP);
                readback_f(lacc, m.g2[a], prims[a] * CAP);
            }
        }
    };

    // Argument pack shared by the two API calls.
    auto check_projective_state = [&](const Model& m) {
        std::vector<float> colors(3*CAP), state(4*CAP), information(CAP);
        backend::memcpy_sync(colors.data(),m.dc,colors.size()*4,MemcpyKind::DeviceToHost);
        backend::memcpy_sync(state.data(),m.projective_state,state.size()*4,MemcpyKind::DeviceToHost);
        backend::memcpy_sync(information.data(),m.projective_information,information.size()*4,MemcpyKind::DeviceToHost);
        for (int64_t i = 0; i < CAP; ++i) {
            if (information[i] != colors[3*i]*colors[3*i]+1)
                throw std::runtime_error("split child lost its bearing information");
            for (int k = 0; k < 3; ++k)
                if (colors[3*i+k] != state[4*i+k])
                    throw std::runtime_error("split child lost its parent's projective state");
            if (state[4*i+3] != 42) throw std::runtime_error("split child lost its optimizer age");
        }
    };

    auto call_relocate_las = [&](Model& m, float min_opacity, uint32_t seed,
                                 float* max_weight = nullptr,
                                 bool dead_by_opacity = true,
                                 int64_t* num_dead = nullptr,
                                 float min_split_opacity = 0.0f,
                                 float min_weight = 0.0f,
                                 float* sample = nullptr, float* score = nullptr,
                                 bool reset_parent = false, float min_relocate_fraction = 0.0f) {
        const int64_t moved = relocate_splats_with_long_axis_split_tensor(
            N, min_opacity, /*split_opacity_k=*/0.6f, min_split_opacity, reset_parent,
            min_relocate_fraction, /*low_cost_min_age=*/10.0f, /*adam_beta2=*/0.999f,
            dv<float3>(m.means, CAP), dv<float4>(m.quats, CAP),
            dv<float3>(m.scales, CAP), dv<float>(m.opacs, CAP),
            dv<float3>(m.dc, CAP),
            dv<float3>(m.sh, m.sh ? m.num_sh * CAP : 0),
            dv<float3>(m.g1[0], m.g1[0] ? CAP : 0),
            dv<float4>(m.g1[1], m.g1[1] ? CAP : 0),
            dv<float3>(m.g1[2], m.g1[2] ? CAP : 0),
            dv<float>(m.g1[3], m.g1[3] ? CAP : 0),
            dv<float3>(m.g1[4], m.g1[4] ? CAP : 0),
            dv<float3>(m.sh_optim_bits == 32 ? (void*)m.g1_sh
                                             : (void*)m.sh_state_packed,
                       0),
            dv<float3>(m.g2[0], m.g2[0] ? CAP : 0),
            dv<float4>(m.g2[1], m.g2[1] ? CAP : 0),
            dv<float3>(m.g2[2], m.g2[2] ? CAP : 0),
            dv<float>(m.g2[3], m.g2[3] ? CAP : 0),
            dv<float3>(m.g2[4], m.g2[4] ? CAP : 0),
            dv<float3>(m.sh_optim_bits == 32 ? (void*)m.g2_sh
                                             : (void*)m.sh_state_packed,
                       0),
            dv<float2>(m.accum, CAP), dv<float2>(sample, sample ? CAP : 0),
            dv<float2>(score, score ? CAP : 0),
            dv<int32_t>(m.bias_steps, CAP), dv<uint32_t>(m.visit, CAP), /*dead_after_steps=*/100u,
            dv<float>(max_weight, max_weight ? CAP : 0), min_weight, dead_by_opacity,
            m.sh_optim_bits, (int)m.num_sh,
            dv<float4>(m.sh_state_bounds, m.sh_state_bound_f / 4),
            m.bounds_per_splat, dv<uint8_t>(m.sh_value_packed,
                                            m.sh_value_bytes),
            dv<float2>(m.sh_value_bounds, m.sh_value_bound_f / 2),
            m.sh_value_bits, m.bounds_per_splat, (int)m.num_sh_buffer, m.nq, dv<float4>(m.projective_state, CAP), dv<float>(m.projective_information, CAP),
            seed, /*max_relocate=*/0, num_dead);
        backend::device_synchronize();
        check_projective_state(m);
        return moved;
    };

    auto call_add_las = [&](Model& m, int64_t num_add, uint32_t seed,
                            float* max_weight = nullptr,
                            float min_split_opacity = 0.0f,
                            float* oversize = nullptr, float oversize_blend = 0.0f,
                            float* sample = nullptr, float* score = nullptr,
                            bool reset_parent = false) {
        const int64_t added = add_splats_with_long_axis_split_tensor(
            N, num_add, /*split_opacity_k=*/0.6f, min_split_opacity, reset_parent,
            dv<float3>(m.means, CAP), dv<float4>(m.quats, CAP),
            dv<float3>(m.scales, CAP), dv<float>(m.opacs, CAP),
            dv<float3>(m.dc, CAP),
            dv<float3>(m.sh, m.sh ? m.num_sh * CAP : 0),
            dv<float3>(m.g1[0], m.g1[0] ? CAP : 0),
            dv<float4>(m.g1[1], m.g1[1] ? CAP : 0),
            dv<float3>(m.g1[2], m.g1[2] ? CAP : 0),
            dv<float>(m.g1[3], m.g1[3] ? CAP : 0),
            dv<float3>(m.g1[4], m.g1[4] ? CAP : 0),
            dv<float3>(m.sh_optim_bits == 32 ? (void*)m.g1_sh
                                             : (void*)m.sh_state_packed,
                       0),
            dv<float3>(m.g2[0], m.g2[0] ? CAP : 0),
            dv<float4>(m.g2[1], m.g2[1] ? CAP : 0),
            dv<float3>(m.g2[2], m.g2[2] ? CAP : 0),
            dv<float>(m.g2[3], m.g2[3] ? CAP : 0),
            dv<float3>(m.g2[4], m.g2[4] ? CAP : 0),
            dv<float3>(m.sh_optim_bits == 32 ? (void*)m.g2_sh
                                             : (void*)m.sh_state_packed,
                       0),
            dv<float2>(m.accum, CAP), dv<float2>(sample, sample ? CAP : 0),
            dv<float2>(score, score ? CAP : 0),
            dv<float>(oversize, oversize ? CAP : 0), oversize_blend,
            dv<int32_t>(m.bias_steps, CAP), dv<uint32_t>(m.visit, CAP),
            dv<float>(max_weight, max_weight ? CAP : 0),
            m.sh_optim_bits, (int)m.num_sh,
            dv<float4>(m.sh_state_bounds, m.sh_state_bound_f / 4),
            m.bounds_per_splat, dv<uint8_t>(m.sh_value_packed,
                                            m.sh_value_bytes),
            dv<float2>(m.sh_value_bounds, m.sh_value_bound_f / 2),
            m.sh_value_bits, m.bounds_per_splat, (int)m.num_sh_buffer, m.nq, dv<float4>(m.projective_state, CAP), dv<float>(m.projective_information, CAP),
            seed);
        backend::device_synchronize();
        check_projective_state(m);
        return added;
    };

    // A recycled splat must come back alive. Parity cannot see this on its
    // own: both backends leaving the dead splat where it is compares equal.
    bool revived_ok = true;
    auto check_revived = [&](const Model& m, int64_t idx, const char* what) {
        float sc[3];
        backend::memcpy_sync(sc, m.scales + 3 * idx, sizeof sc,
                             MemcpyKind::DeviceToHost);
        float hi = std::max(std::max(sc[0], sc[1]), sc[2]);
        if (!(hi > -87.336548f)) {
            std::printf("densify_parity: %s left splat %lld dead "
                        "(max log scale %g)\n", what, (long long)idx, hi);
            revived_ok = false;
        }
    };

    // A split keeps its source's DC, so splats sharing a DC must decode the
    // same value-codec row. Parity cannot see a clipped copy on its own: both
    // backends clipping alike compares equal.
    bool inherit_ok = true;
    auto check_inherited = [&](const Model& m, int64_t n, const char* what) {
        std::vector<float> dc(3 * n), bd(m.sh_value_bound_f);
        std::vector<uint8_t> pk(m.sh_value_bytes);
        backend::memcpy_sync(dc.data(), m.dc, dc.size() * 4,
                             MemcpyKind::DeviceToHost);
        backend::memcpy_sync(bd.data(), m.sh_value_bounds, bd.size() * 4,
                             MemcpyKind::DeviceToHost);
        backend::memcpy_sync(pk.data(), m.sh_value_packed, pk.size(),
                             MemcpyKind::DeviceToHost);
        const int64_t R = 3 * m.num_sh_buffer;
        const double qmax = m.sh_value_bits == 16 ? 65535.0 : 255.0;
        auto cell_value = [&](int64_t g, int64_t c, double* quantum) {
            int64_t cell = m.bounds_per_splat
                               ? (g >> 8) * ((R + 1) >> 1) * 512 +
                                     (g & 255) * 2 + (c >> 1) * 512 + (c & 1)
                               : g * R + c;
            int64_t b = m.bounds_per_splat ? g / 256 : cell / 256;
            double q = m.sh_value_bits == 16
                           ? (double)(pk[2 * cell] | (pk[2 * cell + 1] << 8))
                           : (double)pk[cell];
            double lo = bd[2 * b], hi = bd[2 * b + 1];
            *quantum = (hi - lo) / qmax;
            return lo + (hi - lo) * q / qmax;
        };
        std::map<std::array<float, 3>, int64_t> first;
        int64_t pairs = 0, bad = 0;
        double worst = 0;
        for (int64_t g = 0; g < n; g++) {
            std::array<float, 3> key{dc[3 * g], dc[3 * g + 1], dc[3 * g + 2]};
            auto [it, fresh] = first.emplace(key, g);
            if (fresh) continue;
            pairs++;
            bool row_ok = true;
            for (int64_t c = 0; c < 3 * m.num_sh; c++) {
                double qa = 0, qb = 0;
                double d = std::fabs(cell_value(it->second, c, &qa) -
                                     cell_value(g, c, &qb));
                worst = std::max(worst, d / (qa + qb));
                row_ok = row_ok && d <= qa + qb;
            }
            bad += row_ok ? 0 : 1;
        }
        if (pairs == 0 || bad != 0) {
            std::printf("densify_parity: %s: %lld of %lld copied rows differ "
                        "from their source (worst %.3g quanta)\n", what,
                        (long long)bad, (long long)pairs, worst);
            inherit_ok = false;
        }
    };

    // Export scores follow copied splats without changing sampling weights.
    const auto rng_before_export_tests = rng;
    for (bool relocate : {false, true}) {
        Model m = build_model(32, 32, false, false, 15, 15, relocate ? 517 : -1, -1, -1);
        std::vector<float> dc(3 * CAP), weights(2 * CAP, 1.f), scores(2 * CAP, -1.f);
        backend::memcpy_sync(dc.data(), m.dc, dc.size() * sizeof(float), MemcpyKind::DeviceToHost);
        std::map<std::array<float, 3>, float> by_color;
        for (int64_t i = 0; i < N; ++i) {
            scores[2*i] = float(i + 1);
            by_color[{dc[3*i], dc[3*i+1], dc[3*i+2]}] = scores[2*i];
        }
        float* d_weights = upload(weights);
        float* d_scores = upload(scores);
        if (relocate)
            call_relocate_las(m, 0.005f, 19u, nullptr, true, nullptr, 0.f, 0.f, d_weights, d_scores);
        else
            call_add_las(m, 100, 19u, nullptr, 0.f, nullptr, 0.f, d_weights, d_scores);
        backend::memcpy_sync(dc.data(), m.dc, dc.size() * sizeof(float), MemcpyKind::DeviceToHost);
        backend::memcpy_sync(scores.data(), d_scores, scores.size() * sizeof(float), MemcpyKind::DeviceToHost);
        std::vector<float> after(weights.size());
        backend::memcpy_sync(after.data(), d_weights, after.size() * sizeof(float), MemcpyKind::DeviceToHost);
        if (after != weights) throw std::runtime_error("score export changed sampling weights");
        if (relocate && scores[2*517] == 518.f)
            throw std::runtime_error("score test did not relocate the dead splat");
        const int64_t first = relocate ? 517 : N;
        const int64_t end = relocate ? 518 : N + 100;
        for (int64_t i = first; i < end; ++i) {
            auto it = by_color.find({dc[3*i], dc[3*i+1], dc[3*i+2]});
            if (it == by_color.end() || scores[2*i] != it->second)
                throw std::runtime_error("split child lost its export score");
        }
        backend::device_free(d_weights);
        backend::device_free(d_scores);
    }

    {
        const auto seed = rng;
        Model baseline = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        rng = seed;
        Model with_score = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        std::vector<float> weights(2 * CAP, 1.f), scores(2 * CAP, 2.f);
        float* w0 = upload(weights);
        float* w1 = upload(weights);
        float* out = upload(scores);
        const auto n0 = call_add_las(baseline, 100, 23u, nullptr, 0.f, nullptr, 0.f, w0);
        const auto n1 = call_add_las(with_score, 100, 23u, nullptr, 0.f, nullptr, 0.f, w1, out);
        if (n0 != 100 || n1 != n0) throw std::runtime_error("score export changed split count");
        std::vector<float> a(3 * CAP), b(3 * CAP);
        for (auto pair : {std::make_pair(baseline.means, with_score.means),
                          std::make_pair(baseline.scales, with_score.scales),
                          std::make_pair(baseline.dc, with_score.dc)}) {
            backend::memcpy_sync(a.data(), pair.first, a.size() * sizeof(float), MemcpyKind::DeviceToHost);
            backend::memcpy_sync(b.data(), pair.second, b.size() * sizeof(float), MemcpyKind::DeviceToHost);
            if (a != b) throw std::runtime_error("score export changed split result");
        }
        backend::device_free(w0);
        backend::device_free(w1);
        backend::device_free(out);
    }
    rng = rng_before_export_tests;

    // relocate (long-axis split): exactly one relocating splat per config
    {
        // fp32, low-opacity trigger
        Model m = build_model(32, 32, false, false, 15, 15, /*lowopac=*/517,
                              /*nan=*/-1, -1);
        call_relocate_las(m, 0.005f, 11u);
        readback_model(m);
    }
    {
        // 8-bit SH state + 16-bit value codec (FPBO layouts) + non-SH
        // quant, non-finite trigger
        Model m = build_model(8, 16, true, true, 15, 15, -1, /*nan=*/1234, -1);
        call_relocate_las(m, 0.005f, 22u);
        readback_model(m);
    }
    {
        // 4-bit SH state + 8-bit value codec (per-cell layouts), degree
        // warmup (num_sh < num_sh_buffer)
        Model m = build_model(4, 8, false, false, 8, 15, /*lowopac=*/2718,
                              -1, -1);
        call_relocate_las(m, 0.005f, 33u);
        readback_model(m);
    }
    {
        // the split parent restarts its optimizer state too: fp32, then quantized
        Model m = build_model(32, 32, false, false, 15, 15, /*lowopac=*/911, -1, -1);
        call_relocate_las(m, 0.005f, 191u, nullptr, true, nullptr, 0.f, 0.f, nullptr, nullptr,
                          /*reset_parent=*/true);
        readback_model(m);
    }
    {
        Model m = build_model(8, 16, true, true, 15, 15, /*lowopac=*/912, -1, -1);
        call_relocate_las(m, 0.005f, 192u, nullptr, true, nullptr, 0.f, 0.f, nullptr, nullptr,
                          /*reset_parent=*/true);
        readback_model(m);
    }

    {
        // dead-scale trigger: too small for exp() to stay normal
        Model m = build_model(32, 32, false, false, 15, 15, -1, -1,
                              /*dead_scale=*/1729);
        call_relocate_las(m, 0.005f, 121u);
        check_revived(m, 1729, "relocate_las");
        readback_model(m);
    }
    {
        // stale trigger: unrendered past dead_after_steps; the counters of
        // the revived splat and of its source both come back zero
        Model m = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        set_visit(m, 2424, /*renders=*/7u, /*streak=*/300u);
        call_relocate_las(m, 0.005f, 141u);
        std::vector<int32_t> vis(N);
        backend::memcpy_sync(vis.data(), m.visit, N * sizeof(int32_t),
                             MemcpyKind::DeviceToHost);
        int zeros = 0;
        for (int64_t i = 0; i < N; i++) zeros += vis[i] == 0;
        if (vis[2424] != 0 || zeros != 2) {
            std::printf("densify_parity: stale relocate reset %d counters "
                        "(splat 2424 = %d), expected 2\n", zeros, vis[2424]);
            revived_ok = false;
        }
        readback_model(m);
    }

    // Low-cost relocation: the cheapest judgeable splats top the dead up to
    // the share, and do not count as dead. Self-checked, not dumped.
    for (int test = 0; test < 6; test++) {
        const int quant = test & 1;
        // No dead splats, a 64th dead to top up, and more dead than the share.
        const float min_opacity = test < 2 ? 1e-9f : 0.005f;
        const float fraction = test < 4 ? 1.0f / 16.0f : 1.0f / 128.0f;
        Model m = quant ? build_model(8, 16, true, true, 15, 15, -1, -1, -1)
                        : build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        const float min_age = 10.0f, beta2 = 0.999f;
        auto sg = [](float x) { return 1.0f / (1.0f + std::exp(-x)); };
        std::vector<float> op(N), g2(N);
        std::vector<int32_t> age(N), after(N);
        backend::memcpy_sync(op.data(), m.opacs, N * sizeof(float), MemcpyKind::DeviceToHost);
        backend::memcpy_sync(age.data(), m.bias_steps, N * sizeof(int32_t),
                             MemcpyKind::DeviceToHost);
        if (!quant)
            backend::memcpy_sync(g2.data(), m.g2[3], N * sizeof(float),
                                 MemcpyKind::DeviceToHost);
        if (test >= 2) {
            for (int64_t i = 0; i < N; i += 64) op[i] = -8.f;
            backend::memcpy_sync(m.opacs, op.data(), N * sizeof(float),
                                 MemcpyKind::HostToDevice);
        }
        int64_t judged = 0, dead = 0;
        std::vector<float> cost(N, std::numeric_limits<float>::infinity());
        for (int64_t i = 0; i < N; i++) {
            const float o = sg(op[i]);
            dead += o <= min_opacity;
            if ((float)age[i] < min_age || o < kLowCostMinOpacity) continue;
            judged++;
            if (quant) continue;
            const float v = g2[i] / (1.0f - std::pow(beta2, (float)age[i]));
            if (v > 0.0f) cost[i] = v / std::max((1.0f - o) * (1.0f - o), 1e-6f);
        }
        int64_t num_dead = -1;
        const int64_t moved = call_relocate_las(m, min_opacity, 211u + test, nullptr, true,
                                                &num_dead, 0.f, 0.f, nullptr, nullptr, false,
                                                fraction);
        backend::memcpy_sync(after.data(), m.bias_steps, N * sizeof(int32_t),
                             MemcpyKind::DeviceToHost);
        int64_t restarted = 0, unjudged = 0;
        float worst_moved = 0.0f, best_kept = std::numeric_limits<float>::infinity();
        for (int64_t i = 0; i < N; i++) {
            const bool was_dead = sg(op[i]) <= min_opacity;
            if (after[i] == 0) {
                restarted++;
                if (was_dead) continue;
                unjudged += (float)age[i] < min_age || sg(op[i]) < kLowCostMinOpacity;
                if (!quant) worst_moved = std::max(worst_moved, cost[i]);
            } else if (!quant && !was_dead) {
                best_kept = std::min(best_kept, cost[i]);
            }
        }
        const float top_up = fraction - (float)dead / (float)N;
        const int64_t want = dead + (top_up > 0.0f ? (int64_t)(top_up * (float)judged) : 0);
        const bool branch = test < 2 ? dead == 0
                          : test < 4 ? dead > 0 && top_up > 0.0f : top_up <= 0.0f;
        if (!branch || num_dead != dead || moved != restarted || unjudged != 0 ||
            std::llabs(moved - want) > 2 || (!quant && worst_moved > best_kept * 1.001f)) {
            std::printf("densify_parity: low-cost relocation (test %d) moved %lld of %lld "
                        "judged (want %lld), %lld restarted, %lld unjudged, %lld dead of "
                        "%lld, cost %g moved vs %g kept\n", test, (long long)moved,
                        (long long)judged, (long long)want, (long long)restarted,
                        (long long)unjudged, (long long)num_dead, (long long)dead,
                        worst_moved, best_kept);
            revived_ok = false;
        }
    }

    // Three dead splats to every live one: each live splat revives exactly one,
    // and a splat left dead is left alone. Drawing past the live ones splits
    // dead sources, which are also destinations. Self-checked, not dumped.
    {
        Model m = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        std::vector<float> op(N), before(3 * N), after(3 * N);
        backend::memcpy_sync(op.data(), m.opacs, N * sizeof(float),
                             MemcpyKind::DeviceToHost);
        backend::memcpy_sync(before.data(), m.means, 3 * N * sizeof(float),
                             MemcpyKind::DeviceToHost);
        const float dead_logit = std::log(0.005f / 0.995f);
        int64_t live = 0;
        for (int64_t i = 0; i < N; i++) {
            if (i % 4 != 0) op[i] = -8.f;
            else live++;
        }
        backend::memcpy_sync(m.opacs, op.data(), N * sizeof(float),
                             MemcpyKind::HostToDevice);
        call_relocate_las(m, 0.005f, 131u);
        backend::memcpy_sync(op.data(), m.opacs, N * sizeof(float),
                             MemcpyKind::DeviceToHost);
        backend::memcpy_sync(after.data(), m.means, 3 * N * sizeof(float),
                             MemcpyKind::DeviceToHost);
        int64_t dead_after = 0, dead_moved = 0;
        for (int64_t i = 0; i < N; i++) {
            if (!(op[i] <= dead_logit)) continue;
            dead_after++;
            dead_moved += std::memcmp(&before[3 * i], &after[3 * i],
                                      3 * sizeof(float)) != 0;
        }
        if (dead_after != N - 2 * live || dead_moved != 0) {
            std::printf("densify_parity: relocate_las with dead splats in the "
                        "majority left %lld dead (want %lld), %lld of them "
                        "moved\n", (long long)dead_after,
                        (long long)(N - 2 * live), (long long)dead_moved);
            revived_ok = false;
        }
    }

    // add (long-axis split): many deterministic dst splats
    {
        Model m = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        call_add_las(m, 555, 44u);
        readback_model(m);
    }
    {
        Model m = build_model(8, 16, true, true, 15, 15, -1, -1, -1);
        call_add_las(m, 600, 55u);
        check_inherited(m, N + 600, "add_las q16");
        readback_model(m);
    }
    {
        Model m = build_model(4, 8, false, false, 8, 15, -1, -1, -1);
        call_add_las(m, 333, 66u);
        check_inherited(m, N + 333, "add_las q8");
        readback_model(m);
    }
    // The oversize channel: the draw's weight is (accum + floor) * score^blend,
    // computed inside the key kernel.
    for (float blend : {0.0f, 0.5f, 1.0f}) {
        Model m = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        std::vector<float> over(CAP);
        for (int64_t i = 0; i < CAP; i++) over[i] = i % 3 == 0 ? 0.f : uf(0.f, 4.f);
        float* d_over = upload(over);
        call_add_las(m, 444, 77u, nullptr, 0.0f, d_over, blend);
        readback_model(m);
        backend::device_free(d_over);
    }
    // Split floor: only splats at or over it are sources, and an add asking
    // for more than there are stops at their count.
    {
        Model m = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        const float floor = 0.97f, floor_logit = std::log(floor / (1.0f - floor));
        std::vector<float> before(N), after(N);
        backend::memcpy_sync(before.data(), m.opacs, N * sizeof(float),
                             MemcpyKind::DeviceToHost);
        int64_t over = 0;
        for (int64_t i = 0; i < N; i++) over += before[i] >= floor_logit;
        const int64_t added = call_add_las(m, 600, 171u, nullptr, floor);
        backend::memcpy_sync(after.data(), m.opacs, N * sizeof(float),
                             MemcpyKind::DeviceToHost);
        int64_t under_split = 0;
        for (int64_t i = 0; i < N; i++)
            under_split += before[i] < floor_logit && after[i] != before[i];
        if (over == 0 || over >= 600 || added != over || under_split != 0) {
            std::printf("densify_parity: add_las under a split floor added "
                        "%lld (want %lld of 600), split %lld under it\n",
                        (long long)added, (long long)over, (long long)under_split);
            revived_ok = false;
        }
        readback_model(m);
    }
    {
        Model m = build_model(32, 32, false, false, 15, 15, /*lowopac=*/517,
                              -1, -1);
        call_relocate_las(m, 0.005f, 181u, nullptr, true, nullptr, 0.9f);
        readback_model(m);
    }

    // Peak-weight dead test: a transparent splat seen in front stays unless
    // opacity is tested too; an unseen opaque one dies. Rows start at half
    // their opacity, and a split scales both. Self-checked, not dumped.
    auto sig = [](float x) { return 1.0f / (1.0f + std::exp(-x)); };
    auto mw_ratio_ok = [&](const std::vector<float>& op,
                           const std::vector<float>& mw, int64_t n,
                           auto&& skip) {
        for (int64_t i = 0; i < n; i++) {
            if (skip(i)) continue;
            const float want = 0.5f * sig(op[i]);
            if (std::fabs(mw[i] - want) > 1e-5f * want) return false;
        }
        return true;
    };
    for (int either = 0; either < 2; either++) {
        Model m = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        std::vector<float> op(CAP), mw(CAP), accum(2 * CAP);
        backend::memcpy_sync(op.data(), m.opacs, CAP * 4, MemcpyKind::DeviceToHost);
        backend::memcpy_sync(accum.data(), m.accum, 2 * CAP * 4,
                             MemcpyKind::DeviceToHost);
        auto transparent = [](int64_t i) { return i % 97 == 5; };
        auto unseen = [&](int64_t i) { return i % 89 == 7 && !transparent(i); };
        int64_t n_transparent = 0, n_unseen = 0;
        for (int64_t i = 0; i < CAP; i++) {
            if (i < N && transparent(i)) {
                op[i] = -12.f;
                accum[2 * i] = 0.f;  // never drawn as a source
            }
            mw[i] = 0.5f * sig(op[i]);
            if (i < N && transparent(i)) { mw[i] = 0.5f; n_transparent++; }
            if (i < N && unseen(i)) { mw[i] = 1e-3f; n_unseen++; }
        }
        backend::memcpy_sync(m.opacs, op.data(), CAP * 4, MemcpyKind::HostToDevice);
        backend::memcpy_sync(m.accum, accum.data(), 2 * CAP * 4,
                             MemcpyKind::HostToDevice);
        float* d_mw = upload(mw);
        int64_t num_dead = 0;
        // Thresholds apart, so a weight tested against min_opacity miscounts.
        call_relocate_las(m, 1e-4f, 151u + either, d_mw, either != 0, &num_dead,
                          0.0f, 0.005f);
        backend::memcpy_sync(op.data(), m.opacs, CAP * 4, MemcpyKind::DeviceToHost);
        backend::memcpy_sync(mw.data(), d_mw, CAP * 4, MemcpyKind::DeviceToHost);
        int64_t kept = 0;
        for (int64_t i = 0; i < N; i++)
            kept += transparent(i) && op[i] == -12.f && mw[i] == 0.5f;
        const int64_t want_dead = n_unseen + (either ? n_transparent : 0);
        const int64_t want_kept = either ? 0 : n_transparent;
        const bool ratio = mw_ratio_ok(op, mw, N, [&](int64_t i) {
            return !either && transparent(i);
        });
        if (num_dead != want_dead || kept != want_kept || !ratio) {
            std::printf("densify_parity: max-weight relocate (%s) found %lld "
                        "dead (want %lld), kept %lld transparent (want %lld), "
                        "weights %s\n", either ? "either" : "max_weight",
                        (long long)num_dead, (long long)want_dead,
                        (long long)kept, (long long)want_kept,
                        ratio ? "ok" : "off");
            revived_ok = false;
        }
        backend::device_free(d_mw);
    }
    {
        Model m = build_model(32, 32, false, false, 15, 15, -1, -1, -1);
        std::vector<float> op(CAP), mw(CAP), want(CAP);
        backend::memcpy_sync(op.data(), m.opacs, CAP * 4, MemcpyKind::DeviceToHost);
        float* d_mw = upload(mw);
        densify_max_weight_init_tensor(N, dv<float>(m.opacs, CAP), dv<float>(d_mw, CAP));
        densify_max_weight_scale_tensor(N, 0.5f, dv<float>(d_mw, CAP));
        backend::device_synchronize();
        check_projective_state(m);
        backend::memcpy_sync(mw.data(), d_mw, CAP * 4, MemcpyKind::DeviceToHost);
        const bool init_ok = mw_ratio_ok(op, mw, N, [](int64_t) { return false; });
        const int64_t num_add = 555;
        call_add_las(m, num_add, 161u, d_mw);
        backend::memcpy_sync(op.data(), m.opacs, CAP * 4, MemcpyKind::DeviceToHost);
        backend::memcpy_sync(mw.data(), d_mw, CAP * 4, MemcpyKind::DeviceToHost);
        const bool add_ok =
            mw_ratio_ok(op, mw, N + num_add, [](int64_t) { return false; });
        if (!init_ok || !add_ok) {
            std::printf("densify_parity: max-weight %s off\n",
                        init_ok ? "after add" : "init/scale");
            revived_ok = false;
        }
        backend::device_free(d_mw);
    }

    if (dumping) {
        std::ofstream f(argv[2], std::ios::binary);
        int64_t nf = (int64_t)acc.size(), nl = (int64_t)lacc.size(),
                nc = (int64_t)codes.size();
        f.write((const char*)&nf, 8);
        f.write((const char*)acc.data(), nf * 4);
        f.write((const char*)&nl, 8);
        f.write((const char*)lacc.data(), nl * 4);
        f.write((const char*)&nc, 8);
        f.write((const char*)codes.data(), nc * 4);
        std::printf("densify_parity: dumped %lld + %lld floats + %lld codes "
                    "to %s\n",
                    (long long)nf, (long long)nl, (long long)nc, argv[2]);
        return revived_ok && inherit_ok ? 0 : 1;
    }

    // Diagnostics: DENSIFY_DUMP_GOT=<path> writes this run's outputs in the
    // ref format before comparing.
    if (const char* dump_got = std::getenv("DENSIFY_DUMP_GOT")) {
        std::ofstream f(dump_got, std::ios::binary);
        int64_t nf = (int64_t)acc.size(), nl = (int64_t)lacc.size(),
                nc = (int64_t)codes.size();
        f.write((const char*)&nf, 8);
        f.write((const char*)acc.data(), nf * 4);
        f.write((const char*)&nl, 8);
        f.write((const char*)lacc.data(), nl * 4);
        f.write((const char*)&nc, 8);
        f.write((const char*)codes.data(), nc * 4);
    }

    std::ifstream f(argv[2], std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "cannot open %s\n", argv[2]);
        return 2;
    }
    int64_t nf = 0, nl = 0, nc = 0;
    f.read((char*)&nf, 8);
    if (nf != (int64_t)acc.size()) {
        std::fprintf(stderr, "tight count mismatch: ref %lld vs got %zu\n",
                     (long long)nf, acc.size());
        return 1;
    }
    std::vector<float> ref(nf);
    f.read((char*)ref.data(), nf * 4);
    f.read((char*)&nl, 8);
    if (nl != (int64_t)lacc.size()) {
        std::fprintf(stderr, "loose count mismatch: ref %lld vs got %zu\n",
                     (long long)nl, lacc.size());
        return 1;
    }
    std::vector<float> lref(nl);
    f.read((char*)lref.data(), nl * 4);
    f.read((char*)&nc, 8);
    if (nc != (int64_t)codes.size()) {
        std::fprintf(stderr, "code count mismatch: ref %lld vs got %zu\n",
                     (long long)nc, codes.size());
        return 1;
    }
    std::vector<int32_t> refc(nc);
    f.read((char*)refc.data(), nc * 4);

    auto cmp_f = [](const std::vector<float>& got,
                    const std::vector<float>& want, int64_t& viol,
                    double& max_abs) {
        viol = 0;
        max_abs = 0;
        for (size_t i = 0; i < got.size(); i++) {
            bool gfin = std::isfinite(got[i]), wfin = std::isfinite(want[i]);
            if (!gfin || !wfin) {
                if (gfin != wfin) viol++;
                continue;
            }
            double d = std::fabs((double)got[i] - (double)want[i]);
            double tol = 5e-3 + 1e-3 * std::fabs((double)want[i]);
            max_abs = std::max(max_abs, d);
            if (d > tol) viol++;
        }
    };
    int64_t fviol = 0, lviol = 0;
    double fmax = 0, lmax = 0;
    cmp_f(acc, ref, fviol, fmax);
    cmp_f(lacc, lref, lviol, lmax);
    int64_t cviol = 0, max_c = 0;
    for (int64_t i = 0; i < nc; i++) {
        int64_t d = std::llabs((int64_t)codes[i] - (int64_t)refc[i]);
        max_c = std::max(max_c, d);
        if (d > 1) cviol++;
    }
    double ffrac = nf ? (double)fviol / (double)nf : 0.0;
    double lfrac = nl ? (double)lviol / (double)nl : 0.0;
    double cfrac = nc ? (double)cviol / (double)nc : 0.0;
    std::printf(
        "densify_parity: %lld tight floats (max_abs %.3g, violations %lld = "
        "%.5f%%), %lld loose floats (max_abs %.3g, violations %lld = "
        "%.5f%%), %lld codes (max |d| %lld, violations %lld = %.5f%%)\n",
        (long long)nf, fmax, (long long)fviol, 100.0 * ffrac, (long long)nl,
        lmax, (long long)lviol, 100.0 * lfrac, (long long)nc,
        (long long)max_c, (long long)cviol, 100.0 * cfrac);
    bool pass = ffrac <= 1e-3 && lfrac <= 2e-2 && cfrac <= 2e-2 && revived_ok &&
                inherit_ok;
    std::printf(pass ? "densify_parity: PASSED\n"
                     : "densify_parity: FAILED\n");
    return pass ? 0 : 1;
}
