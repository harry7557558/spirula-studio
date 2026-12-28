// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#include "rasterizer/kernels.h"

#include "common/cuda.cuh"
#include "common/overflow.cuh"
#include "common/quantization.cuh"
#include "rasterizer/fisheye.cuh"
#include "rasterizer/tile_walk.cuh"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cub/block/block_reduce.cuh>
#include <cuda/atomic>
#include <type_traits>
namespace cg = cooperative_groups;
REGISTER_PAIR_OVERFLOW_TU

namespace FORWARD
{
constexpr uint32_t bucketMask(int shift) { return bucketSpan<uint32_t>(shift) - 1u; }
}

__device__ __forceinline__ __half opacityExponent(const __half opacity)
{
	return __float2half_rn(log2Approx(fminf(__half2float(opacity), kMaxAlpha)));
}

__device__ __forceinline__ unsigned char quantizeU8(const __half value)
{
	const float x = __saturatef(__half2float(value));
	return static_cast<unsigned char>(__float2uint_rz(__fmaf_rn(x, static_cast<float>(kImageByteMax),
		static_cast<float>(kImageRoundingOffset))));
}

__device__ vec3 computeColorFromSH(int idx, int deg, const vec3 pos,
	const vec3* campos, const vec3* dc, const signed char* sh_rest, uint32_t& clamp_bits)
{
	vec3 result = SH_C0 * dc[idx];

	if (deg > 0)
	{
		float inverse;
		const ShDirection d(viewDirection(pos - *campos, inverse));
		ShRestReader sh(sh_rest, idx);
		forEachRestCoefficient(deg, [&](int k) { result = result + shRestBasis(k, d) * sh[k]; });
	}
	result += 0.5f;

	clamp_bits = (result.x < 0 ? 1u : 0u) | (result.y < 0 ? 2u : 0u) | (result.z < 0 ? 4u : 0u);
	return max(result, 0.0f);
}


__device__ float3 computeCov2D(const float3 t, const float inv_tz, const ViewIntrinsics& intrinsics,
	const vec3 scale, const vec4 rotation, const float* viewmatrix)
{
	const float3 clamped = clampCovarianceMean(perspectiveRatios(t, inv_tz), t.z, intrinsics);
	const mat3 R = quatToRotation(rotation);
	const float3 cov = projectCov(clamped, inv_tz, intrinsics, scale, R, viewmatrix).entries();

	return {cov.x + kFilterVariance, cov.y, cov.z + kFilterVariance};
}

constexpr float kOffGridExtent = 11.1f;
constexpr float kOffGridVarianceMargin = 1.001f;
constexpr float kOffGridSlack = 16.0f;
constexpr float kOffGridMaxVariance = 1.0e4f;
constexpr float kOffGridMaxCentre = 16777216.0f;

struct OffGridBounds
{
	float2 grid_max;
	float2 slack_max;
	float tmax_rotation;
	float tmax_covariance;
};

inline OffGridBounds offGridBounds(const dim3 grid, const float compact_box_mult)
{
	const float gx = (float)(BLOCK_X * grid.x);
	const float gy = (float)(BLOCK_Y * grid.y);
	return {{gx, gy}, {gx + kOffGridSlack, gy + kOffGridSlack}, compact_box_mult * kOffGridExtent,
		compact_box_mult * (kOffGridExtent * kOffGridVarianceMargin * (1.0f + 1.0f / 2048.0f))};
}

__device__ __forceinline__ bool offTileGridForAnyRotation(
	const float3 p_view, const float inv_z, const float2 p, const vec3 s, const float* view,
	const ViewIntrinsics& intrinsics, const float compact_box_mult, const OffGridBounds& bounds, bool& centre_off)
{
	const float gx = bounds.grid_max.x;
	const float gy = bounds.grid_max.y;
	if (p.x >= -kOffGridSlack && p.x < bounds.slack_max.x && p.y >= -kOffGridSlack && p.y < bounds.slack_max.y)
		return false;
	if (!(compact_box_mult > 0.0f && fabsf(p.x) < kOffGridMaxCentre && fabsf(p.y) < kOffGridMaxCentre))
		return false;
	centre_off = true;
	const float smax = fmaxf(s.x, fmaxf(s.y, s.z));
	const float2 clamped = clampCovarianceRatios(perspectiveRatios(p_view, inv_z), intrinsics);
	const float ux0 = view[0] - clamped.x * view[2], ux1 = view[4] - clamped.x * view[6],
		ux2 = view[8] - clamped.x * view[10];
	const float uy0 = view[1] - clamped.y * view[2], uy1 = view[5] - clamped.y * view[6],
		uy2 = view[9] - clamped.y * view[10];
	const float jx = intrinsics.focal_x * inv_z;
	const float jy = intrinsics.focal_y * inv_z;
	const float smax_sq = smax * smax * kOffGridVarianceMargin;
	const float bx = jx * jx * (ux0 * ux0 + ux1 * ux1 + ux2 * ux2) * smax_sq + kFilterVariance;
	const float by = jy * jy * (uy0 * uy0 + uy1 * uy1 + uy2 * uy2) * smax_sq + kFilterVariance;
	if (!(bx <= kOffGridMaxVariance && by <= kOffGridMaxVariance))
		return false;
	const float ex = 2.0f * sqrtApprox(bounds.tmax_rotation * bx) + kOffGridSlack;
	const float ey = 2.0f * sqrtApprox(bounds.tmax_rotation * by) + kOffGridSlack;
	return p.x + ex < 0.0f || p.x - ex >= gx || p.y + ey < 0.0f || p.y - ey >= gy;
}

constexpr float kOffGridConditionBound = 256.0f;

__device__ __forceinline__ bool offTileGridForCovariance(
	const float2 p, const float3 cov, const float det, const OffGridBounds& bounds)
{
	const float diagonal = __fmul_rn(cov.x, cov.z);
	if (!(cov.x <= kOffGridMaxVariance && cov.z <= kOffGridMaxVariance && diagonal <= kOffGridConditionBound * det))
		return false;
	const float t = bounds.tmax_covariance * divApprox(det, det - diagonal * (1.0f / 500.0f));
	const float ex = sqrtApprox(t * cov.x) + kOffGridSlack;
	const float ey = sqrtApprox(t * cov.z) + kOffGridSlack;
	return p.x + ex < 0.0f || p.x - ex >= bounds.grid_max.x || p.y + ey < 0.0f || p.y - ey >= bounds.grid_max.y;
}

__device__ __forceinline__ float2 projectToPixel(const float3 p_view, const float inv_z,
	const ViewIntrinsics& intrinsics, const float2 image_centre)
{
	return {fmaf(intrinsics.focal_x * p_view.x, inv_z, image_centre.x),
		fmaf(intrinsics.focal_y * p_view.y, inv_z, image_centre.y)};
}

template <typename SplatIndex>
__device__ __forceinline__ void storeCov2D(float* cov2D_depth, const SplatIndex splat, const float3 cov,
	const float depth)
{
	cov2D_depth[splat * kCov2DDepthFloats + kCov2DXX] = cov.x;
	cov2D_depth[splat * kCov2DDepthFloats + kCov2DXY] = cov.y;
	cov2D_depth[splat * kCov2DDepthFloats + kCov2DYY] = cov.z;
	cov2D_depth[splat * kCov2DDepthFloats + kViewDepth] = depth;
	cov2D_depth[splat * kCov2DDepthFloats + kCov2DMaxTHit] = 0.0f;
}

struct PreprocessArgs
{
	int B, P, D;
	const float* orig_points;
	const vec3* scales;
	const vec4* rotations;
	const float* opacities;
	const vec3* dc;
	const signed char* sh_rest;
	uint32_t* clamped_bits;
	const float* viewmatrix;
	const vec3* cam_pos;
	float compact_box_mult;
	float2 image_centre[kMaxBatchViews];
	float2 last_pixel;
	OffGridBounds off_grid;
	ViewIntrinsics intrinsics[kMaxBatchViews];
	CameraImageIndices image_indices;
	Mean2DConicOpacity* means2D_conic_opacity;
	RGBOpacity* rgb_opacity;
	dim3 grid;
	uint32_t* tiles_touched;
	float* cov2D_depth;
	uint32_t* visibility_filter_bits;
	uint64_t* point_list_keys_ids_unsorted;
	unsigned int* emit_counter;
	unsigned int emit_cap;
	float depth_scale;
	int packed_begin_bit;
	uint4* large_splat_list;
	unsigned int counted_large_cap;
	Divisor views;
	ProjectionRows rows;
};

constexpr int kPreprocessThreads = 64;

__device__ __forceinline__ uint2* uncountedLargeList(uint4* large_splat_list, const unsigned int counted_large_cap)
{
	const size_t counted_items = (size_t)counted_large_cap * (sizeof(uint4) / sizeof(uint2));
	return reinterpret_cast<uint2*>(large_splat_list) + counted_items;
}


struct PairRequest
{
	float depth;
	uint32_t tiles_count = 0u;
};

