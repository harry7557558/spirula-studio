// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#include "rasterizer/kernels.h"

#include "common/cuda.cuh"
#include "common/overflow.cuh"
#include "rasterizer/projection.cuh"
#include "training/adam.cuh"

#include <algorithm>
#include <cuda_pipeline.h>
namespace cg = cooperative_groups;
REGISTER_PAIR_OVERFLOW_TU

__device__ __forceinline__ __half2 half2Masked(const __half2 value, const uint32_t mask)
{
	__half2 output = value;
	*reinterpret_cast<unsigned int*>(&output) &= mask;
	return output;
}

struct __align__(16) BucketSlot
{
	Mean2DConicOpacity mean2D_conic_opacity;
	RGBOpacity appearance;
	int gid;
};
static_assert(sizeof(BucketSlot) == 32, "BucketSlot must stay a 32B record");

struct __align__(16) PreparedSlot
{
	float2 xy;
	float3 conic;
	int gid;
	RGBOpacity appearance;
};
static_assert(sizeof(PreparedSlot) == sizeof(BucketSlot), "a slot is prepared in place");
constexpr int bucketSlotBytes() { return (int)sizeof(BucketSlot); }


constexpr int kBucketLanePixel2 = BLOCK_Y / 2;
constexpr uint32_t kHalfWarp = 16u;
static_assert(BLOCK_X == (int)kHalfWarp && BLOCK_Y == 8, "a half-warp holds the columns of one tile");

struct BucketReduction
{
	char* base;
	uint32_t stride_bytes;
	float scale;
	float opacity;
	uint32_t on;
	uint32_t color_weight, moment_weight, quad_weight;
};

struct ConicTerms
{
	float H, hb, K, c;
};
__device__ __forceinline__ ConicTerms conicTerms(const float3 conic, const float dx)
{
	return {conic.x * dx, conic.y, conic.y * dx, conic.z};
}

struct BucketSums
{
	__half2 grad_color[NUM_CHANNELS];
	__half2 w0, w1, w2, s_ax, s_ay;
	uint32_t maxT_hit;
};

struct AbsRowTerms
{
	__half2 x0, y0, hb, c;
};

struct BucketPixel2Gate
{
	uint32_t valid;
	__half2 alpha;
};

__device__ __forceinline__ unsigned long long mulWide(const uint32_t a, const uint32_t b)
{
	unsigned long long r;
	asm("mul.wide.u32 %0, %1, %2;" : "=l"(r) : "r"(a), "r"(b));
	return r;
}
__device__ __forceinline__ uint32_t half2Bits(const __half2 h)
{
	return *reinterpret_cast<const uint32_t*>(&h);
}
__device__ __forceinline__ __half2 bitsHalf2(const uint32_t b)
{
	return *reinterpret_cast<const __half2*>(&b);
}

template <uint32_t BIT>
__device__ __forceinline__ uint32_t laneSelect(const uint32_t lane, const uint32_t a, const uint32_t b)
{
	uint32_t r;
	asm("{ .reg .pred p; .reg .b32 t; and.b32 t, %1, %2; setp.ne.b32 p, t, 0; selp.b32 %0, %3, %4, p; }"
		: "=r"(r) : "r"(lane), "n"(BIT), "r"(a), "r"(b));
	return r;
}
template <uint32_t BIT>
__device__ __forceinline__ float laneSelect(const uint32_t lane, const float a, const float b)
{
	return __uint_as_float(laneSelect<BIT>(lane, __float_as_uint(a), __float_as_uint(b)));
}

template <bool ABS_GRAD>
__device__ __forceinline__ BucketReduction bucketReductionLane(const uint32_t lane, const int W, const int H,
	const float pair_inv_scale, Mean2DConicColorGrad* dL_dmean2D_conic_color, float2* dL_dmean2D_abs,
		float* dL_dopacity)
{
	constexpr float kConicReductionScale = -0.5f * kHalfColorInvScale;
	float* const gradient = &dL_dmean2D_conic_color->dL_dmean2D.x;
	float* const dL_dmean2D_abs_floats = reinterpret_cast<float*>(dL_dmean2D_abs);
	BucketReduction reduction;
	reduction.base = nullptr;
	reduction.stride_bytes = (uint32_t)sizeof(Mean2DConicColorGrad);
	reduction.scale = kConicReductionScale;
	reduction.opacity = 0.0f;
	reduction.on = 1u;
	const int n = (int)(lane / 4u), j = n / 2, jd = (int)(lane % 4u);
	const auto weight = [lane](const int w) {
		return __shfl_sync(kFullMask, half2Bits(__float2half2_rn((float)w)), lane);
	};
	reduction.color_weight = weight(n == 6);
	reduction.moment_weight = weight(n == 6 ? 0 : n % 2 == 0 || n == 7 ? 1 : j - jd);
	reduction.quad_weight = weight(n % 2 == 0 ? (jd - j) * (jd - j) : 1);
	constexpr float kMeanUnits = 2.0f / kLog2e;
	const uint32_t c = lane % kHalfWarp;
	switch (c)
	{
	case 0:
		reduction.base = reinterpret_cast<char*>(gradient);
		reduction.scale = -1.0f * W * kConicReductionScale * kMeanUnits;
		break;
	case 8:
		reduction.base = reinterpret_cast<char*>(gradient + 1);
		reduction.scale = -1.0f * H * kConicReductionScale * kMeanUnits;
		break;
	case 4: reduction.base = reinterpret_cast<char*>(gradient + 2); break;
	case 12: reduction.base = reinterpret_cast<char*>(gradient + 3); break;
	case 1: reduction.base = reinterpret_cast<char*>(gradient + 4); break;
	case 7:
		reduction.base = reinterpret_cast<char*>(dL_dopacity);
		reduction.stride_bytes = 4u;
		reduction.scale = kHalfColorInvScale;
		reduction.opacity = 1.0f;
		break;
	case 3: case 11: case 15:
		reduction.base = reinterpret_cast<char*>(&dL_dmean2D_conic_color->dL_dcolors.x + c / 6u);
		reduction.scale = kHalfColorInvScale;
		break;
	case 2: case 10:
		reduction.on = (uint32_t)ABS_GRAD;
		reduction.base = reinterpret_cast<char*>(dL_dmean2D_abs_floats + (c == 10u));
		reduction.stride_bytes = 8u;
		reduction.scale = (c == 10u ? 1.0f * H : 1.0f * W) * -kConicReductionScale * kMeanUnits;
		break;
	default: reduction.on = 0u; break;
	}
	reduction.scale *= pair_inv_scale;
	return reduction;
}

