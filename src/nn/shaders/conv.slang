// Convolution, by the shapes SAM 3 runs:
//
//   1x1                -> a Linear. Same kernel, no code here.
//   k x k, few channels-> im2col into a ~32 MiB column buffer (OpConv.cpp
//                         chunks the positions), then the tuned GEMM.
//   3x3 to < 128 out   -> direct (ConvOpts::direct): under the coop GEMM's
//                         width the column buffer costs more than the matmul.
//   depthwise          -> direct, below: only the memory encoder's 7x7 fuser.
//   transpose k=2 s=2  -> GEMM + scatter (misc.slang::convt_scatter).

#include "_common.slang"

// Spec ids 0..5.
[SpecializationConstant] const int kInputF16 = 0;
[SpecializationConstant] const int kAct      = 0;
[SpecializationConstant] const int kPadEdge  = 0;   // im2col only
[SpecializationConstant] const int kWeightF16   = 0;   // conv3x3 only, as are the next two
[SpecializationConstant] const int kHasBias     = 0;
[SpecializationConstant] const int kHasResidual = 0;

static const int WG = 256;

struct Im2ColParams {
    float* out;   // [P, Ci*kh*kw]
    uint*  x;     // [Hi, Wi, Ci]
    uint   Hi;
    uint   Wi;
    uint   Ci;
    uint   Ho;
    uint   Wo;
    uint   kh;
    uint   kw;
    uint   stride_y;
    uint   stride_x;
    uint   pad_y;
    uint   pad_x;
    uint   p0;    // first output position handled by this chunk
    uint   P;     // positions in this chunk
    uint   groups_per_row;
};

// Column order is ci*kh*kw + ky*kw + kx, which is exactly PyTorch's
// [Cout, Cin, kH, kW] weight memory order -- so the GEMM can use the checkpoint
// weight verbatim, with no repacking.
[shader("compute")]
[numthreads(WG, 1, 1)]
void im2col(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
            uniform Im2ColParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    uint K = p.Ci * p.kh * p.kw;
    if (i >= p.P * K) return;
    uint col = i % K;
    uint pos = p.p0 + i / K;

    uint kx = col % p.kw;
    uint rest = col / p.kw;
    uint ky = rest % p.kh;
    uint ci = rest / p.kh;

    uint xo = pos % p.Wo;
    uint yo = pos / p.Wo;
    int y = int(yo * p.stride_y + ky) - int(p.pad_y);
    int x = int(xo * p.stride_x + kx) - int(p.pad_x);

    float v = 0.0f;
    if (kPadEdge != 0) {
        y = clamp(y, 0, int(p.Hi) - 1);
        x = clamp(x, 0, int(p.Wi) - 1);
        v = load_at(p.x, (uint(y) * p.Wi + uint(x)) * p.Ci + ci, kInputF16 != 0);
    } else if (y >= 0 && y < int(p.Hi) && x >= 0 && x < int(p.Wi)) {
        v = load_at(p.x, (uint(y) * p.Wi + uint(x)) * p.Ci + ci, kInputF16 != 0);
    }
    store_at(p.out, i, v);
}

// ---------------------------------------------------------------------------
// Direct 3x3, stride 1, zero padding 1
// ---------------------------------------------------------------------------

// A workgroup makes a 32x16 output tile for 16 output channels; each thread two
// vertically adjacent pixels, so a column of four input rows serves six taps.
// Four rows a thread spilled (2.7x slower); 8 channels reread the input twice.
static const int D_TX = 32;
static const int D_TY = 16;
static const int D_CO = 16;
static const int D_CI = 8;   // input channels staged per step
static const int D_IW = D_TX + 2;
static const int D_IH = D_TY + 2;

groupshared float sTile[D_CI * D_IH * D_IW];  // [ci][row][col]: lanes read adjacent cols
groupshared float4 sTaps[D_CI * 9 * D_CO / 4];  // [ci][tap][co / 4]