__device__ __forceinline__ uint32_t reserveBlockPairs(const uint32_t count, unsigned int* emit_counter)
{
	constexpr int kWarps = kPreprocessThreads / 32;
	static_assert(kWarps <= 32, "the first warp scans the warp totals");
	__shared__ uint32_t warp_base[kWarps];
	const int lane = (int)(threadIdx.x & 31);
	const uint32_t inclusive = __any_sync(kFullMask, count != 0u) ? warpInclusiveSum(count, lane) : count;
	if (lane == 31)
		warp_base[threadIdx.x >> 5] = inclusive;
	__syncthreads();

	if (threadIdx.x < 32)
	{
		const uint32_t warp_total = lane < kWarps ? warp_base[lane] : 0u;
		const uint32_t through = warpInclusiveSum<uint32_t, kWarps>(warp_total, lane);
		const uint32_t total = __shfl_sync(kFullMask, through, kWarps - 1);
		uint32_t block_base = 0u;
		if (lane == 0 && total != 0u)
			block_base = atomicAdd(emit_counter + FORWARD::kEmitPairs, total);
		block_base = __shfl_sync(kFullMask, block_base, 0);
		if (lane < kWarps)
			warp_base[lane] = block_base + through - warp_total;
	}
	__syncthreads();
	return count != 0u ? warp_base[threadIdx.x >> 5] + inclusive - count : 0u;
}

template <bool CAMERA_BATCH>
__device__ __forceinline__ void emitPackedPairs(const PreprocessArgs& a, const PairRequest& r,
	const Mean2DConicOpacity mean2D_conic_opacity, const uint32_t splat, const uint32_t off, const uint32_t cam)
{
	const uint32_t tiles_count = r.tiles_count;
	if (off >= a.emit_cap)
		return;
	const int packed_end_bit = packedKeyEndBit(a.packed_begin_bit);
	if (tiles_count > a.emit_cap - off)
	{
		padSentinels(a.point_list_keys_ids_unsorted, 0u, off, a.emit_cap, a.packed_begin_bit, packed_end_bit);
		return;
	}
	if (tiles_count > FORWARD::kLargeSplatTiles)
	{
		const unsigned int item = atomicAdd(a.emit_counter + FORWARD::kEmitCountedLarge, 1u);
		if (item < a.counted_large_cap)
		{
			a.large_splat_list[item] = make_uint4(splat, off, tiles_count,
				encodePackedSortDepth(r.depth, a.packed_begin_bit, a.depth_scale));
			return;
		}
	}

	const uint32_t tile_base = CAMERA_BATCH ? cam * (uint32_t)(a.grid.x * a.grid.y) : 0u;
	writePairKeys(mean2D_conic_opacity.xy, negatedConicOpacity(mean2D_conic_opacity), a.grid, a.compact_box_mult,
		a.last_pixel, PairKeyEmit{a.point_list_keys_ids_unsorted, off, splat, tile_base, tiles_count, r.depth,
			a.depth_scale, a.packed_begin_bit, packed_end_bit});
}

__device__ __forceinline__ void queueUncountedLargeSplat(const PreprocessArgs& a, const uint32_t splat,
	const float depth)
{
	uncountedLargeList(a.large_splat_list,
		a.counted_large_cap)[atomicAdd(a.emit_counter + FORWARD::kEmitUncountedLarge, 1u)] =
		make_uint2(splat, encodePackedSortDepth(depth, a.packed_begin_bit, a.depth_scale));
}

__device__ __forceinline__ int batchGaussianIndex(const Divisor views, uint32_t& cam)
{
	return (int)(divide(blockIdx.x, views, cam) * kPreprocessThreads + threadIdx.x);
}

template<bool EMIT, bool CAMERA_BATCH, typename GaussianIndex>
__device__ __forceinline__ bool preprocessGaussian(const PreprocessArgs& a, const int cam, const GaussianIndex idx,
	uint32_t& clamp_bits, PairRequest& pairs)
{
	if (idx >= a.P)
		return false;
	const unsigned long long splat = CAMERA_BATCH ? (unsigned long long)cam * a.P + idx : (unsigned long long)idx;
	const int image_index = CAMERA_BATCH ? a.image_indices.index[cam] : 0;
	const float* const view = CAMERA_BATCH ? a.viewmatrix + image_index * 16 : a.viewmatrix;
	const vec3* const campos = CAMERA_BATCH ? a.cam_pos + image_index : a.cam_pos;
	const ViewIntrinsics& intrinsics = a.intrinsics[cam];

	if constexpr (!EMIT)
		a.tiles_touched[splat] = 0;

	const float* const point = a.orig_points + 3 * idx;
	const float3 p_orig = {point[0], point[1], point[2]};
	const float opacity_raw = a.opacities[idx];
	float sort_depth;
	float2 point_image;
	float3 cov, conic;
	if (intrinsics.fisheye)
	{
		if (!instant_lens::project(intrinsics, a.image_centre[cam], view, p_orig,
				loadRotation(a.rotations, idx), a.scales[idx], opacity_raw, point_image, conic, sort_depth))
			return false;
		const float det = conic.x * conic.z - conic.y * conic.y;
		if (!(det > 0.f)) return false;
		if (a.cov2D_depth)
			cov = {conic.z / det, -conic.y / det, conic.x / det};
	}
	else
	{
		float3 p_view;
		if (!inFrontOfNearPlane(p_orig, view, p_view))
			return false;

		const float inv_z = rcpApprox(p_view.z);
		point_image = projectToPixel(p_view, inv_z, intrinsics, a.image_centre[cam]);

		const vec3 scale = activateScale(a.scales[idx]);
		bool centre_off = false;
		if (offTileGridForAnyRotation(p_view, inv_z, point_image, scale, view,
				intrinsics, a.compact_box_mult, a.off_grid, centre_off))
			return false;


		const vec4 rotation = activateRotation(loadRotation(a.rotations, idx));
		cov = computeCov2D(p_view, inv_z, intrinsics, scale, rotation, view);

		float det = (cov.x * cov.z - cov.y * cov.y);
		if (!(det > 0.0f))
			return false;
		if (centre_off && offTileGridForCovariance(point_image, cov, det, a.off_grid))
			return false;
		float det_inv = rcpApprox(det);
		conic = { cov.z * det_inv, -cov.y * det_inv, cov.x * det_inv };
		sort_depth = p_view.z;
	}

	const __half opacity_h = __float2half_rn(sigmoidApprox(opacity_raw));
	const Mean2DConicOpacity mean2D_conic_opacity = packConicOpacity(point_image, conic, opacity_h);
	const float4 con_o = negatedConicOpacity(mean2D_conic_opacity);
	const auto geometry = prepareTileWalk(mean2D_conic_opacity.xy, con_o, a.grid, a.compact_box_mult, a.last_pixel);
	if (!geometry.valid)
		return false;
	const bool uncounted = EMIT && geometry.rect_hi.x - geometry.rect_lo.x > FORWARD::kMaxCountedSlices;
	const uint32_t tiles_count = uncounted ? 0u
		: processTiles<Count>(geometry, con_o, mean2D_conic_opacity.xy, a.grid, PairKeyEmit{});
	if (tiles_count == 0u && !rectangleTouched(geometry, mean2D_conic_opacity.xy, con_o, a.grid))
		return false;
	unsigned row = splat;
	if (a.rows.slots) {
		const unsigned mask = __activemask();
		const int first = __ffs(mask)-1;
		const int lane = threadIdx.x & 31;
		const unsigned base = lane == first ? atomicAdd(a.rows.counter, __popc(mask)) : 0;
		row = __shfl_sync(mask, base, first) + __popc(mask & ((1u << lane)-1));
		if (row >= a.rows.capacity) return false;
		a.rows.slots[splat] = row;
	}
	a.means2D_conic_opacity[row] = mean2D_conic_opacity;
	if (uncounted)
		queueUncountedLargeSplat(a, (uint32_t)splat, sort_depth);

	if (a.cov2D_depth != nullptr)
		storeCov2D(a.cov2D_depth, row, cov, sort_depth);
	if constexpr (!EMIT)
		a.tiles_touched[splat] = tiles_count;
	if (tiles_count == 0u && !uncounted)
		return true;

	const vec3 result = computeColorFromSH(
		idx, a.D, vec3(p_orig.x, p_orig.y, p_orig.z), campos, a.dc, a.sh_rest, clamp_bits);
	a.rgb_opacity[row] = { __floats2half2_rn(result.x, result.y),
		__halves2half2(__float2half_rn(result.z), opacityExponent(opacity_h)) };

	if constexpr (EMIT)
	{
		if (!uncounted)
			pairs = {sort_depth, tiles_count};
	}
	return true;
}

template<typename GaussianIndex>
__device__ __forceinline__ uint32_t storeVisibilityWord(
	const GaussianIndex idx, const bool visible, const int P, uint32_t* __restrict__ camera_words)
{
	const uint32_t word = __ballot_sync(kFullMask, visible);
	if ((threadIdx.x & 31) == 0 && idx < P)
		camera_words[idx >> 5] = word;
	return word;
}

template<bool EMIT, bool CAMERA_BATCH>
__global__ void __launch_bounds__(kPreprocessThreads) preprocessCUDA(const __grid_constant__ PreprocessArgs a)
{
	using GaussianIndex = std::conditional_t<CAMERA_BATCH, int, unsigned long long>;
	uint32_t cam = 0u;
	const GaussianIndex idx = CAMERA_BATCH ? (GaussianIndex)batchGaussianIndex(a.views, cam)
		: (GaussianIndex)cg::this_grid().thread_rank();
	uint32_t clamp_bits = 0u;
	PairRequest pairs;
	const bool visible = preprocessGaussian<EMIT, CAMERA_BATCH>(a, (int)cam, idx, clamp_bits, pairs);
	if (a.visibility_filter_bits != nullptr)
	{
		const uint32_t camera_words = (uint32_t)visibilityWords(a.P);
		const uint32_t visible_word = storeVisibilityWord(idx, visible, a.P, a.visibility_filter_bits + cam * camera_words);
		if (visible_word != 0u)
		{
			#pragma unroll
			for (int c = 0; c < NUM_CHANNELS; ++c)
				storeVisibilityWord(idx, (clamp_bits >> c) & 1u, a.P,
					a.clamped_bits + ((uint32_t)c * a.B + cam) * camera_words);
		}
	}
	if constexpr (EMIT)
	{
		const uint32_t off = reserveBlockPairs(pairs.tiles_count, a.emit_counter);
		if (pairs.tiles_count != 0u)
		{
			const unsigned long long splat = CAMERA_BATCH
				? (unsigned long long)cam * a.P + idx : (unsigned long long)idx;
			emitPackedPairs<CAMERA_BATCH>(a, pairs, a.means2D_conic_opacity[a.rows(splat)], (uint32_t)splat, off, cam);
		}
	}
}

