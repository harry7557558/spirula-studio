#include "common/radix_sort.h"
#include <algorithm>
#include <cuda_runtime.h>
#include <cub/agent/agent_radix_sort_histogram.cuh>
#include <cub/agent/agent_radix_sort_onesweep.cuh>

#include "common/cuda.cuh"

namespace radix_sort {

using PortionOffsetT = int;
struct SortPolicy
{
	using HistogramPolicy = cub::AgentRadixSortHistogramPolicy<256, 16, 1, KeyT, kRadixBits>;
	static constexpr int RANK_NUM_PARTS = 1;
	static constexpr cub::RadixRankAlgorithm RANK_ALGORITHM = cub::RADIX_RANK_MATCH_EARLY_COUNTS_ANY;
	static constexpr cub::BlockScanAlgorithm SCAN_ALGORITHM = cub::BLOCK_SCAN_RAKING_MEMOIZE;
	static constexpr cub::RadixSortStoreAlgorithm STORE_ALGORITHM = cub::RADIX_SORT_STORE_DIRECT;
};
using HistogramPolicy = SortPolicy::HistogramPolicy;
using HistogramAgent = cub::AgentRadixSortHistogram<HistogramPolicy, false, KeyT, OffsetT>;

constexpr int kOnesweepBlockThreads = kRadixDigits;
struct FixedTileScaling
{
	enum { BLOCK_THREADS = kOnesweepBlockThreads, ITEMS_PER_THREAD = kTileItems / kOnesweepBlockThreads };
};
using OnesweepAgent = cub::AgentRadixSortOnesweep<cub::AgentRadixSortOnesweepPolicy<kOnesweepBlockThreads,
	FixedTileScaling::ITEMS_PER_THREAD, KeyT, SortPolicy::RANK_NUM_PARTS, SortPolicy::RANK_ALGORITHM,
	SortPolicy::SCAN_ALGORITHM, SortPolicy::STORE_ALGORITHM, kRadixBits, FixedTileScaling>,
	false, KeyT, cub::NullType, OffsetT, PortionOffsetT>;
static_assert(kTileItems == OnesweepAgent::TILE_ITEMS, "radix_sort.h: tile items of the onesweep agent");
constexpr int kHistogramBlockThreads = HistogramPolicy::BLOCK_THREADS;

constexpr int kLookbackTagMask = 0x60000000;
constexpr int kLookbackTagLow = 0x20000000;
constexpr int kLookbackValueMask = kLookbackTagLow - 1;
static_assert(kMaxItems < (unsigned int)kLookbackTagLow, "lookback values must stay below the tag bits");

constexpr int kHistogramWarps = kHistogramBlockThreads / 32;
constexpr int kHistogramDigitsPerLane = kRadixDigits / 32;
static_assert(kHistogramBlockThreads % 32 == 0 && kHistogramDigitsPerLane == 8,
	"the last-block prefix scan assumes 8-bit digits (8 digits per lane)");

template <typename AgentT>
__device__ __forceinline__ void histogramTwoTiles(AgentT& agent, const OffsetT n,
	typename AgentT::bit_ordered_type (&keys)[2][AgentT::ITEMS_PER_THREAD])
{
	agent.Init();
	__syncthreads();
	const OffsetT stride = (OffsetT)AgentT::TILE_ITEMS * (OffsetT)gridDim.x;
	for (OffsetT offset = (OffsetT)blockIdx.x * AgentT::TILE_ITEMS; offset < n; offset += stride)
	{
		const bool next = offset + stride < n;
		if (next)
			agent.LoadTileKeys(offset + stride, keys[1]);
		agent.AccumulateSharedHistograms(offset, keys[0]);
		if (next)
		{
			#pragma unroll
			for (int u = 0; u < AgentT::ITEMS_PER_THREAD; ++u)
				keys[0][u] = keys[1][u];
		}
	}
	__syncthreads();
	agent.AccumulateGlobalHistograms();
	__syncthreads();
}

__global__ void __launch_bounds__(kHistogramBlockThreads)
histogramKernel(OffsetT* d_bins, const KeyT* d_keys, const unsigned int* d_count, unsigned int cap,
	int begin_bit, int end_bit, unsigned int* d_done, int num_passes, AtomicOffsetT* d_lookback,
	unsigned int lookback_stride, unsigned int* d_state)
{
	__shared__ typename HistogramAgent::TempStorage temp;
	__shared__ bool last_block;
	const OffsetT n = (OffsetT)clampedCount(d_count, cap);
	HistogramAgent agent(temp, d_bins, d_keys, n, begin_bit, end_bit);
	typename HistogramAgent::bit_ordered_type keys[2][HistogramAgent::ITEMS_PER_THREAD];
	if ((OffsetT)blockIdx.x * HistogramAgent::TILE_ITEMS < n)
		agent.LoadTileKeys((OffsetT)blockIdx.x * HistogramAgent::TILE_ITEMS, keys[0]);
	const unsigned int rows = ((unsigned int)n + kTileItems - 1u) / kTileItems;
	const unsigned int last_rows = __ldcg(d_state + kStateRows);
	const unsigned int clean = __ldcg(d_state + kStateClean);
	const unsigned int lo = rows < last_rows ? rows : clean;
	const unsigned int hi = rows < last_rows ? last_rows : rows;
	if (lo < hi)
	{
		const unsigned int words = (hi - lo) * kRadixDigits;
		for (int pass = 0; pass < num_passes; ++pass)
		{
			const size_t lookback_offset = (size_t)pass * lookback_stride + (size_t)lo * kRadixDigits;
			AtomicOffsetT* const row = d_lookback + lookback_offset;
			for (unsigned int i = blockIdx.x * kHistogramBlockThreads + threadIdx.x; i < words;
					i += gridDim.x * kHistogramBlockThreads)
				row[i] = 0;
		}
	}
	histogramTwoTiles(agent, n, keys);
	__threadfence();
	__syncthreads();
	if (threadIdx.x == 0)
		last_block = atomicAdd(d_done, 1u) == gridDim.x - 1u;
	__syncthreads();
	if (!last_block)
		return;
	__threadfence();
	if (threadIdx.x == 0)
	{
		d_state[kStateEpoch] ^= 1u;
		d_state[kStateRows] = rows;
		d_state[kStateClean] = clean > rows ? clean : rows;
	}
	const int lane = threadIdx.x & 31;
	for (int pass = threadIdx.x >> 5; pass < num_passes; pass += kHistogramWarps)
	{
		int4* const lane_bins = reinterpret_cast<int4*>(d_bins + pass * kRadixDigits) + 2 * lane;
		const int4 lo = __ldcg(lane_bins);
		const int4 hi = __ldcg(lane_bins + 1);
		const OffsetT lane_total = lo.x + lo.y + lo.z + lo.w + hi.x + hi.y + hi.z + hi.w;
		const OffsetT inclusive = warpInclusiveSum(lane_total, lane);
		int4 out_lo, out_hi;
		OffsetT run = inclusive - lane_total;
		out_lo.x = run; run += lo.x;
		out_lo.y = run; run += lo.y;
		out_lo.z = run; run += lo.z;
		out_lo.w = run; run += lo.w;
		out_hi.x = run; run += hi.x;
		out_hi.y = run; run += hi.y;
		out_hi.z = run; run += hi.z;
		out_hi.w = run;
		lane_bins[0] = out_lo;
		lane_bins[1] = out_hi;
	}
}

constexpr int kFirstPassItems = 15;
constexpr int kFirstPassTile = kFirstPassItems * kOnesweepBlockThreads;
struct OrderFreeFirstPassShared
{
	KeyT keys[kFirstPassTile];
	int slots[kRadixDigits];
	int shift[kRadixDigits];
	int warp_total[kOnesweepBlockThreads / 32];
};
__global__ void __launch_bounds__(kOnesweepBlockThreads)
orderFreeFirstPassKernel(OffsetT* d_cursors, KeyT* d_keys_out, const KeyT* d_keys_in,
	const unsigned int* d_count, unsigned int cap, int current_bit, int num_bits)
{
	__shared__ OrderFreeFirstPassShared sh;
	const PortionOffsetT n = (PortionOffsetT)clampedCount(d_count, cap);
	const unsigned int mask = (1u << num_bits) - 1u;
	const int lane = threadIdx.x & 31, warp = threadIdx.x >> 5;
	for (long long tile = blockIdx.x; tile * kFirstPassTile < (long long)n; tile += gridDim.x)
	{
		const PortionOffsetT tile_offset = (PortionOffsetT)(tile * kFirstPassTile);
		const int members = min(kFirstPassTile, n - tile_offset);
		KeyT keys[kFirstPassItems];
		#pragma unroll
		for (int u = 0; u < kFirstPassItems; ++u)
		{
			const int at = u * kOnesweepBlockThreads + (int)threadIdx.x;
			keys[u] = at < members ? d_keys_in[tile_offset + at] : KeyT(0);
		}
		sh.slots[threadIdx.x] = 0;
		__syncthreads();
		#pragma unroll
		for (int u = 0; u < kFirstPassItems; ++u)
			if (u * kOnesweepBlockThreads + (int)threadIdx.x < members)
				atomicAdd(sh.slots + ((unsigned int)(keys[u] >> current_bit) & mask), 1);
		__syncthreads();
		const int mine = sh.slots[threadIdx.x];
		const int first_out = mine != 0 ? atomicAdd(d_cursors + threadIdx.x, mine) : 0;
		const int inclusive = warpInclusiveSum(mine, lane);
		if (lane == 31)
			sh.warp_total[warp] = inclusive;
		__syncthreads();
		constexpr int kWarps = kOnesweepBlockThreads / 32;
		const int warp_total = lane < kWarps ? sh.warp_total[lane] : 0;
		const int through = warpInclusiveSum<int, kWarps>(warp_total, lane);
		const int first_local = __shfl_sync(kFullMask, through - warp_total, warp) + inclusive - mine;
		sh.slots[threadIdx.x] = first_local;
		sh.shift[threadIdx.x] = first_out - first_local;
		__syncthreads();
		#pragma unroll
		for (int u = 0; u < kFirstPassItems; ++u)
			if (u * kOnesweepBlockThreads + (int)threadIdx.x < members)
				sh.keys[atomicAdd(sh.slots + ((unsigned int)(keys[u] >> current_bit) & mask), 1)] = keys[u];
		__syncthreads();
		#pragma unroll
		for (int u = 0; u < kFirstPassItems; ++u)
		{
			const int at = u * kOnesweepBlockThreads + (int)threadIdx.x;
			if (at < members)
			{
				const KeyT key = sh.keys[at];
				d_keys_out[at + sh.shift[(unsigned int)(key >> current_bit) & mask]] = key;
			}
		}
		__syncthreads();
	}
}

template <int TAG, typename AgentT>
__device__ __forceinline__ void lookbackPartial(AgentT& agent, int (&bins)[AgentT::BINS_PER_THREAD])
{
	static_assert((int)AgentT::LOOKBACK_PARTIAL_MASK == kLookbackTagMask - kLookbackTagLow, "CUB's partial flag");
	int tagged[AgentT::BINS_PER_THREAD];
	#pragma unroll
	for (int u = 0; u < AgentT::BINS_PER_THREAD; ++u)
		tagged[u] = bins[u] | (TAG & kLookbackTagLow);
	agent.LookbackPartial(tagged);
}

template <typename AgentT, int TAG>
struct PersistentCounts
{
	AgentT& agent;
	int (&bins)[AgentT::BINS_PER_THREAD];
	__device__ __forceinline__ PersistentCounts(AgentT& a, int (&b)[AgentT::BINS_PER_THREAD]) : agent(a), bins(b) {}
	__device__ __forceinline__ void operator()(int (&other_bins)[AgentT::BINS_PER_THREAD])
	{
		#pragma unroll
		for (int u = 0; u < AgentT::BINS_PER_THREAD; ++u)
			bins[u] = other_bins[u];
		lookbackPartial<TAG>(agent, bins);
	}
};

constexpr int kLookbackWindow = 4;
template <int TAG, typename AgentT>
__device__ __forceinline__ void lookbackGlobal(AgentT& agent, int (&bins)[AgentT::BINS_PER_THREAD])
{
	#pragma unroll
	for (int u = 0; u < AgentT::BINS_PER_THREAD; ++u)
	{
		const int bin = agent.ThreadBin(u);
		int inc_sum = bins[u];
		bool done = agent.block_idx == 0;
		for (int j = agent.block_idx - 1; !done; j -= kLookbackWindow)
		{
			int value[kLookbackWindow];
			#pragma unroll
			for (int w = 0; w < kLookbackWindow; ++w)
				value[w] = j - w >= 0
					? cub::ThreadLoad<cub::LOAD_VOLATILE>(agent.d_lookback + (j - w) * kRadixDigits + bin) : 0;
			#pragma unroll
			for (int w = 0; w < kLookbackWindow; ++w)
			{
				if (done)
					continue;
				int v = value[w];
				while ((v & kLookbackTagMask) != TAG)
				{
					__threadfence_block();
					v = cub::ThreadLoad<cub::LOAD_VOLATILE>(agent.d_lookback + (j - w) * kRadixDigits + bin);
				}
				inc_sum += v & kLookbackValueMask;
				done = (v & AgentT::LOOKBACK_GLOBAL_MASK) != 0 || j - w == 0;
			}
		}
		cub::ThreadStore<cub::STORE_VOLATILE>(agent.d_lookback + agent.block_idx * kRadixDigits + bin,
			inc_sum | (int)AgentT::LOOKBACK_GLOBAL_MASK | TAG);
		agent.s.global_offsets[bin] += inc_sum - bins[u];
	}
}

template <typename AgentT, int TAG, bool UNIFORM_TEST>
__device__ __forceinline__ void processTile(AgentT& agent, int& shared_common_digit)
{
	typedef typename AgentT::bit_ordered_type UnsignedBits;
	typedef typename AgentT::Twiddle Twiddle;
	constexpr int ITEMS = AgentT::ITEMS_PER_THREAD;
	constexpr int BINS = AgentT::BINS_PER_THREAD;
	constexpr int TILE = AgentT::TILE_ITEMS;
	const OffsetT tile_offset = agent.block_idx * TILE;

	UnsignedBits keys[ITEMS];
	agent.LoadKeys(tile_offset, keys);

	int bins[BINS];
	bool uniform = false;
	if constexpr (UNIFORM_TEST)
	{
		const int first_digit = agent.Digit(keys[0]);
		bool same = true;
		#pragma unroll
		for (int u = 1; u < ITEMS; ++u)
			same = same && (agent.Digit(keys[u]) == first_digit);
		if (threadIdx.x == 0)
			shared_common_digit = first_digit;
		__syncthreads();
		same = same && (first_digit == shared_common_digit);
		uniform = agent.full_block && __syncthreads_and(same);
	}
	if (uniform)
	{
		const int common_bin = shared_common_digit;
		int offsets[BINS];
		#pragma unroll
		for (int u = 0; u < BINS; ++u)
		{
			const int bin = agent.ThreadBin(u);
			bins[u] = (bin == common_bin) ? TILE : 0;
			offsets[u] = (bin > common_bin) ? TILE : 0;
		}
		lookbackPartial<TAG>(agent, bins);
		agent.LoadBinsToOffsetsGlobal(offsets);
		lookbackGlobal<TAG>(agent, bins);
		agent.UpdateBinsGlobal(bins, offsets);
		__syncthreads();
		const OffsetT global_offset = agent.s.global_offsets[common_bin];
		#pragma unroll
		for (int u = 0; u < ITEMS; ++u)
			keys[u] = Twiddle::Out(keys[u]);
		cub::StoreDirectWarpStriped(threadIdx.x, agent.d_keys_out + global_offset, keys);
		return;
	}

	int ranks[ITEMS];
	int exclusive_digit_prefix[BINS];
	typename AgentT::BlockRadixRankT(agent.s.rank_temp_storage).RankKeys(
		keys, ranks, agent.digit_extractor(), exclusive_digit_prefix, PersistentCounts<AgentT, TAG>(agent, bins));
	__syncthreads();
	agent.ScatterKeysShared(keys, ranks);
	agent.LoadBinsToOffsetsGlobal(exclusive_digit_prefix);
	lookbackGlobal<TAG>(agent, bins);
	agent.UpdateBinsGlobal(bins, exclusive_digit_prefix);
	__syncthreads();
	agent.ScatterKeysGlobal();
#if CUB_VERSION >= 200800
	agent.GatherScatterValues(ranks, ::cuda::std::bool_constant<AgentT::KEYS_ONLY>());
#else
	agent.GatherScatterValues(ranks, cub::Int2Type<AgentT::KEYS_ONLY>());
#endif
}

template <typename AgentT, int TAG, bool UNIFORM_TEST>
__device__ __forceinline__ void onesweepTiles(typename AgentT::TempStorage& temp, int& shared_common_digit,
	AtomicOffsetT* tile_slot, AtomicOffsetT* d_lookback, const OffsetT* d_bins_in,
	KeyT* d_keys_out, const KeyT* d_keys_in, PortionOffsetT n, int current_bit, int num_bits)
{
	for (;;)
	{
		AgentT agent(temp, d_lookback, tile_slot, nullptr, d_bins_in, d_keys_out, d_keys_in,
			nullptr, nullptr, n, current_bit, num_bits);
		if ((long long)agent.block_idx * (long long)AgentT::TILE_ITEMS >= (long long)n)
			break;
		processTile<AgentT, TAG, UNIFORM_TEST>(agent, shared_common_digit);
		__syncthreads();
		if (threadIdx.x == 0)
			*tile_slot = agent.block_idx + (AtomicOffsetT)gridDim.x;
	}
}

template <typename AgentT, bool UNIFORM_TEST>
__device__ __forceinline__ void onesweepTagged(typename AgentT::TempStorage& temp, int& shared_common_digit,
	AtomicOffsetT* tile_slot, AtomicOffsetT* d_lookback, const OffsetT* d_bins_in,
	KeyT* d_keys_out, const KeyT* d_keys_in, PortionOffsetT n, int current_bit, int num_bits, bool odd)
{
	if (odd)
		onesweepTiles<AgentT, kLookbackTagMask, UNIFORM_TEST>(temp, shared_common_digit, tile_slot, d_lookback,
			d_bins_in, d_keys_out, d_keys_in, n, current_bit, num_bits);
	else
		onesweepTiles<AgentT, kLookbackTagMask - kLookbackTagLow, UNIFORM_TEST>(temp, shared_common_digit, tile_slot,
			d_lookback, d_bins_in, d_keys_out, d_keys_in, n, current_bit, num_bits);
}

template <bool UNIFORM_TEST>
__global__ void __launch_bounds__(kOnesweepBlockThreads)
onesweepKernel(AtomicOffsetT* d_lookback, const OffsetT* d_bins_in, KeyT* d_keys_out, const KeyT* d_keys_in,
	const unsigned int* d_count, unsigned int cap, int current_bit, int num_bits, const unsigned int* d_state)
{
	__shared__ OnesweepAgent::TempStorage temp;
	__shared__ int shared_common_digit;
	__shared__ AtomicOffsetT tile_slot;
	if (threadIdx.x == 0)
		tile_slot = (AtomicOffsetT)blockIdx.x;
	const PortionOffsetT n = (PortionOffsetT)clampedCount(d_count, cap);
	const bool odd = (__ldg(d_state + kStateEpoch) & 1u) != 0u;
	onesweepTagged<OnesweepAgent, UNIFORM_TEST>(temp, shared_common_digit, &tile_slot,
		d_lookback, d_bins_in, d_keys_out, d_keys_in, n, current_bit, num_bits, odd);
}

static int deviceSmCount()
{
	static const int sms = multiprocessorCount();
	return sms;
}

template <bool STABLE>
static int onesweepGrid()
{
	static const int grid = residentGrid(onesweepKernel<STABLE>, kOnesweepBlockThreads, "radix sort occupancy");
	return grid;
}

static int orderFreeFirstPassGrid()
{
	static const int grid = residentGrid(orderFreeFirstPassKernel, kOnesweepBlockThreads, "radix sort occupancy");
	return grid;
}

static int histogramGrid(unsigned int cap)
{
	const size_t tiles = ((size_t)cap + HistogramAgent::TILE_ITEMS - 1) / HistogramAgent::TILE_ITEMS;
	return (int)std::max<size_t>(1, std::min<size_t>(tiles, (size_t)deviceSmCount()));
}

template <bool STABLE, class Launch>
static void sortKeysWith(Launch&& launch, const SortScratch& scratch,
	const KeyT* d_keys_in, KeyT* d_keys_out, KeyT* d_keys_spare,
	unsigned int cap, const unsigned int* d_count, int begin_bit, int end_bit)
{
	const auto& [L, storage, num_passes] = scratch;
	const auto [d_bins, d_lookback, d_done, d_state] = storage;
	const size_t blocks = onesweepBlocks(cap);
	const int grid = (int)std::min<size_t>(blocks, (size_t)onesweepGrid<STABLE>());

	launch(histogramKernel, dim3(histogramGrid(cap)), dim3(kHistogramBlockThreads), 0u,
		d_bins, d_keys_in, d_count, cap, begin_bit, end_bit, d_done, num_passes, d_lookback,
		(unsigned int)(L.lookback_bytes / sizeof(AtomicOffsetT)), d_state);

	const KeyT* kin = d_keys_in;
	for (int pass = 0, bit = begin_bit; bit < end_bit; bit += kRadixBits, ++pass)
	{
		const int num_bits = std::min(end_bit - bit, kRadixBits);
		const bool to_out = (((num_passes - 1 - pass) % 2) == 0);
		KeyT* kout = to_out ? d_keys_out : d_keys_spare;
		AtomicOffsetT* pass_lookback = reinterpret_cast<AtomicOffsetT*>(
			reinterpret_cast<char*>(d_lookback) + (size_t)pass * L.lookback_bytes);
		if (!STABLE && pass == 0)
			launch(orderFreeFirstPassKernel,
				dim3((int)std::min<size_t>(((size_t)cap + kFirstPassTile - 1) / kFirstPassTile,
					(size_t)orderFreeFirstPassGrid())),
				dim3(kOnesweepBlockThreads), 0u, d_bins, kout, kin, d_count, cap, bit, num_bits);
		else
			launch(onesweepKernel<STABLE>, dim3(grid), dim3(kOnesweepBlockThreads), 0u,
				pass_lookback, d_bins + (size_t)pass * kRadixDigits, kout, kin, d_count, cap, bit, num_bits, d_state);
		kin = kout;
	}
}

void record(launch_graph::List& list, const SortScratch& scratch, const KeyT* d_keys_in, KeyT* d_keys_out,
	KeyT* d_keys_spare, unsigned int cap, const unsigned int* d_count, int begin_bit, int end_bit)
{
	sortKeysWith<false>(launch_graph::Recorder{list}, scratch, d_keys_in, d_keys_out, d_keys_spare, cap,
		d_count, begin_bit, end_bit);
}

void sortKeys(void* d_temp, Scratch scratch, const KeyT* d_keys_in, KeyT* d_keys_out, KeyT* d_keys_spare,
	unsigned int cap, const unsigned int* d_count, int begin_bit, int end_bit, cudaStream_t stream)
{
	const auto scratch_layout = bindScratch(d_temp, cap, begin_bit, end_bit);
	const ClearPlan plan = clearPlan(scratch_layout);
	const size_t words = scratch == Scratch::Fresh ? plan.lookback_offset_words : plan.head_words;
	requireCuda(cudaMemsetAsync(plan.base, 0, sizeof(unsigned int) * words, stream), "device-count sort clear");
	sortKeysWith<true>([stream](auto kernel, dim3 grid, dim3 block, unsigned int smem, auto... args)
		{ launch_graph::launchKernel(stream, kernel, grid, block, smem, args...); },
		scratch_layout, d_keys_in, d_keys_out, d_keys_spare, cap, d_count, begin_bit, end_bit);
}

void loadRecordKernels()
{
	loadKernels("radix sort kernel load", histogramKernel, orderFreeFirstPassKernel, onesweepKernel<false>);
}

void loadSortKeysKernels()
{
	loadKernels("radix sort kernel load", histogramKernel, onesweepKernel<true>);
}



}
