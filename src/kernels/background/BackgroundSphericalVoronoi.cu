// Spherical Voronoi skybox: a softmax over cells along each pixel's world ray
// (shaders/spherical_voronoi.slang), rays as in BackgroundSphericalHarmonics.cu.
// A block owns a tile of pixels and visits only the cells whose logit can come
// within kSvCullLogit of the tile's best, so a pixel costs the cells near its
// ray rather than all K. The backward turns the loop around -- threads per
// cell over the tile's pixels in shared memory -- and adds each cell's tile
// sum into the gradient with one atomic per parameter.

#include "kernels/background/BackgroundSphericalVoronoi.cuh"

#include "core/Common.cuh"

#include "generated/slang.cuh"
namespace SlangProjectionUtils {
#include "generated/set_namespace.cuh"
#include "generated/projection_utils.cuh"
}
namespace SlangSphericalVoronoi {
#include "generated/set_namespace.cuh"
#include "generated/spherical_voronoi.cuh"
}

#include "core/CameraDistortion.cuh"

#include <stdexcept>

namespace {

namespace SV = SlangSphericalVoronoi;

constexpr int kSvThreads = 256;
constexpr int kSvWarps = kSvThreads / 32;
// Candidate ring: a chunk of up to 256 cells is appended before 256 are used.
constexpr int kSvRing = 2 * kSvThreads;
// A thread's pixels sit kSvThreads apart in the tile, rows kSvTileW wide.
constexpr int kSvTileW = 32;
constexpr int kSvFwdPerThread = 4;
constexpr int kSvBwdPerThread = 2;
constexpr float kLog2e = 1.4426950408889634f;

struct SvCamera {
    float3x3 R;
    float4 intr;
};

__device__ __forceinline__ SvCamera _sv_camera(const float* viewmats, const float4* intrins,
                                               int bi) {
    const float* vm = viewmats + (int64_t)bi * 16;
    SvCamera c;
    c.R = float3x3{vm[0], vm[1], vm[2], vm[4], vm[5], vm[6], vm[8], vm[9], vm[10]};
    c.intr = intrins[bi];
    return c;
}

template<CameraDistortionType D>
__device__ __forceinline__ bool _sv_ray(const SvCamera& c, int camera_model,
                                        const typename SlangDistortion<D>::Coeffs& dist,
                                        int px, int py, float3& dir) {
    const float2 uv = {((float)px + 0.5f - c.intr.z) / c.intr.x,
                       ((float)py + 0.5f - c.intr.w) / c.intr.y};
    float3 raydir;
    if (!SlangDistortion<D>::generate_ray(uv, camera_model, dist, &raydir)) return false;
    const float3 d = SlangProjectionUtils::transform_ray_d(c.R, raydir);
    const float n2 = dot(d, d);
    if (!(n2 > 0.0f)) return false;
    dir = d * rsqrtf(n2);
    return true;
}

__device__ __forceinline__ float _warp_sum(float v) {
    for (int o = 16; o > 0; o >>= 1) v += __shfl_xor_sync(0xffffffffu, v, o);
    return v;
}
__device__ __forceinline__ float _warp_min(float v) {
    for (int o = 16; o > 0; o >>= 1) v = fminf(v, __shfl_xor_sync(0xffffffffu, v, o));
    return v;
}
__device__ __forceinline__ float _warp_max(float v) {
    for (int o = 16; o > 0; o >>= 1) v = fmaxf(v, __shfl_xor_sync(0xffffffffu, v, o));
    return v;
}

// Block-wide reductions over kSvThreads; `scratch` holds kSvWarps floats per
// value and is free again once the call returns to every thread.
__device__ __forceinline__ float3 _block_sum3(float3 v, float* scratch) {
    const int lane = threadIdx.x & 31, warp = threadIdx.x >> 5;
    v = {_warp_sum(v.x), _warp_sum(v.y), _warp_sum(v.z)};
    __syncthreads();
    if (lane == 0) {
        scratch[warp] = v.x;
        scratch[kSvWarps + warp] = v.y;
        scratch[2 * kSvWarps + warp] = v.z;
    }
    __syncthreads();
    float3 t = {0.0f, 0.0f, 0.0f};
    for (int w = 0; w < kSvWarps; w++) {
        t.x += scratch[w];
        t.y += scratch[kSvWarps + w];
        t.z += scratch[2 * kSvWarps + w];
    }
    return t;
}

// (min of a, max of b) over the block.
__device__ __forceinline__ float2 _block_min_max(float a, float b, float* scratch) {
    const int lane = threadIdx.x & 31, warp = threadIdx.x >> 5;
    a = _warp_min(a);
    b = _warp_max(b);
    __syncthreads();
    if (lane == 0) {
        scratch[warp] = a;
        scratch[kSvWarps + warp] = b;
    }
    __syncthreads();
    float2 t = {scratch[0], scratch[kSvWarps]};
    for (int w = 1; w < kSvWarps; w++) {
        t.x = fminf(t.x, scratch[w]);
        t.y = fmaxf(t.y, scratch[kSvWarps + w]);
    }
    return t;
}

// Ordered block compaction: this thread's slot among the kept, and the total.
__device__ __forceinline__ int _block_compact(bool keep, int& pos, int* scratch) {
    const int lane = threadIdx.x & 31, warp = threadIdx.x >> 5;
    const unsigned ballot = __ballot_sync(0xffffffffu, keep);
    __syncthreads();
    if (lane == 0) scratch[warp] = __popc(ballot);
    __syncthreads();
    int base = 0, total = 0;
    for (int w = 0; w < kSvWarps; w++) {
        const int c = scratch[w];
        base += w < warp ? c : 0;
        total += c;
    }
    pos = base + __popc(ballot & ((1u << lane) - 1u));
    return total;
}

// (tau * s_hat, tau) and (color, 1/|raw site|), one row per cell.
__global__ void sv_prepare_kernel(int K, const float* __restrict__ params,
                                  float4* __restrict__ sites, float4* __restrict__ colors) {
    const int k = blockIdx.x * blockDim.x + threadIdx.x;
    if (k >= K) return;
    const float3 raw = {params[3 * k], params[3 * k + 1], params[3 * k + 2]};
    float inv_norm;
    sites[k] = SV::sv_prepare_site(raw, params[3 * K + k], &inv_norm);
    const float* c = params + 4 * K + 3 * k;
    colors[k] = {c[0], c[1], c[2], inv_norm};
}

// The cone around `axis` that holds every direction in the tile, and the
// version's logit shift the bounds take.
struct SvCone {
    float3 axis;
    float cos_a, sin_a, shift;
};

__device__ __forceinline__ SvCone _sv_cone(float3 axis, float min_dot, float shift) {
    SvCone c;
    c.axis = axis;
    c.shift = shift;
    c.cos_a = fminf(fmaxf(min_dot, -1.0f), 1.0f);
    c.sin_a = sqrtf(fmaxf(1.0f - c.cos_a * c.cos_a, 0.0f));
    return c;
}

__device__ __forceinline__ float2 _sv_bounds(const float4* sites, int k, const SvCone& cone) {
    return SV::sv_logit_bounds(sites[k], cone.shift, cone.axis, cone.cos_a, cone.sin_a);
}

// Walks the cells whose upper bound reaches `cut`, in index order, handing
// `use(first, n)` batches of ring slots: up to 256, or with kPow2 a power of
// two from 8 up (or the whole tail under 8), so 256 / n threads split a cell.
template<bool kPow2, class Use>
__device__ __forceinline__ void _sv_for_candidates(const float4* sites, int K, const SvCone& cone,
                                                   float cut, int* s_ring, int* s_cnt, Use use) {
    int head = 0, count = 0;
    for (int base = 0; base < K; base += kSvThreads) {
        const int k = base + (int)threadIdx.x;
        const bool keep = k < K && _sv_bounds(sites, k, cone).y >= cut;
        int pos;
        const int total = _block_compact(keep, pos, s_cnt);
        if (keep) s_ring[(head + count + pos) % kSvRing] = k;
        count += total;
        const bool last = base + kSvThreads >= K;
        while (count >= kSvThreads || (last && count > 0)) {
            int n = min(count, kSvThreads);
            if (kPow2 && n >= 8)
                while (n & (n - 1)) n &= n - 1;
            __syncthreads();
            use(head, n);
            head = (head + n) % kSvRing;
            count -= n;
        }
    }
}


// ---- Forward ----------------------------------------------------------------

template<CameraDistortionType D>
__global__ void __launch_bounds__(kSvThreads) sv_forward_kernel(
    const dim3 img_size, int camera_model, int K, float shift,
    const float* __restrict__ viewmats, const float4* __restrict__ intrins,
    const CameraDistortionCoeffsBuffer dist_coeffs,
    const float4* __restrict__ sites, const float4* __restrict__ colors,
    float3* __restrict__ out_img, float* __restrict__ out_lse  // lse: null = not wanted
) {
    constexpr int P = kSvFwdPerThread;
    constexpr int kTileH = kSvThreads * P / kSvTileW;
    __shared__ float s_red[3 * kSvWarps];
    __shared__ int s_cnt[kSvWarps];
    __shared__ int s_ring[kSvRing];
    __shared__ float4 s_site[kSvThreads];
    __shared__ float4 s_color[kSvThreads];

    const int W = (int)img_size.x, H = (int)img_size.y;
    const int tiles_x = (W + kSvTileW - 1) / kSvTileW;
    const int bi = blockIdx.y;
    const int tx0 = (blockIdx.x % tiles_x) * kSvTileW, ty0 = (blockIdx.x / tiles_x) * kTileH;
    const SvCamera cam = _sv_camera(viewmats, intrins, bi);
    const auto dist = dist_coeffs.load<D>(bi);

    float3 dir[P];
    bool valid[P];
    float3 sum = {0.0f, 0.0f, 0.0f};
    #pragma unroll
    for (int i = 0; i < P; i++) {
        const int local = (int)threadIdx.x + i * kSvThreads;
        const int px = tx0 + local % kSvTileW, py = ty0 + local / kSvTileW;
        dir[i] = {0.0f, 0.0f, 0.0f};
        valid[i] = px < W && py < H && _sv_ray<D>(cam, camera_model, dist, px, py, dir[i]);
        sum = sum + dir[i];
    }

    float3 axis = _block_sum3(sum, s_red);
    const float n2 = dot(axis, axis);
    float ref[P], z[P];
    float3 acc[P];
    #pragma unroll
    for (int i = 0; i < P; i++) {
        ref[i] = -INFINITY;
        z[i] = 0.0f;
        acc[i] = {0.0f, 0.0f, 0.0f};
    }
    if (n2 > 0.0f) {
        axis = axis * rsqrtf(n2);
        float min_dot = 1.0f;
        #pragma unroll
        for (int i = 0; i < P; i++)
            if (valid[i]) min_dot = fminf(min_dot, dot(axis, dir[i]));
        const SvCone cone = _sv_cone(axis, _block_min_max(min_dot, 0.0f, s_red).x, shift);

        // The best lower bound is a floor on every pixel's maximum logit and
        // the best upper bound a ceiling.
        float lo = -INFINITY, hi = -INFINITY;
        for (int k = threadIdx.x; k < K; k += kSvThreads) {
            const float2 b = _sv_bounds(sites, k, cone);
            lo = fmaxf(lo, b.x);
            hi = fmaxf(hi, b.y);
        }
        const float2 span = _block_min_max(-lo, hi, s_red);
        const float floor_logit = -span.x, ceiling = span.y;
        const float cut = SV::sv_cull_threshold(floor_logit);
        const bool fixed = SV::sv_fixed_reference(floor_logit, ceiling);
        // The fixed path keeps logits in log2 units (exp2 is one instruction),
        // less the reference; a staged cell's w holds its offset.
        const float scale = fixed ? kLog2e : 1.0f;
        const float offset = fixed ? ceiling * kLog2e : 0.0f;

        _sv_for_candidates<false>(sites, K, cone, cut, s_ring, s_cnt, [&](int first, int n) {
            if ((int)threadIdx.x < n) {
                const int c = s_ring[(first + threadIdx.x) % kSvRing];
                const float4 s = sites[c];
                s_site[threadIdx.x] = {s.x * scale, s.y * scale, s.z * scale, -s.w * shift * scale - offset};
                s_color[threadIdx.x] = colors[c];
            }
            __syncthreads();
            // Pixels without a ray accumulate too, from a zero direction, and are
            // never written; it keeps the loop free of branches.
            if (fixed) {
                for (int j = 0; j < n; j++) {
                    const float4 s = s_site[j], col = s_color[j];
                    #pragma unroll
                    for (int i = 0; i < P; i++) {
                        const float e = exp2f(fmaf(s.x, dir[i].x,
                                                   fmaf(s.y, dir[i].y, fmaf(s.z, dir[i].z, s.w))));
                        z[i] += e;
                        acc[i].x = fmaf(e, col.x, acc[i].x);
                        acc[i].y = fmaf(e, col.y, acc[i].y);
                        acc[i].z = fmaf(e, col.z, acc[i].z);
                    }
                }
            } else {
                for (int j = 0; j < n; j++) {
                    const float4 s = s_site[j], col = s_color[j];
                    #pragma unroll
                    for (int i = 0; i < P; i++)
                        SV::sv_accumulate(s.x * dir[i].x + s.y * dir[i].y + s.z * dir[i].z + s.w,
                                          make_float3(col.x, col.y, col.z), &ref[i], &z[i], &acc[i]);
                }
            }
        });
        if (fixed) {
            #pragma unroll
            for (int i = 0; i < P; i++) ref[i] = ceiling;
        }
    }

    #pragma unroll
    for (int i = 0; i < P; i++) {
        const int local = (int)threadIdx.x + i * kSvThreads;
        const int px = tx0 + local % kSvTileW, py = ty0 + local / kSvTileW;
        if (px >= W || py >= H) continue;
        const int64_t pix = ((int64_t)bi * H + py) * W + px;
        if (!valid[i] || !(z[i] > 0.0f)) {
            out_img[pix] = {0.0f, 0.0f, 0.0f};
            if (out_lse) out_lse[pix] = 0.0f;
            continue;
        }
        const float inv_z = 1.0f / z[i];
        out_img[pix] = {fmaxf(acc[i].x * inv_z + 0.5f, 0.0f), fmaxf(acc[i].y * inv_z + 0.5f, 0.0f),
                        fmaxf(acc[i].z * inv_z + 0.5f, 0.0f)};
        if (out_lse) out_lse[pix] = ref[i] + __logf(z[i]);
    }
}


// ---- Backward ---------------------------------------------------------------

template<CameraDistortionType D>
__global__ void __launch_bounds__(kSvThreads) sv_backward_kernel(
    const dim3 img_size, int camera_model, int K, float shift,
    const float* __restrict__ viewmats, const float4* __restrict__ intrins,
    const CameraDistortionCoeffsBuffer dist_coeffs,
    const float4* __restrict__ sites, const float4* __restrict__ colors,
    const float* __restrict__ params,
    const float3* __restrict__ out_img, const float* __restrict__ out_lse,
    const SkyboxImageGrad grad, float* __restrict__ v_params
) {
    constexpr int P = kSvBwdPerThread;
    constexpr int kTileH = kSvThreads * P / kSvTileW;
    constexpr int kPixels = kSvThreads * P;
    __shared__ float s_red[3 * kSvWarps];
    __shared__ int s_cnt[kSvWarps];
    __shared__ int s_ring[kSvRing];
    __shared__ float4 s_dir[kPixels];   // ray direction, -lse in log2 units
    __shared__ float4 s_grad[kPixels];  // dL/drgb, its dot with the pre-clamp rgb

    const int W = (int)img_size.x, H = (int)img_size.y;
    const int tiles_x = (W + kSvTileW - 1) / kSvTileW;
    const int bi = blockIdx.y;
    const int tx0 = (blockIdx.x % tiles_x) * kSvTileW, ty0 = (blockIdx.x / tiles_x) * kTileH;
    const SvCamera cam = _sv_camera(viewmats, intrins, bi);
    const auto dist = dist_coeffs.load<D>(bi);

    // Stage the pixels with a gradient, compacted in pixel order.
    float3 axis = {0.0f, 0.0f, 0.0f};
    float lse_min = INFINITY;
    int np = 0;
    #pragma unroll
    for (int i = 0; i < P; i++) {
        const int local = (int)threadIdx.x + i * kSvThreads;
        const int px = tx0 + local % kSvTileW, py = ty0 + local / kSvTileW;
        float3 g = {0.0f, 0.0f, 0.0f}, rgb = {0.0f, 0.0f, 0.0f}, d = {0.0f, 0.0f, 0.0f};
        float lse = 0.0f;
        bool use = false;
        if (px < W && py < H) {
            const int64_t pix = ((int64_t)bi * H + py) * W + px;
            rgb = out_img[pix];
            g = skybox_image_grad(grad, bi, px, py, W, H, pix);
            if (rgb.x == 0.0f || !isfinite(g.x)) g.x = 0.0f;
            if (rgb.y == 0.0f || !isfinite(g.y)) g.y = 0.0f;
            if (rgb.z == 0.0f || !isfinite(g.z)) g.z = 0.0f;
            use = (g.x != 0.0f || g.y != 0.0f || g.z != 0.0f) &&
                  _sv_ray<D>(cam, camera_model, dist, px, py, d);
            lse = out_lse[pix];
        }
        int pos;
        const int total = _block_compact(use, pos, s_cnt);
        if (use) {
            const float h = g.x * (rgb.x - 0.5f) + g.y * (rgb.y - 0.5f) + g.z * (rgb.z - 0.5f);
            s_dir[np + pos] = make_float4(d.x, d.y, d.z, -lse * kLog2e);
            s_grad[np + pos] = make_float4(g.x, g.y, g.z, h);
            axis = axis + d;
            lse_min = fminf(lse_min, lse);
        }
        np += total;
    }
    if (np == 0) return;

    axis = _block_sum3(axis, s_red);
    const float n2 = dot(axis, axis);
    if (!(n2 > 0.0f)) return;
    axis = axis * rsqrtf(n2);
    float min_dot = 1.0f;
    for (int p = threadIdx.x; p < np; p += kSvThreads) {
        const float4 d = s_dir[p];
        min_dot = fminf(min_dot, axis.x * d.x + axis.y * d.y + axis.z * d.z);
    }
    const float2 mins = _block_min_max(min_dot, -lse_min, s_red);
    const SvCone cone = _sv_cone(axis, mins.x, shift);
    // A cell's weight at any pixel is at most exp(upper bound - that pixel's lse).
    const float cut = SV::sv_cull_threshold(-mins.y);

    _sv_for_candidates<true>(sites, K, cone, cut, s_ring, s_cnt, [&](int first, int n) {
        // `groups` adjacent lanes split a cell's pixels, then sum by shuffles.
        const int groups = min(kSvThreads / n, 32);
        const int q = (int)threadIdx.x % groups, j = (int)threadIdx.x / groups;
        const bool active = j < n;
        int c = 0;
        float4 site = {0.0f, 0.0f, 0.0f, 0.0f}, col = {0.0f, 0.0f, 0.0f, 0.0f};
        float sum[7] = {};  // w*g, dL/dlogit*d, dL/dlogit
        if (active) {
            c = s_ring[(first + j) % kSvRing];
            site = sites[c];
            col = colors[c];
            const float sx = site.x * kLog2e, sy = site.y * kLog2e, sz = site.z * kLog2e;
            const float sw = -site.w * shift * kLog2e;
            for (int p = q; p < np; p += groups) {
                const float4 d = s_dir[p], g = s_grad[p];
                const float w = exp2f(fmaf(sx, d.x, fmaf(sy, d.y, fmaf(sz, d.z, d.w + sw))));
                sum[0] = fmaf(w, g.x, sum[0]);
                sum[1] = fmaf(w, g.y, sum[1]);
                sum[2] = fmaf(w, g.z, sum[2]);
                const float vl = w * fmaf(g.x, col.x, fmaf(g.y, col.y, fmaf(g.z, col.z, -g.w)));
                sum[3] = fmaf(vl, d.x, sum[3]);
                sum[4] = fmaf(vl, d.y, sum[4]);
                sum[5] = fmaf(vl, d.z, sum[5]);
                sum[6] += vl;
            }
        }
        for (int o = groups / 2; o > 0; o >>= 1) {
            #pragma unroll
            for (int v = 0; v < 7; v++) sum[v] += __shfl_xor_sync(0xffffffffu, sum[v], o);
        }
        if (active && q == 0) {
            float3 v_raw, v_color;
            float v_log_tau;
            SV::sv_site_grad(site, shift, col.w, params[3 * K + c], make_float3(sum[0], sum[1], sum[2]),
                             sum[6], make_float3(sum[3], sum[4], sum[5]), &v_raw, &v_log_tau,
                             &v_color);
            auto add = [](float* p, float v) { if (v != 0.0f) atomicAdd(p, v); };
            add(v_params + 3 * c, v_raw.x);
            add(v_params + 3 * c + 1, v_raw.y);
            add(v_params + 3 * c + 2, v_raw.z);
            add(v_params + 3 * K + c, v_log_tau);
            add(v_params + 4 * K + 3 * c, v_color.x);
            add(v_params + 4 * K + 3 * c + 1, v_color.y);
            add(v_params + 4 * K + 3 * c + 2, v_color.z);
        }
    });
}


// ---- Host -------------------------------------------------------------------

#define _SS_DISPATCH_DISTORTION(name, BODY)                                     \
    do { switch (cdt(name)) {                                                      \
        case CameraDistortionType::None:      BODY(CameraDistortionType::None);      break; \
        case CameraDistortionType::OpenCV:    BODY(CameraDistortionType::OpenCV);    break; \
        case CameraDistortionType::ThinPrism: BODY(CameraDistortionType::ThinPrism); break; \
        default: throw std::runtime_error(                                         \
            "Unknown camera distortion: " + std::string(name));                    \
    } } while (0)

int64_t _sv_batch(const TorchTensorView& t, int64_t per_item) {
    int64_t n = 1;
    for (auto s : std::get<2>(t)) n *= s;
    return n / per_item;
}

int _sv_camera_model(const std::string& camera_model) {
    auto cm = cmt(camera_model);
    if (cm == (CameraModelType)-1)
        throw std::runtime_error("Camera model " + camera_model + " is not supported for skybox");
    return (int)cm;
}

void _sv_check(int K, const TorchTensorView& params, const char* who) {
    if (K < 1 || K > kSvMaxCells || _sv_batch(params, 1) != 7 * (int64_t)K)
        throw std::runtime_error(std::string(who) + ": params must hold 7 floats per cell");
}

void _sv_check_version(int version, const char* who) {
    if (version != 0 && version != 1)
        throw std::runtime_error(std::string(who) + ": unknown skybox version");
}

// Per-cell rows for the tile kernels, rebuilt each launch from the parameters.
void _sv_prepare(int K, const float* params, float4*& sites, float4*& colors) {
    float4* rows = (float4*)DevicePool::global().acquire_dynamic(
        VramCategory::Appearance, "bg_sv.rows", (size_t)K * 2 * sizeof(float4));
    sites = rows;
    colors = rows + K;
    sv_prepare_kernel<<<_LAUNCH_ARGS_1D(K, 256)>>>(K, params, sites, colors);
}

dim3 _sv_grid(int w, int h, int64_t b, int per_thread) {
    const int tile_h = kSvThreads * per_thread / kSvTileW;
    return dim3((unsigned)(((w + kSvTileW - 1) / kSvTileW) * ((h + tile_h - 1) / tile_h)),
                (unsigned)b);
}

}  // namespace