using PreprocessKernel = void (*)(PreprocessArgs);

using FORWARD::kLargeSplatThreads;
constexpr int kLargeSplatWarps = kLargeSplatThreads / 32;
struct LargeSplatWalkShared
{
	float2 upper[kLargeSplatThreads];
	uint32_t first[kLargeSplatThreads];
	uint32_t count[kLargeSplatThreads];
	int min_tile_v[kLargeSplatThreads];
	uint32_t warp_total[kLargeSplatWarps];
	uint32_t round_base;
};

__device__ __forceinline__ uint32_t walkTilesBlock(LargeSplatWalkShared& sh,
	const TileWalkGeometry& g, const float2 p, const float4 con_o,
	const dim3 grid, const uint32_t idx, const uint32_t off,
	const uint32_t depth_key, uint64_t* keys, const uint32_t tile_base,
	const uint32_t max_emit, const int packed_begin_bit, const int packed_end_bit,
	unsigned int* const reserve, const unsigned int cap)
{
	const int tid = threadIdx.x;
	const int lane = tid & 31;
	const int warp = tid >> 5;
	const uint64_t key_without_tile = packBinningKeyPayload(depth_key, idx, packed_begin_bit, packed_end_bit);
	const float tile_u = g.along_y ? BLOCK_Y : BLOCK_X;
	const float inv_tile_v = g.along_y ? 1.0f / BLOCK_X : 1.0f / BLOCK_Y;
	const int2 rect_lo = g.cut_lo, rect_hi = g.cut_hi;
	const float2 empty_span = { g.hi.y, g.lo.y };
	const float first_u = rect_lo.x * tile_u;
	const float2 first_min = firstSpan(g, con_o, p, first_u);

	const int slices = rect_hi.x - rect_lo.x;
	float2 carry = empty_span;
	uint32_t walked = 0;
	for (int round_begin = 0; round_begin < slices; round_begin += kLargeSplatThreads)
	{
		const int u = rect_lo.x + round_begin + tid;
		const bool in = round_begin + tid < slices;
		const float min_line = u * tile_u;
		const float max_line = min_line + tile_u;
		const bool computed = in && max_line <= g.hi.x;
		float2 upper = {0.0f, 0.0f};
		if (computed)
			upper = computeEllipseIntersection(con_o, g.disc, g.t, p, g.along_y, max_line, g.inv_a_v);
		sh.upper[tid] = upper;
		const int computed_count = __syncthreads_count(computed);
		const float2 latest = computed_count > 0 ? sh.upper[computed_count - 1] : carry;
		if (!computed)
			upper = latest;
		const float2 lower = tid > 0
			? (tid - 1 < computed_count ? sh.upper[tid - 1] : latest)
			: (round_begin == 0 ? first_min : carry);
		carry = latest;

		const int2 tiles = sliceTiles(g, min_line, max_line, lower, upper, inv_tile_v, rect_lo, rect_hi, con_o, p);
		const int min_tile_v = tiles.x;
		const int max_tile_v = tiles.y;
		const uint32_t count = in ? (uint32_t)max(0, max_tile_v - min_tile_v) : 0u;

		const uint32_t inclusive = __any_sync(kFullMask, count != 0u) ? warpInclusiveSum(count, lane) : count;
		if (lane == 31)
			sh.warp_total[warp] = inclusive;
		__syncthreads();
		const uint32_t warp_total = lane < kLargeSplatWarps ? sh.warp_total[lane] : 0u;
		const uint32_t through = warpInclusiveSum<uint32_t, kLargeSplatWarps>(warp_total, lane);
		const uint32_t warp_base = __shfl_sync(kFullMask, through - warp_total, warp);
		const uint32_t round_tiles = __shfl_sync(kFullMask, through, kLargeSplatWarps - 1);
		sh.first[tid] = walked + warp_base + inclusive - count;
		sh.count[tid] = count;
		sh.min_tile_v[tid] = min_tile_v;
		if (reserve != nullptr && tid == 0)
			sh.round_base = round_tiles != 0u ? atomicAdd(reserve, round_tiles) : 0u;
		__syncthreads();
		uint32_t round_off = off;
		bool round_writes = true;
		if (reserve != nullptr)
		{
			const uint32_t base = sh.round_base;
			round_off = base - walked;
			round_writes = round_tiles != 0u && base < cap && round_tiles <= cap - base;
			if (round_tiles != 0u && base < cap && !round_writes)
			{
				const uint64_t sentinel = packedBinningSentinelKey(packed_begin_bit, packed_end_bit);
				for (uint32_t f = base + (uint32_t)tid; f < cap; f += kLargeSplatThreads)
					keys[f] = sentinel;
			}
		}
		const int round_slices = round_writes ? min(kLargeSplatThreads, slices - round_begin) : 0;
		for (int k = warp; k < round_slices; k += kLargeSplatWarps)
		{
			const uint32_t first = sh.first[k];
			const uint32_t run = sh.count[k];
			const int min_v = sh.min_tile_v[k];
			const int uk = rect_lo.x + round_begin + k;
			for (uint32_t j = lane; j < run && first + j < max_emit; j += 32)
				keys[round_off + first + j] = key_without_tile
					| tileKey(tile_base, walkTileId(g.along_y, uk, min_v + (int)j, grid));
		}
		walked += round_tiles;
	}
	return walked;
}

__global__ void __launch_bounds__(kLargeSplatThreads) walkLargeSplatsCUDA(uint4* __restrict__ large_splat_list,
	unsigned int* __restrict__ emit_counter, const unsigned int emit_cap, const unsigned int counted_large_cap,
	const unsigned int uncounted_large_cap, ProjectionView means2D_conic_opacity,
	const float compact_box_mult, const dim3 grid, const float2 last_pixel, const Divisor P, const int packed_begin_bit,
	uint64_t* __restrict__ point_list_keys_ids_unsorted)
{
	__shared__ LargeSplatWalkShared sh;
	const unsigned int counted = min(emit_counter[FORWARD::kEmitCountedLarge], counted_large_cap);
	const unsigned int count = counted + min(emit_counter[FORWARD::kEmitUncountedLarge], uncounted_large_cap);
	const uint2* const uncounted = uncountedLargeList(large_splat_list, counted_large_cap);
	const int packed_end_bit = packedKeyEndBit(packed_begin_bit);
	for (unsigned int i = blockIdx.x; i < count; i += gridDim.x)
	{
		const bool reserve = i >= counted;
		uint4 item;
		if (reserve)
		{
			const uint2 queued = uncounted[i - counted];
			item = make_uint4(queued.x, 0u, 0u, queued.y);
		}
		else
			item = large_splat_list[i];
		const uint32_t splat = item.x, off = item.y, tiles = item.z;
		const Mean2DConicOpacity mean2D_conic_opacity = means2D_conic_opacity[splat];
		const float2 p = mean2D_conic_opacity.xy;
		const float4 c = negatedConicOpacity(mean2D_conic_opacity);
		const uint32_t written = walkTilesBlock(sh,
			prepareTileWalk(p, c, grid, compact_box_mult, last_pixel), p, c, grid, splat, off, item.w,
			point_list_keys_ids_unsorted, divide(splat, P) * (grid.x * grid.y), reserve ? UINT32_MAX : tiles,
			packed_begin_bit, packed_end_bit, reserve ? emit_counter + FORWARD::kEmitPairs : nullptr, emit_cap);
		if (threadIdx.x == 0 && !reserve && written != tiles)
			padSentinels(point_list_keys_ids_unsorted, off, written, tiles, packed_begin_bit, packed_end_bit);
	}
}

static int largeSplatGridBlocks()
{
	static const int blocks = residentGrid(walkLargeSplatsCUDA, kLargeSplatThreads, "large splat walk occupancy");
	return blocks;
}
static unsigned int largeSplatBlocks(const unsigned int items)
{
	return std::max(1u, std::min((unsigned int)largeSplatGridBlocks(), items));
}




