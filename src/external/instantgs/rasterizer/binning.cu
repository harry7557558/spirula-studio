#include "rasterizer/buffers.h"

#include "common/cuda.cuh"
#include "rasterizer/pairs.h"
#include "rasterizer/projection.cuh"
#include "rasterizer/tile_schedule.cuh"
#include "rasterizer/tile_walk.cuh"

#include <algorithm>
#include <cstddef>
#include <cub/block/block_scan.cuh>
#include <cub/device/device_scan.cuh>
#include <device_launch_parameters.h>

using pair_capacity::ReadbackSlot;

constexpr int kDuplicateThreads = 256;
template <bool CAMERA_BATCH>
__global__ void __launch_bounds__(kDuplicateThreads) duplicateWithKeys(int B, const Divisor P,
	const float compact_box_mult, const float* orig_points, const float* viewmatrix,
	const CameraImageIndices image_indices, bool fisheye,
	ProjectionView means2D_conic_opacity, const uint32_t* offsets, uint64_t* point_list_keys_ids_unsorted,
	dim3 grid, const float2 last_pixel, int packed_begin_bit, int packed_end_bit, const float depth_scale)
{
	const uint32_t splat = cg::this_grid().thread_rank();
	const int total = CAMERA_BATCH ? B * (int)P.d : (int)P.d;
	if (splat >= (uint32_t)total)
		return;
	const uint32_t off = splat == 0 ? 0 : offsets[splat - 1];
	const uint32_t expected = offsets[splat] - off;
	if (expected == 0)
		return;

	const uint32_t camera = CAMERA_BATCH ? divide(splat, P) : 0u;
	const uint32_t tile_base = camera * (uint32_t)(grid.x * grid.y);
	const int idx = (int)(splat - camera * P.d);
	const float* const point = orig_points + 3 * idx;
	const float3 p_orig = {point[0], point[1], point[2]};
	const float* view = CAMERA_BATCH ? viewmatrix + image_indices.index[camera] * 16 : viewmatrix;
	float depth = transformPoint4x3Z(p_orig, view);
	if (fisheye) {
		// Same fourth-root sort key as the fused emission path.
		const float2 xy = transformPoint4x3XY(p_orig, view);
		const float r2 = xy.x*xy.x + xy.y*xy.y;
		depth = sqrtf(sqrtf(depth*depth*depth*depth + r2*r2/512.f));
	}
	const Mean2DConicOpacity mean2D_conic_opacity = means2D_conic_opacity[splat];
	writePairKeys(mean2D_conic_opacity.xy, negatedConicOpacity(mean2D_conic_opacity), grid, compact_box_mult,
		last_pixel,
		PairKeyEmit{point_list_keys_ids_unsorted, off, splat, tile_base, expected, depth, depth_scale,
			packed_begin_bit, packed_end_bit});
}

