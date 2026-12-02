// EvalScore.cu -- held-out view scoring on the device: the colour fit's sums
// and apply, per-pixel error sums, SSIM (torchmetrics' 11x11 Gaussian, reflect
// padding, masked support as app/EvalMetrics.cpp), a mask at render size.
// Vulkan twin: backend/vulkan/shaders/eval_score.slang.

#include "kernels/pixelwise/EvalScore.cuh"

#include "core/ColorFit.h"
#include "core/Common.cuh"
#include "core/PixelFormat.h"

namespace {

constexpr int kPerThread = kEvalScorePixels / kEvalScoreBlock;
constexpr int kHalo = 5;
constexpr int kSpan = kEvalSsimTile + 2 * kHalo;

// colorfit::monomials()'s pairs, spelled out so the indices are constants.
#define ES_PAIR_A {0, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, \
                   6, 6, 6, 6, 7, 7, 7, 7, 7, 8, 8, 8, 8, 9, 9, 9, 9}
#define ES_PAIR_B {0, 0, 1, 0, 1, 2, 1, 2, 3, 2, 3, 4, 2, 4, 5, 0, 1, 2, \
                   3, 4, 5, 6, 3, 4, 5, 6, 7, 5, 6, 7, 8, 6, 7, 8, 9}
constexpr int kPairA[35] = ES_PAIR_A;
constexpr int kPairB[35] = ES_PAIR_B;
__constant__ int c_pair_a[35] = ES_PAIR_A;
__constant__ int c_pair_b[35] = ES_PAIR_B;
constexpr bool pairs_match() {
    constexpr spirula::colorfit::Monomials m = spirula::colorfit::monomials();
    for (int i = 0; i < 35; ++i)
        if (m.a[i] != kPairA[i] || m.b[i] != kPairB[i]) return false;
    return true;
}
static_assert(pairs_match(), "EvalScore's monomial pairs differ from core/ColorFit.h");

// torchmetrics' window, sigma 1.5, normalized; symmetric, so taps k and 10-k share.
__constant__ float c_gauss[11] = {1.02838008e-03f, 7.59875814e-03f, 3.60007721e-02f,
                                  1.09360690e-01f, 2.13005538e-01f, 2.66011725e-01f,
                                  2.13005538e-01f, 1.09360690e-01f, 3.60007721e-02f,
                                  7.59875814e-03f, 1.02838008e-03f};

__device__ __forceinline__ float es_channel(float3 v, int c) {
    return c == 0 ? v.x : (c == 1 ? v.y : v.z);
}

__device__ __forceinline__ bool es_live(float v, float lo, float hi) {
    return v >= lo && v <= hi;
}

// The block's sum of each of N per-thread values into out[0..N).
template <int N>
__device__ __forceinline__ void es_block_store(float (&acc)[N], float* out) {
    __shared__ float red[kEvalScoreBlock / 32][N];
    const int lane = threadIdx.x & 31, warp = threadIdx.x >> 5;
#pragma unroll
    for (int i = 0; i < N; ++i) {
        float v = acc[i];
        for (int o = 16; o > 0; o >>= 1) v += __shfl_down_sync(0xffffffffu, v, o);
        if (lane == 0) red[warp][i] = v;
    }
    __syncthreads();
    if ((int)threadIdx.x < N) {
        float t = 0.0f;
        for (int w = 0; w < kEvalScoreBlock / 32; ++w) t += red[w][threadIdx.x];
        out[threadIdx.x] = t;
    }
}

__global__ void eval_mask_bit0_kernel(const uint8_t* __restrict__ src, int Hm, int Wm, int H,
                                      int W, uint8_t* __restrict__ dst, float* __restrict__ counts) {
    const int64_t n = (int64_t)H * W;
    const int64_t p0 = (int64_t)blockIdx.x * kEvalScorePixels;
    float acc[1] = {0.0f};
    for (int k = 0; k < kPerThread; ++k) {
        const int64_t p = p0 + (int64_t)k * kEvalScoreBlock + threadIdx.x;
        if (p >= n) break;
        const int64_t y = p / W, x = p % W;
        // floor((y + 0.5) Hm / H), exactly, as the host resample does.
        const int64_t sy = min((2 * y + 1) * Hm / (2 * H), (int64_t)Hm - 1);
        const int64_t sx = min((2 * x + 1) * Wm / (2 * W), (int64_t)Wm - 1);
        const uint8_t v = src[sy * Wm + sx] & 1;
        dst[p] = v;
        acc[0] += (float)v;
    }
    es_block_store(acc, counts + blockIdx.x);
}

