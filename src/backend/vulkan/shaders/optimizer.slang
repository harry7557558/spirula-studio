// Portable Adam/AdaGrad and quantized-state optimizers. Quant blocks are
// 256 cells; tail threads must reach every block reduction.

#define CudaDeviceExport ForceInline
#include "shaders/pixel_wise.slang"
#undef CudaDeviceExport
#include "optim_quant.slang"
#include "optim_rule.slang"
#include "sb_cells.slang"

[SpecializationConstant]
const int kOptimBits = 8;   // QuantizedAdamState bits: 4 or 8
[SpecializationConstant]
const int kValueBits = 8;   // QuantizedTensor value bits: 8 or 16
[SpecializationConstant]
const int kColorTrust = 0;  // linear splat colour space (SH cells); 2: sh_relative_step
[SpecializationConstant]
const uint kOptimStride = 0;
[SpecializationConstant]
const int kServ = 0;        // fused_adam_qq: SERV votes instead of Adam

static const float kBeta1 = 0.9f;
static const float kBeta2 = 0.999f;
static const float kOptSh0 = 0.28209479177387814f;  // 1 / (2*sqrt(pi))

// SH stays in coefficient space under a linear working colour space (the DC
// reparameterization needs |sh| << c_dc, which 3DGS does not satisfy); only
// the gradient carry and the trust-region clip apply. Matches fpbo.slang.
struct ShColorTrust {
    float scale;  // 1 / (dx/d(dc)) at this cell's DC colour
    float clip;   // step rail; 0 disables clipping
    float step;   // kColorTrust 2: carries the clipped step to the coefficient
};

[ForceInline]
ShColorTrust _sh_color_trust(float* features_dc, float* opacities,
                             float eps_tr, uint idx, uint stride) {
    ShColorTrust r;
    uint splat = idx / stride;
    float dc = features_dc[3 * splat + (idx % 3)];
    float c_dc = kOptSh0 * dc + 0.5f;
    float opac = max(1.0f / (1.0f + exp(-opacities[splat])), 1e-12f);
    r.step = 1.0f;
    if (kColorTrust == 2) {
        // The DC's encoded space; eps_tr arrives scaled (ColorTrustState::for_sh).
        r.scale = r.step = splat_dc_encode_inv_grad(dc);
        r.clip = kOptSh0 * sqrt(max(2.0f * eps_tr / opac, 0.0f));
        return r;
    }
    r.scale = 1.0f / linear_rgb_to_srgb_grad(c_dc);
    float c_cl = max(c_dc, (1.0f / 255.0f) * (1.0f / 255.0f));
    r.clip = kOptSh0 * sqrt(max(4.0f * eps_tr * c_cl / opac, 0.0f));
    return r;
}

[ForceInline]
float _sh_trust_clamp(ShColorTrust t, float delta) {
    delta = clamp(delta, -t.clip, t.clip);
    return isfinite(delta) ? delta * t.step : 0.0f;
}

[ForceInline]
bool _finitef(float v) {
    return (asuint(v) & 0x7f800000u) != 0x7f800000u;
}

// A cell's raw value, for SB_CELL_REG_GRAD.
#define _PARAM(i) p.param[i]
#define _VALUE(i) \
    qtensor_decode_v<VALUE_BITS>(p.value_packed, i, p.value_bounds[(i) / 256])

// ---------------------------------------------------------------------------
// fused_adam_step (fp32 state)
// ---------------------------------------------------------------------------

struct FusedAdamParams {  // 96 bytes: pushed directly
    float* param;
    float* grad;
    float* exp_avg;
    float* exp_avg_sq;
    int* steps;          // per-splat steps (has_steps gates; fallback-backed)
    float lr;
    float decay;         // 2 * l2_reg / numel (host-computed)
    float decay_offset;
    float grad_scale;
    int scalar_step;
    uint has_steps;
    uint numel;
    uint stride;         // param stride per splat (steps index = idx/stride)
    uint zero_grad;
    uint wgs_per_row;
    uint sb_first;       // first lobe cell of a row; kSbNoLobes: none
    float sb_lr;
    float sb_reg;
};