namespace {
struct FillRegion
{
	unsigned int* ptr;
	unsigned int words;
	unsigned int block_begin;
	unsigned int block_count;
};

__device__ __forceinline__ void zeroWords(unsigned int* dst, unsigned int words, unsigned int tid, unsigned int stride)
{
	const unsigned int vec = words >> 2;
	uint4* v = reinterpret_cast<uint4*>(dst);
	const uint4 zero = make_uint4(0u, 0u, 0u, 0u);
	for (unsigned int i = tid; i < vec; i += stride)
		v[i] = zero;
	for (unsigned int i = (vec << 2) + tid; i < words; i += stride)
		dst[i] = 0u;
}

constexpr unsigned int kPrologueFillThreads = 256;
__launch_bounds__(kPrologueFillThreads)
__global__ void fillPrologueCUDA(const radix_sort::ClearPlan sort_clear, const FillRegion ranges_region,
	const FillRegion status_region, const unsigned int sort_clear_blocks)
{
	if (blockIdx.x < sort_clear_blocks)
	{
		const unsigned int tid = (unsigned int)cg::this_grid().thread_rank();
		const unsigned int stride = blockDim.x * sort_clear_blocks;
		zeroWords(sort_clear.base, sort_clear.head_words, tid, stride);
		if (sort_clear.num_passes == 0)
			return;
		zeroWords(sort_clear.base + sort_clear.lookback_offset_words,
			(unsigned int)sort_clear.num_passes * sort_clear.stride_words, tid, stride);
		if (tid == 0)
		{
			sort_clear.state[radix_sort::kStateEpoch] = 0u;
			sort_clear.state[radix_sort::kStateRows] = 0u;
			sort_clear.state[radix_sort::kStateClean] = sort_clear.stride_words / sort_clear.digit_words;
		}
		return;
	}
	const FillRegion& r = (blockIdx.x < ranges_region.block_begin + ranges_region.block_count)
		? ranges_region : status_region;
	const unsigned int local = blockIdx.x - r.block_begin;
	zeroWords(r.ptr, r.words, local * blockDim.x + threadIdx.x, blockDim.x * r.block_count);
}

constexpr unsigned int kMaxBlocksPerRegion = 4096u;
static unsigned int prologueBlocks(size_t words)
{
	return (unsigned int)std::min<size_t>(kMaxBlocksPerRegion, blocksFor((words + 3) / 4, kPrologueFillThreads));
}

static FillRegion prologueRegion(unsigned int* ptr, unsigned int words, unsigned int begin)
{
	return {ptr, words, begin, prologueBlocks(words)};
}
}

static_assert(radix_sort::passes(kTieDepthBits, kPairKeyDepthBudget) % 2 == 1,
	"the binning sort needs an odd pass count");

__device__ __forceinline__ uint32_t keyPayload(uint2 key, uint32_t low_mask)
{
	return (key.x & low_mask) | (key.y & ~low_mask);
}

__device__ __forceinline__ bool keySortedEqual(uint2 a, uint32_t b_lo, uint32_t b_tile, uint32_t low_mask,
	uint32_t tie_max)
{
	return (a.y & low_mask) == b_tile && (a.x ^ b_lo) <= tie_max;
}

__device__ __forceinline__ uint32_t binningTieDepth(uint32_t lo, int packed_begin_bit)
{
	return (lo >> packed_begin_bit) & ((1u << kTieDepthBits) - 1u);
}

template <uint32_t BIT>
__device__ __forceinline__ uint32_t ballotBit(uint32_t x)
{
	uint32_t r;
	asm volatile("{\n\t.reg .pred p;\n\t.reg .b32 t;\n\tand.b32 t, %1, %2;\n\tsetp.ne.u32 p, t, 0;\n\t"
		"vote.sync.ballot.b32 %0, p, 0xffffffff;\n\t}" : "=r"(r) : "r"(x), "n"(BIT));
	return r;
}

template <int K>
__device__ __forceinline__ uint32_t bitToMask(uint32_t x)
{
	uint32_t r;
	asm("{\n\t.reg .b32 t;\n\tshl.b32 t, %1, %2;\n\tshr.s32 %0, t, 31;\n\t}" : "=r"(r) : "r"(x), "n"(31 - K));
	return r;
}

struct TieDepthBits
{
	uint32_t bit[kTieDepthBits];
};

__device__ __forceinline__ TieDepthBits tieDepthBits(uint32_t q)
{
	static_assert(kTieDepthBits == 8, "one bitToMask per depth bit");
	return {{bitToMask<0>(q), bitToMask<1>(q), bitToMask<2>(q), bitToMask<3>(q), bitToMask<4>(q), bitToMask<5>(q),
		bitToMask<6>(q), bitToMask<7>(q)}};
}

template <int K>
__device__ __forceinline__ void tieDepthBit(uint32_t x, const TieDepthBits& q, uint32_t& lt, uint32_t& le)
{
	const uint32_t ones = ballotBit<1u << K>(x);
	lt = (lt & ~ones) | (q.bit[K] & (lt | ~ones));
	le = (le & ~ones) | (q.bit[K] & (le | ~ones));
}

