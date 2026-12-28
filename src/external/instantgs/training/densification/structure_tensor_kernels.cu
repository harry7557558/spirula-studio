#include <cuda_runtime_api.h>
#include "common/cuda.cuh"
#include "common/math.cuh"
#include "training/densification/structure_kernels.h"

__forceinline__ __device__ float sourceIndex(const float scale, const int dst)
{
	const float src = scale * (dst + 0.5f) - 0.5f;
	return src < 0.0f ? 0.0f : src;
}

struct UpsampledNext
{
	const float* low;
	int low_h, low_w;
	float h_scale, w_scale;
};

namespace
{
__forceinline__ __device__ float toNormalizedRange(const float v) { return v; }
__forceinline__ __device__ float toNormalizedRange(const uint8_t v) { return byteToNormalized(v); }

template<typename T>
__forceinline__ __device__ float bandResponseAt(
	const T* __restrict__ current, const float* __restrict__ next, const int p, const int C, const int plane)
{
	float sum_sq = 0.0f;
	for (int c = 0; c < C; ++c)
	{
		const float d = toNormalizedRange(current[c * plane + p]) - next[c * plane + p];
		sum_sq += d * d;
	}
	return sqrtApprox(sum_sq);
}

struct BilinearTaps
{
	int y0, y1, x0, x1;
	float ly0, ly1, lx0, lx1;
};
__forceinline__ __device__ BilinearTaps bilinearTaps(const float h_scale, const float w_scale, const int y,
	const int x, const int h, const int w)
{
	BilinearTaps tap;
	const float sy = sourceIndex(h_scale, y);
	const float sx = sourceIndex(w_scale, x);
	tap.y0 = min((int)floorf(sy), h - 1);
	tap.x0 = min((int)floorf(sx), w - 1);
	tap.y1 = min(tap.y0 + 1, h - 1);
	tap.x1 = min(tap.x0 + 1, w - 1);
	tap.ly1 = fminf(fmaxf(sy - (float)tap.y0, 0.0f), 1.0f);
	tap.lx1 = fminf(fmaxf(sx - (float)tap.x0, 0.0f), 1.0f);
	tap.ly0 = 1.0f - tap.ly1;
	tap.lx0 = 1.0f - tap.lx1;
	return tap;
}

__forceinline__ __device__ float bilinearSample(const float* __restrict__ input, const int base, const int in_w,
	const BilinearTaps& tap)
{
	const float v0 = tap.lx0 * input[base + tap.y0 * in_w + tap.x0] + tap.lx1 * input[base + tap.y0 * in_w + tap.x1];
	const float v1 = tap.lx0 * input[base + tap.y1 * in_w + tap.x0] + tap.lx1 * input[base + tap.y1 * in_w + tap.x1];
	return tap.ly0 * v0 + tap.ly1 * v1;
}

__forceinline__ __device__ float bandResponseAtUpsampled(const float* __restrict__ current, const UpsampledNext next,
	const int b, const int y, const int x, const int C, const int in_w, const int in_plane)
{
	const BilinearTaps tap = bilinearTaps(next.h_scale, next.w_scale, y, x, next.low_h, next.low_w);
	const int low_plane = next.low_h * next.low_w;
	float sum_sq = 0.0f;
	for (int c = 0; c < C; ++c)
	{
		const float next_value = bilinearSample(next.low, (b * C + c) * low_plane, next.low_w, tap);
		const float d = current[(b * C + c) * in_plane + y * in_w + x] - next_value;
		sum_sq += d * d;
	}
	return sqrtApprox(sum_sq);
}

template<bool UPSAMPLED>
__forceinline__ __device__ float bandSample(const float* __restrict__ current, const float* __restrict__ next,
	const UpsampledNext up, const int b, const int y, const int x, const int C, const int in_w, const int in_plane)
{
	if constexpr (UPSAMPLED)
		return bandResponseAtUpsampled(current, up, b, y, x, C, in_w, in_plane);
	else
		return bandResponseAt(current + b * C * in_plane, next + b * C * in_plane, y * in_w + x, C, in_plane);
}

__forceinline__ __device__ int reflectIndex(int x, const int size)
{
	if (size <= 1)
		return 0;
	while (x < 0 || x >= size)
	{
		if (x < 0)
			x = -x;
		if (x >= size)
			x = 2 * size - 2 - x;
	}
	return x;
}

__forceinline__ __device__ float bandWeight(const float band)
{
	return band * band * band;
}

struct ResampledLevel
{
	const float* values;
	int height, width;
	float height_scale, width_scale;
};

struct WeightedTensor
{
	float xx, xy, yy, weight;
};

__device__ __forceinline__ WeightedTensor weightedTensor(float xx, float xy, float yy, float band,
	float wavelength_sq_inv)
{
	constexpr float kTraceOffset = 1e-6f;
	const float trace = xx + yy + kTraceOffset;
	const float weight = bandWeight(band);
	const float scale = weight * wavelength_sq_inv * rcpApprox(trace);
	return {xx * scale, xy * scale, yy * scale, weight};
}

__device__ __forceinline__ void addLevel(WeightedTensor& sum, const ResampledLevel& band, const ResampledLevel& tensor,
	int b, int x, int y, float wavelength_sq_inv)
{
	const float response = bilinearSample(band.values, b * band.height * band.width, band.width,
		bilinearTaps(band.height_scale, band.width_scale, y, x, band.height, band.width));
	const BilinearTaps tap = bilinearTaps(tensor.height_scale, tensor.width_scale, y, x, tensor.height, tensor.width);
	const int plane = tensor.height * tensor.width, base = b * 3 * plane;
	const float xx = bilinearSample(tensor.values, base, tensor.width, tap);
	const float xy = bilinearSample(tensor.values, base + plane, tensor.width, tap);
	const float yy = bilinearSample(tensor.values, base + 2 * plane, tensor.width, tap);
	const auto contribution = weightedTensor(xx, xy, yy, response, wavelength_sq_inv);
	sum.xx = sum.xx + contribution.xx;
	sum.xy = sum.xy + contribution.xy;
	sum.yy = sum.yy + contribution.yy;
	sum.weight = sum.weight + contribution.weight;
}

constexpr int kBaseTileW = 32, kBaseTileH = 16;
using STRUCTURE_TENSOR::kBaseRadius;
constexpr int kBaseSmoothW = kBaseTileW + 2 * (kBaseRadius + 1);
constexpr int kBaseSmoothH = kBaseTileH + 2 * (kBaseRadius + 1);
constexpr int kBaseHorizH = kBaseSmoothH + 2 * kBaseRadius;
constexpr int kBaseInputW = kBaseSmoothW + 2 * kBaseRadius;
constexpr int kBaseProdW = kBaseTileW + 2 * kBaseRadius;
constexpr int kBaseProdH = kBaseTileH + 2 * kBaseRadius;
constexpr int kBaseThreads = kBaseTileW * kBaseTileH;
constexpr int kBaseInputPitch = kBaseSmoothW + 32, kBaseSmoothPitch = kBaseProdW + 32;
constexpr int kBaseRegionA = 3 * kBaseHorizH * kBaseSmoothW;
constexpr int kBaseRegionB = 3 * kBaseHorizH * kBaseInputPitch;
static_assert(3 * kBaseSmoothH * kBaseSmoothPitch <= kBaseRegionB, "smooth fits region B");
static_assert((kBaseRegionA + kBaseRegionB) * sizeof(float) <= 48 * 1024,
	"base shared storage stays within the default per-block launch limit");
static_assert(3 * kBaseProdH * kBaseProdW <= kBaseRegionA, "products fit region A");
static_assert(3 * kBaseProdH * kBaseTileW <= kBaseRegionB, "products blur fits region B");

__forceinline__ __device__ void sobelProductsAt(
	const float* __restrict__ smooth, const int smooth_plane, const int row_w,
	const int ly, const int lx, const int y, const int x, const int H, const int W, float &sxx, float &sxy, float &syy)
{
#pragma unroll
	for (int c = 0; c < 3; ++c)
	{
		float ix = 0.0f, iy = 0.0f;
		for (int dy = -1; dy <= 1; ++dy)
		{
			const int yy = y + dy; if (yy < 0 || yy >= H) continue;
			for (int dx = -1; dx <= 1; ++dx)
			{
				const int xx = x + dx; if (xx < 0 || xx >= W) continue;
				const float v = smooth[c * smooth_plane + (ly + dy) * row_w + lx + dx];
				const float wx = float(dx) * ((dy == 0) ? 2.0f : 1.0f);
				const float wy = float(dy) * ((dx == 0) ? 2.0f : 1.0f);
				ix += wx * v; iy += wy * v;
			}
		}
		sxx += ix * ix; sxy += ix * iy; syy += iy * iy;
	}
}
}