struct Conv3x3Params {
    float* out;       // [H, W, Co]
    uint*  x;         // [H, W, Ci]
    uint*  w;         // [Co, Ci, 3, 3]
    uint*  bias;      // [Co] f32 (never null)
    float* residual;  // [H, W, Co] (never null)
    uint   H;
    uint   W;
    uint   Ci;
    uint   Co;
    uint   tile_y0;   // first tile row of this dispatch
};

[shader("compute")]
[numthreads(WG, 1, 1)]
void conv3x3(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
             uniform Conv3x3Params p) {
    const uint t = tid.x;
    const uint lx = t % uint(D_TX), ly = t / uint(D_TX);   // ly in 0..7: rows 2ly, 2ly+1
    const int x0 = int(gid.x) * D_TX, y0 = int(gid.y + p.tile_y0) * D_TY;
    const uint co0 = gid.z * uint(D_CO);
    float acc[2][D_CO];
    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < D_CO; ++c) acc[r][c] = 0.0f;

    for (uint c0 = 0; c0 < p.Ci; c0 += uint(D_CI)) {
        for (uint e = t; e < uint(D_CI * D_IH * D_IW); e += uint(WG)) {
            const uint ci = e % uint(D_CI), pix = e / uint(D_CI);
            const int y = y0 - 1 + int(pix / uint(D_IW)), x = x0 - 1 + int(pix % uint(D_IW));
            float v = 0.0f;
            if (c0 + ci < p.Ci && y >= 0 && y < int(p.H) && x >= 0 && x < int(p.W))
                v = load_activation(p.x, (uint(y) * p.W + uint(x)) * p.Ci + c0 + ci,
                                    kInputF16 != 0);
            sTile[ci * uint(D_IH * D_IW) + pix] = v;
        }
        for (uint e = t; e < uint(D_CI * 9 * D_CO); e += uint(WG)) {
            const uint tap = e % 9u, rest = e / 9u;
            const uint ci = rest % uint(D_CI), co = rest / uint(D_CI);
            float v = 0.0f;
            if (c0 + ci < p.Ci && co0 + co < p.Co)
                v = load_elem(p.w, ((co0 + co) * p.Ci + c0 + ci) * 9u + tap, kWeightF16 != 0);
            sTaps[(ci * 9u + tap) * uint(D_CO / 4) + co / 4u][co % 4u] = v;
        }
        GroupMemoryBarrierWithGroupSync();
        for (uint ci = 0; ci < uint(D_CI); ++ci) {
            const uint base = ci * uint(D_IH * D_IW) + (2u * ly) * uint(D_IW) + lx;
            for (uint kx = 0; kx < 3u; ++kx) {
                float v[4];
                for (uint r = 0; r < 4u; ++r) v[r] = sTile[base + r * uint(D_IW) + kx];
                for (uint ky = 0; ky < 3u; ++ky) {
                    const uint tap = (ci * 9u + ky * 3u + kx) * uint(D_CO / 4);
                    for (uint q = 0; q < uint(D_CO / 4); ++q) {
                        const float4 a = sTaps[tap + q];
                        for (uint r = 0; r < 2u; ++r) {
                            const float s = v[ky + r];
                            acc[r][q * 4u] += s * a.x;
                            acc[r][q * 4u + 1u] += s * a.y;
                            acc[r][q * 4u + 2u] += s * a.z;
                            acc[r][q * 4u + 3u] += s * a.w;
                        }
                    }
                }
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }

    const int x = x0 + int(lx);
    if (x >= int(p.W)) return;
    for (uint r = 0; r < 2u; ++r) {
        const int y = y0 + int(2u * ly + r);
        if (y >= int(p.H)) break;
        const uint at = (uint(y) * p.W + uint(x)) * p.Co;
        for (uint c = 0; c < uint(D_CO); ++c) {
            const uint co = co0 + c;
            if (co >= p.Co) break;
            float v = acc[r][c];
            if (kHasBias != 0) v += asfloat(p.bias[co]);
            if (kHasResidual != 0) v += load_output(p.residual, at + co);
            store_activation(p.out, at + co, apply_act(v, kAct));
        }
    }
}

// ---------------------------------------------------------------------------
// Deformable convolution
// ---------------------------------------------------------------------------

struct DeformIm2ColParams {
    float* out;      // [P, Ci*kh*kw]
    uint*  x;        // [Hi, Wi, Ci]
    uint*  offset;   // [Ho, Wo, 2*kh*kw] -- (dy, dx) per tap, channel-last
    uint*  mask;     // [Ho, Wo, kh*kw] modulation; read only when has_mask
    uint   Hi;
    uint   Wi;
    uint   Ci;
    uint   Ho;
    uint   Wo;
    uint   kh;
    uint   kw;
    uint   stride_y;
    uint   stride_x;
    uint   pad_y;
    uint   pad_x;
    uint   p0;
    uint   P;
    float  max_offset;   // offsets are clamped to +-this; <= 0 disables
    uint   groups_per_row;
    uint   has_mask;
};

// torchvision's deform_conv2d in im2col's column layout, so the GEMM and the
// weight are conv2d's. Offsets are (dy, dx) per tap at channel 2*tap (swapped,
// it trains fine and matches badly); taps outside the input read zero.
[shader("compute")]
[numthreads(WG, 1, 1)]
void deform_im2col(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                   uniform DeformIm2ColParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    uint K = p.Ci * p.kh * p.kw;
    if (i >= p.P * K) return;
    uint col = i % K;
    uint pos = p.p0 + i / K;

    uint kx = col % p.kw;
    uint rest = col / p.kw;
    uint ky = rest % p.kh;
    uint ci = rest / p.kh;

    uint xo = pos % p.Wo;
    uint yo = pos / p.Wo;

    uint tap = ky * p.kw + kx;
    uint obase = (yo * p.Wo + xo) * (2u * p.kh * p.kw) + 2u * tap;
    float dy = asfloat(load_u32_at(p.offset, obase));
    float dx = asfloat(load_u32_at(p.offset, obase + 1u));
    if (p.max_offset > 0.0f) {
        dy = clamp(dy, -p.max_offset, p.max_offset);
        dx = clamp(dx, -p.max_offset, p.max_offset);
    }

    float y = float(int(yo * p.stride_y + ky) - int(p.pad_y)) + dy;
    float x = float(int(xo * p.stride_x + kx) - int(p.pad_x)) + dx;
    float v = sample_bilinear_zero(p.x, kInputF16 != 0, int(p.Hi), int(p.Wi), int(p.Ci),
                                   int(ci), y, x);
    if (p.has_mask != 0u)
        v *= asfloat(load_u32_at(p.mask, (yo * p.Wo + xo) * (p.kh * p.kw) + tap));
    store_at(p.out, i, v);
}

// ---------------------------------------------------------------------------
// Patch gather
// ---------------------------------------------------------------------------

struct PatchGatherParams {
    float* out;      // [N, C*k*k]
    uint*  x;        // [Hi, Wi, C]
    uint*  centers;  // [N, 2] i32 (x, y) pixel coordinates
    uint   Hi;
    uint   Wi;
    uint   C;
    uint   N;
    uint   k;
    uint   groups_per_row;
};

// A k x k patch around each of N integer centers, laid out so the result
// multiplies a [Cout, C*k*k] conv weight verbatim -- im2col at arbitrary
// positions rather than at every position.
//
// What ALIKED's descriptor head does first: its offset network is a
// Conv2d(dim, 2M, k=3, padding=0) evaluated at the keypoints only, which is
// this gather and then one GEMM, instead of a convolution over a whole image
// to read a few thousand pixels of.
//
// Out-of-range taps read zero, matching a VALID convolution of a
// zero-padded map.
[shader("compute")]
[numthreads(WG, 1, 1)]
void patch_gather(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                  uniform PatchGatherParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    uint K = p.C * p.k * p.k;
    if (i >= p.N * K) return;
    uint col = i % K;
    uint n = i / K;

    uint kx = col % p.k;
    uint rest = col / p.k;
    uint ky = rest % p.k;
    uint ci = rest / p.k;

    int cx = int(p.centers[2u * n]);
    int cy = int(p.centers[2u * n + 1u]);
    int r = int(p.k) / 2;
    int y = cy - r + int(ky);
    int x = cx - r + int(kx);

    float v = 0.0f;
    if (y >= 0 && y < int(p.Hi) && x >= 0 && x < int(p.Wi))
        v = load_at(p.x, (uint(y) * p.Wi + uint(x)) * p.C + ci, kInputF16 != 0);
    store_at(p.out, i, v);
}

struct DepthwiseParams {
    float* out;   // [Ho, Wo, C]
    uint*  x;     // [Hi, Wi, C]
    uint*  w;     // [C, kh, kw]
    uint*  bias;  // [C] f32 (never null)
    uint   Hi;
    uint   Wi;
    uint   Ho;
    uint   Wo;
    uint   C;
    uint   kh;
    uint   kw;
    uint   stride_y;
    uint   stride_x;
    uint   pad_y;
    uint   pad_x;
    uint   groups_per_row;
};

[shader("compute")]
[numthreads(WG, 1, 1)]
void conv2d_depthwise(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
                      uniform DepthwiseParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= p.Ho * p.Wo * p.C) return;
    uint c = i % p.C;
    uint rest = i / p.C;
    uint xo = rest % p.Wo;
    uint yo = rest / p.Wo;

    float sum = asfloat(p.bias[c]);
    for (uint ky = 0; ky < p.kh; ++ky) {
        int y = int(yo * p.stride_y + ky) - int(p.pad_y);
        if (y < 0 || y >= int(p.Hi)) continue;
        for (uint kx = 0; kx < p.kw; ++kx) {
            int x = int(xo * p.stride_x + kx) - int(p.pad_x);
            if (x < 0 || x >= int(p.Wi)) continue;
            float xv = load_at(p.x, (uint(y) * p.Wi + uint(x)) * p.C + c, kInputF16 != 0);
            float wv = load_elem(p.w, (c * p.kh + ky) * p.kw + kx, kInputF16 != 0);
            sum += xv * wv;
        }
    }
    store_at(p.out, i, apply_act(sum, kAct));
}