__global__ void eval_clamp_kernel(float* __restrict__ v, int64_t n) {
    const int64_t i = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) v[i] = fminf(fmaxf(v[i], 0.0f), 1.0f);
}

__global__ void eval_cc_sums_kernel(const float* __restrict__ cur, const float* __restrict__ img,
                                    const void* __restrict__ ref, PixelFormat ref_fmt,
                                    const uint8_t* __restrict__ mask, int64_t n, float lo,
                                    float hi, float ctr, float* __restrict__ partials) {
    const int c = blockIdx.y;
    const int64_t p0 = (int64_t)blockIdx.x * kEvalScorePixels;
    float acc[kEvalCcSums];
#pragma unroll
    for (int i = 0; i < kEvalCcSums; ++i) acc[i] = 0.0f;
    for (int k = 0; k < kPerThread; ++k) {
        const int64_t p = p0 + (int64_t)k * kEvalScoreBlock + threadIdx.x;
        if (p >= n) break;
        if (mask && !(mask[p] & 1)) continue;
        const float x = cur[3 * p], y = cur[3 * p + 1], z = cur[3 * p + 2];
        const float rc = es_channel(pixel_load3(ref, ref_fmt, p), c);
        if (!es_live(img[3 * p + c], lo, hi) || !es_live(c == 0 ? x : (c == 1 ? y : z), lo, hi) ||
            !es_live(rc, lo, hi))
            continue;
        const float u = x - ctr, v = y - ctr, w = z - ctr;
        const float r[10] = {u * u, u * v, u * w, v * v, v * w, w * w, u, v, w, 1.0f};
#pragma unroll
        for (int m = 0; m < 35; ++m) acc[m] += r[c_pair_a[m]] * r[c_pair_b[m]];
#pragma unroll
        for (int i = 0; i < 10; ++i) acc[35 + i] += r[i] * rc;
    }
    es_block_store(acc, partials + ((int64_t)c * gridDim.x + blockIdx.x) * kEvalCcSums);
}