__global__ void __launch_bounds__(kBaseThreads) computeStructureTensorCUDA(
	const uint8_t* __restrict__ image, const int64_t* __restrict__ image_indices, const float* __restrict__ weights,
	float* __restrict__ out, float* __restrict__ smooth_out, float* __restrict__ partial_max, const int H, const int W)
{
	extern __shared__ float storage[];
	constexpr int radius = kBaseRadius, halo = kBaseRadius + 1;
	constexpr int input_plane = kBaseHorizH * kBaseInputPitch, input_size = kBaseHorizH * kBaseInputW;
	constexpr int smooth_plane = kBaseSmoothH * kBaseSmoothPitch, smooth_size = kBaseSmoothH * kBaseSmoothW;
	constexpr int horiz_plane = kBaseHorizH * kBaseSmoothW;
	constexpr int prod_plane = kBaseProdH * kBaseProdW;
	constexpr int hblur_plane = kBaseProdH * kBaseTileW;
	float *region_a = storage, *region_b = storage + kBaseRegionA;
	const int tile_x = (int)blockIdx.x * kBaseTileW, tile_y = (int)blockIdx.y * kBaseTileH;
	const int b = (int)blockIdx.z, plane = H * W;
	const int tx = (int)threadIdx.x, ty = (int)threadIdx.y;
	const int tid = ty * kBaseTileW + tx;
	const uint8_t* source = image + image_indices[b] * 3 * plane;

	for (int pos = tid; pos < 3 * input_size; pos += kBaseThreads)
	{
		const int c = pos / input_size, q = pos - c * input_size;
		const int hy = q / kBaseInputW, hx = q - hy * kBaseInputW;
		const int gy = reflectIndex(tile_y - halo - radius + hy, H);
		const int gx = reflectIndex(tile_x - halo - radius + hx, W);
		region_b[c * input_plane + hy * kBaseInputPitch + hx] = toNormalizedRange(source[c * plane + gy * W + gx]);
	}
	__syncthreads();

	for (int pos = tid; pos < 3 * horiz_plane; pos += kBaseThreads)
	{
		const int c = pos / horiz_plane, q = pos - c * horiz_plane;
		const int hy = q / kBaseSmoothW, hx = q - hy * kBaseSmoothW;
		float acc = 0.0f;
#pragma unroll
		for (int k = -radius; k <= radius; ++k)
			acc += region_b[c * input_plane + hy * kBaseInputPitch + hx + k + radius] * weights[k + radius];
		region_a[pos] = acc;
	}
	__syncthreads();

	for (int pos = tid; pos < 3 * smooth_size; pos += kBaseThreads)
	{
		const int c = pos / smooth_size, q = pos - c * smooth_size;
		const int ey = q / kBaseSmoothW, ex = q - ey * kBaseSmoothW;
		float acc = 0.0f;
#pragma unroll
		for (int k = -radius; k <= radius; ++k)
			acc += region_a[c * horiz_plane + (ey + k + radius) * kBaseSmoothW + ex] * weights[k + radius];
		region_b[c * smooth_plane + ey * kBaseSmoothPitch + ex] = acc;
	}
	__syncthreads();

	const int x = tile_x + tx, y = tile_y + ty;
	const bool inside = x < W && y < H;
	if (inside)
	{
#pragma unroll
		for (int c = 0; c < 3; ++c)
			smooth_out[(b * 3 + c) * plane + y * W + x] =
				region_b[c * smooth_plane + (ty + halo) * kBaseSmoothPitch + tx + halo];
	}

	for (int pos = tid; pos < prod_plane; pos += kBaseThreads)
	{
		const int sy = pos / kBaseProdW, sx = pos - sy * kBaseProdW;
		const int ry = reflectIndex(tile_y - radius + sy, H);
		const int rx = reflectIndex(tile_x - radius + sx, W);
		const int ly = ry - tile_y + halo, lx = rx - tile_x + halo;
		float sxx = 0.0f, sxy = 0.0f, syy = 0.0f;
		if (ly >= 1 && ly < kBaseSmoothH - 1 && lx >= 1 && lx < kBaseSmoothW - 1)
			sobelProductsAt(region_b, smooth_plane, kBaseSmoothPitch, ly, lx, ry, rx, H, W, sxx, sxy, syy);
		region_a[pos] = sxx;
		region_a[prod_plane + pos] = sxy;
		region_a[2 * prod_plane + pos] = syy;
	}
	__syncthreads();

	for (int pos = tid; pos < 3 * hblur_plane; pos += kBaseThreads)
	{
		const int c = pos / hblur_plane, q = pos - c * hblur_plane;
		const int sy = q / kBaseTileW, qx = q - sy * kBaseTileW;
		float acc = 0.0f;
		if (tile_x + qx < W)
		{
#pragma unroll
			for (int k = -radius; k <= radius; ++k)
				acc += region_a[c * prod_plane + sy * kBaseProdW + qx + k + radius] * weights[k + radius];
		}
		region_b[pos] = acc;
	}
	__syncthreads();

	float local_max = 0.0f;
	if (inside)
	{
		float blurred[3];
#pragma unroll
		for (int c = 0; c < 3; ++c)
		{
			float acc = 0.0f;
#pragma unroll
			for (int k = -radius; k <= radius; ++k)
				acc += region_b[c * hblur_plane + (ty + k + radius) * kBaseTileW + tx] * weights[k + radius];
			blurred[c] = acc;
			out[(b * 3 + c) * plane + y * W + x] = acc;
		}
		local_max = blurred[0] + blurred[2];
	}
	local_max = warpMaxNonNegative(kFullMask, local_max);
	if (tx == 0)
		region_a[ty] = local_max;
	__syncthreads();
	if (ty == 0)
	{
		float value = tx < kBaseTileH ? region_a[tx] : 0.0f;
		value = warpMaxNonNegative(kFullMask, value);
		if (tx == 0)
			partial_max[b * (int)(gridDim.x * gridDim.y) + (int)blockIdx.y * (int)gridDim.x + (int)blockIdx.x] = value;
	}
}

