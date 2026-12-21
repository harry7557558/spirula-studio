// Spherical Voronoi skybox (Vulkan backend), the kernels of
// kernels/background/BackgroundSphericalVoronoi.cu: a workgroup owns a pixel
// tile and visits only the cells that can matter in it
// (shaders/spherical_voronoi.slang). Subgroups are 8 to 64 lanes, so per-wave
// partials have room for 32 waves and a cell's lane group in the backward
// never spans two waves. Buffers are flat float* or float4* (MoltenVK rule 2).
// Tiles fold into (wg.x, wg.y) under the 65535 limit; the batch is wg.z.

#define CudaDeviceExport ForceInline
#include "int64_compat.slang"
#include "shaders/projection_utils.slang"
#include "shaders/spherical_voronoi.slang"
#undef CudaDeviceExport
#include "atomic_float.slang"
#include "dist_spec.slang"
#include "skybox_grad.slang"

static const uint kSvThreads = 256;
static const uint kSvMaxWaves = 32;
// Candidate ring: a chunk of up to 256 cells is appended before 256 are used.
static const uint kSvRing = 512;
// A thread's pixels sit kSvThreads apart in the tile, rows kSvTileW wide.
static const uint kSvTileW = 32;
static const uint kSvFwdPerThread = 4;
static const uint kSvBwdPerThread = 2;
static const uint kSvBwdPixels = kSvThreads * kSvBwdPerThread;
static const float kLog2e = 1.4426950408889634;

groupshared float _sv_red[3 * kSvMaxWaves];
groupshared uint _sv_cnt[kSvMaxWaves];
groupshared uint _sv_ring[kSvRing];
groupshared float4 _sv_site[kSvThreads];
groupshared float4 _sv_color[kSvThreads];
groupshared float4 _sv_dir[kSvBwdPixels];   // ray direction, -lse in log2 units
groupshared float4 _sv_grad[kSvBwdPixels];  // dL/drgb, its dot with the pre-clamp rgb

[ForceInline]
bool _sv_finite(float v) {
    return (asuint(v) & 0x7f800000u) != 0x7f800000u;
}

// Block-wide reductions; every thread must call them.
float3 _sv_block_sum3(float3 v, uint tid) {
    uint wsize = WaveGetLaneCount();
    float3 w = float3(WaveActiveSum(v.x), WaveActiveSum(v.y), WaveActiveSum(v.z));
    GroupMemoryBarrierWithGroupSync();
    if (WaveIsFirstLane()) {
        uint wv = tid / wsize;
        _sv_red[wv] = w.x;
        _sv_red[kSvMaxWaves + wv] = w.y;
        _sv_red[2 * kSvMaxWaves + wv] = w.z;
    }
    GroupMemoryBarrierWithGroupSync();
    float3 t = float3(0.0);
    for (uint i = 0; i < kSvThreads / wsize; i++)
        t += float3(_sv_red[i], _sv_red[kSvMaxWaves + i], _sv_red[2 * kSvMaxWaves + i]);
    return t;
}

// (min of a, max of b) over the block.
float2 _sv_block_min_max(float a, float b, uint tid) {
    uint wsize = WaveGetLaneCount();
    float wa = WaveActiveMin(a), wb = WaveActiveMax(b);
    GroupMemoryBarrierWithGroupSync();
    if (WaveIsFirstLane()) {
        _sv_red[tid / wsize] = wa;
        _sv_red[kSvMaxWaves + tid / wsize] = wb;
    }
    GroupMemoryBarrierWithGroupSync();
    float2 t = float2(_sv_red[0], _sv_red[kSvMaxWaves]);
    for (uint i = 1; i < kSvThreads / wsize; i++)
        t = float2(min(t.x, _sv_red[i]), max(t.y, _sv_red[kSvMaxWaves + i]));
    return t;
}

// Ordered block compaction: this thread's slot among the kept, and the total.
uint _sv_block_compact(bool keep, uint tid, out uint pos) {
    uint wsize = WaveGetLaneCount();
    uint prefix = WavePrefixCountBits(keep);
    uint wtotal = WaveActiveCountBits(keep);
    GroupMemoryBarrierWithGroupSync();
    if (WaveIsFirstLane()) _sv_cnt[tid / wsize] = wtotal;
    GroupMemoryBarrierWithGroupSync();
    uint base = 0, total = 0;
    for (uint i = 0; i < kSvThreads / wsize; i++) {
        uint c = _sv_cnt[i];
        if (i < tid / wsize) base += c;
        total += c;
    }
    pos = base + prefix;
    return total;
}