[shader("compute")]
[numthreads(256, 1, 1)]
void fused_adam_fwd(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                    uniform FusedAdamParams p) {
    uint idx = (wg.y * p.wgs_per_row + wg.x) * 256 + tid;
    if (idx >= p.numel) return;
    float step = float(p.has_steps == 0 ? p.scalar_step
                                         : p.steps[idx / p.stride]);
    float ibc1 = 1.0f / (1.0f - pow(kBeta1, step));
    float ibc2 = 1.0f / (1.0f - pow(kBeta2, step));

    float x = p.param[idx];
    float v = p.grad[idx];
    if (!_finitef(v)) v = 0.0f;
    v *= p.grad_scale;
    uint c = idx % p.stride;
    bool lobe = c >= p.sb_first;
    if (lobe)
        v += SB_CELL_REG_GRAD(c - p.sb_first, _PARAM, idx, p.sb_reg);
    else
        v += p.decay *
             (max(x - p.decay_offset, 0.0f) + min(x + p.decay_offset, 0.0f));
    float g1 = p.exp_avg[idx];
    float g2 = p.exp_avg_sq[idx];
    // Self-heal: a moment that is already non-finite would otherwise pin this
    // parameter for the rest of the run.
    if (!_finitef(g1)) g1 = 0.0f;
    if (!_finitef(g2)) g2 = 0.0f;

    g1 = kBeta1 * g1 + (1.0f - kBeta1) * v;
    g2 = kBeta2 * g2 + (1.0f - kBeta2) * v * v;

    float x_new = x - (lobe ? p.sb_lr : p.lr) * ibc1 * g1 /
                          (sqrt(g2 * ibc2) + kAdamEps);

    // A finite parameter must not become non-finite: for the per-photo
    // appearance tables (PPISP, bilagrid) one such entry poisons every pixel
    // of that photo for the rest of the run, and nothing ever restores it.
    if (_finitef(x_new)) p.param[idx] = x_new;
    if (_finitef(g1)) p.exp_avg[idx] = g1;
    if (_finitef(g2)) p.exp_avg_sq[idx] = g2;

    if (p.zero_grad != 0) p.grad[idx] = 0.0f;
}

// ---------------------------------------------------------------------------
// fused_adagrad_step
// ---------------------------------------------------------------------------

struct AdagradParams {  // 36 bytes: pushed directly
    float* param;
    float* grad;
    float* accum;
    float lr;
    uint numel;
    uint wgs_per_row;
};

[shader("compute")]
[numthreads(256, 1, 1)]
void fused_adagrad_fwd(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                       uniform AdagradParams p) {
    uint idx = (wg.y * p.wgs_per_row + wg.x) * 256 + tid;
    if (idx >= p.numel) return;
    float v = p.grad[idx];
    if (!_finitef(v)) v = 0.0f;
    float a0 = p.accum[idx];
    if (!_finitef(a0)) a0 = 0.0f;   // self-heal, see fused_adam_fwd
    float a = a0 + v * v;
    if (!_finitef(a)) a = a0;
    // See fused_adam_fwd: a finite parameter must not become non-finite.
    float x_new = p.param[idx] - p.lr * v / (sqrt(a) + kAdamEps);
    if (_finitef(x_new)) p.param[idx] = x_new;
    p.accum[idx] = a;
}

// ---------------------------------------------------------------------------
// fused_adam_step_quantized (QuantizedAdamState<kOptimBits, 256>)
// ---------------------------------------------------------------------------