constexpr int kTraceThreads = 256;
constexpr int kDownsampleTile = 16;
constexpr int kDownsampleThreads = kDownsampleTile * kDownsampleTile;
constexpr int kMultiscaleThreads = 256;

__global__ void __launch_bounds__(kTraceThreads) reduceMaxTraceCUDA(const float* __restrict__ partial,
	float* __restrict__ max_vals, const int blocks_per_batch)
{
	extern __shared__ float sdata[];
	const int b = blockIdx.x;
	const int tid = threadIdx.x;
	float local = 0.0f;
	for (int i = tid; i < blocks_per_batch; i += blockDim.x)
		local = fmaxf(local, partial[b * blocks_per_batch + i]);
	sdata[tid] = local;
	__syncthreads();
	#pragma unroll
	for (int stride = kTraceThreads / 2; stride > 32; stride /= 2)
	{
		if (tid < stride)
			sdata[tid] = fmaxf(sdata[tid], sdata[tid + stride]);
		__syncthreads();
	}
	if (tid < 32)
	{
		const float value = warpMaxNonNegative(kFullMask, fmaxf(sdata[tid], sdata[tid + 32]));
		constexpr float kMaximumOffset = 1e-6f;
		if (tid == 0)
			max_vals[b] = value + kMaximumOffset;
	}
}