// The world ray through pixel (px, py) of batch image bi, unit length.
#define _sv_ray(D) ok = pixel_ray<D>(dist_coeffs, bi, camera_model, uv, raydir)

[ForceInline]
bool _sv_pixel_dir(float* viewmats, float4* intrins, float* dist_coeffs, uint bi,
                   int camera_model, uint px, uint py, out float3 dir) {
    float* vm = viewmats + bi * 16;
    float3x3 R;
    [ForceUnroll]
    for (int r = 0; r < 3; r++)
        R[r] = float3(vm[4 * r + 0], vm[4 * r + 1], vm[4 * r + 2]);
    float4 intrin = intrins[bi];
    float2 uv = float2((float(px) + 0.5f - intrin.z) / intrin.x,
                       (float(py) + 0.5f - intrin.w) / intrin.y);
    float3 raydir = float3(0.0f);
    bool ok = false;
    SS_DISPATCH_DIST(_sv_ray)
    dir = float3(0.0f);
    if (!ok) return false;
    float3 d = transform_ray_d(R, raydir);
    float n2 = dot(d, d);
    if (!(n2 > 0.0f)) return false;
    dir = d * rsqrt(n2);
    return true;
}

[ForceInline]
float2 _sv_bounds(float4* sites, uint k, float shift, float3 axis, float cos_a, float sin_a) {
    return sv_logit_bounds(sites[k], shift, axis, cos_a, sin_a);
}

// This workgroup's tile of a (tiles_x, ceil(height / tile_h)) grid, or false
// past its end.
[ForceInline]
bool _sv_tile(uint3 wg, uint tiles_per_row, uint tiles_x, uint height, uint tile_h,
              out uint tx0, out uint ty0) {
    uint tile = wg.y * tiles_per_row + wg.x;
    tx0 = (tile % tiles_x) * kSvTileW;
    ty0 = (tile / tiles_x) * tile_h;
    return ty0 < height;
}

// ---------------------------------------------------------------------------
// Per-cell rows: (tau * s_hat, tau) and (color, 1/|raw site|)
// ---------------------------------------------------------------------------

struct SvPrepareParams {  // 32 bytes
    float* params;   // [7K]
    float4* sites;   // [K]
    float4* colors;  // [K]
    uint K;
};

[shader("compute")]
[numthreads(256, 1, 1)]
void background_sv_prepare(uint3 gtid: SV_DispatchThreadID,
                           uniform SvPrepareParams p) {
    uint k = gtid.x;
    if (k >= p.K) return;
    float3 raw = float3(p.params[3 * k], p.params[3 * k + 1], p.params[3 * k + 2]);
    float inv_norm;
    p.sites[k] = sv_prepare_site(raw, p.params[3 * p.K + k], inv_norm);
    uint c = 4 * p.K + 3 * k;
    p.colors[k] = float4(p.params[c], p.params[c + 1], p.params[c + 2], inv_norm);
}

// ---------------------------------------------------------------------------
// Forward: four pixels a thread, one tile a workgroup. Grid (tiles, B).
// ---------------------------------------------------------------------------

struct SvFwdParams {  // 88 bytes: pushed directly
    float* viewmats;     // [B,16] row-major world->camera
    float4* intrins;     // [B]
    float* dist_coeffs;  // [B,8] (fallback-backed)
    float4* sites;       // [K] prepared
    float4* colors;      // [K] prepared
    float* out_img;      // [B,H,W,3]
    float* out_lse;      // [B,H,W] when lse_on
    uint width;
    uint height;
    uint K;
    int camera_model;
    uint tiles_x;
    float shift;         // the version's logit shift
    uint tiles_per_row;  // the fold
    uint lse_on;
};