__device__ __forceinline__ float4 mma16816(const __half2 a0, const __half2 a1, const __half2 a2, const __half2 a3,
	const uint32_t b0, const uint32_t b1)
{
	float4 d;
	asm volatile("mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%0, %1, %2, %3}, {%4, %5, %6, %7}, {%8, %9},"
		" {%10, %10, %10, %10};"
		: "=f"(d.x), "=f"(d.y), "=f"(d.z), "=f"(d.w)
		: "r"(half2Bits(a0)), "r"(half2Bits(a1)), "r"(half2Bits(a2)), "r"(half2Bits(a3)), "r"(b0), "r"(b1), "f"(0.0f));
	return d;
}
__device__ __forceinline__ float4 mma1688(const __half2 a0, const __half2 a1, const uint32_t b)
{
	float4 d;
	asm volatile("mma.sync.aligned.m16n8k8.row.col.f32.f16.f16.f32 {%0, %1, %2, %3}, {%4, %5}, {%6}, {%7, %7, %7, %7};"
		: "=f"(d.x), "=f"(d.y), "=f"(d.z), "=f"(d.w)
		: "r"(half2Bits(a0)), "r"(half2Bits(a1)), "r"(b), "f"(0.0f));
	return d;
}

template <bool ABS_GRAD>
__device__ __forceinline__ void prefetchGaussianReductionLines(const int g, const int opacity_index,
	const Mean2DConicColorGrad* dL_dmean2D_conic_color, const float2* dL_dmean2D_abs, const float* dL_dopacity)
{
	prefetchL2(dL_dmean2D_conic_color + g);
	prefetchL2(dL_dopacity + opacity_index);
	if constexpr (ABS_GRAD)
		prefetchL2(dL_dmean2D_abs + g);
}

template <bool ABS_GRAD, bool HAS_COV2D_MAXT>
__device__ __forceinline__ void bucketReduceGaussian(const BucketReduction& reduction, const uint32_t lane,
	const int gid, const float dx, const float dy0, const float3 conic, const BucketSums& sums,
	const float opacity_exponent, float* __restrict__ cov2D_depth)
{
	const float4 d1 = mma16816(sums.grad_color[0], sums.grad_color[1], sums.w0, sums.w1, reduction.color_weight,
		reduction.moment_weight);
	const float4 d2 = mma1688(sums.w0, sums.w1, reduction.quad_weight);
	const float4 d3 = mma1688(sums.w2, sums.grad_color[2], reduction.quad_weight);
	const float G0 = d1.x, G1 = d1.y, H0 = d1.z, H1 = d1.w, G2 = d2.x, P0 = d3.y;
	const float U = fmaf(dy0, G0, -H0);
	const float V = fmaf(dx, G0, G1);
	const float mean_x = fmaf(conic.x, V, conic.y * U);
	const float mean_y = fmaf(conic.z, U, conic.y * V);
	const float conic_a = fmaf(dx, V + G1, G2);
	const float conic_b = fmaf(dy0, V, -fmaf(dx, H0, H1));
	const float conic_c = fmaf(dy0, U - H0, P0);
	float s0, s1;
	if constexpr (ABS_GRAD)
	{
		const float4 d4 = mma1688(sums.s_ax, sums.s_ay, reduction.quad_weight);
		s0 = laneSelect<1u>(lane, laneSelect<2u>(lane, d1.x, conic_c), laneSelect<2u>(lane, d4.y, mean_x));
		s1 = laneSelect<2u>(lane, laneSelect<1u>(lane, d1.z, d4.w), mean_y);
	}
	else
	{
		s0 = laneSelect<1u>(lane, laneSelect<2u>(lane, d1.x, conic_c), mean_x);
		s1 = laneSelect<1u>(lane, d1.z, mean_y);
	}
	const float s2 = laneSelect<1u>(lane, d1.y, conic_a);
	const float s3 = laneSelect<1u>(lane, d3.w, conic_b);
	float k0 = laneSelect<4u>(lane, s2, s0);
	float k1 = laneSelect<4u>(lane, s3, s1);
	k0 += __shfl_xor_sync(kFullMask, laneSelect<4u>(lane, s0, s2), 4);
	k1 += __shfl_xor_sync(kFullMask, laneSelect<4u>(lane, s1, s3), 4);
	float lane_sum = laneSelect<8u>(lane, k1, k0);
	lane_sum += __shfl_xor_sync(kFullMask, laneSelect<8u>(lane, k0, k1), 8);
	if constexpr (HAS_COV2D_MAXT)
	{
		const uint32_t hit = __ballot_sync(kFullMask, sums.maxT_hit != 0u) >> (lane & kHalfWarp);
		if ((hit & 0xffffu) != 0u && lane % kHalfWarp == 0u)
			asm volatile("st.relaxed.gpu.global.f32 [%0], %1;"
				:: "l"(cov2D_depth + gid * kCov2DDepthFloats + kCov2DMaxTHit), "f"(1.0f));
	}
	const float scale = reduction.scale * exp2Approx(-opacity_exponent * reduction.opacity);
	const auto lane_addr = reinterpret_cast<uintptr_t>(reduction.base) + mulWide((uint32_t)gid, reduction.stride_bytes);
	asm volatile("{ .reg .pred p; setp.ne.b32 p, %0, 0; setp.neu.and.f32 p, %2, 0f00000000, p;"
		" @p red.relaxed.gpu.global.add.f32 [%1], %2; }"
		:: "r"(reduction.on), "l"(lane_addr), "f"(lane_sum * scale));
}