template<bool NORMALIZED, int RADIUS>
__global__ void __launch_bounds__(kDownsampleThreads) downsampleBlurCUDA(const float* __restrict__ image,
	const float* __restrict__ weights, float* __restrict__ out, const float* __restrict__ max_trace, const int in_h,
	const int in_w, const int out_h, const int out_w, const Divisor tile_w, const Divisor shared_w, const float h_scale,
	const float w_scale)
{
	extern __shared__ float storage[];
	constexpr int blur_radius = RADIUS;
	const int tile_x = (int)blockIdx.x * (int)blockDim.x;
	const int tile_y = (int)blockIdx.y * (int)blockDim.y;
	const int plane = (int)blockIdx.z;
	const int in_plane = in_h * in_w;
	const int out_plane = out_h * out_w;
	const int shared_h = (int)blockDim.y + 2 * blur_radius;
	const int shared_width = (int)shared_w.d;
	float* horizontal = storage + shared_h * shared_width;
	const int linear_tid = (int)threadIdx.y * (int)blockDim.x + (int)threadIdx.x;
	const int block_threads = (int)blockDim.x * (int)blockDim.y;

	for (int pos = linear_tid; pos < shared_h * shared_width; pos += block_threads)
	{
		int sx;
		const int sy = divide(pos, shared_w, sx);
		const int oy = reflectIndex(tile_y + sy - blur_radius, out_h);
		const int ox = reflectIndex(tile_x + sx - blur_radius, out_w);
		const BilinearTaps tap = bilinearTaps(h_scale, w_scale, oy, ox, in_h, in_w);
		if constexpr (NORMALIZED)
		{
			const int batch = plane / 3;
			storage[pos] = bilinearSample(image, plane * in_plane, in_w, tap) * rcpApprox(max_trace[batch]);
		}
		else
			storage[pos] = bilinearSample(image, plane * in_plane, in_w, tap);
	}
	__syncthreads();

	for (int pos = linear_tid; pos < shared_h * (int)tile_w.d; pos += block_threads)
	{
		int tx;
		const int sy = divide(pos, tile_w, tx);
		const int x = tile_x + tx;
		float acc = 0.0f;
		if (x < out_w)
		{
			#pragma unroll (2 * RADIUS + 1)
			for (int k = -blur_radius; k <= blur_radius; ++k)
				acc += storage[sy * shared_width + tx + k + blur_radius] * weights[k + blur_radius];
		}
		horizontal[pos] = acc;
	}
	__syncthreads();

	const int x = tile_x + (int)threadIdx.x;
	const int y = tile_y + (int)threadIdx.y;
	if (x >= out_w || y >= out_h)
		return;
	float acc = 0.0f;
	#pragma unroll (2 * RADIUS + 1)
	for (int k = -blur_radius; k <= blur_radius; ++k)
		acc += horizontal[((int)threadIdx.y + k + blur_radius) * (int)blockDim.x
			+ (int)threadIdx.x] * weights[k + blur_radius];
	out[plane * out_plane + y * out_w + x] = acc;
}

