#pragma once
#include <memory>
#include <cuda_runtime.h>
#include <cooperative_groups.h>
#include <cub/block/block_scan.cuh>

#include "rasterizer/projection.cuh"
#include "rasterizer/kernels.h"

namespace tile_schedule
{
template <int SLOTS>
__device__ __forceinline__ SlotTarget slotTarget(const Targets<SLOTS>& targets, const unsigned int slot)
{
	SlotTarget target = {targets.range_offset[0], targets.order_out[0]};
	#pragma unroll
	for (int s = 1; s < SLOTS; ++s)
	{
		const bool here = slot == (unsigned int)s;
		target.range_offset = here ? targets.range_offset[s] : target.range_offset;
		target.order_out = here ? targets.order_out[s] : target.order_out;
	}
	return target;
}

inline Scratch& scratch()
{
	struct Owner {
		std::unique_ptr<unsigned int, decltype(&cudaFree)> storage{nullptr, &cudaFree};
		Scratch regions;

		Owner()
		{
			const size_t words = 2u * kMaxBatchViews * kBins + kCompletionWords;
			const size_t bytes = words * sizeof(unsigned int);
			unsigned int* p = nullptr;
			requireCuda(cudaMalloc(&p, bytes), "tile schedule scratch allocation");
			storage.reset(p);
			requireCuda(cudaMemset(p, 0, bytes), "tile schedule scratch initialization");
			regions = {p, p + kMaxBatchViews * kBins, p + 2u * kMaxBatchViews * kBins};
		}
	};
	static Owner owner;
	return owner.regions;
}

__device__ __forceinline__ unsigned int binOf(unsigned int w)
{
	if (w == 0u)
		return 0u;
	const int e = 31 - __clz((int)w);
	const int shift = e > kMantissaBits ? e - kMantissaBits : 0;
	const unsigned int m = (w >> shift) & (kMantissas - 1u);
	return (unsigned int)e * kMantissas + m;
}

__device__ __forceinline__ unsigned int binAt(int t, int range_offset, const uint2* __restrict__ ranges)
{
	const uint2 r = ranges[range_offset + t];
	return binOf(r.y - r.x);
}

__device__ __forceinline__ void histogramBlock(int n, const int range_offset, const uint2* __restrict__ ranges,
	unsigned int* __restrict__ bins)
{
	__shared__ unsigned int s_hist[kBins];
	for (unsigned int i = threadIdx.x; i < kBins; i += kThreads)
		s_hist[i] = 0u;
	__syncthreads();
	const int t = (int)(blockIdx.x * kThreads + threadIdx.x);
	if (t < n)
		atomicAdd(&s_hist[binAt(t, range_offset, ranges)], 1u);
	__syncthreads();
	for (unsigned int i = threadIdx.x; i < kBins; i += kThreads)
	{
		const unsigned int c = s_hist[i];
		if (c != 0u)
			atomicAdd(&bins[i], c);
	}
}

template <int SLOTS>
__global__ void __launch_bounds__(kThreads) histogramCUDA(int n, const Targets<SLOTS> targets,
	const uint2* __restrict__ ranges, unsigned int* __restrict__ bins)
{
	const unsigned int slot = blockIdx.y;
	histogramBlock(n, slotTarget(targets, slot).range_offset, ranges, bins + slot * kBins);
}

__device__ __forceinline__ void scatterBlock(int n, const int range_offset, unsigned int* const order_out,
	const uint2* __restrict__ ranges, unsigned int* __restrict__ bins, unsigned int* __restrict__ used,
	unsigned int* __restrict__ done)
{
	typedef cub::BlockScan<unsigned int, kThreads> BlockScan;
	constexpr int PER = (int)(kBins / kThreads);
	__shared__ typename BlockScan::TempStorage s_scan;
	__shared__ unsigned int s_off[kBins];
	__shared__ bool s_last;

	unsigned int v[PER];
	unsigned int excl[PER];
	#pragma unroll
	for (int j = 0; j < PER; ++j)
		v[j] = bins[kBins - 1u - (threadIdx.x * PER + j)];
	BlockScan(s_scan).ExclusiveSum(v, excl);
	#pragma unroll
	for (int j = 0; j < PER; ++j)
		s_off[kBins - 1u - (threadIdx.x * PER + j)] = excl[j];
	__syncthreads();

	const int t = (int)(blockIdx.x * kThreads + threadIdx.x);
	const bool valid = t < n;
	const unsigned int active = __ballot_sync(kFullMask, valid);
	if (valid)
	{
		const unsigned int b = binAt(t, range_offset, ranges);
		const unsigned int lane = threadIdx.x & (kMantissas - 1u);
		const unsigned int peers = __match_any_sync(active, b);
		const unsigned int leader = (unsigned int)__ffs((int)peers) - 1u;
		const unsigned int rank = (unsigned int)__popc(peers & ((1u << lane) - 1u));
		unsigned int base = 0u;
		if (lane == leader)
			base = atomicAdd(&used[b], (unsigned int)__popc(peers));
		base = __shfl_sync(peers, base, (int)leader);
		const unsigned int pos = s_off[b] + base + rank;
		order_out[pos] = (unsigned int)t;
	}

	__threadfence();
	__syncthreads();
	if (threadIdx.x == 0)
		s_last = atomicAdd(done, 1u) == gridDim.x - 1u;
	__syncthreads();
	if (s_last)
	{
		__threadfence();
		for (unsigned int i = threadIdx.x; i < kBins; i += kThreads)
		{
			bins[i] = 0u;
			used[i] = 0u;
		}
		if (threadIdx.x == 0)
			*done = 0u;
	}
}

template <int SLOTS>
__global__ void __launch_bounds__(kThreads) scatterCUDA(int n, const Targets<SLOTS> targets,
	const uint2* __restrict__ ranges, unsigned int* __restrict__ bins, unsigned int* __restrict__ used,
	unsigned int* __restrict__ done)
{
	const unsigned int slot = blockIdx.y;
	const SlotTarget target = slotTarget(targets, slot);
	scatterBlock(n, target.range_offset, target.order_out, ranges, bins + slot * kBins,
		used + slot * kBins, done + slot);
}
}
