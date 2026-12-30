#pragma once
#include "rasterizer/projection.cuh"
#include <cfloat>

__device__ inline float2 computeEllipseIntersection(const float4 con_o, const float disc, const float t, const float2 p,
	const bool along_y, const float u_line, const float inv_a_v)
{
	const float h = u_line - (along_y ? p.y : p.x);
	const float a_v = along_y ? con_o.x : con_o.z;
	// A tile edge at a rounded projection limit can lie just beyond tangency.
	const float root = sqrtApprox(fmaxf(0.0f, disc * h * h + t * a_v));
	const float p_v = along_y ? p.x : p.y;
	return { (-con_o.y * h - root) * inv_a_v + p_v, (-con_o.y * h + root) * inv_a_v + p_v };
}

__device__ __forceinline__ uint64_t packBinningKeyPayload(uint64_t key, uint32_t value, int packed_begin_bit,
	int packed_end_bit)
{
	const uint64_t low_mask = (uint64_t(1) << packed_begin_bit) - 1u;
	const uint64_t payload = uint64_t(value);
	const uint64_t sorted_mask = ((uint64_t(1) << packed_end_bit) - 1u) & ~low_mask;
	return (key & sorted_mask) | (payload & low_mask) | ((payload >> packed_begin_bit) << packed_end_bit);
}

__device__ __forceinline__ uint32_t encodePackedSortDepth(float depth, int packed_begin_bit, float depth_scale)
{
	const int depth_bits = kPairKeyDepthBudget - packed_begin_bit;
	const uint32_t max_depth_key = (uint32_t(1) << depth_bits) - 1u;
	const float q = divApprox(depth, depth + depth_scale);
	const uint32_t depth_key = min(__float2uint_rd(q * (float)(uint32_t(1) << depth_bits)), max_depth_key);
	return depth_key << packed_begin_bit;
}

__device__ __forceinline__ uint64_t packedBinningSentinelKey(int packed_begin_bit, int packed_end_bit)
{
	uint64_t key = ((uint64_t)0xFFFFFFFFu) << kPairKeyDepthBudget;
	const float sentinel_depth = FLT_MAX;
	key |= __float_as_uint(sentinel_depth);
	return packBinningKeyPayload(key, 0xFFFFFFFFu, packed_begin_bit, packed_end_bit);
}

__device__ __forceinline__ void padSentinels(uint64_t* keys, const uint32_t base, const uint32_t from,
	const uint32_t to, const int packed_begin_bit, const int packed_end_bit)
{
	const uint64_t sentinel = packedBinningSentinelKey(packed_begin_bit, packed_end_bit);
	for (uint32_t f = from; f < to; ++f)
		keys[base + f] = sentinel;
}

struct PairKeyEmit
{
	uint64_t* keys;
	uint32_t off, idx, tile_base, max_emit;
	float depth, depth_scale;
	int packed_begin_bit, packed_end_bit;
};


struct TileWalkGeometry {
	bool valid;
	bool along_y;
	float disc, t, pixel_trim, cut_t, cut_shift;
	float inv_a_v;
	float2 lo, hi;
	float u_at_v_lo, u_at_v_hi;
	int2 rect_lo, rect_hi;
	int2 cut_lo, cut_hi;
};

__device__ __forceinline__ int2 sliceTiles(
	const TileWalkGeometry& g, const float u0, const float u1, const float2 lower, const float2 upper,
	const float inv_tile_v, const int2 rect_lo, const int2 rect_hi, float4 con_o, float2 p)
{
	const bool holds_v_lo = u0 <= g.u_at_v_lo && g.u_at_v_lo < u1;
	const bool holds_v_hi = u0 <= g.u_at_v_hi && g.u_at_v_hi < u1;
	float v_lo = holds_v_lo ? g.lo.y : min(lower.x, upper.x);
	float v_hi = holds_v_hi ? g.hi.y : max(lower.y, upper.y);
	if (g.pixel_trim > 0.f && v_hi >= v_lo) {
		// Clip the inflated ellipse to the strip's pixel centres. A convex ellipse
		// reaches each vertical extremum at the unconstrained point or a strip edge.
		const float u = g.along_y ? p.y : p.x;
		const float end = u1 - g.pixel_trim;
		const float left = fminf(end, fmaxf(u0, u + g.cut_shift));
		const float right = fminf(end, fmaxf(u0, u - g.cut_shift));
		const float low = computeEllipseIntersection(con_o,g.disc,g.cut_t,p,g.along_y,left,g.inv_a_v).x;
		const float high = computeEllipseIntersection(con_o,g.disc,g.cut_t,p,g.along_y,right,g.inv_a_v).y;
		v_lo = fmaxf(v_lo, low + g.pixel_trim);
		v_hi = fminf(v_hi, high);
	}
	return { max(rect_lo.y, min(rect_hi.y, (int)(v_lo * inv_tile_v))),
		min(rect_hi.y, max(rect_lo.y, (int)(v_hi * inv_tile_v + 1))) };
}

