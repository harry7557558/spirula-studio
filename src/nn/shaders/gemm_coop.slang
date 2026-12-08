// Cooperative-matrix GEMM with FP16 operands and FP32 accumulation.
// OpGemm.cpp gates this module on VK_KHR_cooperative_matrix support.
// W is read directly as column-major K x N fragments from row-major N x K.
// N and K are multiples of 16 so each W fragment is wholly in bounds or skipped.
// The wide tile covers 128 x 128 on wave32 and 64 x 128 on wave64.
// The small tile covers 16 x 64 on both subgroup widths.

#include "_common.slang"

using namespace linalg;

// Specialization constants, module-wide, in declaration order (ids 0..5).
// NOTE this is NOT the same list as gemm.slang's -- there is no kWeightF16,
// because a cooperative-matrix dispatch is only chosen for an fp16 weight.
[SpecializationConstant] const int kInputF16    = 0;
[SpecializationConstant] const int kAct         = 0;
[SpecializationConstant] const int kHasBias     = 0;
[SpecializationConstant] const int kHasResidual = 0;
[SpecializationConstant] const int kSgRows      = 4;
[SpecializationConstant] const int kGatherCi    = 0;   // as gemm.slang's

struct GemmParams {
    float* out;       // [M, N]
    uint*  x;         // [M, K] f32 or packed f16
    uint*  w;         // [N, K] packed f16
    uint*  bias;      // [N]    f32 (never null: launchers substitute a zeroed block)
    float* residual;  // [M, N], same dtype as out
    uint   M;
    uint   N;
    uint   K;
    float  alpha;
    uint   x_row_stride;   // in elements; == K unless x is a slice of a wider buffer
    uint   groups_per_row; // unused here; keeps the struct byte-identical to gemm.slang
    // x is multiplied by this before it is rounded to fp16, and the product
    // divided by it: a range shift for activations past fp16's 65504.
    float  x_scale;
    uint   _pad0;
    uint*  nbr;
    uint   taps;
    uint   n_in;
};

float load_x(GemmParams p, uint m, uint k) {
    if (kGatherCi == 0) return load_activation(p.x, m * p.x_row_stride + k, kInputF16 != 0);
    const uint tap = k / uint(kGatherCi);
    const int id = int(p.nbr[m * p.taps + tap]);
    if (id < 0 || uint(id) >= p.n_in) return 0.0f;
    return load_activation(p.x, uint(id) * uint(kGatherCi) + (k - tap * uint(kGatherCi)), false);
}

void store_output(GemmParams p, uint m, uint n, float v) {
    if (kHasBias != 0) v += asfloat(p.bias[n]);
    const uint i = m * p.N + n;
    if (kHasResidual != 0) v += load_output(p.residual, i);
    store_activation(p.out, i, apply_act(v, kAct));
}

typealias MatA = CoopMat<float16_t, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixA>;
typealias MatB = CoopMat<float16_t, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixB>;
typealias MatC = CoopMat<float, MemoryScope::Subgroup, 16, 16, CoopMatMatrixUse::MatrixAccumulator>;

static const uint CK = 16;      // K per stage == the fragment's K
static const uint TN = 128;     // output columns per workgroup, all widths
static const uint MAX_TM = 128; // output rows at the narrowest subgroup width
static const uint RF = 2;       // accumulator fragments down, per subgroup
static const uint CF = 4;       // accumulator fragments across, per subgroup
static const uint MAX_SG = 8;   // 256 threads / a 32-wide subgroup

// x's tile, [m][k]. The pad spreads the fragment loads across banks: at a bare
// 16-element row the sixteen rows of a fragment start on only four of them.
// 24 elements is 48 B -- still a multiple of 16, which the load requires.
static const uint SA_STRIDE = CK + 8;
groupshared float16_t sA[MAX_TM * SA_STRIDE];
// One 16x16 fp32 landing pad per subgroup. Cooperative matrix does not say
// which element of the tile a given lane holds, so the epilogue -- which needs
// bias[n] and residual[m, n] -- goes through memory to recover the mapping.
groupshared float sEpi[MAX_SG * 256];