__device__ __forceinline__ uint32_t claimWork(const BACKWARD::BucketQueue& queue, const uint32_t lane,
	const uint32_t first_lane)
{
	__syncwarp();
	uint32_t work = 0u;
	if (lane == first_lane)
		work = atomicAdd(queue.work_counter, 1u);
	return __shfl_sync(kFullMask, work, first_lane);
}

constexpr int kCopyPasses = (1 << kMaxBucketShift) / 32;
static_assert(kCopyPasses * 32 == (1 << kMaxBucketShift), "the slot copy covers every slot of the largest bucket");

__device__ __forceinline__ void loadLanePixelStates(const int x, const int y_base, const int W, const int H,
	const uint32_t* __restrict__ n_contrib, const uint32_t state_base, int (&last)[4], __half (&exit_T)[4])
{
	const uint4* const pairs = reinterpret_cast<const uint4*>(n_contrib + 2ull*state_base);
	#pragma unroll
	for (int p = 0; p < 2; ++p)
	{
		const int y = y_base + 2 * p;
        uint4 words{};
        if (x < W && y < H)
            words = pairs[(uint32_t)((y >> 1) * W + x)];
        last[2*p] = int(words.x);
        last[2*p+1] = y+1 < H ? int(words.z) : 0;
        exit_T[2*p] = __ushort_as_half((unsigned short)words.y);
        exit_T[2*p+1] = __ushort_as_half((unsigned short)words.w);
	}
}

struct PowerForwardDifference
{
	float first_power, first_difference;
};
__device__ __forceinline__ PowerForwardDifference powerForwardDifference(const ConicTerms& t, const float dx,
	const float dy0,
	const float opacity_exponent)
{
	const float Y = fmaf(t.c, dy0, t.K);
	PowerForwardDifference w;
	w.first_power = fmaf(dx, t.H, fmaf(dy0, Y + t.K, opacity_exponent));
	w.first_difference = fmaf(-2.0f, Y, t.c);
	return w;
}

template <int P>
__device__ __forceinline__ BucketPixel2Gate gatePixel2(const PowerForwardDifference& w, const float c,
	const uint32_t live,
	const __half2 h_power_min)
{
	float power0, power1;
	if constexpr (P == 0)
	{
		power0 = w.first_power;
		power1 = __fadd_rn(w.first_power, w.first_difference);
	}
	else
	{
		constexpr float n = 2.0f * P;
		power0 = __fmaf_rn(n * (n - 1.0f), c, __fmaf_rn(n, w.first_difference, w.first_power));
		power1 = __fadd_rn(power0, __fmaf_rn(2.0f * n, c, w.first_difference));
	}
	BucketPixel2Gate gate;
	const __half2 power_px2 = __floats2half2_rn(power0, power1);
	gate.alpha = h2exp2Approx(power_px2);
	gate.valid = live & __hge2_mask(power_px2, h_power_min);
	gate.alpha = half2Masked(gate.alpha, gate.valid);
	return gate;
}

__device__ __forceinline__ __half2 pixelGradientDot(const __half2 color[NUM_CHANNELS], const __half2 dlp[NUM_CHANNELS],
	const __half2 init)
{
	__half2 dot = __hfma2(color[0], dlp[0], init);
	#pragma unroll
	for (int ch = 1; ch < NUM_CHANNELS; ++ch)
		dot = __hfma2(color[ch], dlp[ch], dot);
	return dot;
}

template <bool ABS_GRAD, bool HAS_COV2D_MAXT, int P>
__device__ __forceinline__ __half2 bucketBlendPixel2(const BucketPixel2Gate& gate, const AbsRowTerms& abs_terms,
	const __half2 color_halves[NUM_CHANNELS],
	const __half2 dlp[NUM_CHANNELS], __half2& T, __half2& rec, BucketSums& sums, const uint32_t maxT_gate)
{
	const __half2 h_one = __float2half2_rn(1.0f);
	const __half2 h_scale = __float2half2_rn(kHalfColorScale);
	const __half2 alpha = gate.alpha;
	const __half2 reci = h2rcp(__hsub2(h_one, alpha));
	T = __hmin2(h_scale, __hmul2(T, reci));
	const __half2 dchannel_dcolor = __hmul2(alpha, T);
	#pragma unroll
	for (int ch = 0; ch < NUM_CHANNELS; ++ch)
		sums.grad_color[ch] = __hadd2(sums.grad_color[ch], __hmul2(dchannel_dcolor, dlp[ch]));
	const __half2 delta = pixelGradientDot(color_halves, dlp, __hneg2(rec));
	rec = __hfma2(alpha, delta, rec);
	const __half2 d_power = __hmul2(dchannel_dcolor, delta);

	const __half2 rows = __floats2half2_rn((float)(2 * P), (float)(2 * P + 1));
	const __half2 rows_squared = __floats2half2_rn((float)(4 * P * P), (float)((2 * P + 1) * (2 * P + 1)));
	sums.w0 = __hadd2(sums.w0, d_power);
	sums.w1 = __hfma2(rows, d_power, sums.w1);
	sums.w2 = __hfma2(rows_squared, d_power, sums.w2);
	if constexpr (ABS_GRAD)
	{
		sums.s_ax = __hfma2(__habs2(d_power), __habs2(__hfma2(__hneg2(rows), abs_terms.hb, abs_terms.x0)), sums.s_ax);
		sums.s_ay = __hfma2(__habs2(d_power), __habs2(__hfma2(__hneg2(rows), abs_terms.c, abs_terms.y0)), sums.s_ay);
	}
	if constexpr (HAS_COV2D_MAXT)
		sums.maxT_hit |= __hgt2_mask(T, bitsHalf2(maxT_gate)) & gate.valid;
	return dchannel_dcolor;
}

static __device__ uint32_t g_render_background_words[NUM_CHANNELS];