void FORWARD::preprocess(
	const CudaRasterizer::Rasterizer::GaussianInputs& scene, const CudaRasterizer::Rasterizer::ImageSettings& image,
	const CudaRasterizer::Rasterizer::Cameras& cams, uint32_t* clamped_bits, const PreprocessOutput& out,
		cudaStream_t stream, launch_graph::List* record, PreprocessRecords& records)
{
	const int B = cams.B;
	const int W = image.width, H = image.height;
	const bool emit = out.emit_counter != nullptr;
	const bool batch = B > 1;
	PreprocessArgs args = {B, scene.P, scene.D, scene.means3D, reinterpret_cast<const vec3*>(scene.scales),
		reinterpret_cast<const vec4*>(scene.rotations), scene.opacities,
		reinterpret_cast<const vec3*>(scene.dc), scene.sh_rest, clamped_bits,
		cams.viewmatrix, reinterpret_cast<const vec3*>(cams.campos), scene.compact_box_mult,
		{},
		lastPixelCentre(W, H), offGridBounds(out.grid, 1.f), {}, cams.image_indices,
		out.means2D_conic_opacity, out.rgb_opacity,
		out.grid, out.tiles_touched, out.cov2D_depth, out.visibility_filter_bits,
		out.point_list_keys_ids_unsorted, out.emit_counter, out.emit_cap, out.depth_scale, out.packed_begin_bit,
		out.large_splat_list, out.counted_large_cap, divisor(B), scene.rows};
	for (int v = 0; v < B; ++v) {
		args.intrinsics[v] = viewIntrinsics(W, H, cams.tan_fovx[v], cams.tan_fovy[v], cams.fisheye ? cams.fisheye + 8*v : nullptr);
		args.image_centre[v] = cams.centres ? cams.centres[v] : make_float2(.5f*(W-1), .5f*(H-1));
	}
	const PreprocessKernel kernel = batch
		? (emit ? preprocessCUDA<true, true> : preprocessCUDA<false, true>)
		: (emit ? preprocessCUDA<true, false> : preprocessCUDA<false, false>);
	const unsigned int blocks = (unsigned int)B * blocksFor(scene.P, kPreprocessThreads);
	const auto launch = [stream, record](int& index, auto kernel, dim3 grid, dim3 block, auto&&... args) {
		if (record != nullptr)
		{
			index = record->count;
			record->add(kernel, grid, block, 0u, std::forward<decltype(args)>(args)...);
		}
		else
			launch_graph::launchKernel(stream, kernel, grid, block, 0u, std::forward<decltype(args)>(args)...);
	};
	launch(records.preprocess, kernel, dim3(blocks), dim3(kPreprocessThreads), args);
	if (emit)
	{
		const unsigned int uncounted_large_cap = (unsigned int)B * (unsigned int)scene.P;
		launch(records.walk, walkLargeSplatsCUDA, dim3(largeSplatBlocks(out.counted_large_cap + uncounted_large_cap)),
			dim3(kLargeSplatThreads),
			out.large_splat_list, out.emit_counter, out.emit_cap, out.counted_large_cap, uncounted_large_cap,
			ProjectionView{out.means2D_conic_opacity, scene.rows},
			scene.compact_box_mult, out.grid, lastPixelCentre(W, H), divisor(scene.P), out.packed_begin_bit,
			out.point_list_keys_ids_unsorted);
	}
}

__device__ __forceinline__ float2 tilePixelOffset(const uint32_t rank)
{
	return { (float)((int)(rank % BLOCK_X) - BLOCK_X / 2), (float)((int)(rank / BLOCK_X) - BLOCK_Y / 2) };
}

__device__ __forceinline__ float2 doubledTileReference(const float2 pixf, const uint32_t rank)
{
	const float2 l = tilePixelOffset(rank);
	return { 2.0f * (pixf.x - l.x), 2.0f * (pixf.y - l.y) };
}

struct TileCholeskyTerms
{
	ConicCholesky factor;
	float u, v, opacity_exponent;
};

__device__ __forceinline__ TileCholeskyTerms tileCholeskyTerms(
	const float2 xy, const float4 conic, const float2 ref2, const float opacity_exponent)
{
	const ConicCholesky f = conicCholesky(conic);
	const float2 e2 = { fmaf(2.0f, xy.x, -ref2.x), fmaf(2.0f, xy.y, -ref2.y) };
	return { f, -0.5f * fmaf(f.s, e2.x, f.w * e2.y), -0.5f * (f.t * e2.y), opacity_exponent };
}

struct PixelBlend
{
	__half2 C_rg;
	__half2 C_bT;
	float total_r, total_g, total_b;
	uint32_t last_contributor;
	__device__ __forceinline__ __half T() const { return __high2half(C_bT); }
};

__device__ __forceinline__ PixelBlend startBlend()
{
	return { __float2half2_rn(0.0f), __floats2half2_rn(0.0f, kHalfColorScale), 0.0f, 0.0f, 0.0f, 0u };
}

template <bool SCALED>
__device__ __forceinline__ float3 blendedColor(const PixelBlend& px, const float T_start)
{
	const float2 rg = __half22float2(px.C_rg);
	const float b = __low2float(px.C_bT);
	if constexpr (SCALED)
		return { px.total_r + T_start * rg.x, px.total_g + T_start * rg.y, px.total_b + T_start * b };
	else
		return { px.total_r + rg.x, px.total_g + rg.y, px.total_b + b };
}

__device__ __forceinline__ void flushColor(PixelBlend& px, const float3 color)
{
	px.total_r = color.x;
	px.total_g = color.y;
	px.total_b = color.z;
	px.C_rg = __float2half2_rn(0.0f);
	px.C_bT = __halves2half2(__float2half_rn(0.0f), px.T());
}

__device__ __forceinline__ __half stepTransmittance(const __half T, const __half alpha)
{
	return __hsub(T, __hmul_rn(T, alpha));
}

__device__ __forceinline__ bool belowMinAlpha(const __half power)
{
	return __hlt(power, __float2half_rn(kMinAlphaLog2));
}

__device__ __forceinline__ void blendAlpha(PixelBlend& px, const bool skip, const __half alpha, const __half2 rg,
	const __half2 blue_and_neg_one, const uint32_t contributor)
{
	if (skip)
		return;
	const __half weight = __hmul(px.T(), alpha);
	const __half2 weight_halves = __halves2half2(weight, weight);
	px.C_rg = __hfma2(rg, weight_halves, px.C_rg);
	px.C_bT = __hfma2(blue_and_neg_one, weight_halves, px.C_bT);
	px.last_contributor = contributor;
}

__device__ __forceinline__ void storeBucketState(uint2* __restrict__ sampled_T_ar,
	const uint32_t slot, const uint32_t pixel, const __half T, const float3 color)
{
	sampled_T_ar[bucketStateIndex(slot * BLOCK_SIZE + pixel)] = packBucketState(T, color);
}

struct __align__(16) Splat2RGB
{
	__half2 rg[2];
	__half2 blue_and_neg_one[2];
};

struct Splat2RowCoefficients
{
	__half2 peak, offset;
};

struct CollectedSplats
{
	Splat2RowCoefficients* rows;
	__half2* slope;
	Splat2RGB* rgb;
};

struct PixelRow
{
	const Splat2RowCoefficients* coefficients;
	__half2 lx;
};

__device__ __forceinline__ PixelRow pixelRow(const CollectedSplats collected, const uint32_t rank)
{
	return { collected.rows + (rank / BLOCK_X) * (BLOCK_SIZE / 2), __float2half2_rn(tilePixelOffset(rank).x) };
}

__device__ __forceinline__ void storeRows(const CollectedSplats collected, const int j, const TileCholeskyTerms q)
{
#pragma unroll
	for (int r = 0; r < BLOCK_Y; ++r)
	{
		const float ly = (float)(r - BLOCK_Y / 2);
		const float v = fmaf(q.factor.t, ly, q.v);
		__half* const splats = reinterpret_cast<__half*>(collected.rows + r * (BLOCK_SIZE / 2) + (j >> 1));
		splats[j & 1] = __float2half_rn(fmaf(-v, v, q.opacity_exponent));
		splats[2 + (j & 1)] = __float2half_rn(fmaf(q.factor.w, ly, q.u));
	}
	reinterpret_cast<__half*>(collected.slope + (j >> 1))[j & 1] = __float2half_rn(q.factor.s);
}

__device__ __forceinline__ void storeAppearance(const CollectedSplats collected, const int j,
	const RGBOpacity appearance)
{
	Splat2RGB& splats = collected.rgb[j >> 1];
	splats.rg[j & 1] = appearance.rg;
	splats.blue_and_neg_one[j & 1] = __halves2half2(__low2half(appearance.bo), __float2half_rn(-1.0f));
}

template <bool COLOR>
__device__ __forceinline__ int fetchRound(
	const cg::thread_block& block, const int i, const uint32_t begin, const int count, const int toDo,
	const uint32_t* __restrict__ point_list, ProjectionView means2D_conic_opacity,
	const RGBOpacity* __restrict__ rgb_opacity, const float2 ref2, const CollectedSplats collected)
{
	const int progress = i * BLOCK_SIZE + block.thread_rank();
	if (progress < count)
	{
		const int coll_id = point_list[begin + progress];
		const Mean2DConicOpacity mean2D_conic_opacity = means2D_conic_opacity[coll_id];
		const RGBOpacity appearance = rgb_opacity[means2D_conic_opacity.rows(coll_id)];
		storeRows(collected, block.thread_rank(), tileCholeskyTerms(mean2D_conic_opacity.xy,
			unpackConicOpacity(mean2D_conic_opacity), ref2, __high2float(appearance.bo)));
		if constexpr (COLOR)
			storeAppearance(collected, block.thread_rank(), appearance);
	}
	const int chunk = min(BLOCK_SIZE, toDo);
	if ((chunk & 1) && block.thread_rank() == chunk)
	{
		storeRows(collected, chunk, { { 0.0f, 0.0f, 0.0f }, 0.0f, 0.0f, -INFINITY });
		if constexpr (COLOR)
		{
			RGBOpacity pad;
			pad.rg = __float2half2_rn(0.0f);
			pad.bo = __float2half2_rn(0.0f);
			storeAppearance(collected, chunk, pad);
		}
	}
	block.sync();
	return (chunk + 1) & ~1;
}

struct Splat2Alpha
{
	__half2 power, alpha;
};

__device__ __forceinline__ Splat2Alpha splat2Alpha(
	const Splat2RowCoefficients coefficients, const __half2 slope, const __half2 lx)
{
	const __half2 u = __hfma2(slope, lx, coefficients.offset);
	const __half2 power = __hfma2(__hneg2(u), u, coefficients.peak);
	return { power, h2exp2Approx(power) };
}