__device__ __forceinline__ void warpTieDepthMasks(uint32_t x, const TieDepthBits& q, uint32_t& lt, uint32_t& le)
{
	static_assert(kTieDepthBits == 8, "one tieDepthBit per depth bit");
	lt = 0u;
	le = 0xFFFFFFFFu;
	tieDepthBit<0>(x, q, lt, le);
	tieDepthBit<1>(x, q, lt, le);
	tieDepthBit<2>(x, q, lt, le);
	tieDepthBit<3>(x, q, lt, le);
	tieDepthBit<4>(x, q, lt, le);
	tieDepthBit<5>(x, q, lt, le);
	tieDepthBit<6>(x, q, lt, le);
	tieDepthBit<7>(x, q, lt, le);
}

__device__ __forceinline__ uint32_t warpTieDepthBelow(uint32_t x, const TieDepthBits& q)
{
	uint32_t lt, le;
	warpTieDepthMasks(x, q, lt, le);
	return lt;
}

__device__ __forceinline__ uint32_t warpTieIdRank(uint32_t same, uint32_t before, uint32_t v, uint32_t value)
{
	uint32_t rank = 0;
	while (__any_sync(kFullMask, same != 0u))
	{
		const int src = same != 0u ? __ffs((int)same) - 1 : 0;
		const uint32_t w = __shfl_sync(kFullMask, v, src);
		if (same != 0u)
		{
			rank += w < value || (w == value && ((before >> src) & 1u) != 0u);
			same &= same - 1u;
		}
	}
	return rank;
}

constexpr int kTileRangeThreads = 256;

