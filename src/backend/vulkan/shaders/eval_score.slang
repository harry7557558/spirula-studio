// Held-out view scoring on the device (Vulkan twin of
// kernels/pixelwise/EvalScore.cu): the colour fit's sums and apply, per-pixel
// error sums, SSIM (11x11 Gaussian, reflect padding, masked support), and a
// view's mask at the render's size. Sums are float partials per workgroup.

#include "int8_compat.slang"
#include "rgb_format.slang"

static const uint kBlock = 256;
static const uint kPixels = 4096;      // a summing workgroup's pixels, 16 a thread
static const uint kPerThread = kPixels / kBlock;
static const int kTile = 16;
static const int kHalo = 5;
static const int kSpan = kTile + 2 * kHalo;
static const int kSums = 45;           // 35 monomials, then 10 rows times the reference

// core/ColorFit.h's monomial pairs, as EvalScore.cu spells them out.
static const int kPairA[35] = {0, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6,
                               6, 6, 6, 6, 7, 7, 7, 7, 7, 8, 8, 8, 8, 9, 9, 9, 9};
static const int kPairB[35] = {0, 0, 1, 0, 1, 2, 1, 2, 3, 2, 3, 4, 2, 4, 5, 0, 1, 2,
                               3, 4, 5, 6, 3, 4, 5, 6, 7, 5, 6, 7, 8, 6, 7, 8, 9};
static const float kGauss[11] = {1.02838008e-03f, 7.59875814e-03f, 3.60007721e-02f,
                                 1.09360690e-01f, 2.13005538e-01f, 2.66011725e-01f,
                                 2.13005538e-01f, 1.09360690e-01f, 3.60007721e-02f,
                                 7.59875814e-03f, 1.02838008e-03f};

// Mirrors EvalScoreParams in backend/vulkan/kernels/EvalScore.cpp.
struct EvalScoreParams {
    float* cur;        // [H,W,3] f32: the image being fitted, scored or clamped
    float* img;        // [H,W,3] f32: the fit's input, for its saturation
    uint* ref;         // [H,W,3] as ref_fmt
    uint* mask;        // [H,W] bytes, bit 0 (has_mask); mask_bit0's source [Hm,Wm]
    float* warp;       // [30] f32: the fit's coefficients, (row, channel)
    float* partials;   // per-workgroup sums
    uint* dst;         // mask_bit0's [H,W] bytes
    int H, W, Hm, Wm;
    uint ref_fmt, has_mask;
    float lo, hi, center;
    uint n;            // pixels (clamp: floats)
    uint wgs_per_row;
};

groupshared float _es_red[32 * kSums];

// Each of the first N per-thread values summed over the workgroup into out[0..N).
void es_block_store(float acc[kSums], int N, uint tid, float* out) {
    uint wsize = WaveGetLaneCount();
    uint wave = tid / wsize;
    for (int i = 0; i < N; ++i) {
        float v = WaveActiveSum(acc[i]);
        if (WaveIsFirstLane()) _es_red[wave * uint(kSums) + uint(i)] = v;
    }
    GroupMemoryBarrierWithGroupSync();
    if (int(tid) < N) {
        float t = 0.0f;
        for (uint w = 0; w < kBlock / wsize; ++w) t += _es_red[w * uint(kSums) + tid];
        out[tid] = t;
    }
}

float es_channel(float3 v, int c) { return c == 0 ? v.x : (c == 1 ? v.y : v.z); }

bool es_live(float v, float lo, float hi) { return v >= lo && v <= hi; }