__global__ void eval_cc_apply_kernel(float* __restrict__ cur, const float* __restrict__ warp,
                                     int64_t n, float ctr) {
    const int64_t p = (int64_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (p >= n) return;
    const float u = cur[3 * p] - ctr, v = cur[3 * p + 1] - ctr, w = cur[3 * p + 2] - ctr;
    const float r[10] = {u * u, u * v, u * w, v * v, v * w, w * w, u, v, w, 1.0f};
#pragma unroll
    for (int c = 0; c < 3; ++c) {
        float s = 0.0f;
#pragma unroll
        for (int i = 0; i < 10; ++i) s += r[i] * warp[i * 3 + c];
        cur[3 * p + c] = fminf(fmaxf(s, 0.0f), 1.0f);
    }
}

__global__ void eval_diff_sums_kernel(const void* __restrict__ ref, PixelFormat ref_fmt,
                                      const float* __restrict__ pred,
                                      const uint8_t* __restrict__ mask, int64_t n,
                                      float* __restrict__ partials) {
    const int64_t p0 = (int64_t)blockIdx.x * kEvalScorePixels;
    float acc[3] = {0.0f, 0.0f, 0.0f};
    for (int k = 0; k < kPerThread; ++k) {
        const int64_t p = p0 + (int64_t)k * kEvalScoreBlock + threadIdx.x;
        if (p >= n) break;
        if (mask && !(mask[p] & 1)) continue;
        const float3 g = pixel_load3(ref, ref_fmt, p);
        const float d0 = g.x - pred[3 * p], d1 = g.y - pred[3 * p + 1], d2 = g.z - pred[3 * p + 2];
        acc[0] += fabsf(d0) + fabsf(d1) + fabsf(d2);
        acc[1] += d0 * d0 + d1 * d1 + d2 * d2;
        acc[2] += 1.0f;
    }
    es_block_store(acc, partials + (int64_t)blockIdx.x * 3);
}

__device__ __forceinline__ int es_reflect(int i, int n) {
    if (i < 0) i = -i;
    if (i >= n) i = 2 * (n - 1) - i;
    return min(max(i, 0), n - 1);
}

// The 11 taps at s[0], s[step], ..., in the host's order: centre, then pairs.
__device__ __forceinline__ float es_filter(const float* s, int step) {
    float a = s[5 * step] * c_gauss[5];
#pragma unroll
    for (int k = 0; k < 5; ++k) a += (s[k * step] + s[(10 - k) * step]) * c_gauss[k];
    return a;
}

// One 16 x 16 output tile a workgroup: the tile and its 5-pixel halo, filtered
// across then down, every channel's SSIM summed over the tile's valid pixels.
__global__ void eval_ssim_kernel(const void* __restrict__ ref, PixelFormat ref_fmt,
                                 const float* __restrict__ pred, const uint8_t* __restrict__ mask,
                                 int H, int W, float* __restrict__ partials) {
    constexpr int T = kEvalSsimTile;
    __shared__ float sx[kSpan * kSpan], sy[kSpan * kSpan], sm[kSpan * kSpan];
    __shared__ float hq[6][kSpan * T];
    const int x0 = blockIdx.x * T, y0 = blockIdx.y * T;
    const int tid = threadIdx.x, tx = tid % T, ty = tid / T;
    const int ox = x0 + tx, oy = y0 + ty;
    const bool inside = ox < W && oy < H;
    const bool centre = inside && (!mask || (mask[(int64_t)oy * W + ox] & 1));
    for (int i = tid; i < kSpan * kSpan; i += kEvalScoreBlock) {
        const int r = i / kSpan, c = i % kSpan;
        const int gy = es_reflect(y0 - kHalo + r, H), gx = es_reflect(x0 - kHalo + c, W);
        sm[i] = mask ? (float)(mask[(int64_t)gy * W + gx] & 1) : 1.0f;
    }
    constexpr float C1 = 0.0001f, C2 = 0.0009f;
    float total = 0.0f;
    for (int ch = 0; ch < 3; ++ch) {
        __syncthreads();
        for (int i = tid; i < kSpan * kSpan; i += kEvalScoreBlock) {
            const int r = i / kSpan, c = i % kSpan;
            const int gy = es_reflect(y0 - kHalo + r, H), gx = es_reflect(x0 - kHalo + c, W);
            const int64_t g = (int64_t)gy * W + gx;
            const bool on = sm[i] != 0.0f;
            sx[i] = on ? es_channel(pixel_load3(ref, ref_fmt, g), ch) : 0.0f;
            sy[i] = on ? pred[3 * g + ch] : 0.0f;
        }
        __syncthreads();
        for (int i = tid; i < kSpan * T; i += kEvalScoreBlock) {
            const int r = i / T, c = i % T;
            const float* a = sx + r * kSpan + c;
            const float* b = sy + r * kSpan + c;
            float xx[11], yy[11], xy[11];
#pragma unroll
            for (int k = 0; k < 11; ++k) {
                xx[k] = a[k] * a[k];
                yy[k] = b[k] * b[k];
                xy[k] = a[k] * b[k];
            }
            hq[0][i] = es_filter(a, 1);
            hq[1][i] = es_filter(b, 1);
            hq[2][i] = es_filter(xx, 1);
            hq[3][i] = es_filter(yy, 1);
            hq[4][i] = es_filter(xy, 1);
            if (ch == 0 && mask) hq[5][i] = es_filter(sm + r * kSpan + c, 1);
        }
        __syncthreads();
        if (centre) {
            const int o = ty * T + tx;
            const float mx = es_filter(hq[0] + o, T), my = es_filter(hq[1] + o, T);
            const float mxx = es_filter(hq[2] + o, T), myy = es_filter(hq[3] + o, T);
            const float mxy = es_filter(hq[4] + o, T);
            const float w = mask ? 1.0f / fmaxf(es_filter(hq[5] + o, T), 1e-30f) : 1.0f;
            const float ux = mx * w, uy = my * w;
            const float sxx = fmaxf(mxx * w - ux * ux, 0.0f);
            const float syy = fmaxf(myy * w - uy * uy, 0.0f);
            const float sxy = mxy * w - ux * uy;
            total += ((2.0f * ux * uy + C1) * (2.0f * sxy + C2)) /
                     ((ux * ux + uy * uy + C1) * (sxx + syy + C2));
        }
    }
    float acc[1] = {total};
    es_block_store(acc, partials + (int64_t)blockIdx.y * gridDim.x + blockIdx.x);
}

const void* es_ptr(const TorchTensorView& t) { return (const void*)std::get<0>(t); }

void es_image(const TorchTensorView& t, const char* what, int64_t& H, int64_t& W) {
    const auto& s = std::get<2>(t);
    if (s.size() != 3 || s[2] != 3) throw std::runtime_error(std::string(what) + ": expects [H, W, 3]");
    H = s[0];
    W = s[1];
}

const uint8_t* es_mask(const TorchTensorView& mask, int64_t H, int64_t W) {
    if (std::get<0>(mask) == 0) return nullptr;
    const auto& s = std::get<2>(mask);
    if (s.size() < 2 || s[0] != H || s[1] != W)
        throw std::runtime_error("eval score: the mask must be [H, W] at the image's size");
    return (const uint8_t*)es_ptr(mask);
}

}  // namespace