[shader("compute")]
[numthreads(256, 1, 1)]
void gemm_nt_coop(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                  uniform GemmParams p) {
    const uint TM = uint(kSgRows) * 32u;
    const uint SG_SIZE = 256u / (uint(kSgRows) * 2u);
    const uint sg = tid.x / SG_SIZE;
    const uint lane = tid.x - sg * SG_SIZE;
    // Subgroup (sr, sc) owns rows [sr*32, +32) and columns [sc*64, +64).
    const uint sr = sg >> 1;
    const uint sc = sg & 1u;

    const uint tile_m = gid.y * TM;
    const uint tile_n = gid.x * TN;
    float16_t* wh = (float16_t*)p.w;

    MatC acc[RF][CF];
    [ForceUnroll] for (uint i = 0; i < RF; ++i)
        [ForceUnroll] for (uint j = 0; j < CF; ++j) acc[i][j] = MatC(0.0f);

    // 16 threads cover one row's K step, 16 rows at a time.
    const uint load_k = tid.x & 15u;
    const uint load_row = tid.x >> 4;
    const uint MAX_RA = MAX_TM / 16u;   // rows of x staged per thread

    // A literal trip count keeps ra in registers. Specialization folds the TM predicate.
    float ra[MAX_RA];
    [ForceUnroll] for (uint u = 0; u < MAX_RA; ++u) {
        const uint m = tile_m + u * 16u + load_row;
        ra[u] = (u * 16u < TM && m < p.M)
                    ? load_x(p, m, load_k) * p.x_scale
                    : 0.0f;
    }

    for (uint k0 = 0; k0 < p.K; k0 += CK) {
        // Issued first so the load is in flight across the staging barrier.
        MatB b[CF];
        [ForceUnroll] for (uint j = 0; j < CF; ++j) {
            const uint n0 = tile_n + sc * 64u + j * 16u;
            b[j] = n0 < p.N ? MatB.Load<CoopMatMatrixLayout::ColumnMajor>(
                                  wh, n0 * p.K + k0, p.K)
                            : MatB(float16_t(0.0f));
        }

        [ForceUnroll] for (uint u = 0; u < MAX_RA; ++u)
            if (u * 16u < TM)
                sA[(u * 16u + load_row) * SA_STRIDE + load_k] = float16_t(ra[u]);
        GroupMemoryBarrierWithGroupSync();

        // The next K block's x tile sits in registers while this one multiplies.
        if (k0 + CK < p.K) {
            const uint k = k0 + CK + load_k;
            [ForceUnroll] for (uint u = 0; u < MAX_RA; ++u) {
                const uint m = tile_m + u * 16u + load_row;
                ra[u] = (u * 16u < TM && m < p.M)
                            ? load_x(p, m, k) * p.x_scale
                            : 0.0f;
            }
        }

        MatA a[RF];
        [ForceUnroll] for (uint i = 0; i < RF; ++i)
            a[i] = MatA.Load<CoopMatMatrixLayout::RowMajor>(
                sA, (sr * RF + i) * 16u * SA_STRIDE, SA_STRIDE);
        [ForceUnroll] for (uint i = 0; i < RF; ++i)
            [ForceUnroll] for (uint j = 0; j < CF; ++j)
                acc[i][j] = coopMatMulAdd<float, false>(a[i], b[j], acc[i][j]);

        GroupMemoryBarrierWithGroupSync();
    }

    // ---- epilogue -------------------------------------------------------
    const float out_scale = p.alpha / p.x_scale;
    // One fragment at a time through sEpi, where element e of the pad is row
    // e/16, column e%16 of that fragment. Every subgroup runs the same RF*CF
    // iterations, so the workgroup-wide barriers stay uniform.
    [ForceUnroll] for (uint i = 0; i < RF; ++i) {
        [ForceUnroll] for (uint j = 0; j < CF; ++j) {
            GroupMemoryBarrierWithGroupSync();
            acc[i][j].Store<CoopMatMatrixLayout::RowMajor>(sEpi, sg * 256u, 16u);
            GroupMemoryBarrierWithGroupSync();
            const uint m0 = tile_m + sr * 32u + i * 16u;
            const uint n0 = tile_n + sc * 64u + j * 16u;
            for (uint e = lane; e < 256u; e += SG_SIZE) {
                const uint m = m0 + (e >> 4);
                const uint n = n0 + (e & 15u);
                if (m >= p.M || n >= p.N) continue;
                store_output(p, m, n, sEpi[sg * 256u + e] * out_scale);
            }
        }
    }
}