__device__ __forceinline__ uint32_t walkTileId(const bool along_y, const int u, const int v, const dim3 grid)
{
	return along_y ? (u * grid.x + v) : (v * grid.x + u);
}

__device__ __forceinline__ uint64_t tileKey(uint32_t base, uint32_t tile)
{
	return uint64_t(base + tile) << kPairKeyDepthBudget;
}

__device__ __forceinline__ float2 firstSpan(const TileWalkGeometry& g, float4 con_o, float2 p, float u)
{
	return g.lo.x <= u ? computeEllipseIntersection(con_o, g.disc, g.t, p, g.along_y, u, g.inv_a_v)
		: float2{g.hi.y, g.lo.y};
}

enum TileWalkMode { Count, TestRectangle, Emit };
template <TileWalkMode purpose>
__device__ inline uint32_t processTiles(
	const TileWalkGeometry& g, const float4 con_o, const float2 p, const dim3 grid, const PairKeyEmit emit)
{
	const int2 rect_lo = purpose == TestRectangle ? g.rect_lo : g.cut_lo;
	const int2 rect_hi = purpose == TestRectangle ? g.rect_hi : g.cut_hi;
	const float tile_u = g.along_y ? BLOCK_Y : BLOCK_X;
	const float inv_tile_v = g.along_y ? 1.0f / BLOCK_X : 1.0f / BLOCK_Y;
	uint64_t key_without_tile = 0u;
	if constexpr (purpose == Emit)
	{
		const uint32_t depth_key = encodePackedSortDepth(emit.depth, emit.packed_begin_bit, emit.depth_scale);
		key_without_tile = packBinningKeyPayload(depth_key, emit.idx, emit.packed_begin_bit, emit.packed_end_bit);
	}
	const float2 empty_span = { g.hi.y, g.lo.y };
	float u0 = rect_lo.x * tile_u;
	float2 lower = firstSpan(g, con_o, p, u0);
	float2 upper = empty_span;
	uint32_t touched = 0, off = emit.off;
	for (int u = rect_lo.x; u < rect_hi.x; ++u)
	{
		const float u1 = u0 + tile_u;
		if (u1 <= g.hi.x)
			upper = computeEllipseIntersection(con_o, g.disc, g.t, p, g.along_y, u1, g.inv_a_v);
		const int2 tiles = sliceTiles(g, u0, u1, lower, upper, inv_tile_v, rect_lo, rect_hi, con_o, p);
		if constexpr (purpose == Emit)
		{
			for (int v = tiles.x; v < tiles.y; ++v)
				if (++touched <= emit.max_emit)
					emit.keys[off++] = key_without_tile | tileKey(emit.tile_base, walkTileId(g.along_y, u, v, grid));
		}
		else
			touched += (uint32_t)max(0, tiles.y - tiles.x);
		if (purpose == TestRectangle && touched != 0)
			break;
		lower = upper;
		u0 = u1;
	}
	return touched;
}

constexpr float kCutoffMarginBase = 0.0625f;
constexpr float kCutoffMarginTerms = 1.0f / 262144.0f;