__global__ void __launch_bounds__(kTileRangeThreads) identifyTileRangesAndRankTies(
	const unsigned int* __restrict__ d_count, unsigned int cap, int num_tiles, int packed_begin_bit, uint32_t low_mask,
	uint32_t tie_max, const uint64_t* __restrict__ point_list_keys_ids, uint32_t* __restrict__ point_list,
	uint2* __restrict__ ranges)
{
	const uint32_t count = d_count == nullptr ? cap : clampedCount(d_count, cap);
	const uint32_t stride = cg::this_grid().size();
	const uint2* __restrict__ keys = reinterpret_cast<const uint2*>(point_list_keys_ids);
	const int lane = (int)(threadIdx.x & 31u);
	const uint2 none = make_uint2(0xFFFFFFFFu, 0xFFFFFFFFu);
	const uint32_t first = cg::this_grid().thread_rank();
	uint2 ahead = first < count ? keys[first] : none;
	for (uint32_t base = first - (uint32_t)lane; base < count; base += stride)
	{
		const uint32_t idx = base + (uint32_t)lane;
		const bool in = idx < count;
		const uint2 key = ahead;
		ahead = idx + stride < count ? keys[idx + stride] : none;
		const uint2 prev = in ? keys[idx - (idx != 0u)] : none;
		const uint2 next = in ? keys[min(idx + 1u, count - 1u)] : none;
		const uint32_t splat = keyPayload(key, low_mask);
		const uint32_t tile = key.y & low_mask;
		const bool valid = tile < (uint32_t)num_tiles;

		uint32_t tie_prev = 0u;
		uint32_t tie_next = 0u;
		if (valid)
		{
			const bool starts = idx == 0u || (prev.y & low_mask) != tile;
			if (starts)
				ranges[tile].x = idx;
			else
				tie_prev = (prev.x ^ key.x) <= tie_max;

			const bool ends = idx + 1u == count || (next.y & low_mask) != tile;
			if (ends)
				ranges[tile].y = idx + 1u;
			else
				tie_next = (next.x ^ key.x) <= tie_max;
		}

		uint32_t point_list_slot = idx;
		const uint32_t tied = tie_prev | tie_next;
		if (__any_sync(kFullMask, tied))
		{
			const uint32_t tie_depth = binningTieDepth(key.x, packed_begin_bit);
			const uint32_t equal = __match_any_sync(kFullMask, tie_depth);
			const uint32_t starts_run = __ballot_sync(kFullMask, tie_prev == 0u);
			const uint32_t heads = starts_run | 1u;
			const uint32_t upto = kFullMask >> (31 - lane);
			const int head = 31 - __clz((int)(heads & upto));
			const uint32_t later = heads & ~upto;
			const uint32_t run = tied ? ((later & (0u - later)) - 1u) & (0u - (1u << head)) : 0u;
			const uint32_t self = 1u << lane;
			const TieDepthBits tie_bits = tieDepthBits(tie_depth);
			const uint32_t below = warpTieDepthBelow(tie_depth, tie_bits);
			uint32_t rank = __popc(below & run) + warpTieIdRank(equal & run & ~self, self - 1u, splat, splat);
			uint32_t start = base + (uint32_t)head;
			const bool first_run = tied && head == 0;
			const bool last_run = tied && (run >> 31) != 0u;
			uint32_t lt, le;
			if ((starts_run & 1u) == 0u)
			{
				const uint32_t ref_lo = __shfl_sync(kFullMask, key.x, 0);
				const uint32_t ref_tile = __shfl_sync(kFullMask, tile, 0);
				for (uint32_t c = base; c > 0u;)
				{
					c -= 32u;
					const uint2 k = keys[c + (uint32_t)lane];
					const uint32_t m = __ballot_sync(kFullMask, keySortedEqual(k, ref_lo, ref_tile, low_mask, tie_max));
					const uint32_t part = first_run ? m : 0u;
					warpTieDepthMasks(binningTieDepth(k.x, packed_begin_bit), tie_bits, lt, le);
					rank += __popc(lt & part) + warpTieIdRank(le & ~lt & part, kFullMask, keyPayload(k, low_mask),
						splat);
					if (first_run)
						start = c + (uint32_t)(32 - __popc(m));
					if (m != kFullMask)
						break;
				}
			}
			if (__shfl_sync(kFullMask, tie_next, 31))
			{
				const uint32_t ref_lo = __shfl_sync(kFullMask, key.x, 31);
				const uint32_t ref_tile = __shfl_sync(kFullMask, tile, 31);
				for (uint32_t c = base + 32u; c < count; c += 32u)
				{
					const uint32_t j = c + (uint32_t)lane;
					const uint2 k = j < count ? keys[j] : none;
					const uint32_t m = __ballot_sync(kFullMask, keySortedEqual(k, ref_lo, ref_tile, low_mask, tie_max));
					const uint32_t part = last_run ? m : 0u;
					warpTieDepthMasks(binningTieDepth(k.x, packed_begin_bit), tie_bits, lt, le);
					rank += __popc(lt & part) + warpTieIdRank(le & ~lt & part, 0u, keyPayload(k, low_mask), splat);
					if (m != kFullMask)
						break;
				}
			}
			if (tied)
				point_list_slot = start + rank;
		}
		if (in)
			point_list[point_list_slot] = splat;
	}
}

constexpr unsigned int kTileRangeBlocksPerSm = 16u;

static unsigned int identifyTileRangesGrid(int cap, int sms)
{
	const unsigned int blocks = (unsigned int)blocksFor(cap, kTileRangeThreads);
	const unsigned int limit = kTileRangeBlocksPerSm * (unsigned int)sms;
	return blocks < limit ? blocks : limit;
}