__device__ __forceinline__ Splat2Alpha splat2Alpha(const CollectedSplats collected, const int j, const PixelRow row)
{
	return splat2Alpha(row.coefficients[j >> 1], collected.slope[j >> 1], row.lx);
}

__device__ __forceinline__ __half stopThreshold(const float T_start)
{
	return __float2half_rn(T_start > 0.0f ? fminf(__fdividef(kStopTransmittance, T_start), kHalfMaxFinite)
		: kHalfMaxFinite);
}

__device__ __forceinline__ bool stopped(const __half T, const __half stop_T)
{
	return !__hgt(T, stop_T);
}

struct Splat2
{
	Splat2RGB appearance;
	Splat2Alpha alpha;
};

__device__ __forceinline__ Splat2 splat2(const CollectedSplats collected, const int j, const PixelRow row)
{
	return { collected.rgb[j >> 1], splat2Alpha(collected, j, row) };
}

__device__ __forceinline__ bool blendSplat2(PixelBlend& px, const Splat2 splats, const uint32_t member)
{
	const bool skip0 = belowMinAlpha(__low2half(splats.alpha.power)),
		skip1 = belowMinAlpha(__high2half(splats.alpha.power));
	blendAlpha(px, skip0, __low2half(splats.alpha.alpha), splats.appearance.rg[0],
		splats.appearance.blue_and_neg_one[0],
		member + 1u);
	blendAlpha(px, skip1, __high2half(splats.alpha.alpha), splats.appearance.rg[1],
		splats.appearance.blue_and_neg_one[1],
		member + 2u);
	return skip1;
}

constexpr int kBlendChunkSize = 16;
static_assert(BLOCK_SIZE % 4 == 0 && kBlendChunkSize % 4 == 0, "four-member loads stay aligned");

struct Splat4Coefficients
{
	alignas(16) __half2_raw rows[4];
	alignas(8) __half2_raw slopes[2];
};

__device__ __forceinline__ Splat4Coefficients loadFourCoefficients(
	const CollectedSplats collected, const int j, const PixelRow row)
{
	static_assert(sizeof(Splat2RowCoefficients) == 8 && sizeof(__half2) == 4 && sizeof(__half2_raw) == 4,
		"packed coefficient widths");
	const int pair = j >> 1;
	Splat4Coefficients coefficients;
	memcpy(&coefficients.rows, __builtin_assume_aligned(row.coefficients + pair, 16), sizeof(coefficients.rows));
	memcpy(&coefficients.slopes, __builtin_assume_aligned(collected.slope + pair, 8), sizeof(coefficients.slopes));
	return coefficients;
}

__device__ __forceinline__ Splat2 splat2(const CollectedSplats collected, const int j, const PixelRow row,
	const Splat4Coefficients& coefficients)
{
	const int pair = (j >> 1) & 1;
	return {collected.rgb[j >> 1],
		splat2Alpha({coefficients.rows[2 * pair], coefficients.rows[2 * pair + 1]}, coefficients.slopes[pair], row.lx)};
}

template <bool CONTRIBUTORS, bool NO_TILE_SPLIT>
__device__ __forceinline__ bool blendChunk(PixelBlend& px, const CollectedSplats collected, const int j_begin,
	const int j_end, const PixelRow row, const uint32_t member, const __half stop_T)
{
	bool second_skipped = false;
	if (j_end - j_begin == kBlendChunkSize)
	{
		constexpr int kStopStep = NO_TILE_SPLIT ? 4 : 2;
		Splat4Coefficients coefficients;
		Splat2 next;
		if constexpr (NO_TILE_SPLIT)
		{
			coefficients = loadFourCoefficients(collected, j_begin, row);
			next = splat2(collected, j_begin, row, coefficients);
		}
#pragma unroll
		for (int p = 0; p < kBlendChunkSize; p += kStopStep)
		{
			if (stopped(px.T(), stop_T))
			{
				if constexpr (!CONTRIBUTORS)
					return true;
				break;
			}
#pragma unroll
			for (int q = p; q < p + kStopStep; q += 2)
			{
				const Splat2 splats = NO_TILE_SPLIT ? next : splat2(collected, j_begin + q, row);
				if (NO_TILE_SPLIT && q + 2 < kBlendChunkSize)
				{
					const int next_j = j_begin + q + 2;
					if ((q + 2) % kStopStep == 0)
						coefficients = loadFourCoefficients(collected, next_j, row);
					next = splat2(collected, next_j, row, coefficients);
				}
				second_skipped = blendSplat2(px, splats, member + (uint32_t)q);
			}
		}
	}
	else
	{
		for (int j = j_begin; j < j_end; j += 2)
		{
			if (stopped(px.T(), stop_T))
			{
				if constexpr (!CONTRIBUTORS)
					return true;
				break;
			}
			second_skipped = blendSplat2(px, splat2(collected, j, row), member + (uint32_t)(j - j_begin));
		}
	}
	if constexpr (CONTRIBUTORS)
		return stopped(px.T(), stop_T) && px.last_contributor != member + (uint32_t)(j_end - j_begin);
	else
		return second_skipped && stopped(px.T(), stop_T);
}

constexpr uint32_t kColorFlush = 64u;
constexpr uint32_t kColorFlushMask = kColorFlush - 1u;
static_assert(kColorFlush >= kBlendChunkSize && (kColorFlush & kColorFlushMask) == 0u,
	"flushes lie on blend chunk boundaries");
constexpr int kTileSplitAlign = 1 << kMaxBucketShift;
static_assert(kTileSplitAlign % kColorFlush == 0 && BLOCK_SIZE % kTileSplitAlign == 0,
	"part starts must be colour-flush points");

template <bool SCALED, bool CHECKPOINTS>
__device__ __forceinline__ void renderWalk(const cg::thread_block& block, const uint32_t begin, const int count,
	const uint32_t* __restrict__ point_list, ProjectionView means2D_conic_opacity,
	const RGBOpacity* __restrict__ rgb_opacity, const CollectedSplats collected,
	const float2 pixf, const uint32_t local_pixel_id, const uint32_t bucket_mask, uint2* __restrict__ sampled_T_ar,
	bool& done, const uint32_t contributor, PixelBlend& px, uint32_t& bucket_slot, const float T_start = 1.0f)
{
	const int rounds = ((count + BLOCK_SIZE - 1) / BLOCK_SIZE);
	int toDo = count;
	const float2 ref2 = doubledTileReference(pixf, block.thread_rank());
	const PixelRow row = pixelRow(collected, block.thread_rank());
	const __half stop_T = stopThreshold(T_start);
	for (int i = 0; i < rounds; i++, toDo -= BLOCK_SIZE)
	{
		if (i != 0 && __syncthreads_count(done) == BLOCK_SIZE)
			break;

		const int pair_limit = fetchRound<true>(block, i, begin, count, toDo, point_list,
			means2D_conic_opacity, rgb_opacity, ref2, collected);
		const uint32_t round_base = contributor + (uint32_t)i * BLOCK_SIZE;
		const uint32_t exit_mask = CHECKPOINTS ? (bucket_mask & kColorFlushMask) : kColorFlushMask;
		for (int j_begin = 0; !done && j_begin < pair_limit; j_begin += kBlendChunkSize)
		{
			const uint32_t depth = (uint32_t)(i * BLOCK_SIZE + j_begin);
			if ((i | j_begin) != 0 && (depth & exit_mask) == 0u)
			{
				const float3 exit = blendedColor<SCALED>(px, T_start);
				if ((depth & kColorFlushMask) == 0u)
					flushColor(px, exit);
				if constexpr (CHECKPOINTS)
				{
					if ((depth & bucket_mask) == 0u)
						storeBucketState(sampled_T_ar, bucket_slot++, local_pixel_id,
							SCALED ? __float2half_rn(T_start * __half2float(px.T())) : px.T(), exit);
				}
			}
			done = blendChunk<CHECKPOINTS, !SCALED>(px, collected, j_begin,
				min(j_begin + kBlendChunkSize, pair_limit), row, round_base + (uint32_t)j_begin, stop_T);
		}
	}
}

__device__ __forceinline__ __half localExitTransmittance(const cg::thread_block& block,
	const uint32_t begin, const int count, const uint32_t* __restrict__ point_list,
	ProjectionView means2D_conic_opacity, const RGBOpacity* __restrict__ rgb_opacity,
	const CollectedSplats collected, const float2 pixf, bool done)
{
	__half T = __float2half_rn(kHalfColorScale);
	const int rounds = ((count + BLOCK_SIZE - 1) / BLOCK_SIZE);
	int toDo = count;
	const float2 ref2 = doubledTileReference(pixf, block.thread_rank());
	const PixelRow row = pixelRow(collected, block.thread_rank());
	const __half stop_T = stopThreshold(1.0f);
	for (int i = 0; i < rounds; i++, toDo -= BLOCK_SIZE)
	{
		if (i != 0 && __syncthreads_count(done) == BLOCK_SIZE)
			break;
		const int pair_limit = fetchRound<false>(block, i, begin, count, toDo, point_list,
			means2D_conic_opacity, rgb_opacity, ref2, collected);
		for (int j = 0; !done && j < pair_limit; j += 2)
		{
			if (stopped(T, stop_T))
				break;
			const Splat2Alpha splats = splat2Alpha(collected, j, row);
			if (!belowMinAlpha(__low2half(splats.power)))
				T = stepTransmittance(T, __low2half(splats.alpha));
			if (!belowMinAlpha(__high2half(splats.power)))
				T = stepTransmittance(T, __high2half(splats.alpha));
		}
		done = done || stopped(T, stop_T);
	}
	return T;
}