struct QAdamParams {  // 120 bytes: pushed directly
    float* param;
    float* grad;
    uint* packed;          // AoS (u, log_s) cells
    float4* quant_bounds;  // per-block (u_min, u_max, log_s_min, log_s_max)
    int* steps;            // has_steps gates; fallback-backed
    float* ct_features_dc;  // [N, 3]; kColorTrust gates, fallback-backed
    float* ct_opacities;    // [N] pre-sigmoid
    float lr;
    float decay;
    float decay_offset;
    float grad_scale;
    float ct_eps_tr;
    int scalar_step;
    uint has_steps;
    uint numel;
    uint stride;
    uint zero_grad;
    uint num_blocks;       // ceil(numel / 256); grid may be folded larger
    uint wgs_per_row;
    uint sb_first;         // first lobe cell of a row; kSbNoLobes: none
    float sb_lr;
    float sb_reg;
};

[ForceInline]
void _adam_q_impl<let BITS : int>(uint3 wg, uint tid, QAdamParams p) {
    uint blk = wg.y * p.wgs_per_row + wg.x;
    bool blk_ok = blk < p.num_blocks;
    uint idx = blk * 256 + tid;
    bool inside = blk_ok && idx < p.numel;

    float step = float(p.has_steps == 0
                           ? p.scalar_step
                           : p.steps[min(idx, p.numel - 1) / p.stride]);
    float ibc1 = 1.0f / (1.0f - pow(kBeta1, step));
    float ibc2 = 1.0f / (1.0f - pow(kBeta2, step));

    float x = inside ? p.param[idx] : 0.0f;
    float v = inside ? p.grad[idx] : 0.0f;
    if (!_finitef(v)) v = 0.0f;
    v *= p.grad_scale;
    uint c = min(idx, p.numel - 1) % p.stride;
    bool lobe = c >= p.sb_first;
    if (lobe) {
        if (inside) v += SB_CELL_REG_GRAD(c - p.sb_first, _PARAM, idx, p.sb_reg);
    } else
        v += p.decay *
             (max(x - p.decay_offset, 0.0f) + min(x + p.decay_offset, 0.0f));

    ShColorTrust trust = { 1.0f, 0.0f, 1.0f };
    if (kColorTrust != 0 && inside && !lobe) {
        trust = _sh_color_trust(p.ct_features_dc, p.ct_opacities,
                                p.ct_eps_tr, idx, p.stride);
        v *= trust.scale;
    }

    float4 mm = blk_ok ? p.quant_bounds[blk] : float4(0.0f);
    float g1 = 0.0f, g2 = 0.0f;
    if (inside) {
        float2 g = qadam_decode_g1g2<BITS>(p.packed, idx, mm);
        g1 = g.x;
        g2 = g.y;
    }

    g1 = kBeta1 * g1 + (1.0f - kBeta1) * v;
    g2 = kBeta2 * g2 + (1.0f - kBeta2) * v * v;

    float delta = -(lobe ? p.sb_lr : p.lr) * ibc1 * g1 /
                  (sqrt(g2 * ibc2) + kAdamEps);
    if (kColorTrust != 0 && !lobe) delta = _sh_trust_clamp(trust, delta);
    x += delta;
    if (inside) p.param[idx] = x;

    float2 us = qadam_g1g2_to_us(g1, g2);
    float4 red = inside ? float4(us.x, us.x, us.y, us.y)
                        : float4(1e30f, -1e30f, 1e30f, -1e30f);
    mm = oq_block_reduce_mm4(red, tid);

    uint2 q = qadam_quantize_us<BITS>(us.x, us.y, mm);
    qadam_store<BITS>(p.packed, idx, tid, inside, q);
    if (tid == 0 && blk_ok) p.quant_bounds[blk] = mm;

    // Last, per fused_adam_fwd.
    if (p.zero_grad != 0 && inside) p.grad[idx] = 0.0f;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void fused_adam_q(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                  uniform QAdamParams p) {
    if (kOptimBits == 4) _adam_q_impl<4>(wg, tid, p);
    else _adam_q_impl<8>(wg, tid, p);
}

// ---------------------------------------------------------------------------
// fused_adam_step_quantized_value — quantized optimizer state AND parameter
// value; optionally reads the block-quantized SH gradient (gradq codec).
// ---------------------------------------------------------------------------

struct QQAdamParams {  // 144 bytes: above the push floor, passed by ring
    float* grad;            // fp32 dense; null under grad-quant
    uint* grad_q_packed;    // int8 codes; null keeps the fp32 read
    float2* grad_q_bounds;  // per-splat-block bounds, index (idx/stride)/256
    uint* optim_packed;
    float4* optim_bounds;
    uint* value_packed;
    float2* value_bounds;
    int* steps;             // has_steps gates; fallback-backed
    float* ct_features_dc;  // [N, 3]; kColorTrust gates, fallback-backed
    float* ct_opacities;    // [N] pre-sigmoid
    float lr;
    float decay;
    float decay_offset;
    float grad_scale;
    float ct_eps_tr;
    int scalar_step;
    uint has_steps;
    uint grad_quant;        // 1: decode grad_q_* ; 0: read fp32 grad
    uint numel;
    uint stride;
    uint zero_grad;
    uint num_blocks;
    uint wgs_per_row;
    uint sb_first;          // first lobe cell of a row; kSbNoLobes: none
    float sb_lr;
    float sb_reg;
};

// Each packed word fits within the minimum eight-lane Vulkan subgroup.
[ForceInline]
void _qq_store_word<let BITS : int>(uint* packed, uint idx, uint tid,
                                    bool inside, uint code) {
    const uint cells = 32u / BITS;
    uint lane = WaveGetLaneIndex();
    uint base = lane & ~(cells - 1u);
    code = inside ? code : 0u;
    uint word = code;
    [ForceUnroll]
    for (uint i = 1; i < cells; ++i)
        word |= WaveReadLaneAt(code, base + i) << (BITS * i);
    if ((tid & (cells - 1u)) == 0u && inside)
        packed[idx / cells] = word;
}

[ForceInline]
void _adam_qq_impl<let OPTIM_BITS : int, let VALUE_BITS : int>(
    uint3 wg, uint tid, QQAdamParams p) {
    const uint stride = kOptimStride != 0 ? kOptimStride : p.stride;
    uint blk = wg.y * p.wgs_per_row + wg.x;
    bool blk_ok = blk < p.num_blocks;
    uint idx = blk * 256 + tid;
    bool inside = blk_ok && idx < p.numel;

    float step = float(p.has_steps == 0
                           ? p.scalar_step
                           : p.steps[min(idx, p.numel - 1) / stride]);
    const bool serv = kServ != 0;
    float ibc1 = optim_bias(serv, kBeta1, step);
    float ibc2 = optim_bias(serv, kBeta2, step);

    float2 value_mm_old = inside ? p.value_bounds[blk] : float2(0.0f);
    float x = inside ? qtensor_decode_v<VALUE_BITS>(p.value_packed, idx,
                                                    value_mm_old)
                     : 0.0f;

    float v;
    if (p.grad_quant != 0) {
        float2 gmm =
            inside ? p.grad_q_bounds[(idx / stride) / 256] : float2(0.0f);
        v = inside ? gradq8_decode1(p.grad_q_packed, idx, gmm) : 0.0f;
    } else {
        v = inside ? p.grad[idx] : 0.0f;
    }
    if (!_finitef(v)) v = 0.0f;
    v *= p.grad_scale;
    const bool seen = v != 0.0f;
    if (serv && !seen) ibc1 = 0.0f;  // no data, no step
    uint c = min(idx, p.numel - 1) % stride;
    bool lobe = c >= p.sb_first;
    if (lobe) {
        if (inside) v += SB_CELL_REG_GRAD(c - p.sb_first, _VALUE, idx, p.sb_reg);
    } else
        v += p.decay *
             (max(x - p.decay_offset, 0.0f) + min(x + p.decay_offset, 0.0f));

    ShColorTrust trust = { 1.0f, 0.0f, 1.0f };
    if (kColorTrust != 0 && inside && !lobe) {
        trust = _sh_color_trust(p.ct_features_dc, p.ct_opacities,
                                p.ct_eps_tr, idx, stride);
        v *= trust.scale;
    }

    float4 optim_mm = blk_ok ? p.optim_bounds[blk] : float4(0.0f);
    float g1 = 0.0f, g2 = 0.0f;
    if (inside) {
        float2 g =
            qadam_decode_g1g2<OPTIM_BITS>(p.optim_packed, idx, optim_mm);
        g1 = g.x;
        g2 = g.y;
    }

    optim_accum1(serv, seen, v, g1, g2);

    float delta = -(lobe ? p.sb_lr : p.lr) * ibc1 * g1 /
                  (sqrt(g2 * ibc2) + kAdamEps);
    if (kColorTrust != 0 && !lobe) delta = _sh_trust_clamp(trust, delta);
    x += delta;

    float2 value_mm =
        oq_block_reduce_mm2(inside ? float2(x, x) : float2(1e30f, -1e30f),
                            tid);

    float2 us = qadam_g1g2_to_us(g1, g2);
    float4 optim_mm_new = oq_block_reduce_mm4(
        inside ? float4(us.x, us.x, us.y, us.y)
               : float4(1e30f, -1e30f, 1e30f, -1e30f),
        tid);

    uint value_code = qtensor_quantize_v<VALUE_BITS>(x, value_mm);
    uint2 state_code = qadam_quantize_us<OPTIM_BITS>(us.x, us.y, optim_mm_new);
    _qq_store_word<VALUE_BITS>(p.value_packed, idx, tid, inside, value_code);
    _qq_store_word<2 * OPTIM_BITS>(p.optim_packed, idx, tid, inside,
        state_code.x | (state_code.y << OPTIM_BITS));
    if (tid == 0 && blk_ok) {
        p.value_bounds[blk] = value_mm;
        p.optim_bounds[blk] = optim_mm_new;
    }

    // Last, per fused_adam_fwd.
    if (p.zero_grad != 0 && inside && p.grad_quant == 0) p.grad[idx] = 0.0f;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void fused_adam_qq(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                   uniform QQAdamParams* pp) {
    QQAdamParams p = *pp;
    if (kOptimBits == 4) {
        if (kValueBits == 8) _adam_qq_impl<4, 8>(wg, tid, p);
        else _adam_qq_impl<4, 16>(wg, tid, p);
    } else {
        if (kValueBits == 8) _adam_qq_impl<8, 8>(wg, tid, p);
        else _adam_qq_impl<8, 16>(wg, tid, p);
    }
}

// ---------------------------------------------------------------------------
// Utility kernels
// ---------------------------------------------------------------------------

struct FloatAddParams {  // 24 bytes: pushed directly
    float* dst;
    float* src;
    uint n;
    uint wgs_per_row;
};

[shader("compute")]
[numthreads(256, 1, 1)]
void float_add(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
               uniform FloatAddParams p) {
    uint idx = (wg.y * p.wgs_per_row + wg.x) * 256 + tid;
    if (idx < p.n) p.dst[idx] += p.src[idx];
}

[shader("compute")]
[numthreads(256, 1, 1)]
void float_max(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
               uniform FloatAddParams p) {
    uint idx = (wg.y * p.wgs_per_row + wg.x) * 256 + tid;
    if (idx < p.n) p.dst[idx] = max(p.dst[idx], p.src[idx]);
}

struct IncI32Params {  // 16 bytes: pushed directly
    int* data;
    uint n;
    uint wgs_per_row;
};

[shader("compute")]
[numthreads(256, 1, 1)]
void increment_i32(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                   uniform IncI32Params p) {
    uint idx = (wg.y * p.wgs_per_row + wg.x) * 256 + tid;
    if (idx < p.n) p.data[idx] += 1;
}
