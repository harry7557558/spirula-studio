// Modified for Spirula Studio. Interleaved appearance output, FP32 gradients and metrics.
// Derived from InstantGS, Apache-2.0. See README.md for the upstream revision.
#include "NativeBuffer.h"
#include "common/batch.h"
#include "common/launch_graph.h"
#include "common/formats.h"
#include "common/cuda.cuh"
#include "common/math.cuh"
#include <cooperative_groups.h>
#include <cuda_fp16.h>
#include <cstdint>

namespace cg = cooperative_groups;

namespace {

constexpr unsigned kFullWarp = 0xffffffffu;
constexpr int kWarpSize = 32;
constexpr int kWindowRadius = 1;
constexpr int kWindowTaps = 2 * kWindowRadius + 1;
static_assert(kWindowTaps == 3);
constexpr int kStripHalo = 2 * kWindowRadius;

__device__ __forceinline__ float weight(int k) {
  static constexpr float weights[kWindowRadius + 1] = {0.384397341753f, 0.307801329123f};
  return weights[abs(k - kWindowRadius)];
}

struct LossWeights {
  float ssim, l1, l2;
};

__device__ __forceinline__ LossWeights lossWeights(unsigned views, int CH, int H, int W, float dL_dloss,
                                                    float lambda_l1, float lambda_dssim, float lambda_l2) {
  const float inv_count = rcpApprox(float(views * CH * H * W));
  return {-2.0f * lambda_dssim * inv_count * dL_dloss, lambda_l1 * inv_count * dL_dloss,
          2.0f * lambda_l2 * inv_count * dL_dloss};
}

__device__ __forceinline__ float4 ssimDerivatives(float mu1, float sum_x, float mu2, float sum_y,
    float sum_xx, float sum_yy, float sum_xy, float C1, float scaled_C2, float edge_sq) {
  const float sigma1_sq = sum_xx - mu1 * sum_x;
  const float sigma2_sq = sum_yy - mu2 * sum_y;
  const float sigma12 = sum_xy - mu1 * sum_y;
  const float C = 2.0f * mu1 * mu2 + C1;
  const float D = 2.0f * sigma12 + scaled_C2;
  const float A = mu1 * mu1 + mu2 * mu2 + C1;
  const float B = sigma1_sq + sigma2_sq + scaled_C2;
  const float inv_ab = rcpApprox(A * B);
  const float cd_inv_ab2 = C * D * inv_ab * inv_ab;
  const float dm_dmu1 = mu2 * fmaf(edge_sq, D, -C) * inv_ab - mu1 * cd_inv_ab2 * fmaf(edge_sq, B, -A);
  const float dm_dsigma1_sq = -cd_inv_ab2 * A;
  const float dm_dsigma12 = C * inv_ab;
  return make_float4(dm_dmu1, dm_dsigma1_sq, dm_dsigma12, C * D * inv_ab);
}

__device__ __forceinline__ float pixelGradient(const LossWeights& weights, float dmu1, float dsigma1_sq,
                                                float dsigma12, float pix1, float pix2) {
  const float diff = pix1 - pix2;
  const float moments = dmu1 + pix1 * dsigma1_sq + pix2 * dsigma12;

  const float dL_dssim = __fmul_rn(weights.ssim, moments);
  const float dL_dssim_l1 = __fmaf_rn(weights.l1, float(diff > 0.0f) - float(diff < 0.0f), dL_dssim);
  return __fmaf_rn(weights.l2, diff, weights.l1 == 0.0f ? dL_dssim : dL_dssim_l1);
}

constexpr int kStripColumns = kWarpSize - 2 * kStripHalo;
constexpr int kStripWarps = 2;
constexpr int kLossThreads = kStripWarps * kWarpSize;

__device__ __forceinline__ float roll(float partial[2], float value, float middle) {
  const float sum = partial[1] + value;
  partial[1] = partial[0] + middle * value;
  partial[0] = value;
  return sum;
}

template <class Pixel>
__global__ void __launch_bounds__(kLossThreads) fusedssimCUDA(int H, int W, int CH, int strip_rows, float C1, float C2,
    const Pixel* __restrict__ img1, const uint8_t* __restrict__ img2, float* __restrict__ gradient,
    float lambda_l1, float lambda_dssim, float lambda_l2, int views, int channel_groups,
    const Divisor strips_x, float* totals) {
  auto block = cg::this_thread_block();
  const unsigned tid = block.thread_rank();

  // A warp shares one strip and takes the same entry and row-loop branches.
  const unsigned strip = block.group_index().x * kStripWarps + tid / kWarpSize;
  unsigned strip_x;
  const int y0 = divide(strip, strips_x, strip_x) * strip_rows;
  if (y0 >= H) return;
  const int x = strip_x * kStripColumns + tid % kWarpSize - kStripHalo;
  const bool reads = unsigned(x) < unsigned(W);
  const bool writes = tid % kWarpSize < kStripColumns && x + kStripHalo < W;
  const int rows = min(strip_rows, (H - y0 + 1) & ~1);


  const float edge = weight(0), ratio = weight(1) / edge;
  const float edge_sq = edge * edge, scaled_C2 = C2 * (1.0f / edge_sq);
  const int batch = block.group_index().z / channel_groups;
  const int first_channel = block.group_index().z - batch * channel_groups;
  const LossWeights weights = lossWeights(views, CH, H, W, 1.f, lambda_l1, lambda_dssim, lambda_l2);
  float l1 = 0.f, l2 = 0.f, ssim = 0.f;
  const int y_begin = y0 - kStripHalo, y_end = y0 + rows + kStripHalo;
  for (int c = first_channel; c < CH; c += channel_groups) {
    constexpr int MEAN1 = 0, SQUARES1 = 1, MEAN2 = 2, SQUARES2 = 3, CROSS = 4;
    constexpr int kMoments = CROSS + 1, kDerivatives = 3;
    float moment_sums[kMoments][2] = {}, filtered_sums[kDerivatives][2] = {};
    float2 center[2] = {};
    for (int y = y_begin; y < y_end; y += 2) {
      float image_rows[2] = {};
      unsigned target_rows[2] = {};
#pragma unroll
      for (int o = 0; o < 2; ++o) {
        if (reads && unsigned(y+o) < unsigned(H)) {
          const int index = ((batch * H + y + o) * W + x) * CH + c;
          image_rows[o] = float(img1[index]);
          target_rows[o] = img2[index];
        }
      }
      float grad[2];
#pragma unroll
      for (int o = 0; o < 2; ++o) {
        float2 tap[kWindowTaps];
        tap[0] = make_float2(image_rows[o], byteToNormalized(target_rows[o]));
#pragma unroll
        for (int k = 1; k < kWindowTaps; ++k)
          tap[k] = make_float2(__shfl_down_sync(kFullWarp, tap[0].x, k), __shfl_down_sync(kFullWarp, tap[0].y, k));
        const float ratio1 = ratio * tap[1].x, ratio2 = ratio * tap[1].y;
        const float sum_x = roll(moment_sums[MEAN1], tap[0].x + tap[2].x + ratio1, ratio);
        const float sum_xx = roll(moment_sums[SQUARES1],
            tap[0].x * tap[0].x + tap[2].x * tap[2].x + ratio1 * tap[1].x, ratio);
        const float sum_y = roll(moment_sums[MEAN2], tap[0].y + tap[2].y + ratio2, ratio);
        const float sum_yy = roll(moment_sums[SQUARES2],
            tap[0].y * tap[0].y + tap[2].y * tap[2].y + ratio2 * tap[1].y, ratio);
        const float sum_xy = roll(moment_sums[CROSS],
            tap[0].x * tap[0].y + tap[2].x * tap[2].y + ratio1 * tap[1].y, ratio);

        const bool inside = unsigned(x + 1) < unsigned(W) && unsigned(y + o - 1) < unsigned(H);
        const float4 d = ssimDerivatives(edge_sq * sum_x, sum_x, edge_sq * sum_y, sum_y, sum_xx, sum_yy,
            sum_xy, C1, scaled_C2, edge_sq);
        // Exclude the neighbouring strips' halo from the metric reduction.
        if (inside && tid % kWarpSize >= 1 && tid % kWarpSize <= kStripColumns &&
            y + o - 1 >= y0 && y + o - 1 < y0 + rows) ssim += d.w;
        const float derivative[kDerivatives] = {inside ? d.x : 0.0f, inside ? d.y : 0.0f, inside ? d.z : 0.0f};
        float filtered[kDerivatives];
#pragma unroll
        for (int i = 0; i < kDerivatives; ++i) {
          const float sum = derivative[i] + __shfl_down_sync(kFullWarp, derivative[i], 2)
              + ratio * __shfl_down_sync(kFullWarp, derivative[i], 1);
          filtered[i] = roll(filtered_sums[i], sum, ratio);
        }
        grad[o] = pixelGradient(weights, filtered[0], filtered[1], filtered[2], center[o].x, center[o].y);
        const int py = y + o - kStripHalo;
        if (writes && py >= y0 && py < H) {
          const int index = ((batch * H + py) * W + x + kStripHalo) * CH + c;
          gradient[index] = grad[o];
          const float diff = center[o].x - center[o].y;
          l1 += fabsf(diff);
          l2 += diff * diff;
        }
        center[o] = tap[2];
      }
    }
  }
  for (int offset = 16; offset; offset >>= 1) {
    l1 += __shfl_down_sync(kFullWarp, l1, offset);
    l2 += __shfl_down_sync(kFullWarp, l2, offset);
    ssim += __shfl_down_sync(kFullWarp, ssim, offset);
  }
  if (tid % kWarpSize == 0) {
    atomicAdd(totals, l1);
    atomicAdd(totals+1, l2);
    atomicAdd(totals+2, ssim);
  }
}

constexpr int kStripHeights[] = {64, 32, 16};
constexpr long long kStripFillPercent[] = {70, 40};

constexpr dim3 lossBlock() { return dim3(kLossThreads, 1, 1); }

int residentBlocks() {
  static const int count = [] {
    int per_sm = 0;
    requireCuda(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&per_sm, &fusedssimCUDA<float>, lossBlock().x, 0),
                "loss kernel occupancy");
    return multiprocessorCount() * requireResidentBlocks(per_sm, "loss kernel occupancy");
  }();
  return count;
}

