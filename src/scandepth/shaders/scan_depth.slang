// Depth and normal maps of a laser scan: the device copy of
// app/ScanDepth.cpp's render_depth_normal, step for step. Every threshold
// comes in with the params (app/ScanDepth.h, `maprule`); the lens is the
// trainer's own (shaders/projection_utils.slang).

#include "_common.slang"
#include "../../shaders/projection_utils.slang"

static const int  WG = 256;
static const uint kChunk = 128u;               // kScanChunk in ScanDepthGpu.cpp
static const uint kNoPoint = 0x7F7FFFFFu;      // FLT_MAX: no point drew the pixel

[SpecializationConstant] const int kModel = 0;   // CameraModelType
[SpecializationConstant] const int kTier  = 0;   // CameraDistortionType

// ---------------------------------------------------------------------------
// Lens, by tier
// ---------------------------------------------------------------------------

bool project_tier<D : ICameraDistortion>(float3 p, float4 intrins, float d[8], out float2 px) {
    float c[D.kNumParams];
    for (int i = 0; i < D.kNumParams; ++i) c[i] = d[i];
    if (kModel == 1) return fisheye_proj<D, false>(p, intrins, c, px);
    if (kModel == 2) return equisolid_proj<D, false>(p, intrins, c, px);
    return persp_proj<D, false>(p, intrins, c, px);
}

bool project(float3 p, float4 intrins, float d[8], out float2 px) {
    if (kModel == 3) return equirect_proj<false>(p, intrins, px);
    if (kTier == 1) return project_tier<DistOpenCV>(p, intrins, d, px);
    if (kTier == 2) return project_tier<DistThinPrism>(p, intrins, d, px);
    return project_tier<DistNone>(p, intrins, d, px);
}

float3 ray_tier<D : ICameraDistortion>(float2 uv, float d[8]) {
    float c[D.kNumParams];
    for (int i = 0; i < D.kNumParams; ++i) c[i] = d[i];
    float3 ray;
    if (!generate_ray<D>(uv, kModel, c, ray)) ray = float3(0.0f);
    return ray;
}

// The column `x` stands for, less than one map width outside: around a panorama,
// the edge of any other. Not `%`, which Vulkan leaves undefined below zero.
int wrap_x(int x, int w) {
    if (kModel != 3) return clamp(x, 0, w - 1);
    return x < 0 ? x + w : (x >= w ? x - w : x);
}

// ---------------------------------------------------------------------------
// The front-most point per pixel
// ---------------------------------------------------------------------------

struct Chunk {
    uint  begin;     // first point
    uint  count;     // points drawn, at most kChunk
    uint  stride;    // between them
    float spacing;   // ScanCloud::Cell::spacing
};

// Past the 128 bytes a push constant is sure to have, so by pointer.
struct SplatParams {
    float* xyz;
    Chunk* chunks;
    uint*  front;    // depth as f32 bits, whose order is the floats' own
    float  R[9];
    float  b[3];
    float  fx, fy, cx, cy;
    float  dist[8];
    float  cos_reach;
    int    w, h;
    uint   ray_depth;
    int    max_footprint;
    uint   first;
    uint   n_chunks;
    uint   groups_per_row;
};

[shader("compute")]
[numthreads(kChunk, 1, 1)]
void splat(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uniform SplatParams* pp) {
    uint g = gid.y * pp.groups_per_row + gid.x;
    if (g >= pp.n_chunks) return;
    Chunk c = pp.chunks[pp.first + g];
    if (tid.x >= c.count) return;
    uint i = (c.begin + tid.x * c.stride) * 3u;
    float3 q = float3(pp.xyz[i], pp.xyz[i + 1u], pp.xyz[i + 2u]);
    float3 p = float3(pp.R[0] * q.x + pp.R[1] * q.y + pp.R[2] * q.z + pp.b[0],
                      pp.R[3] * q.x + pp.R[4] * q.y + pp.R[5] * q.z + pp.b[1],
                      pp.R[6] * q.x + pp.R[7] * q.y + pp.R[8] * q.z + pp.b[2]);
    float range = length(p);
    if (kModel == 0 ? p.z < 0.01f : (range < 1e-6f || p.z < pp.cos_reach * range)) return;
    float depth = pp.ray_depth != 0u ? range : p.z;
    if (!(depth > 0.0f)) return;
    float2 px;
    if (!project(p, float4(pp.fx, pp.fy, pp.cx, pp.cy), pp.dist, px)) return;
    int w = pp.w, h = pp.h;
    if (!(px.x >= 0.0f && px.y >= 0.0f && px.x < float(w) && px.y < float(h))) return;
    int r = min(pp.max_footprint, int(0.5f * pp.fx * c.spacing / range));
    int x0 = int(px.x), y0 = int(px.y);
    uint bits = asuint(depth), old;
    for (int y = max(0, y0 - r); y <= min(h - 1, y0 + r); ++y)
        for (int dx = -r; dx <= r; ++dx) {
            int x = x0 + dx;
            if (kModel == 3) x = wrap_x(x, w);
            else if (x < 0 || x >= w) continue;
            uint k = uint(y * w + x);
            if (bits < pp.front[k]) InterlockedMin(pp.front[k], bits, old);
        }
}

// ---------------------------------------------------------------------------
// Filters: what shows through a gap in a nearer surface, then the pinholes
// ---------------------------------------------------------------------------