constexpr int kBlurTileW = 32;
constexpr int kBlurStripThreads = 256;
static_assert(kBlurStripThreads % kBlurTileW == 0, "each blur block contains whole tile rows");

struct BlurStripLayout
{
	int shared_h, shared_w;
	size_t bytes;
};

constexpr BlurStripLayout blurStripLayout(const int radius, const int tile_w, const int strip_h)
{
	const int shared_h = strip_h + 2 * radius;
	const int shared_w = tile_w + 2 * radius;
	return {shared_h, shared_w, (size_t)(shared_h * shared_w + shared_h * tile_w) * sizeof(float)};
}

template <int RADIUS, int TILE_W, int STRIP_H>
__device__ __forceinline__ void blurStrip(float* storage, const float* weights, float* out,
	int W, int H, int tile_x, int tile_y, int tid, int threads)
{
	constexpr auto layout = blurStripLayout(RADIUS, TILE_W, STRIP_H);
	constexpr int shared_h = layout.shared_h, shared_w = layout.shared_w;
	float* horizontal = storage + shared_h * shared_w;
	__syncthreads();
	for (int pos = tid; pos < shared_h * TILE_W; pos += threads)
	{
		const int sy = pos / TILE_W, tx = pos - sy * TILE_W;
		float acc = 0.0f;
		if (tile_x + tx < W)
		{
#pragma unroll
			for (int k = -RADIUS; k <= RADIUS; ++k)
				acc += storage[sy * shared_w + tx + k + RADIUS] * weights[k + RADIUS];
		}
		horizontal[pos] = acc;
	}
	__syncthreads();
	for (int pos = tid; pos < STRIP_H * TILE_W; pos += threads)
	{
		const int ty = pos / TILE_W, tx = pos - ty * TILE_W;
		const int x = tile_x + tx, y = tile_y + ty;
		if (x >= W || y >= H)
			continue;
		float acc = 0.0f;
#pragma unroll
		for (int k = -RADIUS; k <= RADIUS; ++k)
			acc += horizontal[(ty + k + RADIUS) * TILE_W + tx] * weights[k + RADIUS];
		out[y * W + x] = acc;
	}
}

