// Cooperative-matrix GEMM with double-buffered K=16 operands and subgroup-local epilogues.
// OpGemm.cpp gates this module on cooperative matrix and 32 KiB shared memory.

#include "_common.slang"

using namespace linalg;

// IDs 0..4 match gemm_coop.slang. ID 5 selects aligned vector loads of X.
[SpecializationConstant] const int kInputF16    = 0;
[SpecializationConstant] const int kAct         = 0;
[SpecializationConstant] const int kHasBias     = 0;
[SpecializationConstant] const int kHasResidual = 0;
[SpecializationConstant] const int kSgRows      = 4;
[SpecializationConstant] const int kVectorX     = 1;

// Prefix of the host's GemmParams through x_scale (68 bytes).
struct GemmParams {
    float* out;
    uint*  x;
    float16_t* w;
    uint*  bias;
    float* residual;
    uint   M, N, K;
    float  alpha;
    uint   x_row_stride;
    uint   groups_per_row;
    float  x_scale;
};

typealias MatA = CoopMat<float16_t, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixA>;
typealias MatB = CoopMat<float16_t, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixB>;
typealias MatC = CoopMat<float, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixAccumulator>;

static const uint THREADS = 256;
static const uint CK = 16;
static const uint BK = CK;
static const uint TN = 128;
static const uint MAX_TM = 128;
static const uint RF = 2;
static const uint CF = 4;
static const uint MAX_SG = 8;
static const uint FRAG_ELEMS = 16 * 16;

// Padding spreads the fragment loads across banks and keeps rows 16-byte aligned.
static const uint A_ROW_VECTORS = (BK + 8) / 4;
static const uint A_VECTORS = MAX_TM * A_ROW_VECTORS;
static const uint B_VECTORS = TN * A_ROW_VECTORS;
groupshared float16_t4 sA[2 * A_VECTORS];     // 12 KiB
groupshared float16_t4 sB[2 * B_VECTORS];     // 12 KiB
groupshared float sEpi[MAX_SG * FRAG_ELEMS];  // 8 KiB

float16_t4 half4_from_bits(uint2 packed) {
    return spirv_asm {
        result:$$float16_t4 = OpBitcast $packed
    };
}

float16_t4 scale_half4(uint2 packed, float scale) {
    if (scale == 1.0f) return half4_from_bits(packed);
    return float16_t4(float4(unpack_half2(packed.x), unpack_half2(packed.y)) * scale);
}

void stage_a_row<uint WIDTH>(GemmParams p, uint m, uint k, uint base) {
    float16_t4 lo = float16_t4(0.0f);
    float16_t4 hi = float16_t4(0.0f);
    if (m < p.M) {
        const uint i = m * p.x_row_stride + k;
        if (kVectorX != 0) {
            if (WIDTH == 8) {
                const uint4 v = loadAligned<16>((uint4*)p.x + (i >> 3));
                lo = scale_half4(v.xy, p.x_scale);
                hi = scale_half4(v.zw, p.x_scale);
            } else {
                const float4 v = loadAligned<16>((float4*)p.x + (i >> 2));
                lo = float16_t4(v * p.x_scale);
            }
        } else {
            [ForceUnroll] for (uint h = 0; h < 4; ++h) {
                lo[h] = float16_t(load_activation(p.x, i + h, WIDTH == 8) * p.x_scale);
                if (WIDTH == 8)
                    hi[h] = float16_t(load_activation(p.x, i + h + 4u, true) * p.x_scale);
            }
        }
    }
    let dst = &sA[base];
    spirv_asm {
        OpStore $dst $lo NonPrivatePointer
    };
    if (WIDTH == 8) {
        let dst_hi = &sA[base + 1u];
        spirv_asm {
            OpStore $dst_hi $hi NonPrivatePointer
        };
    }
}

void stage_a<uint WIDTH>(GemmParams p, uint tid, uint tile_m, uint tm, uint k0, uint buffer) {
    static const uint ROW_THREADS = BK / WIDTH;
    static const uint ROW_STEP = THREADS / ROW_THREADS;
    const uint k = (tid % ROW_THREADS) * WIDTH;
    const uint row = tid / ROW_THREADS;
    const uint base = buffer * A_VECTORS + row * A_ROW_VECTORS + k / 4;
    if (WIDTH == 4 || tm == MAX_TM || row < tm)
        stage_a_row<WIDTH>(p, tile_m + row, k0 + k, base);
    if (WIDTH == 4 && ROW_STEP < tm)
        stage_a_row<WIDTH>(p, tile_m + row + ROW_STEP, k0 + k,
                           base + ROW_STEP * A_ROW_VECTORS);
}

void stage_b(GemmParams p, uint tid, uint tile_n, uint k0, uint buffer) {
    static const uint ROW_THREADS = BK / 8;
    const uint k = (tid % ROW_THREADS) * 8;
    const uint row = tid / ROW_THREADS;
    const uint n = tile_n + row;
    const uint base = buffer * B_VECTORS + row * A_ROW_VECTORS + k / 4;
    uint4 packed = uint4(0u);
    if (n < p.N) packed = loadAligned<16>((uint4*)p.w + ((n * p.K + k0 + k) >> 3));
    const float16_t4 lo = half4_from_bits(packed.xy);
    const float16_t4 hi = half4_from_bits(packed.zw);
    let dst = &sB[base];
    let dst_hi = &sB[base + 1u];
    spirv_asm {
        OpStore $dst $lo NonPrivatePointer;
        OpStore $dst_hi $hi NonPrivatePointer
    };
}