// ---------------------------------------------------------------------------
// Patch embedding
// ---------------------------------------------------------------------------

struct PatchifyParams {
    float* out;   // [(Hi/P)*(Wi/P), P*P*Ci] with column order ci*P*P + ky*P + kx
    uint*  x;     // [Hi, Wi, Ci]
    uint   Hi;
    uint   Wi;
    uint   Ci;
    uint   patch;
    uint   groups_per_row;
    uint   _pad0;
};

// Non-overlapping patch extraction: the k=stride=patch case of im2col, kept
// separate because the ViT stem runs it on the full 1008x1008x3 input and the
// index math collapses to shifts.
[shader("compute")]
[numthreads(WG, 1, 1)]
void patchify(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID,
              uniform PatchifyParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    uint gh = p.Hi / p.patch, gw = p.Wi / p.patch;
    uint K = p.patch * p.patch * p.Ci;
    if (i >= gh * gw * K) return;
    uint col = i % K;
    uint pos = i / K;
    uint kx = col % p.patch;
    uint rest = col / p.patch;
    uint ky = rest % p.patch;
    uint ci = rest / p.patch;
    uint px = pos % gw;
    uint py = pos / gw;
    uint y = py * p.patch + ky;
    uint x = px * p.patch + kx;
    store_at(p.out, i, load_at(p.x, (y * p.Wi + x) * p.Ci + ci, kInputF16 != 0));
}
