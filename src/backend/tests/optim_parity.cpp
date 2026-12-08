// Backend parity tool for the optimizer launch APIs (fused Adam fp32 /
// quantized-state / doubly-quantized, also on rows with spherical-beta
// lobes, AdaGrad, float_add_into, increment_int32_inplace,
// densify_update_weight). The SAME source builds under both backends:
//
//   CUDA build:   ./optim_parity dump ref.bin
//   Vulkan build: ./optim_parity compare ref.bin   (per device)
//
// Ref format: [nf, floats..., nc, int32 codes...]. Quantized cells compare as
// integer codes, +-1 (Vulkan emulates log1pf/expm1f). densify_update_weight's
// Median mode compares only its count channel: its hash14 draws are
// contraction-sensitive.

#include <kernels/optim/Optimizer.cuh>
#include <kernels/densify/Densify.cuh>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <random>
#include <vector>

using backend::MemcpyKind;

template <typename T>
T* upload(const std::vector<T>& host) {
    T* d = (T*)backend::device_malloc(host.size() * sizeof(T));
    backend::memcpy_sync(d, host.data(), host.size() * sizeof(T),
                         MemcpyKind::HostToDevice);
    return d;
}

TorchTensorView ttv(const void* p, std::vector<int64_t> shape) {
    return std::make_tuple((uint64_t)p, (uint32_t)4, std::move(shape));
}

void readback_f(std::vector<float>& acc, const float* d, int64_t n) {
    size_t off = acc.size();
    acc.resize(off + n);
    backend::memcpy_sync(acc.data() + off, d, n * sizeof(float),
                         MemcpyKind::DeviceToHost);
}

std::vector<uint8_t> readback_b(const uint8_t* d, int64_t n) {
    std::vector<uint8_t> h(n);
    backend::memcpy_sync(h.data(), d, n, MemcpyKind::DeviceToHost);
    return h;
}

// Host-side code extraction mirroring the QuantizedAdamState AoS layouts.
void append_qadam_codes(std::vector<int32_t>& codes,
                        const std::vector<uint8_t>& packed, int64_t n_cells,
                        int bits) {
    for (int64_t i = 0; i < n_cells; i++) {
        if (bits == 16) {
            const uint16_t* p16 = (const uint16_t*)packed.data();
            codes.push_back(p16[2 * i]);
            codes.push_back(p16[2 * i + 1]);
        } else if (bits == 8) {
            codes.push_back(packed[2 * i]);
            codes.push_back(packed[2 * i + 1]);
        } else {  // 4
            codes.push_back(packed[i] & 0xf);
            codes.push_back((packed[i] >> 4) & 0xf);
        }
    }
}

// QuantizedTensor codes (value channel of the qq kernel).
void append_qtensor_codes(std::vector<int32_t>& codes,
                          const std::vector<uint8_t>& packed, int64_t n_cells,
                          int bits) {
    for (int64_t i = 0; i < n_cells; i++) {
        if (bits == 16)
            codes.push_back(((const uint16_t*)packed.data())[i]);
        else
            codes.push_back(packed[i]);
    }
}