/*[AutoHeaderGeneratorExport]*/
void render_background_sv_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int num_cells,
    int sv_version,                      // 0 `sv`, 1 `sv_1`: core/SphericalVoronoi.h
    TorchTensorView viewmats,            // [B, 4, 4] row-major world->camera
    TorchTensorView intrins,             // [B, 4]
    TorchTensorView dist_coeffs,         // [B, 8]; null/empty -> zeros
    TorchTensorView sv_params,           // [7 * num_cells], see spherical_voronoi.slang
    TorchTensorView out_color,           // [B, H, W, 3]
    TorchTensorView out_lse              // [B, H, W] log-sum-exp for the backward, or null
) {
    _sv_check(num_cells, sv_params, "render_background_sv_forward");
    _sv_check_version(sv_version, "render_background_sv_forward");
    const int64_t b = _sv_batch(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    float* lse = (float*)std::get<0>(out_lse);
    if (_sv_batch(viewmats, 16) != b || _sv_batch(intrins, 4) != b ||
        (lse && _sv_batch(out_lse, (int64_t)h * w) != b))
        throw std::runtime_error("render_background_sv_forward: batch dims disagree");
    const int cm = _sv_camera_model(camera_model);
    const float* params = (const float*)std::get<0>(sv_params);
    float4 *sites, *colors;
    _sv_prepare(num_cells, params, sites, colors);

    const dim3 img_size = {(uint32_t)w, (uint32_t)h, (uint32_t)b};
    const dim3 grid = _sv_grid(w, h, b, kSvFwdPerThread);
    const CameraDistortionCoeffsBuffer p_dist((float*)std::get<0>(dist_coeffs));
    #define LAUNCH(D) \
        sv_forward_kernel<D><<<grid, kSvThreads>>>( \
            img_size, cm, num_cells, sv_logit_shift(sv_version), \
            (const float*)std::get<0>(viewmats), \
            (const float4*)std::get<0>(intrins), p_dist, sites, colors, \
            (float3*)std::get<0>(out_color), lse)
    _SS_DISPATCH_DISTORTION(distortion, LAUNCH);
    #undef LAUNCH
    CHECK_DEVICE_ERROR(cudaGetLastError());
}


/*[AutoHeaderGeneratorExport]*/
void render_background_sv_backward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int num_cells,
    int sv_version,
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs,
    TorchTensorView sv_params,
    TorchTensorView out_color,           // the forward's outputs
    TorchTensorView out_lse,
    const SkyboxImageGrad& grad,         // dL/d out_color
    TorchTensorView v_sv_params          // [7 * num_cells], accumulated into
) {
    _sv_check(num_cells, sv_params, "render_background_sv_backward");
    _sv_check_version(sv_version, "render_background_sv_backward");
    _sv_check(num_cells, v_sv_params, "render_background_sv_backward");
    const int64_t b = _sv_batch(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (_sv_batch(viewmats, 16) != b || _sv_batch(intrins, 4) != b ||
        _sv_batch(out_lse, (int64_t)h * w) != b)
        throw std::runtime_error("render_background_sv_backward: batch dims disagree");
    if (!grad.v_render || !grad.transmittance)
        throw std::runtime_error("render_background_sv_backward: no image gradient");
    const int cm = _sv_camera_model(camera_model);
    const float* params = (const float*)std::get<0>(sv_params);
    float4 *sites, *colors;
    _sv_prepare(num_cells, params, sites, colors);

    const dim3 img_size = {(uint32_t)w, (uint32_t)h, (uint32_t)b};
    const dim3 grid = _sv_grid(w, h, b, kSvBwdPerThread);
    const CameraDistortionCoeffsBuffer p_dist((float*)std::get<0>(dist_coeffs));
    #define LAUNCH(D) \
        sv_backward_kernel<D><<<grid, kSvThreads>>>( \
            img_size, cm, num_cells, sv_logit_shift(sv_version), \
            (const float*)std::get<0>(viewmats), \
            (const float4*)std::get<0>(intrins), p_dist, sites, colors, params, \
            (const float3*)std::get<0>(out_color), (const float*)std::get<0>(out_lse), grad, \
            (float*)std::get<0>(v_sv_params))
    _SS_DISPATCH_DISTORTION(distortion, LAUNCH);
    #undef LAUNCH
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