[shader("compute")]
[numthreads(256, 1, 1)]
void background_sv_fwd(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                       uniform SvFwdParams p) {
    static const uint P = kSvFwdPerThread;
    static const uint kTileH = kSvThreads * P / kSvTileW;
    uint bi = wg.z;
    uint tx0, ty0;
    if (!_sv_tile(wg, p.tiles_per_row, p.tiles_x, p.height, kTileH, tx0, ty0)) return;

    float3 dir[P];
    bool valid[P];
    float3 sum = float3(0.0f);
    [ForceUnroll]
    for (uint i = 0; i < P; i++) {
        uint local = tid + i * kSvThreads;
        uint px = tx0 + local % kSvTileW, py = ty0 + local / kSvTileW;
        valid[i] = false;
        dir[i] = float3(0.0f);
        if (px < p.width && py < p.height)
            valid[i] = _sv_pixel_dir(p.viewmats, p.intrins, p.dist_coeffs, bi,
                                     p.camera_model, px, py, dir[i]);
        sum += dir[i];
    }

    float3 axis = _sv_block_sum3(sum, tid);
    float n2 = dot(axis, axis);
    float ref[P], z[P];
    float3 acc[P];
    [ForceUnroll]
    for (uint i = 0; i < P; i++) {
        ref[i] = -1e30f;
        z[i] = 0.0f;
        acc[i] = float3(0.0f);
    }
    bool fixed = false;
    float ceiling = 0.0f;
    if (n2 > 0.0f) {
        axis = axis * rsqrt(n2);
        float min_dot = 1.0f;
        [ForceUnroll]
        for (uint i = 0; i < P; i++)
            if (valid[i]) min_dot = min(min_dot, dot(axis, dir[i]));
        float cos_a = clamp(_sv_block_min_max(min_dot, 0.0f, tid).x, -1.0f, 1.0f);
        float sin_a = sqrt(max(1.0f - cos_a * cos_a, 0.0f));

        // The best lower bound floors every pixel's maximum logit, the best
        // upper bound caps it.
        float lo = -1e30f, hi = -1e30f;
        for (uint k = tid; k < p.K; k += kSvThreads) {
            float2 b = _sv_bounds(p.sites, k, p.shift, axis, cos_a, sin_a);
            lo = max(lo, b.x);
            hi = max(hi, b.y);
        }
        float2 span = _sv_block_min_max(-lo, hi, tid);
        float floor_logit = -span.x;
        ceiling = span.y;
        float cut = sv_cull_threshold(floor_logit);
        fixed = sv_fixed_reference(floor_logit, ceiling);
        // The fixed path keeps logits in log2 units, less the reference; a
        // staged cell's w holds its offset.
        float scale = fixed ? kLog2e : 1.0f;
        float offset = fixed ? ceiling * kLog2e : 0.0f;

        uint head = 0, count = 0;
        for (uint base = 0; base < p.K; base += kSvThreads) {
            uint k = base + tid;
            bool keep = k < p.K && _sv_bounds(p.sites, k, p.shift, axis, cos_a, sin_a).y >= cut;
            uint pos;
            uint total = _sv_block_compact(keep, tid, pos);
            if (keep) _sv_ring[(head + count + pos) % kSvRing] = k;
            count += total;
            bool last = base + kSvThreads >= p.K;
            while (count >= kSvThreads || (last && count > 0)) {
                uint n = min(count, kSvThreads);
                GroupMemoryBarrierWithGroupSync();
                if (tid < n) {
                    uint c = _sv_ring[(head + tid) % kSvRing];
                    float4 s = p.sites[c];
                    _sv_site[tid] = float4(s.xyz * scale, -s.w * p.shift * scale - offset);
                    _sv_color[tid] = p.colors[c];
                }
                GroupMemoryBarrierWithGroupSync();
                // Pixels without a ray accumulate too, from a zero direction,
                // and are never written.
                for (uint j = 0; j < n; j++) {
                    float4 s = _sv_site[j], col = _sv_color[j];
                    [ForceUnroll]
                    for (uint i = 0; i < P; i++) {
                        if (fixed) {
                            float e = exp2(dot(s.xyz, dir[i]) + s.w);
                            z[i] += e;
                            acc[i] += e * col.xyz;
                        } else {
                            sv_accumulate(dot(s.xyz, dir[i]) + s.w, col.xyz, ref[i], z[i], acc[i]);
                        }
                    }
                }
                head = (head + n) % kSvRing;
                count -= n;
            }
        }
    }

    [ForceUnroll]
    for (uint i = 0; i < P; i++) {
        uint local = tid + i * kSvThreads;
        uint px = tx0 + local % kSvTileW, py = ty0 + local / kSvTileW;
        if (px >= p.width || py >= p.height) continue;
        uint pix = (bi * p.height + py) * p.width + px;
        float3 rgb = float3(0.0f);
        float lse = 0.0f;
        if (valid[i] && z[i] > 0.0f) {
            rgb = max(acc[i] / z[i] + 0.5f, float3(0.0f));
            lse = (fixed ? ceiling : ref[i]) + log(z[i]);
        }
        p.out_img[3 * pix + 0] = rgb.x;
        p.out_img[3 * pix + 1] = rgb.y;
        p.out_img[3 * pix + 2] = rgb.z;
        if (p.lse_on != 0) p.out_lse[pix] = lse;
    }
}