template <bool OFFSETS>
__global__ void __launch_bounds__(kBucketOffsetThreads) countTileBucketsCUDA(
	const int T, const uint2* __restrict__ ranges, uint32_t* __restrict__ bucket_offsets,
	const ImageTileSplitRule rule, const TileSplitPlan plan, unsigned long long* __restrict__ status)
{
	using BlockScan = cub::BlockScan<uint32_t, kBucketOffsetThreads>;
	__shared__ typename BlockScan::TempStorage scan_storage;
	__shared__ uint32_t block_s, before_s, tile_split_len_s, tile_split_depth_s;
	__shared__ int shift_s;
	if (OFFSETS && threadIdx.x == 0)
		block_s = atomicAdd(reinterpret_cast<unsigned int*>(status + gridDim.x), 1u);
	else if (threadIdx.x == 32)
	{
		const unsigned int count = rule.d_count == nullptr ? rule.cap : clampedCount(rule.d_count, rule.cap);
		const ImageTileSplitPlan image_plan = imageTileSplitPlan(count, rule);
		tile_split_len_s = image_plan.tile_split_len;
		tile_split_depth_s = image_plan.tile_split_depth;
		shift_s = image_plan.bucket_shift;
		if (blockIdx.x == 0)
			*plan.image_plan = make_uint2(image_plan.tile_split_len, (uint32_t)image_plan.bucket_shift);
	}
	__syncthreads();
	const uint32_t block = OFFSETS ? block_s : blockIdx.x;
	const int bucket_shift = shift_s;
	const uint32_t tile_split_len = tile_split_len_s;
	const uint32_t tile_split_depth = tile_split_depth_s;
	const uint32_t first = block * kBucketOffsetTiles + threadIdx.x * kBucketOffsetItems;
	uint32_t count[kBucketOffsetItems];
	uint32_t run = 0;
	#pragma unroll
	for (int k = 0; k < kBucketOffsetItems; ++k)
	{
		const uint32_t idx = first + k;
		count[k] = 0u;
		if (idx >= (uint32_t)T)
			continue;
		const uint2 range = ranges[idx];
		const uint32_t num_splats = range.y - range.x;
		count[k] = (num_splats + FORWARD::bucketSpan<uint32_t>(bucket_shift) - 1u) >> bucket_shift;
		run += count[k];
		uint32_t first_split = FORWARD::kNoTileSplit;
		if (num_splats > tile_split_depth)
		{
			const uint32_t n = FORWARD::tileSplitCount(num_splats, tile_split_len);
			const uint32_t base = atomicAdd(plan.tile_split_count, n);
			if ((uint64_t)base + n <= (uint64_t)plan.cap)
				first_split = base;
			if (first_split != FORWARD::kNoTileSplit)
				for (uint32_t q = 0; q < n; ++q)
				{
					plan.tile_split_list[first_split + q] = idx;
					plan.tile_split_local_T_ready[first_split + q] = 0u;
					plan.tile_split_color_ready[first_split + q] = 0u;
				}
		}
		plan.tile_split_first[idx] = first_split == FORWARD::kNoTileSplit ? first_split | (uint32_t)bucket_shift
			: first_split;
	}
	if constexpr (!OFFSETS)
		return;
	uint32_t offset, aggregate;
	BlockScan(scan_storage).ExclusiveSum(run, offset, aggregate);
	if (threadIdx.x == 0)
	{
		constexpr unsigned long long empty = 0ull, partial = 1ull, inclusive = 2ull;
		constexpr int status_shift = 32;
		uint32_t before = 0;
		if (block > 0)
		{
			atomicExch(status + block, (partial << status_shift) | aggregate);
			for (int j = (int)block - 1; j >= 0; --j)
			{
				unsigned long long word;
				do
					word = *reinterpret_cast<volatile unsigned long long*>(status + j);
				while ((word >> status_shift) == empty);
				before += (uint32_t)word;
				if ((word >> status_shift) == inclusive)
					break;
			}
		}
		atomicExch(status + block, (inclusive << status_shift) | (before + aggregate));
		before_s = before;
	}
	__syncthreads();
	offset += before_s;
	#pragma unroll
	for (int k = 0; k < kBucketOffsetItems; ++k)
	{
		const uint32_t idx = first + k;
		if (idx >= (uint32_t)T)
			break;
		offset += count[k];
		bucket_offsets[idx] = offset;
	}
}