template <RenderVariant VARIANT, bool CAMERA_BATCH>
__global__ void __launch_bounds__(32 * kBucketWarpsPerBlock)
renderCUDA(const BACKWARD::BucketQueue queue, const uint2* __restrict__ ranges, const uint32_t* __restrict__ point_list,
	int W, int H, const TileGrid tiles, const uint32_t* __restrict__ per_tile_bucket_offset,
	const uint32_t* __restrict__ bucket_to_tile, const uint2* __restrict__ sampled_T_ar,
	ProjectionView means2D_conic_opacity, const RGBOpacity* __restrict__ rgb_opacity,
	const uint32_t* __restrict__ n_contrib, const uint32_t* __restrict__ max_contrib,
	const __half2* __restrict__ out_color, const uint32_t* __restrict__ dL_dpixels_px2,
	Mean2DConicColorGrad* __restrict__ dL_dmean2D_conic_color, float2* __restrict__ dL_dmean2D_abs,
	float* __restrict__ dL_dopacity, float* __restrict__ cov2D_depth, const int gaussians_per_camera,
	const uint32_t maxT_gate, const float pair_inv_scale, DetailPass detail)
{
	constexpr RenderVariant BASE = withoutBackground(VARIANT);
	constexpr bool ABS_GRAD = BASE != RenderVariant::kPlain, HAS_COV2D_MAXT = BASE == RenderVariant::kStatistics;
	constexpr bool BACKGROUND = BASE != VARIANT;
	constexpr uint32_t C = NUM_CHANNELS;
	const uint32_t lane = threadIdx.x & 31u;
	const uint32_t column = lane % kHalfWarp;
	extern __shared__ __align__(16) unsigned char bucket_smem[];
	const uint32_t num_work_items = min(*queue.total, queue.cap);
	const uint32_t order_base = *queue.order_base;
	const int bucket_shift = (int)queue.image_plan->y;
	BucketReduction reduction = bucketReductionLane<ABS_GRAD>(lane, W, H, pair_inv_scale, dL_dmean2D_conic_color,
		dL_dmean2D_abs, dL_dopacity);
	BucketSlot* const own_slots = reinterpret_cast<BucketSlot*>(
		bucket_smem + (threadIdx.x / kHalfWarp) * (bucketSlotBytes() << bucket_shift));
	const __half2 h_zero = __float2half2_rn(0.0f);
	const __half2 h_minus_zero = __float2half2_rn(-0.0f);
	const __half2 h_one = __float2half2_rn(1.0f);
	const __half2 h_power_min = __float2half2_rn(kMinAlphaLog2);
	constexpr uint32_t kLowHalfMask = 0x0000ffffu;
	constexpr uint32_t kHighHalfMask = kLowHalfMask << 16;

	__half2 dlp[kBucketLanePixel2][C];
	__half2 T[kBucketLanePixel2], rec[kBucketLanePixel2];
	__half2 live_end[kBucketLanePixel2];
	float2 errors[kBucketLanePixel2]{};
	int view_offset = 0;
	#pragma unroll
	for (int p = 0; p < kBucketLanePixel2; ++p)
	{
		T[p] = rec[p] = live_end[p] = h_zero;
		#pragma unroll
		for (int ch = 0; ch < C; ++ch)
			dlp[p][ch] = h_zero;
	}
	float x_pix = 0.0f, y_pix_base = 0.0f;
	uint32_t slot_index = (uint32_t)(reinterpret_cast<const unsigned char*>(own_slots) - bucket_smem)
		/ sizeof(PreparedSlot);
	__half2 j_rel = h_zero;

	for (;;)
	{
		{
			const uint32_t need = __ballot_sync(kFullMask, half2Bits(j_rel) == 0u);

			bool exhausted = false;
			for (uint32_t h = 0u; h < 2u; ++h)
			{
				if (((need >> (h * kHalfWarp)) & 1u) == 0u)
					continue;
				const bool owner = lane / kHalfWarp == h;
				BucketSlot* const slots = reinterpret_cast<BucketSlot*>(
					bucket_smem + ((threadIdx.x >> 5) * 2u + h) * (bucketSlotBytes() << bucket_shift));
				for (;;)
				{
					const uint32_t work = claimWork(queue, lane, h * kHalfWarp);
					if (work >= num_work_items)
					{
						exhausted = exhausted || owner;
						break;
					}
					const uint32_t bucket = work < order_base ? work : queue.order[work - order_base];
					const uint32_t tile_id = bucket_to_tile[bucket];
					if (tile_id == kDeadBucket)
						continue;
					const TileCamera tile = tileCamera<CAMERA_BATCH>(tile_id, tiles);
					const uint32_t cam_id = tile.cam;
					if constexpr (CAMERA_BATCH)
						if (owner && reduction.opacity != 0.0f)
							reduction.base = reinterpret_cast<char*>(dL_dopacity)
								- (size_t)(cam_id * (uint32_t)gaussians_per_camera) * sizeof(float);
					const uint32_t tile_x = tile.tile_x;
					const uint32_t tile_y = tile.tile_y;
					const int x = (int)(tile_x * BLOCK_X + column);
					const int row_base = owner ? 0 : BLOCK_Y / 2;
					const int y_base = (int)(tile_y * BLOCK_Y) + row_base;
					const uint32_t px2_count = (uint32_t)W * (uint32_t)pixel2Rows(H);
					const uint32_t state_base = CAMERA_BATCH ? cam_id * 2u * px2_count : 0u;
					const uint32_t px2_base = CAMERA_BATCH ? cam_id * C * px2_count : 0u;

					int last[4];
					__half exit_T[4];
					loadLanePixelStates(x, y_base, W, H, n_contrib, state_base, last, exit_T);
					const uint32_t first_bucket = firstBucket(per_tile_bucket_offset, tile_id);
					const int bucket_begin = (int)((bucket - first_bucket) << bucket_shift);
					const uint2 range = ranges[tile_id];
					const int bucket_end = min(min(bucket_begin + (1 << bucket_shift), (int)(range.y - range.x)),
						(int)max_contrib[tile_id]);
					if (bucket_end <= bucket_begin)
						continue;
					const int bucket_count = bucket_end - bucket_begin;
					int copy_gid[kCopyPasses];
					#pragma unroll
					for (int i = 0; i < kCopyPasses; ++i)
					{
						const int s = (int)lane + 32 * i;
						copy_gid[i] = s < bucket_count ? (int)point_list[range.x + bucket_end - 1 - s] : 0;
					}

					#pragma unroll
					for (int p = 0; p < 2; ++p)
					{
						uint32_t inside_mask = 0u;
						#pragma unroll
						for (int m = 0; m < 2; ++m)
							if (last[2 * p + m] > bucket_begin)
								inside_mask |= m ? kHighHalfMask : kLowHalfMask;
						__half T_pix[2];
						__half prefix_pix[2][C];
						uint32_t behind_mask = 0u;
						uint32_t dlp_word[C];
						__half2 color_word[C];
						const uint32_t px2_id = (uint32_t)(((y_base >> 1) + p) * W + x);
						const bool px2_behind = max(last[2 * p], last[2 * p + 1]) > bucket_begin + (1 << bucket_shift);
						const uint32_t px2_state_index = bucketStateIndex(
							bucket * BLOCK_SIZE + (uint32_t)(row_base + 2 * p) * BLOCK_X + column);
						const uint4 px2_bucket_states = px2_behind
							? *reinterpret_cast<const uint4*>(sampled_T_ar + px2_state_index)
							: make_uint4(0u, 0u, 0u, 0u);
						#pragma unroll
						for (int ch = 0; ch < C; ++ch)
						{
							dlp_word[ch] = inside_mask != 0u ? dL_dpixels_px2[px2_base + ch * px2_count + px2_id] : 0u;
							color_word[ch] = px2_behind ? out_color[px2_base + ch * px2_count + px2_id] : __half2();
						}
						#pragma unroll
						for (int m = 0; m < 2; ++m)
						{
							const int k = 2 * p + m;
							const bool live = inside_mask & (m ? kHighHalfMask : kLowHalfMask);
							const bool behind = live && last[k] > bucket_begin + (1 << bucket_shift);
							const uint2 packed = !behind ? make_uint2(0u, 0u)
								: m ? make_uint2(px2_bucket_states.z, px2_bucket_states.w)
								: make_uint2(px2_bucket_states.x, px2_bucket_states.y);
							unpackBucketState(packed, T_pix[m], prefix_pix[m]);
							if (!behind)
								T_pix[m] = live ? exit_T[k] : __float2half_rn(0.0f);
							behind_mask |= behind ? (m ? kHighHalfMask : kLowHalfMask) : 0u;
						}
						if (p == 0)
						{
							#pragma unroll
							for (int i = 0; i < kCopyPasses; ++i)
							{
								const int s = (int)lane + 32 * i;
								if (s >= bucket_count)
									break;
								const int g = copy_gid[i];
								__pipeline_memcpy_async(&slots[s].mean2D_conic_opacity, &means2D_conic_opacity[g], 16);
								__pipeline_memcpy_async(&slots[s].appearance, &rgb_opacity[means2D_conic_opacity.rows(g)], 8);
								slots[s].gid = g;
								prefetchGaussianReductionLines<ABS_GRAD>(means2D_conic_opacity.rows(g),
									g - (int)(cam_id * (uint32_t)gaussians_per_camera), dL_dmean2D_conic_color,
									dL_dmean2D_abs, dL_dopacity);
							}
							__pipeline_commit();
						}
						__half end_pix[2];
						#pragma unroll
						for (int m = 0; m < 2; ++m)
						{
							const int k = 2 * p + m;
							const bool live = inside_mask & (m ? kHighHalfMask : kLowHalfMask);
							end_pix[m] = __int2half_rn(live ? min(last[k] - bucket_begin, 1 << bucket_shift) : 0);
						}
						const __half2 T_px2 = __halves2half2(T_pix[0], T_pix[1]);
						const uint32_t end_word = __byte_perm(__half_as_ushort(end_pix[0]),
							__half_as_ushort(end_pix[1]), 0x5410);
						uint32_t px2_state[3 + C];
						px2_state[1] = end_word;
						px2_state[2] = half2Bits(T_px2);
						__half2 dlp_px2[C];
						#pragma unroll
						for (int ch = 0; ch < C; ++ch)
						{
							px2_state[3 + ch] = dlp_word[ch] & inside_mask;
							dlp_px2[ch] = bitsHalf2(px2_state[3 + ch]);
						}

						const __half2 inv_T = h2rcp(T_px2);
						__half2 behind[C];
						#pragma unroll
						for (int ch = 0; ch < C; ++ch)
						{
							const __half2 prefix_px2 = __halves2half2(prefix_pix[0][ch], prefix_pix[1][ch]);
							const __half2 rest = __hfma2(color_word[ch], __float2half2_rn(kHalfColorScale),
								__hneg2(prefix_px2));
							if constexpr (BACKGROUND)
								behind[ch] = bitsHalf2((half2Bits(__hmul2(rest, inv_T)) & behind_mask)
									| (g_render_background_words[ch] & ~behind_mask));
							else
								behind[ch] = half2Masked(__hmul2(rest, inv_T), behind_mask);
						}
						const __half2 rec_px2 = pixelGradientDot(behind, dlp_px2, __float2half2_rn(-0.0f));
						px2_state[0] = half2Bits(rec_px2);
						uint32_t helped[3 + C];
						#pragma unroll
						for (int w = 0; w < 3 + (int)C; ++w)
							helped[w] = __shfl_xor_sync(kFullMask, px2_state[w], kHalfWarp);
						if (owner)
						{
							rec[p] = bitsHalf2(px2_state[0]);
							live_end[p] = bitsHalf2(px2_state[1]);
							T[p] = bitsHalf2(px2_state[2]);
							rec[p + 2] = bitsHalf2(helped[0]);
							live_end[p + 2] = bitsHalf2(helped[1]);
							T[p + 2] = bitsHalf2(helped[2]);
							#pragma unroll
							for (int ch = 0; ch < C; ++ch)
							{
								dlp[p][ch] = bitsHalf2(px2_state[3 + ch]);
								dlp[p + 2][ch] = bitsHalf2(helped[3 + ch]);
							}
						}
					}
					__pipeline_wait_prior(0);
					PreparedSlot* const prepared = reinterpret_cast<PreparedSlot*>(slots);
					#pragma unroll
					for (int i = 0; i < kCopyPasses; ++i)
					{
						const int s = (int)lane + 32 * i;
						if (s >= bucket_count)
							break;
						const BucketSlot landed = slots[s];
						const float4 c = unpackConicOpacity(landed.mean2D_conic_opacity);
						const float w = conicCholesky(c).w;
						prepared[s] = {landed.mean2D_conic_opacity.xy, {c.x, c.y, fminf(c.z, -(w * w))}, landed.gid,
							landed.appearance};
					}
					__syncwarp();
					if (owner)
					{
						x_pix = (float)x;
						y_pix_base = (float)y_base;
						if constexpr (ABS_GRAD) if (detail.errors)
						{
							view_offset = cam_id * gaussians_per_camera;
							#pragma unroll
							for (int p = 0; p < kBucketLanePixel2; ++p)
							{
								const int y = y_base + 2*p;
								const int i = (cam_id * H + y) * W + x;
								errors[p] = {x < W && y < H ? detail.errors[i] : 0.f,
									x < W && y+1 < H ? detail.errors[i+W] : 0.f};
							}
						}
						slot_index = (uint32_t)(reinterpret_cast<const unsigned char*>(prepared) - bucket_smem)
							/ sizeof(PreparedSlot);
						j_rel = __half2half2(__int2half_rn(bucket_count));
					}
					break;
				}
			}
			const uint32_t out = __ballot_sync(kFullMask, exhausted);
			if (out == kFullMask)
				return;
			if (out != 0u)
			{
				const auto partner = [](const __half2 v) {
					return bitsHalf2(__shfl_xor_sync(kFullMask, half2Bits(v), kHalfWarp));
				};
				#pragma unroll
				for (int p = 0; p < kBucketLanePixel2 / 2; ++p)
				{
					const __half2 T_px2 = partner(T[p + 2]), rec_px2 = partner(rec[p + 2]);
					const __half2 end_px2 = partner(live_end[p + 2]);
					if constexpr (ABS_GRAD) if (detail.errors)
					{
						const float ex = __shfl_xor_sync(kFullMask, errors[p+2].x, kHalfWarp);
						const float ey = __shfl_xor_sync(kFullMask, errors[p+2].y, kHalfWarp);
						if (exhausted) errors[p] = {ex,ey};
					}
					__half2 dlp_px2[C];
					#pragma unroll
					for (int ch = 0; ch < C; ++ch)
						dlp_px2[ch] = partner(dlp[p + 2][ch]);
					if (exhausted)
					{
						T[p] = T_px2;
						rec[p] = rec_px2;
						live_end[p] = end_px2;
						#pragma unroll
						for (int ch = 0; ch < C; ++ch)
							dlp[p][ch] = dlp_px2[ch];
					}
					live_end[p + 2] = h_zero;
				}
				if constexpr (ABS_GRAD && CAMERA_BATCH) {
					const int base = __shfl_xor_sync(kFullMask, view_offset, kHalfWarp);
					if (exhausted) view_offset = base;
				}
				const float partner_x = __shfl_xor_sync(kFullMask, x_pix, kHalfWarp);
				const float partner_y = __shfl_xor_sync(kFullMask, y_pix_base, kHalfWarp);
				const uint32_t partner_slot = __shfl_xor_sync(kFullMask, slot_index, kHalfWarp);
				const unsigned long long partner_base = __shfl_xor_sync(kFullMask,
					reinterpret_cast<unsigned long long>(reduction.base), kHalfWarp);
				const __half2 partner_left = partner(j_rel);
				if (exhausted)
				{
					x_pix = partner_x;
					y_pix_base = partner_y + (float)(BLOCK_Y / 2);
					slot_index = partner_slot;
					reduction.base = reinterpret_cast<char*>(partner_base);
					j_rel = partner_left;
				}
			}
		}

		uint32_t run = __reduce_min_sync(kFullMask, (uint32_t)__half2int_rz(__low2half(j_rel)));
		const auto step = [&]() {
			j_rel = __hsub2(j_rel, h_one);
			const PreparedSlot slot = reinterpret_cast<const PreparedSlot*>(bucket_smem)[slot_index];
			const int gid = slot.gid;
			const float2 xy = slot.xy;
			const float3 conic = slot.conic;
			const float dx = xy.x - x_pix;
			const float dy0 = xy.y - y_pix_base;
			const RGBOpacity packed = slot.appearance;
			const float opacity_exponent = __high2float(packed.bo);
			const ConicTerms terms = conicTerms(conic, dx);
			const PowerForwardDifference powers = powerForwardDifference(terms, dx, dy0, opacity_exponent);
			AbsRowTerms abs_terms;
			if constexpr (ABS_GRAD)
				abs_terms = { __float2half2_rn(fmaf(dy0, terms.hb, terms.H)),
					__float2half2_rn(fmaf(dy0, terms.c, terms.K)),
					__float2half2_rn(terms.hb), __float2half2_rn(terms.c) };
			__half2 color_halves[C];
			{
				const __half r = __low2half(packed.rg);
				const __half g = __high2half(packed.rg);
				const __half b = __low2half(packed.bo);
				color_halves[0] = __halves2half2(r, r);
				color_halves[1] = __halves2half2(g, g);
				color_halves[2] = __halves2half2(b, b);
			}

			BucketSums sums;
			#pragma unroll
			for (int ch = 0; ch < C; ++ch)
				sums.grad_color[ch] = h_zero;
			sums.w0 = h_minus_zero; sums.w1 = h_minus_zero; sums.w2 = h_minus_zero;
			sums.s_ax = h_minus_zero; sums.s_ay = h_minus_zero;
			sums.maxT_hit = 0u;
			float weighted = 0.f, coverage = 0.f, peak = 0.f;
			const auto blend = [&](auto px2) {
				constexpr int P = decltype(px2)::value;
				const BucketPixel2Gate gate = gatePixel2<P>(powers, terms.c, __hlt2_mask(j_rel, live_end[P]),
					h_power_min);
				if (P == 0 || __any_sync(kFullMask, gate.valid != 0u))
				{
					const auto weight = bucketBlendPixel2<ABS_GRAD, HAS_COV2D_MAXT, P>(gate, abs_terms,
						color_halves, dlp[P], T[P], rec[P], sums, maxT_gate);
					if constexpr (ABS_GRAD) if (detail.errors)
					{
						const float2 w = __half22float2(weight);
						const float2 e = errors[P];
						const float a = e.x > 0.f ? w.x : 0.f;
						const float b = e.y > 0.f ? w.y : 0.f;
						weighted += a*e.x + b*e.y;
						coverage += a+b;
						peak = fmaxf(peak, fmaxf(a,b));
					}
				}
			};
			blend(std::integral_constant<int, 0>());
			blend(std::integral_constant<int, 1>());
			blend(std::integral_constant<int, 2>());
			blend(std::integral_constant<int, 3>());
			bucketReduceGaussian<ABS_GRAD, HAS_COV2D_MAXT>(reduction, lane, reduction.opacity != 0.f ? gid : int(means2D_conic_opacity.rows(gid)), dx, dy0,
				conic, sums, opacity_exponent, cov2D_depth);
			if constexpr (ABS_GRAD) if (detail.errors && __any_sync(kFullMask, coverage > 0.f))
			{
				// Each half warp owns one splat. RGB stores T scaled for FP16.
				#pragma unroll
				for (int d = kHalfWarp / 2; d; d >>= 1)
				{
					weighted += __shfl_down_sync(kFullMask, weighted, d, kHalfWarp);
					coverage += __shfl_down_sync(kFullMask, coverage, d, kHalfWarp);
					peak = fmaxf(peak, __shfl_down_sync(kFullMask, peak, d, kHalfWarp));
				}
				if (column == 0 && coverage > 0.f)
				{
					const int idx = gid - view_offset;
					atomicAdd(&detail.attribution[idx].x, weighted*kHalfColorInvScale);
					atomicAdd(&detail.attribution[idx].y, coverage*kHalfColorInvScale);
					atomicMax(reinterpret_cast<unsigned*>(&detail.stats[idx].max_weight),
						__float_as_uint(peak*kHalfColorInvScale));
				}
			}
			++slot_index;
		};
		for (; run >= 2u; run -= 2u)
		{
			step();
			step();
		}
		if (run != 0u)
			step();
	}
}