template<int RADIUS, int STRIP_H>
__global__ void __launch_bounds__(kBlurStripThreads) gaussianBlurCUDA(const float* __restrict__ image,
	const float* __restrict__ weights, float* __restrict__ out, const int H, const int W)
{
	extern __shared__ float storage[];
	const int tile_x = (int)blockIdx.x * kBlurTileW;
	const int tile_y = (int)blockIdx.y * STRIP_H;
	const int plane = (int)blockIdx.z, plane_base = plane * H * W;
	constexpr auto layout = blurStripLayout(RADIUS, kBlurTileW, STRIP_H);
	constexpr int shared_h = layout.shared_h, shared_w = layout.shared_w;
	const int tid = (int)threadIdx.y * kBlurTileW + (int)threadIdx.x;
	for (int pos = tid; pos < shared_h * shared_w; pos += kBlurStripThreads)
	{
		const int sy = pos / shared_w, sx = pos - sy * shared_w;
		const int yy = reflectIndex(tile_y + sy - RADIUS, H);
		const int xx = reflectIndex(tile_x + sx - RADIUS, W);
		storage[pos] = image[plane_base + yy * W + xx];
	}
	blurStrip<RADIUS, kBlurTileW, STRIP_H>(storage, weights, out + plane_base, W,
		H, tile_x, tile_y, tid, kBlurStripThreads);
}

constexpr int kBandTileW = 32, kBandStripH = 48;

template<int RADIUS, bool UPSAMPLED>
__global__ void __launch_bounds__(kBlurStripThreads) bandDownsampleBlurCUDA(const float* __restrict__ current,
	const float* __restrict__ next, const UpsampledNext up, const float* __restrict__ weights, float* __restrict__ out,
	const int C, const int in_h, const int in_w, const int out_h, const int out_w, const float h_scale,
	const float w_scale)
{
	extern __shared__ float storage[];
	constexpr int radius = RADIUS, tile_w = kBandTileW, strip_h = kBandStripH;
	constexpr auto layout = blurStripLayout(radius, tile_w, strip_h);
	constexpr int shared_h = layout.shared_h, shared_w = layout.shared_w;
	const int tile_x = (int)blockIdx.x * tile_w;
	const int tile_y = (int)blockIdx.y * strip_h;
	const int b = (int)blockIdx.z;
	const int in_plane = in_h * in_w;
	const int out_plane = out_h * out_w;
	const int tid = (int)threadIdx.y * (int)blockDim.x + (int)threadIdx.x;
	const int threads = (int)blockDim.x * (int)blockDim.y;

	for (int pos = tid; pos < shared_h * shared_w; pos += threads)
	{
		const int sy = pos / shared_w, sx = pos - sy * shared_w;
		const int oy = reflectIndex(tile_y + sy - radius, out_h);
		const int ox = reflectIndex(tile_x + sx - radius, out_w);
		const BilinearTaps tap = bilinearTaps(h_scale, w_scale, oy, ox, in_h, in_w);
		const float v00 = bandSample<UPSAMPLED>(current, next, up, b, tap.y0, tap.x0, C, in_w, in_plane);
		const float v01 = bandSample<UPSAMPLED>(current, next, up, b, tap.y0, tap.x1, C, in_w, in_plane);
		const float v10 = bandSample<UPSAMPLED>(current, next, up, b, tap.y1, tap.x0, C, in_w, in_plane);
		const float v11 = bandSample<UPSAMPLED>(current, next, up, b, tap.y1, tap.x1, C, in_w, in_plane);
		const float v0 = tap.lx0 * v00 + tap.lx1 * v01;
		const float v1 = tap.lx0 * v10 + tap.lx1 * v11;
		storage[pos] = tap.ly0 * v0 + tap.ly1 * v1;
	}
	blurStrip<RADIUS, tile_w, strip_h>(storage, weights, out + b * out_plane, out_w, out_h,
		tile_x, tile_y, tid, threads);
}

struct MultiscaleArgs
{
	const uint8_t* image;
	const int64_t* image_indices;
	const float* smooth;
	__half* out;
	int B;
	Divisor out_width, out_plane;
	ResampledLevel tensor[STRUCTURE_TENSOR::kStructureLevels], band[STRUCTURE_TENSOR::kStructureBands];
	float wavelength_sq_inv[STRUCTURE_TENSOR::kStructureLevels];
};