__device__ __forceinline__ TileWalkGeometry prepareTileWalk(
	const float2 p, const float4 con_o, const dim3 grid, const float compact_box_mult, const float2 last_pixel)
{
	TileWalkGeometry g;
	g.valid = false;
	const float disc = con_o.y * con_o.y - con_o.x * con_o.z;
	const float t_full = log2Approx(con_o.w * kInverseMinAlpha);
	const float t = t_full;
	if (!(con_o.x > 0.0f && disc < 0.0f && isfinite(disc) && t >= 0.0f && isfinite(t)))
		return g;

	// For q^T Q q <= t, the squared coordinate radii are the diagonal of t Q^-1.
	const float inv_neg_disc = rcpApprox(-disc);
	const float scale = t * inv_neg_disc;
	const float2 radius = { sqrtApprox(scale * con_o.z), sqrtApprox(scale * con_o.x) };
	const float2 lo = { p.x - radius.x, p.y - radius.y };
	const float2 hi = { p.x + radius.x, p.y + radius.y };

	const int2 rect_lo = { max(0, min((int)grid.x, (int)(lo.x / BLOCK_X))),
		max(0, min((int)grid.y, (int)(lo.y / BLOCK_Y))) };
	const int2 rect_hi = { max(0, min((int)grid.x, (int)(hi.x / BLOCK_X + 1))),
		max(0, min((int)grid.y, (int)(hi.y / BLOCK_Y + 1))) };
	const int tiles_x = rect_hi.x - rect_lo.x;
	const int tiles_y = rect_hi.y - rect_lo.y;
	if (tiles_x * tiles_y == 0)
		return g;

	const float cut_t = t_full + kCutoffMarginBase + kCutoffMarginTerms
		* (8.0f * con_o.x * con_o.z * inv_neg_disc * t_full + 256.0f * con_o.x + 64.0f * con_o.z);
	const float half_x = sqrtApprox(cut_t * con_o.z * inv_neg_disc);
	const float half_y = sqrtApprox(cut_t * con_o.x * inv_neg_disc);
	const int2 pix_min = { (int)fmaxf(ceilf(p.x - half_x), 0.0f), (int)fmaxf(ceilf(p.y - half_y), 0.0f) };
	const int2 pix_max = { (int)fminf(floorf(p.x + half_x), last_pixel.x),
		(int)fminf(floorf(p.y + half_y), last_pixel.y) };
	static_assert(BLOCK_X == 1 << 4 && BLOCK_Y == 1 << 3, "tile shifts are log2 of the tile size");
	const int2 cut_lo = { max(rect_lo.x, pix_min.x >> 4), max(rect_lo.y, pix_min.y >> 3) };
	int2 cut_hi = { min(rect_hi.x, (pix_max.x >> 4) + 1), min(rect_hi.y, (pix_max.y >> 3) + 1) };
	if (pix_min.x > pix_max.x || pix_min.y > pix_max.y)
		cut_hi.x = cut_lo.x;

	const bool along_y = tiles_y < tiles_x;
	const auto uv = [along_y](const auto xy) { return along_y ? decltype(xy){xy.y, xy.x} : xy; };
	// At each v extremum the u derivative vanishes, so a_u * du + b * dv = 0.
	const float u = along_y ? p.y : p.x;
	const float radius_v = along_y ? radius.x : radius.y;
	const float inv_a_u = rcpApprox(along_y ? con_o.z : con_o.x);
	const float shift = con_o.y * radius_v * inv_a_u;
	// Preserve the full-opacity cutoff. Only remove the inter-pixel gap,
	// never a whole pixel of support, even on a very large splat.
	g.pixel_trim = compact_box_mult < 1.f && tiles_x > 1 && tiles_y > 1
		? fminf(.999f, fmaxf(radius.x,radius.y) * (1.f - sqrtApprox(compact_box_mult))) : 0.f;
	g.cut_t = cut_t;
	g.cut_shift = con_o.y * (along_y ? half_x : half_y) * inv_a_u;
	g.along_y = along_y;
	g.disc = disc;
	g.t = t;
	g.inv_a_v = rcpApprox(along_y ? con_o.x : con_o.z);
	g.lo = uv(lo);
	g.hi = uv(hi);
	g.u_at_v_lo = u + shift;
	g.u_at_v_hi = u - shift;
	g.rect_lo = uv(rect_lo);
	g.rect_hi = uv(rect_hi);
	g.cut_lo = uv(cut_lo);
	g.cut_hi = uv(cut_hi);
	g.valid = true;
	return g;
}

__device__ __forceinline__ bool rectangleTouched(const TileWalkGeometry& g, float2 p, float4 con_o, dim3 grid)
{
	auto full = g;
	full.pixel_trim = 0.f;
	return processTiles<TestRectangle>(full, con_o, p, grid, PairKeyEmit{}) != 0u;
}

__device__ __forceinline__ void writePairKeys(const float2 p, const float4 con_o, const dim3 grid,
	const float compact_box_mult, const float2 last_pixel, const PairKeyEmit emit)
{
	const auto geometry = prepareTileWalk(p, con_o, grid, compact_box_mult, last_pixel);
	const uint32_t written = geometry.valid ? processTiles<Emit>(geometry, con_o, p, grid, emit) : 0u;
	if (written != emit.max_emit)
		padSentinels(emit.keys, emit.off, written, emit.max_emit, emit.packed_begin_bit, emit.packed_end_bit);
}