int main(int argc, char** argv) {
    if (argc != 3 ||
        (std::strcmp(argv[1], "dump") && std::strcmp(argv[1], "compare"))) {
        std::fprintf(stderr, "usage: %s dump|compare <ref.bin>\n", argv[0]);
        return 2;
    }
    const bool dumping = std::strcmp(argv[1], "dump") == 0;

    std::mt19937 rng(987654u);
    auto uf = [&](float lo, float hi) {
        return lo + (hi - lo) * (float)(rng() & 0xffffff) / 16777215.0f;
    };

    static constexpr int64_t N = 3001;   // splats
    static constexpr int64_t S = 3;      // stride
    static constexpr int64_t NUMEL = N * S;  // 9003 cells: partial word and block

    std::vector<float> acc;        // float outputs
    std::vector<int32_t> codes;    // quantized-cell codes (tol +-1)

    auto make_grad = [&](int64_t n) {
        std::vector<float> g(n);
        for (auto& v : g) v = uf(-1.f, 1.f);
        for (int64_t i = 7; i < n; i += 997)
            g[i] = std::numeric_limits<float>::quiet_NaN();  // isfinite path
        return g;
    };

    // ---- fused_adam_step (fp32) ----
    for (int case_i = 0; case_i < 2; case_i++) {
        std::vector<float> param(NUMEL), g1(NUMEL), g2(NUMEL);
        for (auto& v : param) v = uf(-2.f, 2.f);
        for (auto& v : g1) v = uf(-0.1f, 0.1f);
        for (auto& v : g2) v = uf(0.f, 0.01f);
        std::vector<float> grad = make_grad(NUMEL);
        float* d_param = upload(param);
        float* d_grad = upload(grad);
        float* d_g1 = upload(g1);
        float* d_g2 = upload(g2);
        DeviceVector<int32_t> steps;
        if (case_i == 1) {
            std::vector<int32_t> st(N);
            for (auto& v : st) v = 1 + (int32_t)(rng() % 50);
            steps = DeviceVector<int32_t>(
                std::make_tuple((uint64_t)upload(st), (uint32_t)4,
                                std::vector<int64_t>{N, 1}));
        }
        fused_adam_step(N, ttv(d_param, {N, S, 1}), ttv(d_grad, {N, S, 1}),
                        ttv(d_g1, {N, S, 1}), ttv(d_g2, {N, S, 1}),
                        case_i ? 3e-3f : 1e-2f, 7, steps,
                        case_i ? 0.01f : 0.f, case_i ? 0.1f : 0.f,
                        SbOptimCells{}, case_i ? 0.5f : 1.f, case_i == 1);
        backend::device_synchronize();
        readback_f(acc, d_param, NUMEL);
        readback_f(acc, d_g1, NUMEL);
        readback_f(acc, d_g2, NUMEL);
        readback_f(acc, d_grad, NUMEL);  // zero_grad check (case 1)
    }

    // ---- fused_adagrad_step ----
    {
        const int64_t n = 10007;
        std::vector<float> param(n), accum(n);
        for (auto& v : param) v = uf(-2.f, 2.f);
        for (auto& v : accum) v = uf(0.f, 0.1f);
        std::vector<float> grad = make_grad(n);
        float* d_param = upload(param);
        float* d_grad = upload(grad);
        float* d_accum = upload(accum);
        fused_adagrad_step(ttv(d_param, {n, 1}), ttv(d_grad, {n, 1}),
                           ttv(d_accum, {n, 1}), 5e-3f);
        backend::device_synchronize();
        readback_f(acc, d_param, n);
        readback_f(acc, d_accum, n);
    }

    // ---- fused_adam_step_quantized (bits 4, 8) ----
    const int64_t n_blocks = (NUMEL + 255) / 256;

    // Linear working colour space: the SH cells get the sRGB-Jacobian carry
    // and the per-splat trust-region clip. stride S == 3, so one coefficient.
    ColorTrustState ct{};
    {
        std::vector<float> dc(3 * N), opacs(N);
        for (auto& v : dc) v = uf(-1.5f, 1.5f);
        for (auto& v : opacs) v = uf(-4.f, 4.f);
        ct.enabled = true;
        ct.eps_tr = 1e-4f;
        ct.features_dc = upload(dc);
        ct.opacities = upload(opacs);
    }
    // The last pass repeats 8 bits under sh_relative_step.
    const ColorTrustState ct_rel = ct.for_sh(true, 1e-2f, 4e-2f);
    for (int pass = 0; pass < 3; pass++) {
        const int bits = pass == 0 ? 4 : 8;
        const int64_t packed_bytes = NUMEL * (bits == 8 ? 2 : 1);
        std::vector<uint8_t> packed(packed_bytes);
        for (auto& v : packed) v = (uint8_t)(rng() & 0xff);
        std::vector<float> bounds(n_blocks * 4);
        for (int64_t b = 0; b < n_blocks; b++) {
            bounds[4 * b] = uf(-2.f, -0.5f);      // u_min
            bounds[4 * b + 1] = uf(0.5f, 2.f);    // u_max
            bounds[4 * b + 2] = uf(0.f, 5.f);     // log_s_min
            bounds[4 * b + 3] = uf(20.f, 30.f);   // log_s_max
        }
        std::vector<float> param(NUMEL);
        for (auto& v : param) v = uf(-2.f, 2.f);
        std::vector<float> grad = make_grad(NUMEL);
        float* d_param = upload(param);
        float* d_grad = upload(grad);
        uint8_t* d_packed = upload(packed);
        float* d_bounds = upload(bounds);
        fused_adam_step_quantized(N, ttv(d_param, {N, S, 1}),
                                  ttv(d_grad, {N, S, 1}), d_packed,
                                  (float4*)d_bounds, 1e-2f, 12,
                                  DeviceVector<int32_t>{}, 0.f, 0.f, bits,
                                  pass == 0 ? ColorTrustState{}
                                            : pass == 1 ? ct : ct_rel,
                                  SbOptimCells{}, 1.f, false);
        backend::device_synchronize();
        readback_f(acc, d_param, NUMEL);
        readback_f(acc, d_bounds, n_blocks * 4);
        append_qadam_codes(codes, readback_b(d_packed, packed_bytes), NUMEL,
                           bits);
    }

    // ---- fused_adam_step_quantized_value ----
    // (optim_bits, value_bits, use quantized grad)
    // The fourth column: 16-bit values under sh_relative_step.
    const int qq_cases[5][4] = {{4, 8, 0, 0}, {8, 8, 1, 0}, {8, 16, 0, 0},
                                {4, 16, 1, 0}, {8, 16, 0, 1}};
    const int64_t n_splat_blocks = (N + 255) / 256;
    for (auto& c : qq_cases) {
        const int obits = c[0], vbits = c[1];
        const bool gq = c[2] != 0;
        const int64_t opt_bytes = NUMEL * (obits == 8 ? 2 : 1);
        const int64_t val_bytes = NUMEL * (vbits == 16 ? 2 : 1);
        std::vector<uint8_t> opt_packed(opt_bytes), val_packed(val_bytes),
            gq_packed(NUMEL);
        for (auto& v : opt_packed) v = (uint8_t)(rng() & 0xff);
        for (auto& v : val_packed) v = (uint8_t)(rng() & 0xff);
        for (auto& v : gq_packed) v = (uint8_t)(rng() & 0xff);  // int8 codes
        std::vector<float> obounds(n_blocks * 4), vbounds(n_blocks * 2),
            gbounds(n_splat_blocks * 2);
        for (int64_t b = 0; b < n_blocks; b++) {
            obounds[4 * b] = uf(-2.f, -0.5f);
            obounds[4 * b + 1] = uf(0.5f, 2.f);
            obounds[4 * b + 2] = uf(0.f, 5.f);
            obounds[4 * b + 3] = uf(20.f, 30.f);
            vbounds[2 * b] = uf(-1.f, -0.1f);
            vbounds[2 * b + 1] = uf(0.1f, 1.f);
        }
        for (int64_t b = 0; b < n_splat_blocks; b++) {
            gbounds[2 * b] = uf(-0.5f, 0.f);
            gbounds[2 * b + 1] = uf(0.f, 0.5f);
        }
        std::vector<float> grad = make_grad(NUMEL);
        float* d_grad = gq ? nullptr : upload(grad);
        uint8_t* d_gq = gq ? upload(gq_packed) : nullptr;
        float* d_gb = gq ? upload(gbounds) : nullptr;
        uint8_t* d_opt = upload(opt_packed);
        float* d_ob = upload(obounds);
        uint8_t* d_val = upload(val_packed);
        float* d_vb = upload(vbounds);
        DeviceVector<int32_t> qq_steps;
        if (gq) {
            std::vector<int32_t> steps(N);
            for (int64_t i = 0; i < N; ++i) steps[i] = 1 + (int32_t)(i % 37);
            qq_steps = DeviceVector<int32_t>(ttv(upload(steps), {N, 1}));
        }
        fused_adam_step_quantized_value(
            N, NUMEL, ttv(d_grad, {N, S, 1}), d_gq, (const float2*)d_gb, d_opt,
            (float4*)d_ob, d_val, (float2*)d_vb, 1e-2f, 9,
            qq_steps, 0.f, 0.f, obits, vbits,
            vbits != 16 ? ColorTrustState{} : c[3] ? ct_rel : ct,
            SbOptimCells{}, 1.f, !gq);
        backend::device_synchronize();
        readback_f(acc, d_ob, n_blocks * 4);
        readback_f(acc, d_vb, n_blocks * 2);
        append_qadam_codes(codes, readback_b(d_opt, opt_bytes), NUMEL, obits);
        append_qtensor_codes(codes, readback_b(d_val, val_bytes), NUMEL,
                             vbits);
        if (!gq) readback_f(acc, d_grad, NUMEL);  // zero_grad untouched here
    }

    // ---- float_add_into / float_max_into / increment_int32_inplace ----
    {
        const int64_t n = 5000;
        std::vector<float> dst(n), src(n);
        for (auto& v : dst) v = uf(-1.f, 1.f);
        for (auto& v : src) v = uf(-1.f, 1.f);
        float* d_dst = upload(dst);
        float* d_src = upload(src);
        float_add_into(DeviceVector<float>(ttv(d_dst, {n, 1})),
                       DeviceVector<float>(ttv(d_src, {n, 1})), n);
        backend::device_synchronize();
        readback_f(acc, d_dst, n);

        float* d_dst_m = upload(dst);
        float_max_into(DeviceVector<float>(ttv(d_dst_m, {n, 1})),
                       DeviceVector<float>(ttv(d_src, {n, 1})), n);
        backend::device_synchronize();
        readback_f(acc, d_dst_m, n);

        const int64_t ni = 4097;
        std::vector<int32_t> data(ni);
        for (auto& v : data) v = (int32_t)(rng() & 0xffff);
        int32_t* d_data = upload(data);
        increment_int32_inplace(
            DeviceVector<int32_t>(std::make_tuple(
                (uint64_t)d_data, (uint32_t)4, std::vector<int64_t>{ni, 1})),
            ni);
        backend::device_synchronize();
        std::vector<int32_t> got(ni);
        backend::memcpy_sync(got.data(), d_data, ni * 4,
                             MemcpyKind::DeviceToHost);
        for (auto v : got) codes.push_back(v);
    }

    // ---- rows with spherical-beta lobes (SbOptimCells), own draws ----
    // SH 1 then two lobes: the lobe cells take their own rate and neither
    // the regularizer nor the colour trust region.
    {
        std::mt19937 lrng(7501u);
        auto lf = [&](float lo, float hi) {
            return lo + (hi - lo) * (float)(lrng() & 0xffffff) / 16777215.0f;
        };
        const int64_t RS = 3 * (3 + 2 * 2), RN = N * RS;
        const SbOptimCells sb{9, 2.5e-3f};
        std::vector<float> dc(3 * N), opacs(N);
        for (auto& v : dc) v = lf(-1.5f, 1.5f);
        for (auto& v : opacs) v = lf(-4.f, 4.f);
        ColorTrustState lct{};
        lct.enabled = true;
        lct.eps_tr = 1e-4f;
        lct.features_dc = upload(dc);
        lct.opacities = upload(opacs);
        auto rand_vec = [&](int64_t n, float lo, float hi) {
            std::vector<float> v((size_t)n);
            for (auto& x : v) x = lf(lo, hi);
            return v;
        };
        auto rand_bytes = [&](int64_t n) {
            std::vector<uint8_t> v((size_t)n);
            for (auto& x : v) x = (uint8_t)(lrng() & 0xff);
            return v;
        };
        const int64_t rb = (RN + 255) / 256;
        auto qadam_bounds = [&]() {
            std::vector<float> b((size_t)(4 * rb));
            for (int64_t i = 0; i < rb; i++) {
                b[4 * i] = lf(-2.f, -0.5f);
                b[4 * i + 1] = lf(0.5f, 2.f);
                b[4 * i + 2] = lf(0.f, 5.f);
                b[4 * i + 3] = lf(20.f, 30.f);
            }
            return b;
        };

        float* d_param = upload(rand_vec(RN, -2.f, 2.f));
        float* d_grad = upload(rand_vec(RN, -1.f, 1.f));
        float* d_g1 = upload(rand_vec(RN, -0.1f, 0.1f));
        float* d_g2 = upload(rand_vec(RN, 0.f, 0.01f));
        fused_adam_step(N, ttv(d_param, {N, RS, 1}), ttv(d_grad, {N, RS, 1}),
                        ttv(d_g1, {N, RS, 1}), ttv(d_g2, {N, RS, 1}), 3e-3f, 7,
                        DeviceVector<int32_t>{}, 0.01f, 0.1f, sb, 0.5f, false);
        backend::device_synchronize();
        readback_f(acc, d_param, RN);
        readback_f(acc, d_g1, RN);
        readback_f(acc, d_g2, RN);

        float* q_param = upload(rand_vec(RN, -2.f, 2.f));
        float* q_grad = upload(rand_vec(RN, -1.f, 1.f));
        uint8_t* q_packed = upload(rand_bytes(2 * RN));
        float* q_bounds = upload(qadam_bounds());
        fused_adam_step_quantized(N, ttv(q_param, {N, RS, 1}), ttv(q_grad, {N, RS, 1}),
                                  q_packed, (float4*)q_bounds, 1e-2f, 12,
                                  DeviceVector<int32_t>{}, 0.01f, 0.1f, 8, lct, sb,
                                  1.f, false);
        backend::device_synchronize();
        readback_f(acc, q_param, RN);
        readback_f(acc, q_bounds, 4 * rb);
        append_qadam_codes(codes, readback_b(q_packed, 2 * RN), RN, 8);

        std::vector<float> vb((size_t)(2 * rb));
        for (int64_t i = 0; i < rb; i++) {
            vb[2 * i] = lf(-1.f, -0.1f);
            vb[2 * i + 1] = lf(0.1f, 1.f);
        }
        float* v_grad = upload(rand_vec(RN, -1.f, 1.f));
        uint8_t* v_opt = upload(rand_bytes(2 * RN));
        float* v_ob = upload(qadam_bounds());
        uint8_t* v_val = upload(rand_bytes(2 * RN));
        float* v_vb = upload(vb);
        fused_adam_step_quantized_value(
            N, RN, ttv(v_grad, {N, RS, 1}), nullptr, nullptr, v_opt, (float4*)v_ob,
            v_val, (float2*)v_vb, 1e-2f, 9, DeviceVector<int32_t>{}, 0.01f, 0.1f,
            8, 16, lct, sb, 1.f, false);
        backend::device_synchronize();
        readback_f(acc, v_ob, 4 * rb);
        readback_f(acc, v_vb, 2 * rb);
        append_qadam_codes(codes, readback_b(v_opt, 2 * RN), RN, 8);
        append_qtensor_codes(codes, readback_b(v_val, 2 * RN), RN, 16);
    }

    // ---- densify_update_weight ----
    {
        std::vector<float> radii(N), opacs(N), w1(N), w2(N), accum(N * 2);
        for (int64_t i = 0; i < N; i++) {
            radii[i] = (i % 5 == 0) ? 0.f : uf(0.5f, 30.f);
            opacs[i] = uf(-3.f, 3.f);
            w1[i] = uf(-1.f, 2.f);
            w2[i] = uf(0.f, 2.f);
            accum[2 * i] = uf(0.01f, 2.f);
            accum[2 * i + 1] = (float)(int)(uf(0.f, 3.f));
        }
        float* d_radii = upload(radii);
        float* d_opacs = upload(opacs);
        float* d_w1 = upload(w1);
        float* d_w2 = upload(w2);
        auto dv_f = [&](float* p, int64_t n) {
            return DeviceVector<float>(ttv(p, {n, 1}));
        };
        auto dv_f2 = [&](float* p, int64_t n) {
            return DeviceVector<float2>(ttv(p, {n, 2}));
        };
        // (score_mode, use opacs, use w2, score_power x10): Mean, Max, Geom
        // fully compared.
        const int dcases[4][4] = {
            {0, 0, 0, 10}, {1, 1, 0, 10}, {3, 1, 1, 10}, {0, 0, 0, 5}};
        std::vector<float> over0(N, 0.f);
        for (auto& c : dcases) {
            float* d_accum = upload(accum);
            float* d_over = upload(over0);
            densify_update_weight(
                N, dv_f(d_radii, N), nullptr, c[1] ? d_opacs : nullptr,
                dv_f(d_w1, N),
                c[2] ? dv_f(d_w2, N) : DeviceVector<float>{},
                c[2] ? 0.3f : 0.f, 0.1f * (float)c[3], dv_f2(d_accum, N),
                c[0], 5.0f, dv_f(d_over, N));
            backend::device_synchronize();
            readback_f(acc, d_accum, N * 2);
            readback_f(acc, d_over, N);
        }
        // Median: hash-dependent random walk; compare only the count.
        {
            float* d_accum = upload(accum);
            densify_update_weight(N, dv_f(d_radii, N), nullptr, d_opacs,
                                  dv_f(d_w1, N), DeviceVector<float>{}, 0.f,
                                  1.0f, dv_f2(d_accum, N), 2, 5.0f,
                                  DeviceVector<float>{});
            backend::device_synchronize();
            std::vector<float> got(N * 2);
            backend::memcpy_sync(got.data(), d_accum, N * 2 * 4,
                                 MemcpyKind::DeviceToHost);
            for (int64_t i = 0; i < N; i++) got[2 * i] = 0.f;
            acc.insert(acc.end(), got.begin(), got.end());
        }

        // ---- densify_learned_score ----
        // Ratios past the cap both ways, splats with no weight this step, and
        // ones with no update yet (start from the prior).
        {
            std::vector<float> ratio(N * 2), lacc(N * 2);
            for (int64_t i = 0; i < N; i++) {
                ratio[i] = i % 11 == 0 ? 0.f : i % 13 == 0 ? 1e6f : uf(0.05f, 20.f);
                ratio[N + i] = i % 7 == 0 ? 0.f : uf(0.01f, 3.f);
                lacc[2 * i] = uf(0.f, 1.f);
                lacc[2 * i + 1] = i % 4 == 0 ? 0.f : (float)(int)uf(1.f, 30.f);
            }
            float* d_ratio = upload(ratio);
            float* d_lacc = upload(lacc);
            float* d_over = upload(over0);
            float* d_stats = upload(std::vector<float>(2, 0.f));
            densify_learned_score_tensor(N, 0.4f, 0.1f, -3.0f, 0.02f, dv_f(d_radii, N),
                                         dv_f(d_ratio, 2 * N), dv_f2(d_lacc, N),
                                         5.0f, dv_f(d_over, N), dv_f(d_stats, 2));
            backend::device_synchronize();
            readback_f(acc, d_lacc, N * 2);
            readback_f(acc, d_over, N);
            readback_f(acc, d_stats, 2);
        }

        // ---- densify_clip_score ----
        // (quantile, power): quantile 1 must still run the power pass, and a
        // non-null score_out must leave the accumulator's own .x un-powered.
        std::vector<float> score(N * 2);
        for (int64_t i = 0; i < N; i++) {
            score[2 * i] = uf(0.f, 5.f);
            score[2 * i + 1] = (float)(int)uf(0.f, 4.f);
        }
        score[6] = -1e-9f;
        score[8] = std::numeric_limits<float>::quiet_NaN();
        const float ccases[4][2] = {
            {0.95f, 1.0f}, {1.0f, 0.5f}, {0.95f, 2.0f}, {1.0f, 1.0f}};
        for (auto& c : ccases) {
            float* d_score = upload(score);
            float* d_out = upload(std::vector<float>(N * 2, 0.f));
            densify_clip_score_tensor(N, dv_f2(d_score, N), c[0], c[1],
                                      dv_f2(d_out, N));
            backend::device_synchronize();
            readback_f(acc, d_score, N * 2);
            readback_f(acc, d_out, N * 2);
        }
    }

    if (dumping) {
        std::ofstream f(argv[2], std::ios::binary);
        int64_t nf = (int64_t)acc.size(), nc = (int64_t)codes.size();
        f.write((const char*)&nf, 8);
        f.write((const char*)acc.data(), nf * 4);
        f.write((const char*)&nc, 8);
        f.write((const char*)codes.data(), nc * 4);
        std::printf("optim_parity: dumped %lld floats + %lld codes to %s\n",
                    (long long)nf, (long long)nc, argv[2]);
        return 0;
    }

    std::ifstream f(argv[2], std::ios::binary);
    if (!f) {
        std::fprintf(stderr, "cannot open %s\n", argv[2]);
        return 2;
    }
    int64_t nf = 0, nc = 0;
    f.read((char*)&nf, 8);
    if (nf != (int64_t)acc.size()) {
        std::fprintf(stderr, "float count mismatch: ref %lld vs got %zu\n",
                     (long long)nf, acc.size());
        return 1;
    }
    std::vector<float> ref(nf);
    f.read((char*)ref.data(), nf * 4);
    f.read((char*)&nc, 8);
    if (nc != (int64_t)codes.size()) {
        std::fprintf(stderr, "code count mismatch: ref %lld vs got %zu\n",
                     (long long)nc, codes.size());
        return 1;
    }
    std::vector<int32_t> refc(nc);
    f.read((char*)refc.data(), nc * 4);

    int64_t fviol = 0;
    double max_abs = 0;
    for (int64_t i = 0; i < nf; i++) {
        double d = std::fabs((double)acc[i] - (double)ref[i]);
        double tol = 5e-3 + 5e-4 * std::fabs((double)ref[i]);
        max_abs = std::max(max_abs, d);
        if (d > tol) fviol++;
    }
    int64_t cviol = 0;
    int64_t max_c = 0;
    for (int64_t i = 0; i < nc; i++) {
        int64_t d = std::llabs((int64_t)codes[i] - (int64_t)refc[i]);
        max_c = std::max(max_c, d);
        if (d > 1) cviol++;
    }
    double ffrac = nf ? (double)fviol / (double)nf : 0.0;
    double cfrac = nc ? (double)cviol / (double)nc : 0.0;
    std::printf("optim_parity: %lld floats (max_abs %.3g, violations %lld = "
                "%.5f%%), %lld codes (max |d| %lld, violations %lld = "
                "%.5f%%)\n",
                (long long)nf, max_abs, (long long)fviol, 100.0 * ffrac,
                (long long)nc, (long long)max_c, (long long)cviol,
                100.0 * cfrac);
    bool pass = ffrac <= 1e-3 && cfrac <= 2e-3;
    std::printf(pass ? "optim_parity: PASSED\n" : "optim_parity: FAILED\n");
    return pass ? 0 : 1;
}