/*[AutoHeaderGeneratorExport]*/
void eval_mask_bit0(TorchTensorView src, int H, int W, TorchTensorView dst, TorchTensorView counts) {
    const auto& s = std::get<2>(src);
    const int Hm = (int)s[0], Wm = (int)s[1];
    if (H <= 0 || W <= 0 || Hm <= 0 || Wm <= 0) return;
    const int64_t groups = eval_score_groups((int64_t)H * W);
    eval_mask_bit0_kernel<<<(unsigned)groups, kEvalScoreBlock>>>(
        (const uint8_t*)es_ptr(src), Hm, Wm, H, W, (uint8_t*)es_ptr(dst), (float*)es_ptr(counts));
    CHECK_DEVICE_ERROR(cudaGetLastError());
}

/*[AutoHeaderGeneratorExport]*/
void eval_clamp(TorchTensorView rgb) {
    int64_t H, W;
    es_image(rgb, "eval_clamp", H, W);
    const int64_t n = H * W * 3;
    if (n <= 0) return;
    eval_clamp_kernel<<<(unsigned)_CEIL_DIV(n, kEvalScoreBlock), kEvalScoreBlock>>>(
        (float*)es_ptr(rgb), n);
    CHECK_DEVICE_ERROR(cudaGetLastError());
}

/*[AutoHeaderGeneratorExport]*/
void eval_cc_sums(TorchTensorView cur, TorchTensorView img, TorchTensorView ref,
                  TorchTensorView mask, float lo, float hi, float center,
                  TorchTensorView partials) {
    int64_t H, W;
    es_image(cur, "eval_cc_sums", H, W);
    const int64_t n = H * W;
    if (n <= 0) return;
    const dim3 grid((unsigned)eval_score_groups(n), 3);
    eval_cc_sums_kernel<<<grid, kEvalScoreBlock>>>(
        (const float*)es_ptr(cur), (const float*)es_ptr(img), es_ptr(ref), pixel_format(ref),
        es_mask(mask, H, W), n, lo, hi, center, (float*)es_ptr(partials));
    CHECK_DEVICE_ERROR(cudaGetLastError());
}

/*[AutoHeaderGeneratorExport]*/
void eval_cc_apply(TorchTensorView cur, TorchTensorView warp, float center) {
    int64_t H, W;
    es_image(cur, "eval_cc_apply", H, W);
    const int64_t n = H * W;
    if (n <= 0) return;
    eval_cc_apply_kernel<<<(unsigned)_CEIL_DIV(n, kEvalScoreBlock), kEvalScoreBlock>>>(
        (float*)es_ptr(cur), (const float*)es_ptr(warp), n, center);
    CHECK_DEVICE_ERROR(cudaGetLastError());
}

/*[AutoHeaderGeneratorExport]*/
void eval_diff_sums(TorchTensorView ref, TorchTensorView pred, TorchTensorView mask,
                    TorchTensorView partials) {
    int64_t H, W;
    es_image(pred, "eval_diff_sums", H, W);
    const int64_t n = H * W;
    if (n <= 0) return;
    eval_diff_sums_kernel<<<(unsigned)eval_score_groups(n), kEvalScoreBlock>>>(
        es_ptr(ref), pixel_format(ref), (const float*)es_ptr(pred), es_mask(mask, H, W), n,
        (float*)es_ptr(partials));
    CHECK_DEVICE_ERROR(cudaGetLastError());
}

/*[AutoHeaderGeneratorExport]*/
void eval_ssim(TorchTensorView ref, TorchTensorView pred, TorchTensorView mask,
               TorchTensorView partials) {
    int64_t H, W;
    es_image(pred, "eval_ssim", H, W);
    if (H < 11 || W < 11) throw std::runtime_error("eval_ssim: image smaller than the 11x11 window");
    const dim3 grid((unsigned)_CEIL_DIV(W, kEvalSsimTile), (unsigned)_CEIL_DIV(H, kEvalSsimTile));
    eval_ssim_kernel<<<grid, kEvalScoreBlock>>>(es_ptr(ref), pixel_format(ref),
                                                (const float*)es_ptr(pred), es_mask(mask, H, W),
                                                (int)H, (int)W, (float*)es_ptr(partials));
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