// ---------------------------------------------------------------------------
// Backward: the tile's pixels with a gradient in groupshared memory, then
// lanes per cell over them. Grid (tiles, B).
// ---------------------------------------------------------------------------

struct SvBwdParams {  // 144 bytes: through the params ring
    float* viewmats;
    float4* intrins;
    float* dist_coeffs;
    float4* sites;
    float4* colors;
    float* params;          // [7K], for log sharpness
    float* out_img;         // forward outputs
    float* out_lse;
    float* v_render;        // skybox_image_grad's inputs
    float* transmittance;
    uint* draw_mask;
    float* v_params;        // [7K] accumulated
    uint width;
    uint height;
    uint K;
    int camera_model;
    uint tiles_x;
    float shift;
    uint tiles_per_row;
    uint draw, masked;
    int mask_h, mask_w;
    uint _pad0;
};

[shader("compute")]
[numthreads(256, 1, 1)]
void background_sv_bwd(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                       uniform SvBwdParams* pp) {
    SvBwdParams p = *pp;
    static const uint P = kSvBwdPerThread;
    static const uint kTileH = kSvThreads * P / kSvTileW;
    uint bi = wg.z;
    uint tx0, ty0;
    if (!_sv_tile(wg, p.tiles_per_row, p.tiles_x, p.height, kTileH, tx0, ty0)) return;

    // Stage the pixels with a gradient, compacted in pixel order.
    float3 axis = float3(0.0f);
    float lse_min = 1e30f;
    uint np = 0;
    [ForceUnroll]
    for (uint i = 0; i < P; i++) {
        uint local = tid + i * kSvThreads;
        uint px = tx0 + local % kSvTileW, py = ty0 + local / kSvTileW;
        float3 g = float3(0.0f), rgb = float3(0.0f), d = float3(0.0f);
        float lse = 0.0f;
        bool use = false;
        if (px < p.width && py < p.height) {
            uint pix = (bi * p.height + py) * p.width + px;
            rgb = float3(p.out_img[3 * pix], p.out_img[3 * pix + 1], p.out_img[3 * pix + 2]);
            g = skybox_image_grad(p.v_render, p.transmittance, p.draw != 0, p.masked != 0,
                                  p.draw_mask, p.mask_w, p.mask_h, bi, px, py, p.width,
                                  p.height, pix);
            if (rgb.x == 0.0f || !_sv_finite(g.x)) g.x = 0.0f;
            if (rgb.y == 0.0f || !_sv_finite(g.y)) g.y = 0.0f;
            if (rgb.z == 0.0f || !_sv_finite(g.z)) g.z = 0.0f;
            if (g.x != 0.0f || g.y != 0.0f || g.z != 0.0f)
                use = _sv_pixel_dir(p.viewmats, p.intrins, p.dist_coeffs, bi,
                                    p.camera_model, px, py, d);
            lse = p.out_lse[pix];
        }
        uint pos;
        uint total = _sv_block_compact(use, tid, pos);
        if (use) {
            _sv_dir[np + pos] = float4(d, -lse * kLog2e);
            _sv_grad[np + pos] = float4(g, dot(g, rgb - 0.5f));
            axis += d;
            lse_min = min(lse_min, lse);
        }
        np += total;
    }
    if (np == 0) return;

    axis = _sv_block_sum3(axis, tid);
    float n2 = dot(axis, axis);
    if (!(n2 > 0.0f)) return;
    axis = axis * rsqrt(n2);
    float min_dot = 1.0f;
    for (uint q = tid; q < np; q += kSvThreads) min_dot = min(min_dot, dot(axis, _sv_dir[q].xyz));
    float2 mins = _sv_block_min_max(min_dot, -lse_min, tid);
    float cos_a = clamp(mins.x, -1.0f, 1.0f);
    float sin_a = sqrt(max(1.0f - cos_a * cos_a, 0.0f));
    // A cell's weight at any pixel is at most exp(upper bound - that pixel's lse).
    float cut = sv_cull_threshold(-mins.y);
    uint wsize = WaveGetLaneCount();
    uint lane = WaveGetLaneIndex();

    uint head = 0, count = 0;
    for (uint base = 0; base < p.K; base += kSvThreads) {
        uint k = base + tid;
        bool keep = k < p.K && _sv_bounds(p.sites, k, p.shift, axis, cos_a, sin_a).y >= cut;
        uint pos;
        uint total = _sv_block_compact(keep, tid, pos);
        if (keep) _sv_ring[(head + count + pos) % kSvRing] = k;
        count += total;
        bool last = base + kSvThreads >= p.K;
        while (count >= kSvThreads || (last && count > 0)) {
            // A power of two from 8 up, or the tail under 8, so `groups`
            // adjacent lanes split a cell's pixels and sum by shuffles.
            uint n = min(count, kSvThreads);
            if (n >= 8)
                while ((n & (n - 1)) != 0) n &= n - 1;
            GroupMemoryBarrierWithGroupSync();
            uint groups = min(min(kSvThreads / n, 32u), wsize);
            uint q = tid % groups, j = tid / groups;
            bool active = j < n;
            uint c = 0;
            float4 site = float4(0.0f), col = float4(0.0f);
            float3 sum_wg = float3(0.0f), sum_vd = float3(0.0f);
            float sum_vl = 0.0f;
            if (active) {
                c = _sv_ring[(head + j) % kSvRing];
                site = p.sites[c];
                col = p.colors[c];
                float3 s2 = site.xyz * kLog2e;
                float sw = -site.w * p.shift * kLog2e;
                for (uint px = q; px < np; px += groups) {
                    float4 d = _sv_dir[px], g = _sv_grad[px];
                    float w = exp2(dot(s2, d.xyz) + (d.w + sw));
                    sum_wg += w * g.xyz;
                    float vl = w * (dot(g.xyz, col.xyz) - g.w);
                    sum_vd += vl * d.xyz;
                    sum_vl += vl;
                }
            }
            for (uint o = groups / 2; o > 0; o >>= 1) {
                sum_wg += float3(WaveReadLaneAt(sum_wg.x, lane ^ o), WaveReadLaneAt(sum_wg.y, lane ^ o),
                                 WaveReadLaneAt(sum_wg.z, lane ^ o));
                sum_vd += float3(WaveReadLaneAt(sum_vd.x, lane ^ o), WaveReadLaneAt(sum_vd.y, lane ^ o),
                                 WaveReadLaneAt(sum_vd.z, lane ^ o));
                sum_vl += WaveReadLaneAt(sum_vl, lane ^ o);
            }
            if (active && q == 0) {
                float3 v_raw, v_color;
                float v_log_tau;
                sv_site_grad(site, p.shift, col.w, p.params[3 * p.K + c], sum_wg, sum_vl, sum_vd,
                             v_raw, v_log_tau, v_color);
                atomic_add_f32(&p.v_params[3 * c], v_raw.x);
                atomic_add_f32(&p.v_params[3 * c + 1], v_raw.y);
                atomic_add_f32(&p.v_params[3 * c + 2], v_raw.z);
                atomic_add_f32(&p.v_params[3 * p.K + c], v_log_tau);
                atomic_add_f32(&p.v_params[4 * p.K + 3 * c], v_color.x);
                atomic_add_f32(&p.v_params[4 * p.K + 3 * c + 1], v_color.y);
                atomic_add_f32(&p.v_params[4 * p.K + 3 * c + 2], v_color.z);
            }
            head = (head + n) % kSvRing;
            count -= n;
        }
    }
}

#undef _sv_ray

// Declared last: spec IDs follow declaration order (see dist_spec.slang).
[SpecializationConstant]
const int kDistortion = 0;