__device__ __forceinline__ void resetEntropyCounts(int* __restrict__ entropy_reset, const bool first_thread)
{
	if (entropy_reset != nullptr && first_thread)
	{
		#pragma unroll
		for (int k = 0; k < kMaxBatchViews; ++k)
			entropy_reset[k] = 0;
	}
}

__device__ __forceinline__ void zeroProjectedGradView(
	const unsigned long long splat, float* __restrict__ projected_grads, float2* __restrict__ dL_dmean2D_abs)
{
	const float4 zero4 = make_float4(0.f, 0.f, 0.f, 0.f);
	float4* const record = reinterpret_cast<float4*>(projected_grads) + projected_grads::kRecordVectors * splat;
	record[0] = zero4;
	record[1] = zero4;
	if (dL_dmean2D_abs != nullptr)
		dL_dmean2D_abs[splat] = make_float2(0.f, 0.f);
}

__global__ void clearPackedGradients(ProjectionRows rows, unsigned points, float* grads, float2* absolute)
{
	const unsigned i = blockIdx.x*blockDim.x + threadIdx.x;
	const unsigned live = min(*rows.counter,rows.capacity);
	const unsigned stride = blockDim.x*gridDim.x;
	for (unsigned j=i; j<live; j+=stride) zeroProjectedGradView(j,grads,absolute);
	// Opacity accumulates across cameras and remains indexed by the world row.
	for (unsigned j=i; j<points; j+=stride) grads[projected_grads::opacityOffset(1,rows.capacity)+j] = 0.f;
}