__device__ __forceinline__ void publishTileSplit(const cg::thread_block& block, uint32_t* flag)
{
	__threadfence();
	block.sync();
	if (block.thread_rank() == 0)
		cuda::atomic_ref<uint32_t, cuda::thread_scope_device>(*flag).store(1u, cuda::memory_order_release);
}

__device__ __forceinline__ void waitTileSplits(const cg::thread_block& block, uint32_t* flags, const int n)
{
	if (block.thread_rank() == 0)
	{
		for (int r = 0; r < n; ++r)
		{
			const cuda::atomic_ref<uint32_t, cuda::thread_scope_device> ready(flags[r]);
			while (ready.load(cuda::memory_order_acquire) == 0u)
				__nanosleep(64);
		}
	}
	block.sync();
}

constexpr uint32_t kTileSplitStopped = 0x80000000u;

template <bool TRAINING>
__device__ __forceinline__ uint32_t colorPlanePixels(const int W, const int H)
{
	return (uint32_t)W * (uint32_t)(TRAINING ? 2 * pixel2Rows(H) : H);
}

struct TilePixel
{
	float2 position;
	bool inside;
	uint32_t state, color;
};

template <bool TRAINING, bool CAMERA_BATCH>
__device__ __forceinline__ TilePixel tilePixel(
	const uint32_t tile_id, const TileGrid tiles, const int W, const int H, const uint32_t local_pixel_id)
{
	const TileCamera tile = tileCamera<CAMERA_BATCH>(tile_id, tiles);
	const uint32_t cam_id = tile.cam;

	uint2 pix_min = { tile.tile_x * BLOCK_X, tile.tile_y * BLOCK_Y };
	uint2 pix = { pix_min.x + local_pixel_id % BLOCK_X, pix_min.y + local_pixel_id / BLOCK_X };
	uint32_t pix_id = W * pix.y + pix.x;
	const uint32_t color_id = TRAINING ? 2 * (W * (pix.y >> 1) + pix.x) + (pix.y & 1) : pix_id;
	const uint32_t color = CAMERA_BATCH
		? cam_id * NUM_CHANNELS * colorPlanePixels<TRAINING>(W, H) + color_id : color_id;
	const uint32_t state = CAMERA_BATCH ? cam_id * colorPlanePixels<TRAINING>(W, H) + color_id : color_id;
	return {{ (float)pix.x, (float)pix.y }, pix.x < W && pix.y < H, state, color};
}

__device__ __forceinline__ void writeBucketTiles(
	const cg::thread_block& block, const uint32_t tile_id, const uint2 range,
	const uint32_t first_bucket, const int bucket_shift, const uint32_t last, uint32_t* __restrict__ bucket_to_tile)
{
	if (block.thread_rank() >= 32u)
		return;
	const uint32_t bucket_mask = FORWARD::bucketMask(bucket_shift);
	const uint32_t num_buckets = ((uint32_t)(range.y - range.x) + bucket_mask) >> bucket_shift;
	const uint32_t live_buckets = (__shfl_sync(kFullMask, last, 0) + bucket_mask) >> bucket_shift;
	for (uint32_t b = block.thread_rank(); b < num_buckets; b += 32u)
		bucket_to_tile[first_bucket + b] = b < live_buckets ? tile_id : kDeadBucket;
}

using ForwardVariant = FORWARD::Variant;
template <ForwardVariant VARIANT>
constexpr bool kStoresTraining = FORWARD::storesTraining(VARIANT);

template <ForwardVariant VARIANT>
using ForwardPixel = std::conditional_t<kStoresTraining<VARIANT> || VARIANT == ForwardVariant::kRenderFP16,
	__half, unsigned char>;

__device__ __forceinline__ void roundRGB(const float* rgb, __half (&color)[NUM_CHANNELS])
{
	#pragma unroll
	for (int ch = 0; ch < NUM_CHANNELS; ++ch)
		color[ch] = __float2half_rn(rgb[ch]);
}

template <ForwardVariant VARIANT>
__device__ __forceinline__ void storeRender(ForwardPixel<VARIANT>* __restrict__ out,
	const uint32_t plane, const uint32_t pixel, const __half (&color)[NUM_CHANNELS])
{
	if constexpr (kStoresTraining<VARIANT> || VARIANT == ForwardVariant::kRenderFP16)
	{
		#pragma unroll
		for (int ch = 0; ch < NUM_CHANNELS; ch++)
			out[ch * plane + pixel] = color[ch];
	}
	else
	{
		#pragma unroll
		for (int ch = 0; ch < NUM_CHANNELS; ch++)
			out[ch * plane + pixel] = quantizeU8(color[ch]);
	}
}

template <ForwardVariant VARIANT>
__device__ __forceinline__ void storePixel(ForwardPixel<VARIANT>* __restrict__ out_color,
	const uint32_t color_plane, const uint32_t color_pix_id, const float total[NUM_CHANNELS], const float T,
	const float* __restrict__ bg_color)
{
	float c[NUM_CHANNELS];
	#pragma unroll
	for (int ch = 0; ch < NUM_CHANNELS; ch++)
		c[ch] = total[ch] * kHalfColorInvScale + T * bg_color[ch];
	__half color[NUM_CHANNELS];
	roundRGB(c, color);
	storeRender<VARIANT>(out_color, color_plane, color_pix_id, color);
}

using BlockReduce = cub::BlockReduce<uint32_t, BLOCK_X, cub::BLOCK_REDUCE_WARP_REDUCTIONS, BLOCK_Y>;

template <ForwardVariant VARIANT>
__device__ __forceinline__ uint32_t storeTile(const cg::thread_block& block, const bool inside, uint32_t last, const __half last_T,
	const float (&total)[3], const float T, uint32_t* __restrict__ n_contrib, const uint32_t state_pix_id,
	ForwardPixel<VARIANT>* __restrict__ out_color, const uint32_t color_plane,
	const uint32_t color_pix_id, const float* __restrict__ bg_color,
	typename BlockReduce::TempStorage& temp_storage, uint32_t* __restrict__ max_contrib, const uint32_t tile_id)
{
	if (inside)
	{
		if constexpr (kStoresTraining<VARIANT>)
			reinterpret_cast<uint2*>(n_contrib)[state_pix_id] = make_uint2(last, __half_as_ushort(last_T));
		storePixel<VARIANT>(out_color, color_plane, color_pix_id, total, T, bg_color);
	}
	else
		last = 0u;
	if constexpr (kStoresTraining<VARIANT>)
	{
		last = BlockReduce(temp_storage).Reduce(last, cub::Max());
		if (block.thread_rank() == 0)
			max_contrib[tile_id] = last;
	}
	return last;
}

__device__ __forceinline__ int2 tileSplitSpan(const int depth, const int tile_split_len, const int n, const int p)
{
	const int last_begin = (n - 1) * tile_split_len - ((n * tile_split_len - depth) & ~(kTileSplitAlign - 1));
	return p + 1 == n ? make_int2(last_begin, depth)
		: make_int2(p * tile_split_len, min((p + 1) * tile_split_len, last_begin));
}

template <bool TRAINING>
__device__ __forceinline__ void loadTileSplit(const cg::thread_block& block, const FORWARD::TileSplit tile_split,
	const uint32_t i,
	const uint2* __restrict__ ranges, const uint32_t* __restrict__ per_tile_bucket_offset,
	const int bucket_shift, const int tile_split_len, uint32_t& s_tile,
	uint32_t& s_first_tile_split, uint32_t& s_tile_split, int2& s_span, uint32_t& s_slot_begin,
	uint32_t& s_last_tile_split)
{
	const uint32_t tile_id = tile_split.tile_split_list[i];
	const uint32_t first_tile_split = tile_split.tile_split_first[tile_id];

	const uint2 range = ranges[tile_id];
	const int depth = (int)(range.y - range.x);
	const int num_tile_splits = FORWARD::tileSplitCount(depth, tile_split_len);
	const int p = (int)(i - first_tile_split);
	if (block.thread_rank() == 0)
	{
		uint32_t first_bucket = 0;
		if constexpr (TRAINING)
			first_bucket = firstBucket(per_tile_bucket_offset, tile_id);
		const int2 span = tileSplitSpan(depth, tile_split_len, num_tile_splits, p);
		s_tile = tile_id;
		s_first_tile_split = first_tile_split;
		s_tile_split = (uint32_t)p;
		s_span = span;
		if constexpr (TRAINING)
			s_slot_begin = first_bucket + ((uint32_t)span.x >> bucket_shift);
		s_last_tile_split = p + 1 == num_tile_splits ? 1u : 0u;
	}
}


