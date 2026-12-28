// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#pragma once

#include "common/cuda.cuh"
#include "common/gaussian.cuh"
#include "rasterizer/rasterizer.h"

constexpr float kNearPlane = 0.2f;

__forceinline__ __device__ bool inFrontOfNearPlane(const float3& p_orig, const float* viewmatrix, float3& p_view)
{
	p_view.z = transformPoint4x3Z(p_orig, viewmatrix);
	if (!(p_view.z > kNearPlane))
		return false;
	const float2 xy = transformPoint4x3XY(p_orig, viewmatrix);
	p_view.x = xy.x;
	p_view.y = xy.y;
	return true;
}

constexpr float kFrustumGuard = 1.3f;

struct ViewIntrinsics
{
	float limx, limy, focal_x, focal_y, inv_tan_fovx, inv_tan_fovy;
	int width, height;
	bool fisheye;
	float coeffs[8];
};

inline ViewIntrinsics viewIntrinsics(const int W, const int H, const float tan_fovx, const float tan_fovy,
	const float* coeffs = nullptr)
{
	ViewIntrinsics v{kFrustumGuard * tan_fovx, kFrustumGuard * tan_fovy, W / (2.0f * tan_fovx), H / (2.0f * tan_fovy),
		1.0f / tan_fovx, 1.0f / tan_fovy, W, H, coeffs != nullptr, {}};
	if (coeffs) for (int i = 0; i < 8; ++i) v.coeffs[i] = coeffs[i];
	return v;
}

struct ProjectedCov
{
	vec3 T0, T1, u0, u1;

	__device__ __forceinline__ float3 entries() const
	{
		return {dot(u0, u0), dot(u0, u1), dot(u1, u1)};
	}
};

__device__ __forceinline__ float2 perspectiveRatios(const float3 t, const float inv_tz)
{
	return {t.x * inv_tz, t.y * inv_tz};
}

__device__ __forceinline__ float2 clampCovarianceRatios(const float2 ratios, const ViewIntrinsics& intrinsics)
{
	return {min(intrinsics.limx, max(-intrinsics.limx, ratios.x)),
		min(intrinsics.limy, max(-intrinsics.limy, ratios.y))};
}

__device__ __forceinline__ float3 clampCovarianceMean(
	const float2 ratios, const float z, const ViewIntrinsics& intrinsics)
{
	const float2 clamped = clampCovarianceRatios(ratios, intrinsics);
	return {clamped.x * z, clamped.y * z, z};
}

__device__ __forceinline__ vec3 projectAxis(const vec3 scale, const mat3& R, const vec3 axis)
{
	return scale * (R[0] * axis.x + R[1] * axis.y + R[2] * axis.z);
}

__device__ __forceinline__ ProjectedCov projectCov(const float3 t, const float inv_tz,
	const ViewIntrinsics& intrinsics, const vec3 scale, const mat3& R, const float* view)
{
	const float focal_x = intrinsics.focal_x, focal_y = intrinsics.focal_y;
	const float J00 = focal_x * inv_tz;
	const float J02 = -(focal_x * t.x) * (inv_tz * inv_tz);
	const float J11 = focal_y * inv_tz;
	const float J12 = -(focal_y * t.y) * (inv_tz * inv_tz);
	const vec3 T0(view[0] * J00 + view[2] * J02, view[4] * J00 + view[6] * J02, view[8] * J00 + view[10] * J02);
	const vec3 T1(view[1] * J11 + view[2] * J12, view[5] * J11 + view[6] * J12, view[9] * J11 + view[10] * J12);
	return {T0, T1, projectAxis(scale, R, T0), projectAxis(scale, R, T1)};
}

constexpr int kMinAlphaExponent = 8;
constexpr float kMinAlphaLog2 = -kMinAlphaExponent;
constexpr int kInverseMinAlpha = 1 << kMinAlphaExponent;
constexpr float kMaxAlpha = (kInverseMinAlpha - 1.0f) / kInverseMinAlpha;
constexpr float kStopTransmittance = kHalfColorScale / 8192.0f;

__device__ __forceinline__ uint32_t packHalves(const __half lo, const __half hi)
{
	return (uint32_t)__half_as_ushort(lo) | ((uint32_t)__half_as_ushort(hi) << 16);
}

