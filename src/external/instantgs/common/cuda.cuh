#pragma once

#include "common/cuda.h"
#include "common/launch_graph.h"
#include <cooperative_groups.h>

namespace cg = cooperative_groups;

constexpr int kReadbackThreads = 32;

__device__ __forceinline__ int64_t linearThreadIndex64()
{
	return int64_t(blockIdx.x) * blockDim.x + threadIdx.x;
}

__device__ __forceinline__ float byteToNormalized(const uint8_t byte)
{
	constexpr float kByteNormalizedHigh = 0x1.010102p-8f;
	constexpr float kByteNormalizedLow = -0x1.fdfdfep-33f;
	const float value = static_cast<float>(byte);
	return __fmaf_rn(value, kByteNormalizedHigh, __fmul_rn(value, kByteNormalizedLow));
}

__device__ __forceinline__ uint32_t divide(const uint32_t x, const Divisor by, uint32_t& remainder)
{
	const uint32_t q = __umulhi(x, by.reciprocal), r = x - q * by.d;
	remainder = r >= by.d ? r - by.d : r;
	return q + (r >= by.d);
}
__device__ __forceinline__ uint32_t divide(const uint32_t x, const Divisor by) { uint32_t r; return divide(x, by, r); }
__device__ __forceinline__ int divide(const int x, const Divisor by, int& remainder)
{
	return (int)divide((uint32_t)x, by, reinterpret_cast<uint32_t&>(remainder));
}
__device__ __forceinline__ int divide(const int x, const Divisor by) { return (int)divide((uint32_t)x, by); }

constexpr unsigned int kFullMask = 0xffffffffu;

__device__ __forceinline__ unsigned int clampedCount(const unsigned int* count, const unsigned int capacity)
{
	const unsigned int observed = *count;
	return observed < capacity ? observed : capacity;
}

__device__ __forceinline__ void prefetchL2(const void* line)
{
	asm volatile("prefetch.global.L2 [%0];" :: "l"(line));
}

template <typename T, int WIDTH = 32>
__device__ __forceinline__ T warpInclusiveSum(const T value, const int lane)
{
	T inclusive = value;
	#pragma unroll
	for (int d = 1; d < WIDTH; d <<= 1)
	{
		const T up = __shfl_up_sync(kFullMask, inclusive, d);
		if (lane >= d)
			inclusive += up;
	}
	return inclusive;
}

__device__ __forceinline__ float warpMaxNonNegative(const unsigned int mask, const float value)
{
	return __uint_as_float(__reduce_max_sync(mask, __float_as_uint(value)));
}

__device__ __forceinline__ float warpMaxAbsLive(const float value, const bool live)
{
	return __uint_as_float(__reduce_max_sync(kFullMask, live ? __float_as_uint(fabsf(value)) : 0u));
}

namespace launch_graph {

template <typename... P, typename... A>
void launchKernel(cudaStream_t stream, void (*kernel)(P...), const dim3 grid, const dim3 block, const unsigned int smem,
	A&&... a)
{
	kernel<<<grid, block, smem, stream>>>(std::forward<A>(a)...);
	requireCuda(cudaGetLastError(), "kernel launch");
}

template <typename... P, typename... A>
void launchOrRecord(cudaStream_t stream, List* record, void (*kernel)(P...), const dim3 grid, const dim3 block,
	const unsigned int smem,
	A&&... a)
{
	if (record != nullptr)
	{
		record->add(kernel, grid, block, smem, std::forward<A>(a)...);
		return;
	}
	launchKernel(stream, kernel, grid, block, smem, std::forward<A>(a)...);
}

}