constexpr uint32_t kFillCountBits = 14u;
constexpr uint32_t kFillCountMask = (1u << kFillCountBits) - 1u;
static_assert(kWorkOrderWindow <= kFillCountMask && 2u * kFillCountBits <= 32u, "two class counts per 32-bit word");
__global__ void __launch_bounds__(kWorkOrderThreads) bucketWorkOrderCUDA(
	const int T, const uint2* __restrict__ ranges, const uint32_t* __restrict__ bucket_offsets,
	const uint2* __restrict__ image_plan, const uint32_t cap, uint32_t* __restrict__ work_order,
	uint32_t* __restrict__ order_base)
{
	using BlockScan = cub::BlockScan<uint32_t, kWorkOrderThreads>;
	__shared__ typename BlockScan::TempStorage scan_storage;
	enum BucketFill : uint32_t { Full, HalfOrMore, Short, Inactive };
	constexpr int kClasses = Inactive;
	const uint32_t len = 1u << image_plan->y;
	const uint32_t total = min(bucket_offsets[T - 1], cap);
	const uint32_t window = min(kWorkOrderWindow, total);
	const uint32_t base = total - window;
	const uint32_t first = threadIdx.x * kWorkOrderIdsPerThread;
	__shared__ uint32_t coarse_s[kWorkOrderThreads];
	static_assert((kWorkOrderThreads & (kWorkOrderThreads - 1)) == 0, "the stretch search halves a power of two");
	const int stride = (T + kWorkOrderThreads - 1) / kWorkOrderThreads;
	coarse_s[threadIdx.x] = bucket_offsets[min((int)(threadIdx.x + 1u) * stride, T) - 1];
	__syncthreads();
	uint32_t cls[kWorkOrderIdsPerThread];
	uint32_t packed = 0u;
	int lo = 0;
	if (first < window)
	{
		const uint32_t b = base + first;
		int stretch = 0;
		#pragma unroll
		for (int step = kWorkOrderThreads / 2; step > 0; step >>= 1)
			stretch += coarse_s[stretch + step - 1] <= b ? step : 0;
		lo = stretch * stride;
		int hi = min(lo + stride, T) - 1;
		while (lo < hi)
		{
			const int mid = (lo + hi) >> 1;
			if (bucket_offsets[mid] > b)
				hi = mid;
			else
				lo = mid + 1;
		}
	}
	#pragma unroll
	for (uint32_t k = 0; k < kWorkOrderIdsPerThread; ++k)
	{
		cls[k] = Inactive;
		if (first + k >= window)
			continue;
		const uint32_t b = base + first + k;
		if (bucket_offsets[lo] <= b)
		{
			int hi = lo + 1;
			for (int step = 1; hi < T - 1 && bucket_offsets[hi] <= b; step <<= 1)
			{
				lo = hi;
				hi = min(hi + step, T - 1);
			}
			++lo;
			while (lo < hi)
			{
				const int mid = (lo + hi) >> 1;
				if (bucket_offsets[mid] > b)
					hi = mid;
				else
					lo = mid + 1;
			}
		}
		uint32_t predicted = len;
		if (b + 1u == bucket_offsets[lo])
		{
			const uint2 range = ranges[lo];
			predicted = ((range.y - range.x - 1u) & (len - 1u)) + 1u;
		}
		cls[k] = predicted >= len ? Full : predicted >= len / 2u ? HalfOrMore : Short;
		packed += cls[k] == Full ? 1u : cls[k] == HalfOrMore ? 1u << kFillCountBits : 0u;
	}
	uint32_t packed_at, packed_sum;
	BlockScan(scan_storage).ExclusiveSum(packed, packed_at, packed_sum);
	const uint32_t sum0 = packed_sum & kFillCountMask;
	const uint32_t at0 = packed_at & kFillCountMask;
	const uint32_t at1 = packed_at >> kFillCountBits;
	uint32_t at[kClasses] = {at0, sum0 + at1, sum0 + (packed_sum >> kFillCountBits) + min(first, window) - at0 - at1};
	if (threadIdx.x == 0)
		*order_base = base;
	#pragma unroll
	for (uint32_t k = 0; k < kWorkOrderIdsPerThread; ++k)
	{
		#pragma unroll
		for (int c = 0; c < kClasses; ++c)
			if (cls[k] == (uint32_t)c)
				work_order[at[c]++] = base + first + k;
	}
}