bool es_mask_ok(EvalScoreParams p, uint i) {
    return p.has_mask == 0u || (u8_load(p.mask, i) & 1u) != 0u;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void eval_mask_bit0(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                    uniform EvalScoreParams* pp) {
    EvalScoreParams p = *pp;
    uint p0 = wg.x * kPixels;
    float acc[kSums];
    acc[0] = 0.0f;
    for (uint k = 0; k < kPerThread; ++k) {
        uint i = p0 + k * kBlock + tid;
        if (i >= p.n) break;
        int y = int(i / uint(p.W)), x = int(i % uint(p.W));
        // floor((y + 0.5) Hm / H), exactly, as the host resample does.
        int sy = min(int(gindex_t(2 * y + 1) * gindex_t(p.Hm) / gindex_t(2 * p.H)), p.Hm - 1);
        int sx = min(int(gindex_t(2 * x + 1) * gindex_t(p.Wm) / gindex_t(2 * p.W)), p.Wm - 1);
        uint v = u8_load(p.mask, uint(sy * p.Wm + sx)) & 1u;
        u8_store(p.dst, i, v);
        acc[0] += float(v);
    }
    es_block_store(acc, 1, tid, p.partials + wg.x);
}

[shader("compute")]
[numthreads(256, 1, 1)]
void eval_clamp(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                uniform EvalScoreParams* pp) {
    EvalScoreParams p = *pp;
    uint i = (wg.y * p.wgs_per_row + wg.x) * kBlock + tid;
    if (i >= p.n) return;
    p.cur[i] = clamp(p.cur[i], 0.0f, 1.0f);
}

[shader("compute")]
[numthreads(256, 1, 1)]
void eval_cc_sums(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                  uniform EvalScoreParams* pp) {
    EvalScoreParams p = *pp;
    int c = int(wg.y);
    uint p0 = wg.x * kPixels;
    float acc[kSums];
    [ForceUnroll]
    for (int i = 0; i < kSums; ++i) acc[i] = 0.0f;
    for (uint k = 0; k < kPerThread; ++k) {
        uint i = p0 + k * kBlock + tid;
        if (i >= p.n) break;
        if (!es_mask_ok(p, i)) continue;
        float x = p.cur[3 * i], y = p.cur[3 * i + 1], z = p.cur[3 * i + 2];
        float rc = es_channel(rgb_load3(p.ref, gindex_t(i), p.ref_fmt), c);
        float cc = c == 0 ? x : (c == 1 ? y : z);
        if (!es_live(p.img[3 * i + uint(c)], p.lo, p.hi) || !es_live(cc, p.lo, p.hi) ||
            !es_live(rc, p.lo, p.hi))
            continue;
        float u = x - p.center, v = y - p.center, w = z - p.center;
        float r[10] = {u * u, u * v, u * w, v * v, v * w, w * w, u, v, w, 1.0f};
        [ForceUnroll]
        for (int m = 0; m < 35; ++m) acc[m] += r[kPairA[m]] * r[kPairB[m]];
        [ForceUnroll]
        for (int j = 0; j < 10; ++j) acc[35 + j] += r[j] * rc;
    }
    uint groups = (p.n + kPixels - 1) / kPixels;
    es_block_store(acc, kSums, tid, p.partials + (uint(c) * groups + wg.x) * uint(kSums));
}

[shader("compute")]
[numthreads(256, 1, 1)]
void eval_cc_apply(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                   uniform EvalScoreParams* pp) {
    EvalScoreParams p = *pp;
    uint i = (wg.y * p.wgs_per_row + wg.x) * kBlock + tid;
    if (i >= p.n) return;
    float u = p.cur[3 * i] - p.center, v = p.cur[3 * i + 1] - p.center,
          w = p.cur[3 * i + 2] - p.center;
    float r[10] = {u * u, u * v, u * w, v * v, v * w, w * w, u, v, w, 1.0f};
    [ForceUnroll]
    for (int c = 0; c < 3; ++c) {
        float s = 0.0f;
        [ForceUnroll]
        for (int j = 0; j < 10; ++j) s += r[j] * p.warp[j * 3 + c];
        p.cur[3 * i + uint(c)] = clamp(s, 0.0f, 1.0f);
    }
}

[shader("compute")]
[numthreads(256, 1, 1)]
void eval_diff_sums(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                    uniform EvalScoreParams* pp) {
    EvalScoreParams p = *pp;
    uint p0 = wg.x * kPixels;
    float acc[kSums];
    acc[0] = 0.0f;
    acc[1] = 0.0f;
    acc[2] = 0.0f;
    for (uint k = 0; k < kPerThread; ++k) {
        uint i = p0 + k * kBlock + tid;
        if (i >= p.n) break;
        if (!es_mask_ok(p, i)) continue;
        float3 d = rgb_load3(p.ref, gindex_t(i), p.ref_fmt) -
                   float3(p.cur[3 * i], p.cur[3 * i + 1], p.cur[3 * i + 2]);
        acc[0] += abs(d.x) + abs(d.y) + abs(d.z);
        acc[1] += d.x * d.x + d.y * d.y + d.z * d.z;
        acc[2] += 1.0f;
    }
    es_block_store(acc, 3, tid, p.partials + wg.x * 3u);
}

int es_reflect(int i, int n) {
    if (i < 0) i = -i;
    if (i >= n) i = 2 * (n - 1) - i;
    return clamp(i, 0, n - 1);
}

groupshared float _es_sx[kSpan * kSpan];
groupshared float _es_sy[kSpan * kSpan];
groupshared float _es_sm[kSpan * kSpan];
groupshared float _es_hq[6 * kSpan * kTile];

// The 11 horizontal taps of a span row from column c, in the host's order:
// centre, then the pairs either side.
float es_filter_row(int which, int base) {
    float s[11];
    [ForceUnroll]
    for (int k = 0; k < 11; ++k) {
        float a = _es_sx[base + k], b = _es_sy[base + k];
        s[k] = which == 0 ? a : which == 1 ? b : which == 2 ? a * a : which == 3 ? b * b
             : which == 4 ? a * b : _es_sm[base + k];
    }
    float acc = s[5] * kGauss[5];
    [ForceUnroll]
    for (int k = 0; k < 5; ++k) acc += (s[k] + s[10 - k]) * kGauss[k];
    return acc;
}

float es_filter_col(int q, int o) {
    int base = q * kSpan * kTile + o;
    float acc = _es_hq[base + 5 * kTile] * kGauss[5];
    [ForceUnroll]
    for (int k = 0; k < 5; ++k)
        acc += (_es_hq[base + k * kTile] + _es_hq[base + (10 - k) * kTile]) * kGauss[k];
    return acc;
}

// One 16 x 16 output tile a workgroup: the tile and its 5-pixel halo, filtered
// across then down, every channel's SSIM summed over the tile's valid pixels.
[shader("compute")]
[numthreads(256, 1, 1)]
void eval_ssim(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
               uniform EvalScoreParams* pp) {
    EvalScoreParams p = *pp;
    int x0 = int(wg.x) * kTile, y0 = int(wg.y) * kTile;
    int tx = int(tid) % kTile, ty = int(tid) / kTile;
    int ox = x0 + tx, oy = y0 + ty;
    bool inside = ox < p.W && oy < p.H;
    bool centre = inside && es_mask_ok(p, uint(oy * p.W + ox));
    for (int i = int(tid); i < kSpan * kSpan; i += int(kBlock)) {
        int r = i / kSpan, c = i % kSpan;
        int gy = es_reflect(y0 - kHalo + r, p.H), gx = es_reflect(x0 - kHalo + c, p.W);
        _es_sm[i] = es_mask_ok(p, uint(gy * p.W + gx)) ? 1.0f : 0.0f;
    }
    float total = 0.0f;
    for (int ch = 0; ch < 3; ++ch) {
        GroupMemoryBarrierWithGroupSync();
        for (int i = int(tid); i < kSpan * kSpan; i += int(kBlock)) {
            int r = i / kSpan, c = i % kSpan;
            int gy = es_reflect(y0 - kHalo + r, p.H), gx = es_reflect(x0 - kHalo + c, p.W);
            uint g = uint(gy * p.W + gx);
            bool on = _es_sm[i] != 0.0f;
            _es_sx[i] = on ? es_channel(rgb_load3(p.ref, gindex_t(g), p.ref_fmt), ch) : 0.0f;
            _es_sy[i] = on ? p.cur[3 * g + uint(ch)] : 0.0f;
        }
        GroupMemoryBarrierWithGroupSync();
        for (int i = int(tid); i < kSpan * kTile; i += int(kBlock)) {
            int r = i / kTile, c = i % kTile;
            int base = r * kSpan + c;
            [ForceUnroll]
            for (int q = 0; q < 5; ++q) _es_hq[q * kSpan * kTile + i] = es_filter_row(q, base);
            if (ch == 0 && p.has_mask != 0u) _es_hq[5 * kSpan * kTile + i] = es_filter_row(5, base);
        }
        GroupMemoryBarrierWithGroupSync();
        if (centre) {
            int o = ty * kTile + tx;
            float mx = es_filter_col(0, o), my = es_filter_col(1, o);
            float mxx = es_filter_col(2, o), myy = es_filter_col(3, o), mxy = es_filter_col(4, o);
            float w = p.has_mask != 0u ? 1.0f / max(es_filter_col(5, o), 1e-30f) : 1.0f;
            float ux = mx * w, uy = my * w;
            float sxx = max(mxx * w - ux * ux, 0.0f);
            float syy = max(myy * w - uy * uy, 0.0f);
            float sxy = mxy * w - ux * uy;
            const float C1 = 0.0001f, C2 = 0.0009f;
            total += ((2.0f * ux * uy + C1) * (2.0f * sxy + C2)) /
                     ((ux * ux + uy * uy + C1) * (sxx + syy + C2));
        }
    }
    float acc[kSums];
    acc[0] = total;
    uint tiles_x = (uint(p.W) + uint(kTile) - 1u) / uint(kTile);
    es_block_store(acc, 1, tid, p.partials + wg.y * tiles_x + wg.x);
}