void stage_tile(GemmParams p, uint tid, uint tile_m, uint tm, uint tile_n, uint k0, uint buffer) {
    if (kInputF16 != 0) stage_a<8>(p, tid, tile_m, tm, k0, buffer);
    else stage_a<4>(p, tid, tile_m, tm, k0, buffer);
    stage_b(p, tid, tile_n, k0, buffer);
}

static const uint WORKGROUP_SCOPE = 2;
static const uint SUBGROUP_SCOPE = 3;
static const uint ROW_MAJOR = 0;
static const uint COLUMN_MAJOR = 1;

void shared_barrier<uint SCOPE>() {
    // AcquireRelease | WorkgroupMemory | MakeAvailable | MakeVisible.
    const uint semantics = 0x6108;
    spirv_asm {
        OpControlBarrier $SCOPE $SCOPE $semantics
    };
}

[shader("compute")]
[numthreads(THREADS, 1, 1)]
void gemm_nt_coop_fast(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                       uniform GemmParams p) {
    const uint tm = uint(kSgRows) * RF * CK;
    const uint sg_size = THREADS / (uint(kSgRows) * 2u);
    const uint sg = WaveGetWaveIndex();
    const uint lane = WaveGetLaneIndex();
    const uint sr = sg >> 1;
    const uint sg_col = (sg & 1u) * CF * CK;
    const uint tile_m = gid.y * tm;
    const uint tile_n = gid.x * TN;

    MatC acc[RF][CF];
    [ForceUnroll] for (uint i = 0; i < RF; ++i)
        [ForceUnroll] for (uint j = 0; j < CF; ++j) acc[i][j] = MatC(0.0f);

    stage_tile(p, tid.x, tile_m, tm, tile_n, 0u, 0u);
    shared_barrier<WORKGROUP_SCOPE>();
    uint buffer = 0;
    for (uint k0 = 0; k0 < p.K; k0 += BK) {
        const bool has_next = k0 + BK < p.K;
        if (has_next) stage_tile(p, tid.x, tile_m, tm, tile_n, k0 + BK, buffer ^ 1u);

        // KHR strides are in units of the pointer's pointee (half4).
        MatA a[RF];
        [ForceUnroll] for (uint i = 0; i < RF; ++i) {
            const uint base = buffer * A_VECTORS + (sr * RF + i) * CK * A_ROW_VECTORS;
            let src = &sA[base];
            a[i] = spirv_asm {
                result:$$MatA = OpCooperativeMatrixLoadKHR $src $ROW_MAJOR $A_ROW_VECTORS Aligned | NonPrivatePointer 16
            };
        }

        // Row-major W[N, K] supplies column-major B[K, N].
        MatB b[CF];
        [ForceUnroll] for (uint j = 0; j < CF; ++j) {
            const uint base = buffer * B_VECTORS + (sg_col + j * CK) * A_ROW_VECTORS;
            let src = &sB[base];
            b[j] = spirv_asm {
                result:$$MatB = OpCooperativeMatrixLoadKHR $src $COLUMN_MAJOR $A_ROW_VECTORS Aligned | NonPrivatePointer 16
            };
        }

        [ForceUnroll] for (uint i = 0; i < RF; ++i)
            [ForceUnroll] for (uint j = 0; j < CF; ++j)
                acc[i][j] = coopMatMulAdd<float, false>(a[i], b[j], acc[i][j]);

        // Publishes the next buffer and retires all reads of the current one.
        if (has_next) shared_barrier<WORKGROUP_SCOPE>();
        buffer ^= 1u;
    }

    const uint epi = sg * FRAG_ELEMS;
    const float out_scale = p.alpha / p.x_scale;
    let epi_base = &sEpi[epi];
    [ForceUnroll] for (uint i = 0; i < RF; ++i) {
        [ForceUnroll] for (uint j = 0; j < CF; ++j) {
            const MatC c = acc[i][j];
            spirv_asm {
                OpCooperativeMatrixStoreKHR $epi_base $c $ROW_MAJOR $CK Aligned | NonPrivatePointer 16
            };
            shared_barrier<SUBGROUP_SCOPE>();
            for (uint offset = 0; offset < FRAG_ELEMS; offset += sg_size) {
                const uint e = offset + lane;
                const uint m = tile_m + (sr * RF + i) * CK + e / CK;
                const uint n = tile_n + sg_col + j * CK + e % CK;
                if (m < p.M && n < p.N) {
                    const uint index = m * p.N + n;
                    let src = &sEpi[epi + e];
                    const float sum = spirv_asm {
                        result:$$float = OpLoad $src NonPrivatePointer
                    };
                    float v = sum * out_scale;
                    if (kHasBias != 0) v += asfloat(p.bias[n]);
                    if (kHasResidual != 0) v += load_output(p.residual, index);
                    store_activation(p.out, index, apply_act(v, kAct));
                }
            }
            if (i != RF - 1 || j != CF - 1) shared_barrier<SUBGROUP_SCOPE>();
        }
    }
}