constexpr int kProjectedGradZeroThreads = 32;
static_assert(kProjectedGradZeroThreads == 32, "projected gradient clearing uses one warp per block");
template<int B>
__global__ void __launch_bounds__(kProjectedGradZeroThreads) zeroVisibleProjectedGradsCUDA(
	int P, const unsigned int* __restrict__ visibility_filter_bits, float* __restrict__ projected_grads,
	float2* __restrict__ dL_dmean2D_abs, int* __restrict__ entropy_counts, int* __restrict__ entropy_reset, ProjectionRows rows)
{
	if (pair_overflow::overflowed())
		return;
	const int idx = (int)cg::this_grid().thread_rank();
	resetEntropyCounts(entropy_reset, idx == 0);
	const int words = visibilityWords(P);
	static_assert(B <= kProjectedGradZeroThreads, "camera counts fit one warp");
	bool visible_any = false;
	#pragma unroll
	for (int cam = 0; cam < B; ++cam)
	{
		const unsigned int word = __ldg(visibility_filter_bits + cam * words + (idx >> 5));
		if (entropy_counts != nullptr && (int)threadIdx.x == cam && word != 0u)
			atomicAdd(entropy_counts + cam, __popc(word));
		if (((word >> (idx & 31)) & 1u) != 0u)
		{
			zeroProjectedGradView(rows(cam * P + idx), projected_grads, dL_dmean2D_abs);
			visible_any = true;
		}
	}
	if (visible_any)
		projected_grads[projected_grads::opacityOffset(1, rows.size(B*P)) + idx] = 0.f;
}

