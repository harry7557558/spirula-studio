#pragma once

namespace prune_select
{
constexpr int kThreads = 256;
constexpr int kGaussiansPerBlock = 8192;

struct GaussianInterval { long long begin, end; };

__device__ __forceinline__ GaussianInterval pruneGaussianInterval(const int gaussian_count)
{
	const long long begin = (long long)blockIdx.x * kGaussiansPerBlock;
	return {begin, min(begin + kGaussiansPerBlock, (long long)gaussian_count)};
}
constexpr int kLeadingDigitBits = 11;
constexpr int kDigits = 3;
constexpr int kKeyBits = sizeof(unsigned int) * 8;
constexpr int kLastDigit = kDigits - 1;
constexpr int bits(int digit)
{
	return digit == kLastDigit ? kKeyBits - kLastDigit * kLeadingDigitBits : kLeadingDigitBits;
}
constexpr int bins(int digit) { return 1 << bits(digit); }
constexpr int shift(int digit)
{
	return digit == kLastDigit ? 0 : kKeyBits - (digit + 1) * kLeadingDigitBits;
}
constexpr int histogram(int digit) { return digit * bins(0); }
constexpr int kCut = histogram(kLastDigit) + bins(kLastDigit);
constexpr int kTies = kCut + 3;
constexpr unsigned int kSignBit = 1u << (kKeyBits - 1);
constexpr unsigned int kInfBin = ((0xffu << kFloatExponentShift) | kSignBit) >> shift(0);

__device__ __forceinline__ unsigned int orderedBits(const float key)
{
	const unsigned int u = __float_as_uint(key);
	return (u & kSignBit) ? ~u : (u | kSignBit);
}

template <int BINS>
__device__ __forceinline__ void findBin(const unsigned int* __restrict__ hist, const int need, unsigned int& bin,
	int& rank, unsigned int& count)
{
	using Scan = cub::BlockScan<int, kThreads>;
	__shared__ typename Scan::TempStorage scan;
	__shared__ unsigned int found[3];
	constexpr int kPer = BINS / kThreads;
	const int first = (int)threadIdx.x * kPer;
	int local = 0;
	#pragma unroll
	for (int b = 0; b < kPer; ++b)
		local += (int)hist[first + b];
	int before;
	Scan(scan).ExclusiveSum(local, before);
	if (before < need && need <= before + local)
	{
		for (int b = 0; b < kPer; ++b)
		{
			const int c = (int)hist[first + b];
			if (need <= before + c)
			{
				found[0] = (unsigned int)(first + b);
				found[1] = (unsigned int)(need - before);
				found[2] = (unsigned int)c;
				break;
			}
			before += c;
		}
	}
	__syncthreads();
	bin = found[0];
	rank = (int)found[1];
	count = found[2];
	__syncthreads();
}

template <int DEPTH>
__device__ __forceinline__ bool cutPrefix(const unsigned int* __restrict__ ws, const int P, const int max_remove,
	unsigned int& prefix, int& rank, unsigned int& count)
{
	const int m = min(max_remove, P - (int)ws[kInfBin] - 1);
	if (m <= 0)
		return false;
	prefix = 0u;
	rank = m;
	#pragma unroll
	for (int d = 0; d < DEPTH; ++d)
	{
		unsigned int bin;
		if (d != kLastDigit)
			findBin<bins(0)>(ws + histogram(d), rank, bin, rank, count);
		else
			findBin<bins(kLastDigit)>(ws + histogram(d), rank, bin, rank, count);
		prefix = (prefix << bits(d)) | bin;
	}
	return true;
}

__device__ __forceinline__ void countBin(unsigned int* hist, const bool valid, const unsigned int bin)
{
	const unsigned int peers = __match_any_sync(0xffffffffu, valid ? bin : 0xffffffffu);
	if (valid && ((int)threadIdx.x & 31) == __ffs(peers) - 1)
		atomicAdd(&hist[bin], (unsigned int)__popc(peers));
}

template <int BINS>
__device__ __forceinline__ void flushBins(const unsigned int* hist, unsigned int* __restrict__ out)
{
	__syncthreads();
	for (int b = threadIdx.x; b < BINS; b += kThreads)
		if (hist[b] != 0u)
			atomicAdd(&out[b], hist[b]);
}

template <typename Key>
__global__ void __launch_bounds__(kThreads) keysCUDA(const int P, const Key key, float* __restrict__ keys,
	unsigned int* __restrict__ ws)
{
	__shared__ unsigned int hist[bins(0)];
	for (int b = threadIdx.x; b < bins(0); b += kThreads)
		hist[b] = 0u;
	__syncthreads();
	const auto [begin, end] = pruneGaussianInterval(P);
	for (long long i = begin + threadIdx.x; i - (long long)threadIdx.x < end; i += kThreads)
	{
		const bool valid = i < end;
		const float k = valid ? key((int)i) : 0.0f;
		if (valid)
			keys[i] = k;
		countBin(hist, valid, orderedBits(k) >> shift(0));
	}
	flushBins<bins(0)>(hist, ws + histogram(0));
}

template <int DEPTH>
__global__ void __launch_bounds__(kThreads) digitCUDA(const int P, const int max_remove,
	const float* __restrict__ keys, unsigned int* __restrict__ ws)
{
	constexpr int kBins = bins(DEPTH);
	__shared__ unsigned int hist[kBins];
	unsigned int prefix, count;
	int rank;
	if (!cutPrefix<DEPTH>(ws, P, max_remove, prefix, rank, count))
		return;
	for (int b = threadIdx.x; b < kBins; b += kThreads)
		hist[b] = 0u;
	__syncthreads();
	const auto [begin, end] = pruneGaussianInterval(P);
	for (long long i = begin + threadIdx.x; i - (long long)threadIdx.x < end; i += kThreads)
	{
		const unsigned int u = i < end ? orderedBits(keys[i]) : 0u;
		const bool valid = i < end && (u >> shift(DEPTH - 1)) == prefix;
		countBin(hist, valid, (u >> shift(DEPTH)) & (unsigned int)(kBins - 1));
	}
	flushBins<kBins>(hist, ws + histogram(DEPTH));
}

__global__ void __launch_bounds__(kThreads) markCUDA(const int P, const int max_remove,
	const float* __restrict__ keys, unsigned int* __restrict__ ws, bool* __restrict__ prune_mask)
{
	__shared__ unsigned int ties;
	unsigned int cut, count;
	int rank;
	const bool any = cutPrefix<kDigits>(ws, P, max_remove, cut, rank, count);
	if (blockIdx.x == 0 && threadIdx.x == 0)
	{
		ws[kCut + 1] = any ? (unsigned int)rank : 0u;
		if (any)
		{
			ws[kCut] = cut;
			ws[kCut + 2] = count;
		}
	}
	if (!any)
		return;
	if (threadIdx.x == 0)
		ties = 0u;
	__syncthreads();
	const bool all = (unsigned int)rank == count;
	const auto [begin, end] = pruneGaussianInterval(P);
	unsigned int equal = 0u;
	for (long long i = begin + threadIdx.x; i < end; i += kThreads)
	{
		const unsigned int u = orderedBits(keys[i]);
		if (u < cut || (all && u == cut))
			prune_mask[i] = true;
		equal += u == cut;
	}
	if (equal != 0u)
		atomicAdd(&ties, equal);
	__syncthreads();
	if (threadIdx.x == 0)
		ws[kTies + blockIdx.x] = ties;
}

__global__ void __launch_bounds__(kThreads) tiesCUDA(const int P, const float* __restrict__ keys,
	const unsigned int* __restrict__ ws, bool* __restrict__ prune_mask)
{
	const unsigned int take = ws[kCut + 1];
	if (take == 0)
		return;
	const unsigned int count = ws[kCut + 2];
	if (take == count || ws[kTies + blockIdx.x] == 0u)
		return;
	const unsigned int cut = ws[kCut];
	using Scan = cub::BlockScan<int, kThreads>;
	using Reduce = cub::BlockReduce<int, kThreads>;
	__shared__ union { typename Scan::TempStorage scan; typename Reduce::TempStorage reduce; } temp;
	__shared__ int before;
	int earlier = 0;
	for (int b = threadIdx.x; b < (int)blockIdx.x; b += kThreads)
		earlier += (int)ws[kTies + b];
	earlier = Reduce(temp.reduce).Sum(earlier);
	if (threadIdx.x == 0)
		before = earlier;
	__syncthreads();
	int rank = before;
	const auto [begin, end] = pruneGaussianInterval(P);
	for (long long base = begin; base < end; base += kThreads)
	{
		const long long i = base + threadIdx.x;
		const int equal = (i < end && orderedBits(keys[i]) == cut) ? 1 : 0;
		int offset, total;
		__syncthreads();
		Scan(temp.scan).ExclusiveSum(equal, offset, total);
		if (equal)
		{
			// Morton neighbours share scores. Round cumulative quotas to spread exactly 'take' drops.
			const auto quota = (unsigned long long)(rank + offset) * take + count / 2;
			if (quota % count >= count - take)
				prune_mask[i] = true;
		}
		rank += total;
	}
}

inline long long statsOffset(const int P)
{
	return ((long long)P + 31) / 32 * 32;
}

inline long long workspaceWords(const int P)
{
	return statsOffset(P) + kTies + blocksFor(P, kGaussiansPerBlock);
}

template <typename Key>
void select(const int P, const int max_remove, const Key& key, unsigned int* ws, bool* prune_mask,
	const cudaStream_t stream)
{
	const unsigned int blocks = (unsigned int)blocksFor(P, kGaussiansPerBlock);
	float* const keys = reinterpret_cast<float*>(ws);
	ws += statsOffset(P);
	requireCuda(cudaMemsetAsync(ws, 0, (size_t)kCut * sizeof(unsigned int), stream), "optimizer prune workspace clear");
	launch_graph::launchKernel(stream, keysCUDA<Key>, blocks, kThreads, 0, P, key, keys, ws);
	launch_graph::launchKernel(stream, digitCUDA<1>, blocks, kThreads, 0, P, max_remove, keys, ws);
	launch_graph::launchKernel(stream, digitCUDA<2>, blocks, kThreads, 0, P, max_remove, keys, ws);
	launch_graph::launchKernel(stream, markCUDA, blocks, kThreads, 0, P, max_remove, keys, ws, prune_mask);
	launch_graph::launchKernel(stream, tiesCUDA, blocks, kThreads, 0, P, keys, ws, prune_mask);
}

template <typename Key>
void loadKernels()
{
	::loadKernels("prune selection kernel load", keysCUDA<Key>, digitCUDA<1>, digitCUDA<2>, markCUDA, tiesCUDA);
}
}