__global__ void __launch_bounds__(kMultiscaleThreads) multiscaleAccumulateCUDA(const __grid_constant__ MultiscaleArgs a)
{
	static_assert(STRUCTURE_TENSOR::kStructureLevels == 4 && STRUCTURE_TENSOR::kStructureBands == 3);
	const int idx = (int)cg::this_grid().thread_rank();
	const int pixels = (int)a.out_plane.d;
	if (idx >= a.B * pixels) return;
	int p, x;
	const int b = divide(idx, a.out_plane, p);
	const int y = divide(p, a.out_width, x);

	const BilinearTaps i_tap = bilinearTaps(a.tensor[0].height_scale, a.tensor[0].width_scale, y, x,
		a.tensor[0].height, a.tensor[0].width);
	const int scale0_st_plane = a.tensor[0].height * a.tensor[0].width;
	const int scale0_st_base = b * 3 * scale0_st_plane;
	const float i_sxx = bilinearSample(a.tensor[0].values, scale0_st_base, a.tensor[0].width, i_tap);
	const float i_sxy = bilinearSample(a.tensor[0].values, scale0_st_base + scale0_st_plane, a.tensor[0].width, i_tap);
	const float i_syy = bilinearSample(a.tensor[0].values, scale0_st_base + 2 * scale0_st_plane,
		a.tensor[0].width, i_tap);
	const float scale0_band = bandResponseAt(a.image + a.image_indices[b] * 3 * pixels, a.smooth + b * 3 * pixels, p, 3,
		pixels);
	auto sum = weightedTensor(i_sxx, i_sxy, i_syy, scale0_band, a.wavelength_sq_inv[0]);
	addLevel(sum, a.band[0], a.tensor[1], b, x, y, a.wavelength_sq_inv[1]);
	addLevel(sum, a.band[1], a.tensor[2], b, x, y, a.wavelength_sq_inv[2]);
	addLevel(sum, a.band[2], a.tensor[3], b, x, y, a.wavelength_sq_inv[3]);
	constexpr float kWeightOffset = 1e-6f;
	const float inv = rcpApprox(sum.weight + kWeightOffset);
	const float sxx = sum.xx * inv, sxy = sum.xy * inv;
	const float syy = sum.yy * inv, half_trace = (sxx + syy) * 0.5f;
	const float det = sxx * syy - sxy * sxy;
	const float delta = sqrtApprox(fmaxf(half_trace * half_trace - det, 0.0f));
	a.out[b * pixels + p] = __float2half_rn(sqrtApprox(half_trace + delta));
}