__global__ void __launch_bounds__(kMaxBatchViews) computeEntropyReciprocalsCUDA(
	const int* __restrict__ counts, float* __restrict__ reciprocals)
{
	if (pair_overflow::overflowed())
		return;
	const int view = (int)threadIdx.x;
	const int count = counts[view];
	reciprocals[view] = count > 0 ? rcpApprox(float(count)) : 0.0f;
}

cudaError_t BACKWARD::uploadRenderBackground(const uint32_t (&words)[NUM_CHANNELS])
{
	return cudaMemcpyToSymbol(g_render_background_words, words, sizeof(words));
}

void CudaRasterizer::clearProjectedGrads(int B, int P, const unsigned int* visibility_filter_bits, float* projected_grads,
	float2* dL_dmean2D_abs, int* entropy_counts, int* entropy_reset, float* entropy_reciprocals,
	cudaStream_t stream, launch_graph::List* record, ProjectionRows rows)
{
	if (rows.counter && !entropy_counts && !entropy_reset) {
		const unsigned blocks = std::min(8192u,(std::max(unsigned(P),rows.capacity)+255)/256);
		launch_graph::launchOrRecord(stream, record, clearPackedGradients, dim3(blocks), dim3(256), 0u,
			rows, unsigned(P), projected_grads, dL_dmean2D_abs);
		return;
	}
	dispatchBatch<1>(B, [&](auto b) {
		constexpr int NB = decltype(b)::value;
		launch_graph::launchOrRecord(stream, record, zeroVisibleProjectedGradsCUDA<NB>, dim3(visibilityWords(P)),
			dim3(kProjectedGradZeroThreads), 0u,
			P, visibility_filter_bits, projected_grads, dL_dmean2D_abs, entropy_counts, entropy_reset, rows);
	});
	if (entropy_counts != nullptr)
		launch_graph::launchOrRecord(stream, record, computeEntropyReciprocalsCUDA, dim3(1), dim3(B), 0u,
			entropy_counts, entropy_reciprocals);
}

