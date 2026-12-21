// Subgroup tensor cores for both matmuls. The online softmax keeps O in fragments.
#include "_common.slang"

using namespace linalg;

[SpecializationConstant] const int kHeadDim = 64;
[SpecializationConstant] const int kBiasMode = 0;
[SpecializationConstant] const int kQF16 = 0;
[SpecializationConstant] const int kKVF16 = 0;
[SpecializationConstant] const int kSplitK = 0;

static const int BIAS_PERKEY = 1;
static const int BIAS_FULL = 2;
static const int BIAS_CAUSAL = 3;
static const int BIAS_WINDOW = 4;

static const uint WG = 256;
static const uint BR = 64;
static const uint BC = 32;
static const uint FRAG = 16;
static const uint QK_CHUNK = 64;
static const uint V_CHUNK = 128;
static const uint QK_STRIDE = QK_CHUNK + 8;
static const uint SCORE_STRIDE = BC + 4;
static const uint PROB_STRIDE = BC + 8;
static const uint OUT_FRAGS_PER_CHUNK = V_CHUNK / (2 * FRAG);
static const float NEG_INF = -asfloat(0x7f800000u);
static const float EMPTY_MAX = -1e30f;

typealias MatA = CoopMat<float16_t, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixA>;
typealias MatB = CoopMat<float16_t, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixB>;
typealias MatC = CoopMat<float, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixAccumulator>;

// 32000 B total. K is dead before P is written, and scores are dead at the epilogue.
groupshared float16_t sQ[BR * QK_STRIDE];
groupshared float16_t sKP[BR * PROB_STRIDE];
groupshared float16_t sV[BC * V_CHUNK];
groupshared float sScore[BR * SCORE_STRIDE];
groupshared float sScale[BR];

struct AttnParams {
    float* out;
    uint*  q;
    uint*  k;
    uint*  v;
    uint*  bias;
    float* part_ml;
    uint*  labels;
    uint   nq;
    uint   nk;
    uint   n_heads;
    float  scale;
    uint   q_stride;
    uint   k_stride;
    uint   v_stride;
    uint   out_stride;
    uint   bias_stride_h;
    uint   bias_stride_q;
    uint   bias_stride_b;
    uint   keys_per_split;
    uint   n_splits;
};

void stage_q(uint t, uint q0, uint c0, uint base, AttnParams p) {
    for (uint i = t; i < BR * QK_CHUNK; i += WG) {
        const uint row = i / QK_CHUNK;
        const uint c = i % QK_CHUNK;
        const uint q = q0 + row;
        sQ[row * QK_STRIDE + c] = float16_t(q < p.nq && c0 + c < uint(kHeadDim)
            ? load_activation(p.q, base + q * p.q_stride + c0 + c, kQF16 != 0)
            : 0.0f);
    }
}

void stage_k(uint t, uint j0, uint j_end, uint c0, uint base, AttnParams p) {
    for (uint i = t; i < BC * QK_CHUNK; i += WG) {
        const uint row = i / QK_CHUNK;
        const uint c = i % QK_CHUNK;
        const uint k = j0 + row;
        sKP[row * QK_STRIDE + c] = float16_t(k < j_end && c0 + c < uint(kHeadDim)
            ? load_activation(p.k, base + k * p.k_stride + c0 + c, kKVF16 != 0)
            : 0.0f);
    }
}

void stage_v(uint t, uint j0, uint j_end, uint c0, uint base, AttnParams p) {
    // Each 32-key x 16-dim B tile is contiguous in shared memory.
    const uint width = min(V_CHUNK, uint(kHeadDim) - c0);
    for (uint i = t; i < BC * width; i += WG) {
        const uint row = i / width;
        const uint c = i % width;
        const uint k = j0 + row;
        const uint offset = ((c / FRAG) * BC + row) * FRAG + c % FRAG;
        sV[offset] = float16_t(k < j_end
            ? load_activation(p.v, base + k * p.v_stride + c0 + c, kKVF16 != 0)
            : 0.0f);
    }
}