static const uint SMALL_M = 16;
static const uint SMALL_N = 64;
static const uint SMALL_THREADS = 128;
static const uint SMALL_CF = 2;
groupshared float16_t sSmallA[SMALL_M * SA_STRIDE];
groupshared float sSmallEpi[SMALL_M * SMALL_N];

[shader("compute")]
[numthreads(SMALL_THREADS, 1, 1)]
void gemm_nt_coop_small_m(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                          uniform GemmParams p) {
    const uint tile_m = gid.y * SMALL_M;
    const uint tile_n = gid.x * SMALL_N;
    // kSgRows is 128 / subgroup width. Each subgroup owns 16 or 32 columns.
    const uint cf = 4u / uint(kSgRows);
    const uint sg_size = 128u / uint(kSgRows);
    const uint sg_col = (tid.x / sg_size) * cf * 16u;
    float16_t* wh = (float16_t*)p.w;

    MatC acc[SMALL_CF];
    [ForceUnroll] for (uint j = 0; j < SMALL_CF; ++j) acc[j] = MatC(0.0f);

    const uint load_k = tid.x % CK;
    const uint load_row = tid.x / CK;
    static const uint ROW_STEP = SMALL_THREADS / CK;
    float ra[SMALL_M / ROW_STEP];
    [ForceUnroll] for (uint u = 0; u < SMALL_M / ROW_STEP; ++u) {
        const uint m = tile_m + load_row + u * ROW_STEP;
        ra[u] = m < p.M ? load_x(p, m, load_k) * p.x_scale : 0.0f;
    }

    for (uint k0 = 0; k0 < p.K; k0 += CK) {
        MatB b[SMALL_CF];
        [ForceUnroll] for (uint j = 0; j < SMALL_CF; ++j) {
            const uint n = tile_n + sg_col + j * 16u;
            b[j] = j < cf && n < p.N ? MatB.Load<CoopMatMatrixLayout::ColumnMajor>(
                                          wh, n * p.K + k0, p.K)
                                     : MatB(float16_t(0.0f));
        }

        [ForceUnroll] for (uint u = 0; u < SMALL_M / ROW_STEP; ++u)
            sSmallA[(load_row + u * ROW_STEP) * SA_STRIDE + load_k] = float16_t(ra[u]);
        GroupMemoryBarrierWithGroupSync();

        if (k0 + CK < p.K) {
            [ForceUnroll] for (uint u = 0; u < SMALL_M / ROW_STEP; ++u) {
                const uint m = tile_m + load_row + u * ROW_STEP;
                ra[u] = m < p.M ? load_x(p, m, k0 + CK + load_k) * p.x_scale : 0.0f;
            }
        }

        MatA a = MatA.Load<CoopMatMatrixLayout::RowMajor>(sSmallA, 0u, SA_STRIDE);
        [ForceUnroll] for (uint j = 0; j < SMALL_CF; ++j)
            if (j < cf) acc[j] = coopMatMulAdd<float, false>(a, b[j], acc[j]);
        GroupMemoryBarrierWithGroupSync();
    }

    // Subgroups store disjoint columns before threads read the full tile.
    [ForceUnroll] for (uint j = 0; j < SMALL_CF; ++j)
        if (j < cf)
            acc[j].Store<CoopMatMatrixLayout::RowMajor>(sSmallEpi, sg_col + j * 16u, SMALL_N);
    GroupMemoryBarrierWithGroupSync();

    const float out_scale = p.alpha / p.x_scale;
    for (uint i = tid.x; i < SMALL_M * SMALL_N; i += SMALL_THREADS) {
        const uint m = tile_m + i / SMALL_N;
        const uint n = tile_n + i % SMALL_N;
        if (m < p.M && n < p.N) store_output(p, m, n, sSmallEpi[i] * out_scale);
    }
}