struct LaunchConfig {
  dim3 grid;
  int channel_groups;
  int strip_rows;
  Divisor strips_x;
};

inline int stripBlocks(int rows, int H, int strips_x) {
  const int strips = strips_x * ((H + rows - 1) / rows);
  return (strips + kStripWarps - 1) / kStripWarps;
}

LaunchConfig launchConfig(int views, int CH, int H, int W) {
  const int resident = residentBlocks();
  const int strips_x = (W + kStripColumns - 1) / kStripColumns;
  constexpr int adaptive_heights = sizeof(kStripFillPercent) / sizeof(kStripFillPercent[0]);
  static_assert(sizeof(kStripHeights) / sizeof(kStripHeights[0]) == adaptive_heights + 1);
  int strip_rows = kStripHeights[adaptive_heights];
  for (int i = 0; i < adaptive_heights; ++i)
    if (100LL * stripBlocks(kStripHeights[i], H, strips_x) * views * CH >= kStripFillPercent[i] * resident) {
      strip_rows = kStripHeights[i];
      break;
    }
  const int blocks = stripBlocks(strip_rows, H, strips_x);
  const int channel_groups = blocks * views < resident ? CH : 1;
  return {dim3(blocks, 1, views * channel_groups), channel_groups, strip_rows, divisor(strips_x)};
}

}  // namespace

namespace instantgs {
void recordRgbLoss(launch_graph::List& chain, const void* pixels, int bytes, const uint8_t* target,
                   float* gradient, int views, int h, int w, float l1, float l2, float ssim, float* totals) {
  const auto cfg = launchConfig(views, 3, h, w);
  auto add = [&](auto* p) {
    using Pixel = std::remove_cv_t<std::remove_pointer_t<decltype(p)>>;
    chain.add(fusedssimCUDA<Pixel>, cfg.grid, lossBlock(), 0u, h, w, 3, cfg.strip_rows, .0001f, .0009f,
              p, target, gradient, l1, ssim, l2, views, cfg.channel_groups, cfg.strips_x, totals);
  };
  if (bytes == 2) add(static_cast<const __half*>(pixels));
  else add(static_cast<const float*>(pixels));
}
}