__device__ __forceinline__ uint2 packBucketState(const uint2 sampled_T_ar, const float3 color)
{
	return make_uint2((sampled_T_ar.x & 0xffffu)
		| ((uint32_t)__half_as_ushort(__float2half_rn(color.x)) << 16),
		packHalves(__float2half_rn(color.y), __float2half_rn(color.z)));
}

__device__ __forceinline__ uint2 packBucketState(const __half T, const float3 color)
{
	return packBucketState(make_uint2((uint32_t)__half_as_ushort(T), 0u), color);
}

__device__ __forceinline__ uint32_t bucketStateIndex(const uint32_t i)
{
	static_assert((BLOCK_X & (BLOCK_X - 1)) == 0 && BLOCK_SIZE % (2 * BLOCK_X) == 0,
		"two-row groups of a power-of-two width");
	return (i & ~(2u * BLOCK_X - 1u)) | ((i << 1) & (2u * BLOCK_X - 2u)) | ((i / BLOCK_X) & 1u);
}

__device__ __forceinline__ void unpackBucketState(const uint2 sampled_T_ar, __half& T, __half* prefix)
{
	T = __ushort_as_half((unsigned short)(sampled_T_ar.x & 0xffffu));
	prefix[0] = __ushort_as_half((unsigned short)(sampled_T_ar.x >> 16));
	prefix[1] = __ushort_as_half((unsigned short)(sampled_T_ar.y & 0xffffu));
	prefix[2] = __ushort_as_half((unsigned short)(sampled_T_ar.y >> 16));
}

constexpr float kConicLog2Scale = -0.5f * kLog2e;

__device__ __forceinline__ Mean2DConicOpacity packConicOpacity(const float2 xy, const float3 conic,
	const __half opacity)
{
	return { xy, __floats2half2_rn(kConicLog2Scale * conic.x, kConicLog2Scale * conic.y),
		__halves2half2(__float2half_rn(kConicLog2Scale * conic.z), opacity) };
}

__device__ __forceinline__ float4 unpackConicOpacity(const Mean2DConicOpacity mean2D_conic_opacity)
{
	return { __low2float(mean2D_conic_opacity.conic_ab), __high2float(mean2D_conic_opacity.conic_ab),
		__low2float(mean2D_conic_opacity.conic_c_opacity), __high2float(mean2D_conic_opacity.conic_c_opacity) };
}

__device__ __forceinline__ float4 negatedConicOpacity(const Mean2DConicOpacity mean2D_conic_opacity)
{
	const float4 c = unpackConicOpacity(mean2D_conic_opacity);
	return { -c.x, -c.y, -c.z, c.w };
}

struct ConicCholesky
{
	float s, w, t;
};

constexpr float kMinCholeskyPivot = 5.9604644775390625e-08f;

__device__ __forceinline__ ConicCholesky conicCholesky(const float4 conic)
{
	const float a = fmaxf(-conic.x, kMinCholeskyPivot);
	const float inv_s = rsqrtApprox(a);
	const float w = -conic.y * inv_s;
	return { a * inv_s, w, sqrtApprox(fmaxf(fmaf(-w, w, -conic.z), 0.0f)) };
}

struct TileGrid
{
	Divisor horizontal_blocks, tiles_per_image;
};

inline TileGrid tileGrid(const int W, const int H)
{
	const uint32_t horizontal_blocks = horizontalTiles(W);
	return {divisor(horizontal_blocks), divisor(horizontal_blocks * verticalTiles(H))};
}

inline float2 lastPixelCentre(const int W, const int H)
{
	return make_float2((float)(W - 1), (float)(H - 1));
}

struct TileCamera
{
	uint32_t cam, tile_x, tile_y;
};

template<bool CAMERA_BATCH>
__device__ __forceinline__ TileCamera tileCamera(const uint32_t tile_id, const TileGrid tiles)
{
	TileCamera tile = {0u, 0u, 0u};
	uint32_t local_tile = tile_id;
	if constexpr (CAMERA_BATCH)
		tile.cam = divide(tile_id, tiles.tiles_per_image, local_tile);
	tile.tile_y = divide(local_tile, tiles.horizontal_blocks, tile.tile_x);
	return tile;
}

__device__ __forceinline__ uint32_t firstBucket(const uint32_t* __restrict__ per_tile_bucket_offset,
	const uint32_t tile_id)
{
	return tile_id == 0 ? 0 : per_tile_bucket_offset[tile_id - 1];
}

constexpr uint32_t kDeadBucket = 0xffffffffu;