namespace STRUCTURE_TENSOR
{

static float bilinearScale(const int in, const int out)
{
	return (float)in / (float)out;
}

static auto bandDownsampleBlurKernel(const int radius, const bool upsampled)
{
	return radius == kFirstBandRadius
		? (upsampled ? bandDownsampleBlurCUDA<kFirstBandRadius, true> : bandDownsampleBlurCUDA<kFirstBandRadius, false>)
		: (upsampled ? bandDownsampleBlurCUDA<kSecondBandRadius, true>
			: bandDownsampleBlurCUDA<kSecondBandRadius, false>);
}

void launchBandBlur(const float* current, const float* next, const float* weights, float* out,
	const int B, const int C, const int in_h, const int in_w, const int next_h, const int next_w,
	const int out_h, const int out_w, const int radius, const bool upsampled, cudaStream_t stream)
{
	const UpsampledNext up = upsampled
		? UpsampledNext{next, next_h, next_w, bilinearScale(next_h, in_h), bilinearScale(next_w, in_w)}
		: UpsampledNext{nullptr, 0, 0, 0.0f, 0.0f};
	const dim3 block(kBandTileW, kBlurStripThreads / kBandTileW, 1);
	const dim3 grid(blocksFor(out_w, kBandTileW), blocksFor(out_h, kBandStripH), B);
	const size_t bytes = blurStripLayout(radius, kBandTileW, kBandStripH).bytes;
	const auto kernel = bandDownsampleBlurKernel(radius, upsampled);
	launch_graph::launchKernel(stream, kernel, grid, block, bytes, current, next, up, weights, out, C, in_h, in_w,
		out_h, out_w, bilinearScale(in_h, out_h), bilinearScale(in_w, out_w));
}

void launchMultiscaleAccumulate(const uint8_t* image, const int64_t* image_indices, const float* smooth, __half* out,
	const int B, const int oh, const int ow, const std::array<StructureLevel, kStructureLevels>& tensor,
	const std::array<StructureLevel, kStructureBands>& band,
	const std::array<float, kStructureLevels>& wavelength_sq_inv, cudaStream_t stream)
{
	const int total = B * oh * ow;
	const auto level = [oh, ow](const StructureLevel& src) {
		return ResampledLevel{src.values, src.height, src.width, bilinearScale(src.height, oh),
			bilinearScale(src.width, ow)};
	};
	const MultiscaleArgs args{image, image_indices, smooth, out, B, divisor(ow), divisor(oh * ow),
		{level(tensor[0]), level(tensor[1]), level(tensor[2]), level(tensor[3])},
		{level(band[0]), level(band[1]), level(band[2])},
		{wavelength_sq_inv[0], wavelength_sq_inv[1], wavelength_sq_inv[2], wavelength_sq_inv[3]}};
	launch_graph::launchKernel(stream, multiscaleAccumulateCUDA, blocksFor(total, kMultiscaleThreads),
		kMultiscaleThreads, 0, args);
}

template<int RADIUS, int STRIP_H>
void launchBlurStrip(const float* image, const float* weights, float* out,
	const int H, const int W, const int planes, cudaStream_t stream)
{
	const dim3 block(kBlurTileW, kBlurStripThreads / kBlurTileW, 1);
	const dim3 grid(blocksFor(W, kBlurTileW), blocksFor(H, STRIP_H), planes);
	const size_t bytes = blurStripLayout(RADIUS, kBlurTileW, STRIP_H).bytes;
	launch_graph::launchKernel(stream, gaussianBlurCUDA<RADIUS, STRIP_H>, grid, block, bytes, image, weights, out, H,
		W);
}

template <typename Visit>
void visitBlurStripVariant(int radius, Visit visit)
{
	if (radius == 4)
		visit(std::integral_constant<int, 4>{}, std::integral_constant<int, 48>{});
	else
		visit(std::integral_constant<int, 7>{}, std::integral_constant<int, 64>{});
}

void launchGaussianBlur(const float* image, const float* weights, float* out,
	const int H, const int W, const int planes, const int radius, cudaStream_t stream)
{
	visitBlurStripVariant(radius, [&](auto r, auto height) {
		launchBlurStrip<decltype(r)::value, decltype(height)::value>(image, weights, out, H, W, planes, stream);
	});
}

static auto downsampleBlurKernel(const int radius, const bool normalized)
{
	if (!normalized)
		return downsampleBlurCUDA<false, 5>;
	switch (radius)
	{
	case 2: return downsampleBlurCUDA<true, 2>;
	case 3: return downsampleBlurCUDA<true, 3>;
	case 4: return downsampleBlurCUDA<true, 4>;
	default: return downsampleBlurCUDA<true, 5>;
	}
}

void launchDownsampleBlur(const float* image, const float* weights, float* out, const float* max_trace,
	const int planes, const int in_h, const int in_w, const int out_h, const int out_w, const int radius,
	cudaStream_t stream)
{
	const dim3 block(kDownsampleTile, kDownsampleTile, 1),
		grid(blocksFor(out_w, kDownsampleTile), blocksFor(out_h, kDownsampleTile), planes);
	const int shared_h = kDownsampleTile + 2 * radius, shared_w = kDownsampleTile + 2 * radius;
	const size_t shared_bytes = (size_t)shared_h * (shared_w + kDownsampleTile) * sizeof(float);
	const auto kernel = downsampleBlurKernel(radius, max_trace != nullptr);
	launch_graph::launchKernel(stream, kernel, grid, block, shared_bytes, image, weights, out, max_trace, in_h, in_w,
		out_h, out_w, divisor(block.x), divisor(shared_w), bilinearScale(in_h, out_h), bilinearScale(in_w, out_w));
}

int structureBlocksPerImage(const int H, const int W)
{
	return blocksFor(W, kBaseTileW) * blocksFor(H, kBaseTileH);
}

void launchStructureTensor(const uint8_t* image, const int64_t* image_indices, const float* weights, float* out,
	float* smooth, float* partial, float* max_vals, const int B, const int H, const int W,
	const int blocks_per_image, cudaStream_t stream)
{
	const dim3 block(kBaseTileW, kBaseTileH, 1);
	const dim3 grid(blocksFor(W, kBaseTileW), blocksFor(H, kBaseTileH), B);
	const size_t shared_bytes = (size_t)(kBaseRegionA + kBaseRegionB) * sizeof(float);
	launch_graph::launchKernel(stream, computeStructureTensorCUDA, grid, block, shared_bytes, image, image_indices,
		weights, out,
		smooth, partial, H, W);
	launch_graph::launchKernel(stream, reduceMaxTraceCUDA, B, kTraceThreads, kTraceThreads * sizeof(float), partial,
		max_vals,
		blocks_per_image);
}



}
