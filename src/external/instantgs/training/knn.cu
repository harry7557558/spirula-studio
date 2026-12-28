#include "cuda_runtime.h"
#include "knn.h"
#include <algorithm>
#include <cfloat>
#include <stdexcept>
#include <string>
#include <cub/device/device_radix_sort.cuh>
#include <cooperative_groups.h>

namespace cg = cooperative_groups;

constexpr int kHilbertBits = 10;
constexpr int kFanOutBits = 5;
constexpr int kFanOut = 1 << kFanOutBits;
constexpr int kWarpWidth = 32;
constexpr int kBoxSize = kWarpWidth;
static_assert(kFanOut == kWarpWidth);
constexpr int kBoxThreads = kBoxSize * kFanOut;
constexpr int kBoundsBlocks = 64;
constexpr int kMaxLevels = 7;
constexpr uint32_t kFullMask = 0xffffffffu;
constexpr uint32_t kWalkBudget = 128;

__device__ __forceinline__ uint32_t pointIndex()
{
	return blockIdx.x * blockDim.x + threadIdx.x;
}

__device__ __forceinline__ uint32_t ancestorIndex(uint32_t leaf_index, int levels_up)
{
	return leaf_index >> (kFanOutBits * levels_up);
}

#define KNN_CHECK(call) \
	do { \
		cudaError_t status = (call); \
		if (status != cudaSuccess) \
			throw std::runtime_error(std::string("simple knn: ") + #call + ": " + cudaGetErrorString(status)); \
	} while (0)

__device__ __forceinline__ uint32_t spreadHilbertAxis(uint32_t value)
{
	static_assert(kHilbertBits == 10);
	value = (value * 0x00010001u) & 0x030000ffu;
	value = (value * 0x00000101u) & 0x0300f00fu;
	value = (value * 0x00000011u) & 0x030c30c3u;
	return (value * 0x00000005u) & 0x09249249u;
}

__device__ uint32_t coord2Hilbert(float3 coord, float3 minn, float3 maxx)
{
	const float cells = float((1 << kHilbertBits) - 1);
	uint32_t X[3] = {
		uint32_t(fminf(fmaxf((coord.x - minn.x) / (maxx.x - minn.x) * cells, 0.f), cells)),
		uint32_t(fminf(fmaxf((coord.y - minn.y) / (maxx.y - minn.y) * cells, 0.f), cells)),
		uint32_t(fminf(fmaxf((coord.z - minn.z) / (maxx.z - minn.z) * cells, 0.f), cells)) };
#pragma unroll
	for (uint32_t Q = 1u << (kHilbertBits - 1); Q > 1; Q >>= 1)
	{
#pragma unroll
		for (int i = 0; i < 3; i++)
		{
			if (X[i] & Q)
				X[0] ^= Q - 1;
			else
			{
				uint32_t t = (X[0] ^ X[i]) & (Q - 1);
				X[0] ^= t;
				X[i] ^= t;
			}
		}
	}
	X[1] ^= X[0];
	X[2] ^= X[1];
	// Each correction bit is the XOR of the higher bits of the last axis.
	uint32_t t = X[2] >> 1;
	t ^= t >> 1;
	t ^= t >> 2;
	t ^= t >> 4;
	t ^= t >> 8;
	return (spreadHilbertAxis(X[0] ^ t) << 2) | (spreadHilbertAxis(X[1] ^ t) << 1) | spreadHilbertAxis(X[2] ^ t);
}

struct MinMax
{
	float4 minn;
	float4 maxx;
};

constexpr uint32_t parentBoxCount(uint32_t boxes) { return (boxes + kFanOut - 1) / kFanOut; }

struct BoxTree
{
	int top;
	uint32_t count[kMaxLevels];
	uint32_t offset[kMaxLevels];

	uint32_t upperBegin() const { return top >= 2 ? offset[2] : levelEnd(top); }
	uint32_t levelEnd(int level) const { return offset[level] + count[level]; }
};

__device__ __forceinline__ uint32_t orderedBits(float f)
{
	uint32_t u = __float_as_uint(f);
	return (u & 0x80000000u) ? ~u : u | 0x80000000u;
}

__device__ __forceinline__ float orderedFloat(uint32_t u)
{
	return __uint_as_float((u & 0x80000000u) ? u ^ 0x80000000u : ~u);
}

__device__ __forceinline__ void warpMinMax(float3& lo, float3& hi)
{
	for (int off = 16; off >= 1; off /= 2)
	{
		lo.x = fminf(lo.x, __shfl_xor_sync(kFullMask, lo.x, off));
		lo.y = fminf(lo.y, __shfl_xor_sync(kFullMask, lo.y, off));
		lo.z = fminf(lo.z, __shfl_xor_sync(kFullMask, lo.z, off));
		hi.x = fmaxf(hi.x, __shfl_xor_sync(kFullMask, hi.x, off));
		hi.y = fmaxf(hi.y, __shfl_xor_sync(kFullMask, hi.y, off));
		hi.z = fmaxf(hi.z, __shfl_xor_sync(kFullMask, hi.z, off));
	}
}

__global__ void __launch_bounds__(kBoxThreads) pointBounds(int P, const float3* points, float3* partials)
{
	static_assert(kBoxThreads == kWarpWidth * kWarpWidth);
	float3 lo = { FLT_MAX, FLT_MAX, FLT_MAX }, hi = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
	for (int i = pointIndex(); i < P; i += gridDim.x * blockDim.x)
	{
		float3 p = points[i];
		lo = { fminf(lo.x, p.x), fminf(lo.y, p.y), fminf(lo.z, p.z) };
		hi = { fmaxf(hi.x, p.x), fmaxf(hi.y, p.y), fmaxf(hi.z, p.z) };
	}
	warpMinMax(lo, hi);

	__shared__ float3 warpMin[kWarpWidth], warpMax[kWarpWidth];
	uint32_t lane = threadIdx.x % kWarpWidth, warp = threadIdx.x / kWarpWidth;
	if (lane == 0)
	{
		warpMin[warp] = lo;
		warpMax[warp] = hi;
	}
	__syncthreads();
	if (warp != 0)
		return;
	lo = warpMin[lane];
	hi = warpMax[lane];
	warpMinMax(lo, hi);
	if (lane == 0)
	{
		partials[2 * blockIdx.x] = lo;
		partials[2 * blockIdx.x + 1] = hi;
	}
}

constexpr int kHilbertThreads = 256;

__global__ void __launch_bounds__(kHilbertThreads)
coord2Hilbert(int P, const float3* points, const float3* partials, int num_partials, uint32_t* codes,
	uint32_t* indices, uint4* upper, uint32_t num_upper)
{
	__shared__ float3 bounds[2];
	if (threadIdx.x < kWarpWidth)
	{
		float3 lo = { FLT_MAX, FLT_MAX, FLT_MAX }, hi = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
		for (int b = threadIdx.x; b < num_partials; b += kWarpWidth)
		{
			float3 l = partials[2 * b], h = partials[2 * b + 1];
			lo = { fminf(lo.x, l.x), fminf(lo.y, l.y), fminf(lo.z, l.z) };
			hi = { fmaxf(hi.x, h.x), fmaxf(hi.y, h.y), fmaxf(hi.z, h.z) };
		}
		warpMinMax(lo, hi);
		if (threadIdx.x == 0)
		{
			bounds[0] = lo;
			bounds[1] = hi;
		}
	}
	__syncthreads();

	auto idx = cg::this_grid().thread_rank();
	if (idx < num_upper)
	{
		uint32_t lo = orderedBits(FLT_MAX), hi = orderedBits(-FLT_MAX);
		upper[2 * idx] = { lo, lo, lo, lo };
		upper[2 * idx + 1] = { hi, hi, hi, hi };
	}
	if (idx >= P)
		return;

	codes[idx] = coord2Hilbert(points[idx], bounds[0], bounds[1]);
	indices[idx] = idx;
}

__global__ void __launch_bounds__(kBoxThreads)
boxMinMax(uint32_t P, const float3* points, const uint32_t* indices, float4* sorted, MinMax* boxes, BoxTree tree)
{
	uint32_t idx = pointIndex();
	uint32_t lane = threadIdx.x % kWarpWidth, warp = threadIdx.x / kWarpWidth, leaf = idx / kBoxSize;

	float3 lo = { FLT_MAX, FLT_MAX, FLT_MAX }, hi = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
	if (idx < P)
	{
		uint32_t i = indices[idx];
		float3 p = points[i];
		sorted[idx] = { p.x, p.y, p.z, __uint_as_float(i) };
		lo = { fminf(lo.x, p.x), fminf(lo.y, p.y), fminf(lo.z, p.z) };
		hi = { fmaxf(hi.x, p.x), fmaxf(hi.y, p.y), fmaxf(hi.z, p.z) };
	}
	else if (leaf < tree.count[0])
		sorted[idx] = { NAN, NAN, NAN, 0.f };
	warpMinMax(lo, hi);

	__shared__ float3 leafMin[kFanOut], leafMax[kFanOut];
	if (lane == 0)
	{
		if (leaf < tree.count[0])
			boxes[tree.offset[0] + leaf] = { { lo.x, lo.y, lo.z, 0.f }, { hi.x, hi.y, hi.z, 0.f } };
		leafMin[warp] = lo;
		leafMax[warp] = hi;
	}
	__syncthreads();
	if (warp != 0 || tree.top < 1)
		return;
	lo = leafMin[lane];
	hi = leafMax[lane];
	warpMinMax(lo, hi);
	if (lane != 0)
		return;
	boxes[tree.offset[1] + blockIdx.x] = { { lo.x, lo.y, lo.z, 0.f }, { hi.x, hi.y, hi.z, 0.f } };
	for (int k = 2; k <= tree.top; k++)
	{
		uint4* box = reinterpret_cast<uint4*>(boxes + tree.offset[k] + ancestorIndex(blockIdx.x, k - 1));
		atomicMin(&box[0].x, orderedBits(lo.x));
		atomicMin(&box[0].y, orderedBits(lo.y));
		atomicMin(&box[0].z, orderedBits(lo.z));
		atomicMax(&box[1].x, orderedBits(hi.x));
		atomicMax(&box[1].y, orderedBits(hi.y));
		atomicMax(&box[1].z, orderedBits(hi.z));
	}
}

__device__ __forceinline__ float squaredDistance(float dx, float dy, float dz)
{
	return __fmaf_rn(dz, dz, __fmaf_rn(dx, dx, __fmul_rn(dy, dy)));
}

__device__ __forceinline__ float distPointPoint(const float4& point, const float4& ref)
{
	float dx = __fsub_rn(point.x, ref.x), dy = __fsub_rn(point.y, ref.y), dz = __fsub_rn(point.z, ref.z);
	return squaredDistance(dx, dy, dz);
}

__device__ __forceinline__ float distBoxPoint(const MinMax& box, const float4& p)
{
	float dx = fmaxf(fmaxf(__fsub_rn(box.minn.x, p.x), __fsub_rn(p.x, box.maxx.x)), 0.f);
	float dy = fmaxf(fmaxf(__fsub_rn(box.minn.y, p.y), __fsub_rn(p.y, box.maxx.y)), 0.f);
	float dz = fmaxf(fmaxf(__fsub_rn(box.minn.z, p.z), __fsub_rn(p.z, box.maxx.z)), 0.f);
	return squaredDistance(dx, dy, dz);
}

template<int K>
__device__ __forceinline__ void insertDistance(float d, float (&best)[K])
{
	if (isnan(d)) return;
	#pragma unroll
	for (int j=0; j<K; ++j) {
		const float carry = fmaxf(d, best[j]);
		best[j] = fminf(d, best[j]);
		d = carry;
	}
}

__device__ __forceinline__ MinMax treeBox(const MinMax* boxes, const BoxTree& tree, int level, uint32_t node)
{
	MinMax box = boxes[tree.offset[level] + node];
	if (level >= 2)
	{
		box.minn = { orderedFloat(__float_as_uint(box.minn.x)), orderedFloat(__float_as_uint(box.minn.y)),
			orderedFloat(__float_as_uint(box.minn.z)), 0.f };
		box.maxx = { orderedFloat(__float_as_uint(box.maxx.x)), orderedFloat(__float_as_uint(box.maxx.y)),
			orderedFloat(__float_as_uint(box.maxx.z)), 0.f };
	}
	return box;
}

__device__ __forceinline__ bool overlaps(const MinMax& box, const float3& qlo, const float3& qhi)
{
	return !(box.maxx.x < qlo.x || box.minn.x > qhi.x || box.maxx.y < qlo.y || box.minn.y > qhi.y
		|| box.maxx.z < qlo.z || box.minn.z > qhi.z);
}

template<int K>
__device__ __forceinline__ void offerLeaf(const float4& cand, int q, const float4& ref, uint32_t lane, float (&best)[K])
{
	float dist = distPointPoint(cand, ref);
	uint32_t m = __ballot_sync(kFullMask, dist < __shfl_sync(kFullMask, best[K-1], q));
	while (m)
	{
		bool mine = (m >> lane) & 1;
		uint32_t dmin = __reduce_min_sync(kFullMask, mine ? __float_as_uint(dist) : 0xffffffffu);
		if (lane == q)
			insertDistance(__uint_as_float(dmin), best);
		m &= ~(1u << (__ffs(__ballot_sync(kFullMask, mine && __float_as_uint(dist) == dmin)) - 1));
		m &= __ballot_sync(kFullMask, dist < __shfl_sync(kFullMask, best[K-1], q));
	}
}

__device__ __forceinline__ float4 laneQuery(const float4& self, int q)
{
	return { __shfl_sync(kFullMask, self.x, q), __shfl_sync(kFullMask, self.y, q), __shfl_sync(kFullMask, self.z, q),
		0.f };
}

template<int K>
__device__ __forceinline__ void searchLeaf(uint32_t f, const float4* sorted, const MinMax* boxes, const BoxTree& tree,
	const float4& self, bool seeking, uint32_t lane, float (&best)[K])
{
	MinMax box = boxes[tree.offset[0] + f];
	uint32_t hit = __ballot_sync(kFullMask, seeking && distBoxPoint(box, self) < best[K-1]);
	if (!hit)
		return;
	float4 cand = sorted[f * kBoxSize + lane];
	while (hit)
	{
		int q = __ffs(hit) - 1;
		hit &= hit - 1;
		offerLeaf(cand, q, laneQuery(self, q), lane, best);
	}
}

template <typename Ballot, typename Visit>
__device__ __forceinline__ void walkLeaves(const BoxTree& tree, uint32_t leaf, uint32_t* parent_masks,
	Ballot ballot, Visit visit)
{
	int level = tree.top;
	uint32_t first = 0;
	uint32_t pending = ballot(level, first);
	while (true)
	{
		if (!pending)
		{
			if (++level > tree.top)
				return;
			const uint32_t parent = ancestorIndex(first, 1);
			first = parent - parent % kFanOut;
			pending = parent_masks[level];
			continue;
		}
		const uint32_t node = first + __ffs(pending) - 1;
		pending &= pending - 1;
		if (level > 0)
		{
			parent_masks[level] = pending;
			--level;
			first = node * kFanOut;
			pending = ballot(level, first);
			continue;
		}
		if ((node + 1 < leaf || node > leaf + 1) && !visit(node))
			return;
	}
}

template<int K>
__device__ __forceinline__ void searchQuery(int q, uint32_t first_untested_leaf, uint32_t leaf,
	const float4* sorted, const MinMax* boxes,
	const BoxTree& tree, const float4& self, uint32_t lane, float (&best)[K], uint32_t* parent_masks)
{
	const float4 ref = laneQuery(self, q);
	walkLeaves(tree, leaf, parent_masks, [&](int level, uint32_t first) {
			const uint32_t child = first + lane;
			const float radius_sq = __shfl_sync(kFullMask, best[K-1], q);
			return __ballot_sync(kFullMask,
				child < tree.count[level] && child >= ancestorIndex(first_untested_leaf, level)
				&& distBoxPoint(treeBox(boxes, tree, level, child), ref) < radius_sq);
		}, [&](uint32_t node) {
			offerLeaf(sorted[node * kBoxSize + lane], q, ref, lane, best);
			return true;
		});
}

template<int K>
__global__ void __launch_bounds__(kBoxThreads)
boxMeanDist(uint32_t P, const float4* sorted, const MinMax* boxes, BoxTree tree, float* meanDists)
{
	uint32_t idx = pointIndex();
	uint32_t lane = threadIdx.x % kWarpWidth, leaf = idx / kBoxSize;
	if (leaf >= tree.count[0])
		return;

	float4 self = sorted[idx];
	bool live = idx < P;
	float best[K];
	#pragma unroll
	for (int j=0; j<K; ++j) best[j] = FLT_MAX;

	for (int c = 0; c < kBoxSize; c++)
	{
		const float4 cand = laneQuery(self, c);
		insertDistance(c == lane ? FLT_MAX : distPointPoint(cand, self), best);
	}
	if (leaf > 0)
		searchLeaf(leaf - 1, sorted, boxes, tree, self, live, lane, best);
	if (leaf + 1 < tree.count[0])
		searchLeaf(leaf + 1, sorted, boxes, tree, self, live, lane, best);

	float r = __fsqrt_ru(best[K-1]);
	float3 warp_lo = { INFINITY, INFINITY, INFINITY }, warp_hi = { -INFINITY, -INFINITY, -INFINITY };
	if (live)
	{
		warp_lo = { __fsub_rd(self.x, r), __fsub_rd(self.y, r), __fsub_rd(self.z, r) };
		warp_hi = { __fadd_ru(self.x, r), __fadd_ru(self.y, r), __fadd_ru(self.z, r) };
	}
	warpMinMax(warp_lo, warp_hi);

	uint32_t parent_masks[kMaxLevels];
	uint32_t shared_leaves_tested = 0, first_untested_leaf = tree.count[0];
	walkLeaves(tree, leaf, parent_masks, [&](int level, uint32_t first) {
			const uint32_t child = first + lane;
			return __ballot_sync(kFullMask, child < tree.count[level]
				&& overlaps(treeBox(boxes, tree, level, child), warp_lo, warp_hi));
		}, [&](uint32_t node) {
			if (shared_leaves_tested == kWalkBudget)
			{
				first_untested_leaf = node;
				return false;
			}
			++shared_leaves_tested;
			searchLeaf(node, sorted, boxes, tree, self, live, lane, best);
			return true;
		});
	if (first_untested_leaf < tree.count[0])
		for (uint32_t seekers = __ballot_sync(kFullMask, live); seekers; seekers &= seekers - 1)
			searchQuery(__ffs(seekers) - 1, first_untested_leaf, leaf, sorted, boxes, tree, self, lane,
				best, parent_masks);

	if (live) {
		float sum = 0.f;
		#pragma unroll
		for (int j=0; j<K; ++j) sum = __fadd_rn(sum, best[j]);
		meanDists[__float_as_uint(self.w)] = __fdiv_rn(sum, float(K));
	}
}

struct Scratch
{
	float3* partials;
	uint32_t *codes, *codes_sorted, *indices, *indices_sorted;
	float4* sorted;
	MinMax* boxes;
	BoxTree tree;
	uint32_t num_blocks, num_upper;
	int num_partials;
	void* temp_storage;
	size_t sort_bytes;

	Scratch(int P, const std::function<char*(size_t)>& allocate)
	{
		size_t offset = 0;
		auto take = [&](size_t bytes) {
			const size_t start = offset;
			offset += (bytes + 255) & ~size_t(255);
			return start;
		};
		tree.count[0] = (P + kBoxSize - 1) / kBoxSize;
		tree.offset[0] = 0;
		tree.top = 0;
		num_blocks = parentBoxCount(tree.count[0]);
		while (tree.count[tree.top] > kFanOut)
		{
			tree.count[tree.top + 1] = parentBoxCount(tree.count[tree.top]);
			tree.offset[tree.top + 1] = tree.levelEnd(tree.top);
			tree.top++;
		}
		uint32_t num_boxes = tree.levelEnd(tree.top);
		num_upper = num_boxes - tree.upperBegin();
		num_partials = std::min(kBoundsBlocks, (P + kBoxThreads - 1) / (kBoxThreads));
		const auto partials_offset = take(2 * kBoundsBlocks * sizeof(float3));
		const auto codes_offset = take(P * sizeof(uint32_t));
		const auto codes_sorted_offset = take(P * sizeof(uint32_t));
		const auto indices_offset = take(P * sizeof(uint32_t));
		const auto indices_sorted_offset = take(P * sizeof(uint32_t));
		const auto sorted_offset = take(size_t(tree.count[0]) * kBoxSize * sizeof(float4));
		const auto boxes_offset = take(num_boxes * sizeof(MinMax));
		sort_bytes = 0;
		uint32_t* const unused = nullptr;
		KNN_CHECK(cub::DeviceRadixSort::SortPairs(nullptr, sort_bytes, unused, unused, unused, unused,
			P, 0, 3 * kHilbertBits));
		const auto sort_offset = take(sort_bytes);
		char* const base = allocate(offset);
		partials = reinterpret_cast<float3*>(base + partials_offset);
		codes = reinterpret_cast<uint32_t*>(base + codes_offset);
		codes_sorted = reinterpret_cast<uint32_t*>(base + codes_sorted_offset);
		indices = reinterpret_cast<uint32_t*>(base + indices_offset);
		indices_sorted = reinterpret_cast<uint32_t*>(base + indices_sorted_offset);
		sorted = reinterpret_cast<float4*>(base + sorted_offset);
		boxes = reinterpret_cast<MinMax*>(base + boxes_offset);
		temp_storage = base + sort_offset;
	}
};

void SimpleKNN::knn(int P, const float3* points, float* meanDists,
	const std::function<char*(size_t)>& allocate_scratch, cudaStream_t stream, bool four_neighbors)
{
	Scratch s(P, allocate_scratch);

	pointBounds<<<s.num_partials, kBoxThreads, 0, stream>>>(P, points, s.partials);
	KNN_CHECK(cudaGetLastError());

	coord2Hilbert<<<(P + kHilbertThreads - 1) / kHilbertThreads, kHilbertThreads, 0, stream>>>
		(P, points, s.partials, s.num_partials, s.codes, s.indices,
		reinterpret_cast<uint4*>(s.boxes + s.tree.upperBegin()), s.num_upper);
	KNN_CHECK(cudaGetLastError());

	KNN_CHECK(cub::DeviceRadixSort::SortPairs(s.temp_storage, s.sort_bytes, s.codes, s.codes_sorted, s.indices,
		s.indices_sorted, P, 0, 3 * kHilbertBits, stream));

	boxMinMax<<<s.num_blocks, kBoxThreads, 0, stream>>>(P, points, s.indices_sorted, s.sorted, s.boxes, s.tree);
	KNN_CHECK(cudaGetLastError());
	if (four_neighbors && P >= 5)
		boxMeanDist<4><<<s.num_blocks, kBoxThreads, 0, stream>>>(P, s.sorted, s.boxes, s.tree, meanDists);
	else
		boxMeanDist<3><<<s.num_blocks, kBoxThreads, 0, stream>>>(P, s.sorted, s.boxes, s.tree, meanDists);
	KNN_CHECK(cudaGetLastError());
}