template <bool TRAINING>
__device__ __forceinline__ bool compositeEarlierTileSplits(const cg::thread_block& block,
	const FORWARD::TileSplit tile_split,
	const uint32_t first_tile_split, const int p, const uint32_t local_pixel_id, const bool last_tile_split,
	float& r_sum, float& g_sum, float& b_sum, __half& T, uint32_t& last, __half& last_T)
{
	waitTileSplits(block, tile_split.tile_split_color_ready + first_tile_split, p);
	bool earlier_stopped = false;
	uint32_t earlier_last = 0u;
	__half earlier_T = last_T;
	for (int r = 0; r < p && !earlier_stopped; ++r)
	{
		const uint32_t offset = (first_tile_split + r) * BLOCK_SIZE + local_pixel_id;
		__half exit_T, color[3];
		unpackBucketState(__ldcg(tile_split.pixels.tile_split_exit + offset), exit_T, color);
		r_sum += __half2float(color[0]);
		g_sum += __half2float(color[1]);
		b_sum += __half2float(color[2]);
		if (last_tile_split)
		{
			const uint32_t v = __ldcg(tile_split.pixels.tile_split_last + offset);
			if constexpr (TRAINING)
				if ((v & ~kTileSplitStopped) > earlier_last)
				{
					earlier_last = v & ~kTileSplitStopped;
					earlier_T = exit_T;
				}
			if (v & kTileSplitStopped)
			{
				earlier_stopped = true;
				T = exit_T;
			}
		}
	}
	if constexpr (TRAINING)
		if (last_tile_split)
		{
			last_T = earlier_stopped || earlier_last > last ? earlier_T : last_T;
			last = earlier_stopped ? earlier_last : max(last, earlier_last);
		}
	return earlier_stopped;
}

__device__ __forceinline__ float tileSplitStartTransmittance(
	const cg::thread_block& block, const FORWARD::TileSplit& tile_split, const uint32_t i,
	const uint32_t first_tile_split, const int p, const bool last_tile_split, const uint32_t begin, const int count,
	const uint32_t* __restrict__ point_list, ProjectionView means2D_conic_opacity,
	const RGBOpacity* __restrict__ rgb_opacity, const CollectedSplats collected, const float2 pixf, const bool inside,
	const uint32_t local_pixel_id)
{
	if (!last_tile_split)
	{
		const __half local_T = localExitTransmittance(
			block, begin, count, point_list, means2D_conic_opacity, rgb_opacity, collected, pixf, !inside);
		tile_split.pixels.tile_split_local_T[i * BLOCK_SIZE + local_pixel_id] = local_T;
		publishTileSplit(block, tile_split.tile_split_local_T_ready + i);
	}
	waitTileSplits(block, tile_split.tile_split_local_T_ready + first_tile_split, p);
	float T_start = 1.0f;
	for (int r = 0; r < p; ++r)
		T_start *= fmaxf(__half2float(__ldcg(tile_split.pixels.tile_split_local_T + (first_tile_split + r) * BLOCK_SIZE
			+ local_pixel_id)), 0.0f) * kHalfColorInvScale;
	return T_start;
}

__device__ __forceinline__ void addEarlierColorToBucketStates(uint2* __restrict__ sampled_T_ar,
	const uint32_t slot_begin, const uint32_t slot_end, const uint32_t local_pixel_id,
	const float before_r, const float before_g, const float before_b)
{
	for (uint32_t k = slot_begin; k < slot_end; ++k)
	{
		uint2& packed = sampled_T_ar[bucketStateIndex(k * BLOCK_SIZE + local_pixel_id)];
		__half T;
		__half prefix[3];
		unpackBucketState(packed, T, prefix);
		const __half2 rg = __halves2half2(prefix[0], prefix[1]);
		packed = packBucketState(packed, make_float3(__low2float(rg) + before_r,
			__high2float(rg) + before_g, __half2float(prefix[2]) + before_b));
	}
}

template <ForwardVariant VARIANT>
__device__ __noinline__ void renderTileSplits(const FORWARD::TileSplit tile_split, const uint32_t tile_splits,
	const uint2* __restrict__ ranges, const uint32_t* __restrict__ point_list,
	const uint32_t* __restrict__ per_tile_bucket_offset, uint32_t* __restrict__ bucket_to_tile,
	uint2* __restrict__ sampled_T_ar, const int bucket_shift, const int tile_split_len,
	const int W, const int H, const TileGrid tiles, ProjectionView means2D_conic_opacity,
	const RGBOpacity* __restrict__ rgb_opacity, uint32_t* __restrict__ n_contrib, uint32_t* __restrict__ max_contrib,
	const float* __restrict__ bg_color, ForwardPixel<VARIANT>* __restrict__ out_color, const CollectedSplats collected,
	typename BlockReduce::TempStorage& temp_storage)
{
	constexpr bool TRAINING = kStoresTraining<VARIANT>;
	constexpr bool CAMERA_BATCH = VARIANT == ForwardVariant::kTrainingBatch;
	auto block = cg::this_thread_block();
	const uint32_t local_pixel_id = block.thread_rank();
	const uint32_t color_plane = colorPlanePixels<TRAINING>(W, H);
	const uint32_t bucket_mask = TRAINING ? FORWARD::bucketMask(bucket_shift) : 0u;
	__shared__ uint32_t s_tile, s_first_tile_split, s_tile_split, s_slot_begin, s_last_tile_split, s_work;
	__shared__ int2 s_span;
	for (;;)
	{
		if (block.thread_rank() == 0)
			s_work = atomicAdd(tile_split.render_work_counter, 1u);
		block.sync();
		const uint32_t i = s_work;
		if (i >= tile_splits)
			break;
		loadTileSplit<TRAINING>(block, tile_split, i, ranges, per_tile_bucket_offset,
			bucket_shift, tile_split_len, s_tile, s_first_tile_split, s_tile_split, s_span, s_slot_begin,
			s_last_tile_split);
		block.sync();
		const uint32_t tile_id = s_tile;
		const uint32_t first_tile_split = s_first_tile_split;
		const int p = (int)s_tile_split;

		const uint2 range = ranges[tile_id];
		const int tile_split_begin = s_span.x;
		const int tile_split_end = s_span.y;
		const auto [pixf, inside, state_pix_id, color_pix_id] =
			tilePixel<TRAINING, CAMERA_BATCH>(tile_id, tiles, W, H, local_pixel_id);

		const bool last_tile_split = s_last_tile_split != 0u;
		const float T_start = p > 0
			? tileSplitStartTransmittance(block, tile_split, i, first_tile_split, p, last_tile_split,
				range.x + (uint32_t)tile_split_begin, tile_split_end - tile_split_begin, point_list,
				means2D_conic_opacity, rgb_opacity,
				collected, pixf, inside, local_pixel_id)
			: 1.0f;

		bool done = !inside;
		PixelBlend px = startBlend();
		uint32_t bucket_slot = TRAINING ? s_slot_begin : 0u;
		renderWalk<true,
			TRAINING>(block, range.x + (uint32_t)tile_split_begin, tile_split_end - tile_split_begin, point_list,
			means2D_conic_opacity, rgb_opacity, collected, pixf, local_pixel_id, bucket_mask, sampled_T_ar,
			done, (uint32_t)tile_split_begin, px, bucket_slot, T_start);
		const __half T_true = __float2half_rn(T_start * __half2float(px.T()));

		if (!last_tile_split && !done)
		{
			const float3 exit = blendedColor<true>(px, T_start);
			flushColor(px, exit);
			if constexpr (TRAINING)
				storeBucketState(sampled_T_ar, bucket_slot++, local_pixel_id, T_true, exit);
		}
		if (p == 0)
		{
			tile_split.pixels.tile_split_local_T[i * BLOCK_SIZE + local_pixel_id] = px.T();
			publishTileSplit(block, tile_split.tile_split_local_T_ready + i);
		}
		const float3 own = blendedColor<true>(px, T_start);
		if (!last_tile_split)
		{
			tile_split.pixels.tile_split_exit[i * BLOCK_SIZE + local_pixel_id] = packBucketState(T_true, own);
			tile_split.pixels.tile_split_last[i * BLOCK_SIZE + local_pixel_id] =
				(TRAINING ? px.last_contributor : 0u) | ((inside && done) ? kTileSplitStopped : 0u);
			publishTileSplit(block, tile_split.tile_split_color_ready + i);
		}

		float before_r = 0.0f, before_g = 0.0f, before_b = 0.0f;
		__half stop_T = T_true;
		uint32_t last = px.last_contributor;
		__half last_T = T_true;
		bool earlier_stopped = false;
		if (p > 0 && (TRAINING || last_tile_split))
		{
			earlier_stopped = compositeEarlierTileSplits<TRAINING>(block, tile_split, first_tile_split, p, local_pixel_id,
				last_tile_split,
				before_r, before_g, before_b, stop_T, last, last_T);
			if constexpr (TRAINING)
				addEarlierColorToBucketStates(sampled_T_ar, s_slot_begin, bucket_slot, local_pixel_id,
					before_r, before_g, before_b);
		}
		if (last_tile_split)
		{
			const float T = __half2float(stop_T) * kHalfColorInvScale;
			float total[NUM_CHANNELS] = {before_r, before_g, before_b};
			if (!earlier_stopped)
			{
				total[0] += own.x;
				total[1] += own.y;
				total[2] += own.z;
			}
			last = storeTile<VARIANT>(block, inside, last, last_T, total, T, n_contrib, state_pix_id, out_color,
				color_plane, color_pix_id, bg_color, temp_storage, max_contrib, tile_id);
			if constexpr (TRAINING)
				writeBucketTiles(block, tile_id, range, firstBucket(per_tile_bucket_offset, tile_id),
					bucket_shift, last, bucket_to_tile);
		}

		block.sync();
	}
}

__device__ __forceinline__ uint32_t orderedTile(const uint32_t linear_tile, const FORWARD::TileOrderTable& tile_order)
{
	uint32_t tile_id = linear_tile;
	if (tile_order.order[0] != nullptr)
	{
		uint32_t cam;
		const uint32_t rank = divide(linear_tile, tile_order.cameras, cam);
		const uint32_t* order = tile_order.order[0];
		#pragma unroll
		for (uint32_t c = 1; c < kMaxBatchViews; ++c)
			order = cam == c ? tile_order.order[c] : order;
		tile_id = cam * tile_order.tiles_per_camera + order[rank];
	}
	return tile_id;
}