float score(float dot, uint q, uint k, uint j_end, uint head, uint batch, AttnParams p) {
    if (q >= p.nq || k >= j_end || (kBiasMode == BIAS_CAUSAL && k > q))
        return NEG_INF;

    float value = dot * p.scale;
    const uint bias_base = batch * p.bias_stride_b;
    if (kBiasMode == BIAS_PERKEY)
        value += asfloat(p.bias[bias_base + k]);
    if (kBiasMode == BIAS_FULL || kBiasMode == BIAS_WINDOW)
        value += asfloat(p.bias[bias_base + head * p.bias_stride_h + q * p.bias_stride_q + k]);
    if (kBiasMode == BIAS_WINDOW && p.labels[batch * p.nq + q] != p.labels[batch * p.nq + k])
        value -= 100.0f;
    return value;
}

float scale_output_row(uint row, uint col, float value) {
    return value * sScale[(WaveGetWaveIndex() / 2) * FRAG + row];
}

[shader("compute")]
[numthreads(WG, 1, 1)]
void flash_attn_coop2(uint3 gid : SV_GroupID, uint t : SV_GroupIndex, uniform AttnParams p) {
    const uint sg = WaveGetWaveIndex();
    const uint lane = WaveGetLaneIndex();
    const uint row0 = (sg / 2) * FRAG;
    const uint col0 = (sg % 2) * FRAG;
    const uint q0 = gid.x * BR;
    const uint head = gid.y;
    const uint batch = kSplitK != 0 ? 0u : gid.z;
    const uint split = kSplitK != 0 ? gid.z : 0u;
    const uint j_begin = kSplitK != 0 ? split * p.keys_per_split : 0u;
    const uint j_end = kSplitK != 0 ? min(p.nk, j_begin + p.keys_per_split) : p.nk;
    const uint hd = uint(kHeadDim);
    const uint head_off = head * hd;
    const uint qbase = batch * p.nq * p.q_stride + head_off;
    const uint kbase = batch * p.nk * p.k_stride + head_off;
    const uint vbase = batch * p.nk * p.v_stride + head_off;
    const uint obase = gid.z * p.nq * p.out_stride + head_off;

    // Four adjacent subgroup lanes own one softmax row.
    const uint row = sg * 8 + lane / 4;
    const uint key_lane = lane % 4;
    float row_max = EMPTY_MAX;
    float row_sum = 0.0f;
    MatC out_frag[2 * OUT_FRAGS_PER_CHUNK];
    [ForceUnroll]
    for (uint f = 0; f < 2 * OUT_FRAGS_PER_CHUNK; ++f)
        out_frag[f] = MatC(0.0f);

    if (hd <= QK_CHUNK) stage_q(t, q0, 0, qbase, p);

    for (uint j0 = j_begin; j0 < j_end; j0 += BC) {
        stage_v(t, j0, j_end, 0, vbase, p);

        MatC logits = MatC(0.0f);
        for (uint c0 = 0; c0 < hd; c0 += QK_CHUNK) {
            if (hd > QK_CHUNK) stage_q(t, q0, c0, qbase, p);
            stage_k(t, j0, j_end, c0, kbase, p);
            GroupMemoryBarrierWithGroupSync();

            [ForceUnroll]
            for (uint c = 0; c < QK_CHUNK; c += FRAG) {
                if (c0 + c < hd) {
                    let q = MatA.Load<CoopMatMatrixLayout::RowMajor>(sQ, row0 * QK_STRIDE + c, QK_STRIDE);
                    let k = MatB.Load<CoopMatMatrixLayout::ColumnMajor>(sKP, col0 * QK_STRIDE + c, QK_STRIDE);
                    logits = coopMatMulAdd<float, false>(q, k, logits);
                }
            }
            if (c0 + QK_CHUNK < hd) GroupMemoryBarrierWithGroupSync();
        }
        logits.Store<CoopMatMatrixLayout::RowMajor>(sScore, row0 * SCORE_STRIDE + col0, SCORE_STRIDE);
        GroupMemoryBarrierWithGroupSync();

        float scores[BC / 4];
        float tile_max = NEG_INF;
        [ForceUnroll]
        for (uint n = 0; n < BC / 4; ++n) {
            const uint key = 4 * n + key_lane;
            scores[n] = score(sScore[row * SCORE_STRIDE + key], q0 + row, j0 + key, j_end, head, batch, p);
            tile_max = max(tile_max, scores[n]);
        }
        tile_max = max(tile_max, QuadReadAcrossX(tile_max));
        tile_max = max(tile_max, QuadReadAcrossY(tile_max));

        const bool live = tile_max > -1e29f;
        const float next_max = max(row_max, tile_max);
        const float corr = live ? exp(row_max - next_max) : 1.0f;
        float tile_sum = 0.0f;
        [ForceUnroll]
        for (uint n = 0; n < BC / 4; ++n) {
            const float prob = live ? exp(scores[n] - next_max) : 0.0f;
            sKP[row * PROB_STRIDE + 4 * n + key_lane] = float16_t(prob);
            tile_sum += prob;
        }
        tile_sum += QuadReadAcrossX(tile_sum);
        tile_sum += QuadReadAcrossY(tile_sum);
        if (live) row_max = next_max;
        row_sum = row_sum * corr + tile_sum;
        if (key_lane == 0) sScale[row] = corr;
        GroupMemoryBarrierWithGroupSync();

        let p0 = MatA.Load<CoopMatMatrixLayout::RowMajor>(sKP, row0 * PROB_STRIDE, PROB_STRIDE);
        let p1 = MatA.Load<CoopMatMatrixLayout::RowMajor>(sKP, row0 * PROB_STRIDE + FRAG, PROB_STRIDE);

        [ForceUnroll]
        for (uint chunk = 0; chunk < 2; ++chunk) {
            if (chunk * V_CHUNK >= hd) continue;
            if (chunk != 0) {
                GroupMemoryBarrierWithGroupSync();
                stage_v(t, j0, j_end, chunk * V_CHUNK, vbase, p);
                GroupMemoryBarrierWithGroupSync();
            }

            [ForceUnroll]
            for (uint f = 0; f < OUT_FRAGS_PER_CHUNK; ++f) {
                const uint d = chunk * V_CHUNK + 2 * FRAG * f + col0;
                if (d >= hd) continue;

                const uint i = chunk * OUT_FRAGS_PER_CHUNK + f;
                const uint offset = (2 * f + sg % 2) * BC * FRAG;
                let v0 = MatB.Load<CoopMatMatrixLayout::RowMajor>(sV, offset, FRAG);
                let v1 = MatB.Load<CoopMatMatrixLayout::RowMajor>(sV, offset + FRAG * FRAG, FRAG);
                out_frag[i] = out_frag[i].MapElement(scale_output_row);
                out_frag[i] = coopMatMulAdd<float, false>(p0, v0, out_frag[i]);
                out_frag[i] = coopMatMulAdd<float, false>(p1, v1, out_frag[i]);
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (key_lane == 0) {
        if (kSplitK == 0) {
            sScale[row] = row_sum > 0.0f ? 1.0f / row_sum : 0.0f;
        } else if (q0 + row < p.nq) {
            const uint i = ((split * p.n_heads + head) * p.nq + q0 + row) * 2;
            p.part_ml[i] = row_max;
            p.part_ml[i + 1] = row_sum;
        }
    }
    GroupMemoryBarrierWithGroupSync();

    // Shared staging here handles ragged rows and arbitrary output strides.
    const uint slot = sg * FRAG * FRAG;
    [ForceUnroll]
    for (uint f = 0; f < 2 * OUT_FRAGS_PER_CHUNK; ++f) {
        const uint d = 2 * FRAG * f + col0;
        if (f * 2 * FRAG >= hd) continue;
        if (d < hd) {
            if (kSplitK == 0)
                out_frag[f] = out_frag[f].MapElement(scale_output_row);
            out_frag[f].Store<CoopMatMatrixLayout::RowMajor>(sScore, slot, FRAG);
        }
        GroupMemoryBarrierWithGroupSync();
        if (d < hd) {
            [unroll]
            for (uint i = lane; i < FRAG * FRAG; i += 32) {
                const uint q = q0 + row0 + i / FRAG;
                if (q < p.nq) {
                    const uint index = obase + q * p.out_stride + d + i % FRAG;
                    const float value = sScore[slot + i];
                    if (kSplitK != 0) p.out[index] = value;
                    else store_activation(p.out, index, value);
                }
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }
}