namespace {
__device__ __forceinline__ void publishPairCount(const ReadbackSlot& rb)
{
	const unsigned int c = *reinterpret_cast<volatile unsigned int*>(rb.d_counter);
	*reinterpret_cast<volatile unsigned int*>(rb.mapped_count) = c;
	if (rb.projected)
		*reinterpret_cast<volatile unsigned*>(rb.mapped_projected) = *rb.projected;
	if (rb.overflow_flag != nullptr && c > rb.cap)
		*rb.overflow_flag = 1u;
	__threadfence_system();
	*reinterpret_cast<volatile unsigned int*>(rb.mapped_ready) = rb.ready_seq;
}
}

__global__ void clearPairCountCUDA(unsigned int* counter)
{
	if (threadIdx.x < FORWARD::kEmitCounterWords)
		counter[threadIdx.x] = 0u;
}

__global__ void __launch_bounds__(kReadbackThreads) publishPairCountCUDA(const ReadbackSlot rb)
{
	if (threadIdx.x == 0)
		publishPairCount(rb);
}

cudaError_t CudaRasterizer::geometryScanTempBytes(size_t P, size_t& bytes)
{
	return cub::DeviceScan::InclusiveSum(nullptr, bytes, (uint32_t*)nullptr, (uint32_t*)nullptr, P);
}

void CudaRasterizer::scanPairOffsets(GeometryState& geometry, int points, cudaStream_t stream)
{
	requireCuda(cub::DeviceScan::InclusiveSum(geometry.scanning_space, geometry.scan_size,
		geometry.point_offsets, geometry.point_offsets, points, stream), "pair offset scan");
}

void CudaRasterizer::duplicatePairs(const Rasterizer::GaussianInputs& scene, const Rasterizer::Cameras& cams,
	const Rasterizer::ImageSettings& image, const GeometryState& geometry, const BinningState& binning, dim3 grid,
	int packed_begin_bit, int packed_end_bit, cudaStream_t stream)
{
	const int B = cams.B;
	const auto launch = [&](auto batched) {
		launch_graph::launchKernel(stream, duplicateWithKeys<decltype(batched)::value>,
			blocksFor(B * scene.P, kDuplicateThreads), kDuplicateThreads, 0, B, divisor(scene.P),
			scene.compact_box_mult, scene.means3D, cams.viewmatrix, cams.image_indices, cams.fisheye != nullptr,
			ProjectionView{geometry.means2D_conic_opacity,scene.rows},
			geometry.point_offsets, binning.point_list_keys_ids_unsorted, grid,
			lastPixelCentre(image.width, image.height), packed_begin_bit, packed_end_bit, cams.depth_scale);
	};
	if (B > 1)
		launch(std::true_type{});
	else
		launch(std::false_type{});
}

void CudaRasterizer::recordForwardClear(launch_graph::List& list, const radix_sort::ClearPlan& sort_clear,
	const ImageState& image, int num_tiles)
{
	const size_t words = (size_t)sort_clear.head_words + (size_t)sort_clear.num_passes * sort_clear.stride_words;
	const auto sort_clear_blocks = prologueBlocks(words);
	const auto ranges = prologueRegion(reinterpret_cast<unsigned int*>(image.ranges),
		(unsigned int)((size_t)num_tiles * 2), sort_clear_blocks);
	const auto status = prologueRegion(reinterpret_cast<unsigned int*>(image.bucket_scan_status),
		bucketScanStatusWords(num_tiles), ranges.block_begin + ranges.block_count);
	list.add(fillPrologueCUDA, dim3(status.block_begin + status.block_count), dim3(kPrologueFillThreads), 0u,
		sort_clear, ranges, status, sort_clear_blocks);
}

void CudaRasterizer::recordTileRanges(launch_graph::List& list, const BinningState& binning, const ImageState& image,
	const unsigned int* emit_counter, int sort_capacity, int num_tiles, int packed_begin_bit, int sms)
{
	const uint32_t low_mask = (1u << packed_begin_bit) - 1u;
	const uint32_t tie_max = 0xFFFFFFFFu >> (kPairKeyDepthBudget - kTieDepthBits - packed_begin_bit);
	list.add(identifyTileRangesAndRankTies, dim3(identifyTileRangesGrid(sort_capacity, sms)), dim3(kTileRangeThreads), 0u,
		emit_counter, (unsigned int)sort_capacity, num_tiles, packed_begin_bit, low_mask, tie_max,
		binning.point_list_keys_ids, binning.point_list, image.ranges);
}