template <ForwardVariant VARIANT>
__device__ __forceinline__ void renderTile(const cg::thread_block& block, const uint32_t tile_id,
	const FORWARD::TileSplit& tile_split, const uint2* __restrict__ ranges, const uint32_t* __restrict__ point_list,
	const uint32_t* __restrict__ per_tile_bucket_offset, uint32_t* __restrict__ bucket_to_tile,
	uint2* __restrict__ sampled_T_ar, const int W, const int H, const TileGrid& tiles,
	ProjectionView means2D_conic_opacity, const RGBOpacity* __restrict__ rgb_opacity,
	uint32_t* __restrict__ n_contrib, uint32_t* __restrict__ max_contrib, const float* __restrict__ bg_color,
	ForwardPixel<VARIANT>* __restrict__ out_color, const CollectedSplats collected,
	typename BlockReduce::TempStorage& temp_storage)
{
	constexpr bool TRAINING = kStoresTraining<VARIANT>;
	constexpr bool CAMERA_BATCH = VARIANT == ForwardVariant::kTrainingBatch;
	const uint32_t local_pixel_id = block.thread_rank();
	const uint32_t color_plane = colorPlanePixels<TRAINING>(W, H);

	const uint2 range = ranges[tile_id];
	const uint32_t tile_split_first = __ldg(tile_split.tile_split_first + tile_id);
	if (tile_split_first < FORWARD::kNoTileSplit)
		return;
	const int bucket_shift = (int)FORWARD::bucketWordShift(tile_split_first);
	const uint32_t bucket_mask = TRAINING ? FORWARD::bucketMask(bucket_shift) : 0u;
	const auto [pixf, inside, state_pix_id, color_pix_id] =
		tilePixel<TRAINING, CAMERA_BATCH>(tile_id, tiles, W, H, local_pixel_id);
	bool done = !inside;
	uint32_t first_bucket = 0;
	if constexpr (TRAINING)
		first_bucket = firstBucket(per_tile_bucket_offset, tile_id);

	PixelBlend px = startBlend();
	uint32_t bucket_slot = first_bucket;
	renderWalk<false, TRAINING>(block, range.x, (int)(range.y - range.x), point_list,
		means2D_conic_opacity, rgb_opacity, collected, pixf, local_pixel_id, bucket_mask, sampled_T_ar,
		done, 0u, px, bucket_slot);

	const float3 color = blendedColor<false>(px, 1.0f);
	const float total[NUM_CHANNELS] = {color.x, color.y, color.z};
	const uint32_t last = storeTile<VARIANT>(block, inside,
		px.last_contributor, px.T(), total,
		__half2float(px.T()) * kHalfColorInvScale, n_contrib, state_pix_id,
		out_color, color_plane, color_pix_id,
		bg_color, temp_storage, max_contrib, tile_id);
	if constexpr (TRAINING)
		writeBucketTiles(block, tile_id, range, first_bucket, bucket_shift, last, bucket_to_tile);
}

template <ForwardVariant VARIANT>
__global__ void __launch_bounds__(BLOCK_X * BLOCK_Y)
renderCUDA(const FORWARD::TileSplit tile_split, const uint2* __restrict__ ranges,
	const uint32_t* __restrict__ point_list,
	const uint32_t* __restrict__ per_tile_bucket_offset, uint32_t* __restrict__ bucket_to_tile,
	uint2* __restrict__ sampled_T_ar, int W, int H, const __grid_constant__ TileGrid tiles,
	ProjectionView means2D_conic_opacity, const RGBOpacity* __restrict__ rgb_opacity,
	uint32_t* __restrict__ n_contrib, uint32_t* __restrict__ max_contrib, const float* __restrict__ bg_color,
	ForwardPixel<VARIANT>* __restrict__ out_color, const __grid_constant__ FORWARD::TileOrderTable tile_order)
{
	auto block = cg::this_thread_block();
	const uint32_t linear_block = block.group_index().x;

	__shared__ __align__(16) Splat2RowCoefficients collected_rows[BLOCK_Y * (BLOCK_SIZE / 2)];
	__shared__ __align__(8) __half2 collected_slope[BLOCK_SIZE / 2];
	__shared__ Splat2RGB collected_rgb[BLOCK_SIZE / 2];
	const CollectedSplats collected = {collected_rows, collected_slope, collected_rgb};
	__shared__ typename BlockReduce::TempStorage temp_storage;
	if ((int)linear_block >= tile_split.num_workers)
		renderTile<VARIANT>(block, orderedTile(linear_block - (uint32_t)tile_split.num_workers, tile_order),
			tile_split, ranges, point_list, per_tile_bucket_offset, bucket_to_tile, sampled_T_ar, W, H, tiles,
			means2D_conic_opacity, rgb_opacity, n_contrib, max_contrib, bg_color, out_color, collected, temp_storage);
	else
	{
		const uint32_t tile_splits = min(*tile_split.tile_split_count, tile_split.tile_split_cap);
		if (linear_block >= tile_splits)
			return;
		const uint2 image_plan = __ldg(tile_split.image_plan);
		renderTileSplits<VARIANT>(tile_split, tile_splits, ranges, point_list,
			per_tile_bucket_offset, bucket_to_tile, sampled_T_ar, (int)image_plan.y, (int)image_plan.x,
			W, H, tiles, means2D_conic_opacity, rgb_opacity, n_contrib, max_contrib,
			bg_color, out_color, collected, temp_storage);
	}
}

void FORWARD::render(const dim3 grid, dim3 block, Variant variant, const TileSplit& tile_split, const uint2* ranges,
	const uint32_t* point_list, const uint32_t* per_tile_bucket_offset, uint32_t* bucket_to_tile, uint2* sampled_T_ar,
	int W, int H, ProjectionView means2D_conic_opacity, const RGBOpacity* rgb_opacity, uint32_t* n_contrib,
	uint32_t* max_contrib, const float* bg_color, void* out_color, const TileOrderTable& tile_order,
	cudaStream_t stream, launch_graph::List* record)
{
	const auto launch = [&](auto kernel, auto* pixels) {
		launch_graph::launchOrRecord(stream, record, kernel, grid, block, 0u, tile_split, ranges,
			point_list, per_tile_bucket_offset, bucket_to_tile, sampled_T_ar, W, H, tileGrid(W, H),
			means2D_conic_opacity, rgb_opacity, n_contrib, max_contrib, bg_color, pixels, tile_order);
	};
	switch (variant)
	{
	case Variant::kTraining:
		launch(renderCUDA<Variant::kTraining>, static_cast<__half*>(out_color));
		break;
	case Variant::kTrainingBatch:
		launch(renderCUDA<Variant::kTrainingBatch>, static_cast<__half*>(out_color));
		break;
	case Variant::kRender:
		launch(renderCUDA<Variant::kRender>, static_cast<unsigned char*>(out_color));
		break;
	case Variant::kRenderFP16:
		launch(renderCUDA<Variant::kRenderFP16>, static_cast<__half*>(out_color));
		break;
	}
}

constexpr int kFillBackgroundThreads = 256;
template <ForwardVariant VARIANT>
__global__ void __launch_bounds__(kFillBackgroundThreads) fillBackgroundCUDA(const int W, const int H,
	const float* __restrict__ bg_color, ForwardPixel<VARIANT>* __restrict__ out)
{
	const uint32_t x = blockIdx.x * blockDim.x + threadIdx.x;
	const uint32_t y = blockIdx.y;
	if (x < W)
	{
		__half color[NUM_CHANNELS];
		roundRGB(bg_color, color);
		storeRender<VARIANT>(out, colorPlanePixels<false>(W, H), y * W + x, color);
	}
}

template <FORWARD::Variant VARIANT>
void FORWARD::fillBackground(const int W, const int H, const float* bg_color, void* out, cudaStream_t stream)
{
	launch_graph::launchKernel(stream, fillBackgroundCUDA<VARIANT>, dim3(blocksFor(W, kFillBackgroundThreads), H),
		kFillBackgroundThreads, 0, W, H, bg_color, static_cast<ForwardPixel<VARIANT>*>(out));
}

template void FORWARD::fillBackground<FORWARD::Variant::kRender>(int, int, const float*, void*, cudaStream_t);
template void FORWARD::fillBackground<FORWARD::Variant::kRenderFP16>(int, int, const float*, void*, cudaStream_t);



int FORWARD::trainingResidentBlocks(int B)
{
	const auto kernel = B == 1 ? renderCUDA<Variant::kTraining> : renderCUDA<Variant::kTrainingBatch>;
	int blocks = 0;
	requireCuda(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&blocks, kernel, BLOCK_X * BLOCK_Y, 0),
		"tile split render occupancy query");
	return requireResidentBlocks(blocks, "tile split render");
}

void FORWARD::loadTrainingKernels(int B)
{
	loadKernels("forward kernel load", walkLargeSplatsCUDA);
	if (B == 1)
		loadKernels("forward kernel load", preprocessCUDA<false, false>, preprocessCUDA<true, false>,
			renderCUDA<Variant::kTraining>);
	else
		loadKernels("forward kernel load", preprocessCUDA<false, true>, preprocessCUDA<true, true>,
			renderCUDA<Variant::kTrainingBatch>);
}

void FORWARD::loadRenderKernels(bool empty)
{
	if (empty)
		loadKernels("background kernel load", fillBackgroundCUDA<Variant::kRender>);
	else
		loadKernels("render kernel load", preprocessCUDA<false, false>, preprocessCUDA<true, false>,
			walkLargeSplatsCUDA, renderCUDA<Variant::kRender>);
}