static size_t bucketSmemBytes(int shift)
{
	return (size_t)kBucketWarpsPerBlock * 2 * (bucketSlotBytes() << shift);
}
template <bool CAMERA_BATCH>
static decltype(&renderCUDA<RenderVariant::kPlain, CAMERA_BATCH>) renderKernel(const RenderVariant variant)
{
	switch (variant)
	{
	case RenderVariant::kStatistics: return renderCUDA<RenderVariant::kStatistics, CAMERA_BATCH>;
	case RenderVariant::kAbsMean: return renderCUDA<RenderVariant::kAbsMean, CAMERA_BATCH>;
	case RenderVariant::kPlainBackground: return renderCUDA<RenderVariant::kPlainBackground, CAMERA_BATCH>;
	case RenderVariant::kAbsMeanBackground: return renderCUDA<RenderVariant::kAbsMeanBackground, CAMERA_BATCH>;
	case RenderVariant::kStatisticsBackground: return renderCUDA<RenderVariant::kStatisticsBackground, CAMERA_BATCH>;
	case RenderVariant::kPlain: break;
	}
	return renderCUDA<RenderVariant::kPlain, CAMERA_BATCH>;
}
cudaError_t BACKWARD::queryBucketOccupancy(int B, RenderVariant variant, int shift, int& per_sm)
{
	const auto kernel = B > 1 ? renderKernel<true>(variant) : renderKernel<false>(variant);
	return cudaOccupancyMaxActiveBlocksPerMultiprocessor(&per_sm, kernel, 32 * kBucketWarpsPerBlock, bucketSmemBytes(shift));
}

void BACKWARD::render(int B, const uint2* ranges, const uint32_t* point_list,
	int W, int H, const BucketQueue& buckets, int max_shift, int gaussians_per_camera,
	const uint32_t* per_tile_bucket_offset, const uint32_t* bucket_to_tile, const uint2* sampled_T_ar,
	ProjectionView means2D_conic_opacity, const RGBOpacity* rgb_opacity, const uint32_t* n_contrib,
	const uint32_t* max_contrib, const __half2* out_color, const uint32_t* dL_dpixels_px2,
	Mean2DConicColorGrad* dL_dmean2D_conic_color, float2* dL_dmean2D_abs, float* dL_dopacity, float* cov2D_depth,
	const RenderVariant variant, int resident_blocks, uint32_t freq_transmittance_gate, DetailPass detail,
	cudaStream_t stream, launch_graph::List* record)
{
	const unsigned int cap_blocks = blocksFor(buckets.cap, kBucketWarpsPerBlock);
	const size_t slot_bytes = bucketSmemBytes(max_shift);

	const auto kernel = B > 1 ? renderKernel<true>(variant) : renderKernel<false>(variant);
	launch_graph::launchOrRecord(stream, record, kernel, dim3(std::min(cap_blocks, (unsigned int)resident_blocks)),
		dim3(32 * kBucketWarpsPerBlock), (unsigned int)slot_bytes,
		buckets, ranges, point_list, W, H, tileGrid(W, H), per_tile_bucket_offset, bucket_to_tile, sampled_T_ar,
		means2D_conic_opacity, rgb_opacity, n_contrib, max_contrib, out_color, dL_dpixels_px2,
		dL_dmean2D_conic_color, dL_dmean2D_abs, dL_dopacity, cov2D_depth, gaussians_per_camera,
		freq_transmittance_gate, 1.0f / packedGradientScale(H * W, B), detail);
}

void BACKWARD::loadTrainingKernels(int B, RenderVariant launched_variant)
{
	constexpr const char* kLoad = "backward kernel load";
	loadKernels(kLoad, B > 1 ? renderKernel<true>(launched_variant) : renderKernel<false>(launched_variant));
	dispatchBatch<1>(B, [](auto b) {
		constexpr int batch = decltype(b)::value;
		loadKernels(kLoad, zeroVisibleProjectedGradsCUDA<batch>);
	});
	loadStepKernels(B);
}

void CudaRasterizer::prewarmEntropy()
{
	loadKernels("entropy kernel load", computeEntropyReciprocalsCUDA);
}