void CudaRasterizer::recordBucketOffsets(launch_graph::List& list, int num_tiles, const ImageState& image,
	const ImageTileSplitRule& rule, const TileSplitPlan& tile_split, bool offsets)
{
	list.add(offsets ? countTileBucketsCUDA<true> : countTileBucketsCUDA<false>, dim3(bucketOffsetBlocks(num_tiles)),
		dim3(kBucketOffsetThreads), 0u, num_tiles, image.ranges, image.bucket_offsets, rule, tile_split,
		image.bucket_scan_status);
}

void CudaRasterizer::recordPairReadback(launch_graph::List& list, const ReadbackSlot& readback)
{
	list.add(publishPairCountCUDA, dim3(1), dim3(kReadbackThreads), 0u, readback);
	list.add(clearPairCountCUDA, dim3(1), dim3(32), 0u, readback.d_counter);
}

template <int SLOTS>
void CudaRasterizer::recordTileSchedule(launch_graph::List& list, int num_tiles, int slots,
	const tile_schedule::Targets<SLOTS>& targets, const uint2* ranges)
{
	using namespace tile_schedule;
	Scratch& s = scratch();
	const dim3 grid(((unsigned int)num_tiles + kThreads - 1u) / kThreads, (unsigned int)slots);
	list.add(histogramCUDA<SLOTS>, grid, dim3(kThreads), 0u, num_tiles, targets, ranges, s.bins);
	list.add(scatterCUDA<SLOTS>, grid, dim3(kThreads), 0u, num_tiles, targets, ranges, s.bins, s.used, s.done);
}

template void CudaRasterizer::recordTileSchedule(launch_graph::List&, int, int, const tile_schedule::Targets<2>&,
	const uint2*);
template void CudaRasterizer::recordTileSchedule(launch_graph::List&, int, int, const tile_schedule::Targets<4>&,
	const uint2*);
template void CudaRasterizer::recordTileSchedule(launch_graph::List&, int, int,
	const tile_schedule::Targets<kMaxBatchViews>&, const uint2*);

void CudaRasterizer::recordBucketWorkOrder(launch_graph::List& list, const ImageState& image, const SampleState& sample,
	int num_tiles, BucketStatusTail* status, unsigned int cap)
{
	list.add(bucketWorkOrderCUDA, dim3(1), dim3(kWorkOrderThreads), 0u, num_tiles, image.ranges,
		image.bucket_offsets, &status->image_plan, cap, sample.work_order, &status->order_base);
}

void CudaRasterizer::loadTrainingKernels(int B, const LoadScratch& scratch)
{
	constexpr const char* kLoad = "rasterizer kernel load";
	loadKernels(kLoad, fillPrologueCUDA, identifyTileRangesAndRankTies, countTileBucketsCUDA<true>,
		publishPairCountCUDA, clearPairCountCUDA, bucketWorkOrderCUDA);
	dispatchBatch<1>(B, [](auto b) {
		constexpr int batch = decltype(b)::value;
		constexpr int slots = tile_schedule::slotsFor<batch>();
		loadKernels(kLoad, duplicateWithKeys<(batch > 1)>, tile_schedule::histogramCUDA<slots>,
			tile_schedule::scatterCUDA<slots>);
	});
	radix_sort::loadRecordKernels();
	tile_schedule::scratch();
	uint32_t* const point_offsets = reinterpret_cast<uint32_t*>(scratch.bytes);
	loadByLaunch("pair offset scan load", scratch, sizeof(uint32_t), [&](void* temp, size_t& bytes) {
		return cub::DeviceScan::InclusiveSum(temp, bytes, point_offsets, point_offsets, 1, scratch.stream);
	});
}