struct MapParams {
    float* src;
    float* dst;
    float* other;    // near_rows: unused; show_through: the front; normals: the rays
    int    w, h;
    int    r;        // map_stencil()
    float  a, b;     // show_through: ratio, slack; fill: spread, neighbours; normals: spread, -
    uint   ray_depth;
    uint   groups_per_row;
};

// The nearest depth `r` pixels either side along the row.
[shader("compute")]
[numthreads(WG, 1, 1)]
void near_rows(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uniform MapParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= uint(p.w * p.h)) return;
    int x = int(i) % p.w, y = int(i) / p.w;
    float m = p.src[i];
    for (int k = -p.r; k <= p.r; ++k) m = min(m, p.src[y * p.w + wrap_x(x + k, p.w)]);
    p.dst[i] = m;
}

// ... then down the column, and a pixel much further than that dropped.
[shader("compute")]
[numthreads(WG, 1, 1)]
void show_through(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uniform MapParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= uint(p.w * p.h)) return;
    int x = int(i) % p.w, y = int(i) / p.w;
    float m = p.src[i];
    for (int k = -p.r; k <= p.r; ++k) m = min(m, p.src[clamp(y + k, 0, p.h - 1) * p.w + x]);
    float d = p.other[i];
    p.dst[i] = asuint(d) == kNoPoint || d > m * p.a + p.b ? 0.0f : d;
}

[shader("compute")]
[numthreads(WG, 1, 1)]
void fill(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uniform MapParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= uint(p.w * p.h)) return;
    float d = p.src[i];
    if (!(d > 0.0f)) {
        int x = int(i) % p.w, y = int(i) / p.w;
        float lo = 3e38f, hi = 0.0f, sum = 0.0f;
        int n = 0;
        for (int yy = max(0, y - 1); yy <= min(p.h - 1, y + 1); ++yy)
            for (int dx = -1; dx <= 1; ++dx) {
                float v = p.src[yy * p.w + wrap_x(x + dx, p.w)];
                if (!(v > 0.0f)) continue;
                lo = min(lo, v);
                hi = max(hi, v);
                sum += v;
                n++;
            }
        d = float(n) >= p.b && hi <= lo * p.a ? sum / float(n) : 0.0f;
    }
    p.dst[i] = d;
}

// ---------------------------------------------------------------------------
// Normals
// ---------------------------------------------------------------------------

struct RayParams {
    float* rays;     // w * h * 3
    float  fx, fy, cx, cy;
    float  dist[8];
    int    w, h;
    uint   groups_per_row;
};

[shader("compute")]
[numthreads(WG, 1, 1)]
void rays(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uniform RayParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= uint(p.w * p.h)) return;
    float2 uv = float2((float(int(i) % p.w) + 0.5f - p.cx) / p.fx,
                       (float(int(i) / p.w) + 0.5f - p.cy) / p.fy);
    float3 ray = kTier == 1   ? ray_tier<DistOpenCV>(uv, p.dist)
                 : kTier == 2 ? ray_tier<DistThinPrism>(uv, p.dist)
                              : ray_tier<DistNone>(uv, p.dist);
    for (uint a = 0u; a < 3u; ++a) p.rays[i * 3u + a] = ray[a];
}

float3 map_point(MapParams p, int k) {
    float3 ray = float3(p.other[k * 3], p.other[k * 3 + 1], p.other[k * 3 + 2]);
    // Planar depth scales the ray to z = 1.
    float s = p.ray_depth != 0u ? p.src[k] : (ray.z > 1e-6f ? p.src[k] / ray.z : 0.0f);
    return ray * s;
}

// 127.5 + 127.5 n a channel; 0 where the stencil leaves the surface.
uint map_normal(MapParams p, int i) {
    if (i >= p.w * p.h) return 0u;
    int x = i % p.w, y = i / p.w;
    if (y < p.r || y >= p.h - p.r || (kModel != 3 && (x < p.r || x >= p.w - p.r))) return 0u;
    float d0 = p.src[i];
    if (!(d0 > 0.0f)) return 0u;
    int at[4] = { y * p.w + wrap_x(x - p.r, p.w), y * p.w + wrap_x(x + p.r, p.w),
                  i - p.r * p.w, i + p.r * p.w };
    for (int j = 0; j < 4; ++j) {
        float d = p.src[at[j]];
        if (!(d > 0.0f) || abs(d - d0) > p.a * d0) return 0u;
    }
    float3 n = cross(map_point(p, at[1]) - map_point(p, at[0]),
                     map_point(p, at[2]) - map_point(p, at[3]));
    float len = length(n);
    if (!(len > 0.0f)) return 0u;
    n *= (dot(n, map_point(p, i)) > 0.0f ? -1.0f : 1.0f) / len;
    uint3 c = uint3(clamp(127.5f + 127.5f * n, 0.0f, 255.0f) + 0.5f);
    return c.x | (c.y << 8u) | (c.z << 16u);
}

// Tightly packed RGB: four pixels to three words, a thread each four.
[shader("compute")]
[numthreads(WG, 1, 1)]
void normals(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uniform MapParams p) {
    uint i = fold_index(gid, tid, p.groups_per_row, uint(WG));
    if (i >= uint(p.w * p.h + 3) / 4u) return;
    uint c[4];
    for (int j = 0; j < 4; ++j) c[j] = map_normal(p, int(i) * 4 + j);
    uint* dst = (uint*)p.dst;
    dst[i * 3u] = c[0] | (c[1] << 24u);
    dst[i * 3u + 1u] = (c[1] >> 8u) | (c[2] << 16u);
    dst[i * 3u + 2u] = (c[2] >> 16u) | (c[3] << 8u);
}
