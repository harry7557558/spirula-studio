#pragma once

#include "common/formats.h"
#include "common/math.cuh"

__device__ const float SH_C0 = 0.28209479177387814f;
__device__ const float SH_C1 = 0.4886025119029199f;
__device__ const float SH_C2[] = {
	1.0925484305920792f, -1.0925484305920792f, 0.31539156525252005f, -1.0925484305920792f, 0.5462742152960396f
};
__device__ const float SH_C3[] = {
	-0.5900435899266435f, 2.890611442640554f, -0.4570457994644658f, 0.3731763325901154f, -0.4570457994644658f,
	1.445305721320277f, -0.5900435899266435f
};

__forceinline__ __device__ vec3 activateScale(const vec3 raw)
{
	return vec3(expApprox(raw.x), expApprox(raw.y), expApprox(raw.z));
}

__forceinline__ __device__ float rotationNormSquared(const vec4 raw)
{
	return raw.x * raw.x + raw.y * raw.y + raw.z * raw.z + raw.w * raw.w;
}

constexpr float kRotationNormSquaredFloor = 1.0e-24f;

__forceinline__ __device__ float rotationInverseNorm(const float norm_squared)
{
	return rsqrtApprox(fmaxf(norm_squared, kRotationNormSquaredFloor));
}

__forceinline__ __device__ vec4 activateRotation(const vec4 raw)
{
	const float inv_norm = rotationInverseNorm(rotationNormSquared(raw));
	return vec4(raw.x * inv_norm, raw.y * inv_norm, raw.z * inv_norm, raw.w * inv_norm);
}

__forceinline__ __device__ vec4 loadRotation(const vec4* rotations, const int idx)
{
	const float4 q = reinterpret_cast<const float4*>(rotations)[idx];
	return vec4(q.x, q.y, q.z, q.w);
}

__forceinline__ __device__ void storeRotation(vec4* rotations, const int idx, const vec4 q)
{
	reinterpret_cast<float4*>(rotations)[idx] = make_float4(q.x, q.y, q.z, q.w);
}

__forceinline__ __device__ float2 quaternionPlaneEntries(const float a, const float b, const float r, const float normal)
{
	return {2.f * (a * b - r * normal), 2.f * (a * b + r * normal)};
}

__forceinline__ __device__ mat3 quatToRotation(const vec4 q)
{
	// Quaternion components are stored in scalar-first order.
	const float r = q.x;
	const float x = q.y;
	const float y = q.z;
	const float z = q.w;
	const float2 xy = quaternionPlaneEntries(x, y, r, z);
	const float2 xz = quaternionPlaneEntries(x, z, r, y);
	const float2 yz = quaternionPlaneEntries(y, z, r, x);
	const vec3 diagonal(1.f - 2.f * (y * y + z * z), 1.f - 2.f * (x * x + z * z), 1.f - 2.f * (x * x + y * y));
	return mat3(diagonal.x, xy.x, xz.y, xy.y, diagonal.y, yz.x, xz.x, yz.y, diagonal.z);
}

__forceinline__ __device__ vec4 quatToRotationBackward(const vec4 q, const mat3& grad_transposed)
{
	const float twice_r = 2.f * q.x;
	const vec3 twice_axis(2.f * q.y, 2.f * q.z, 2.f * q.w);

	const float symmetric_xy = grad_transposed[1][0] + grad_transposed[0][1];
	const float symmetric_xz = grad_transposed[2][0] + grad_transposed[0][2];
	const float symmetric_yz = grad_transposed[1][2] + grad_transposed[2][1];
	const float skew_xy = grad_transposed[0][1] - grad_transposed[1][0];
	const float skew_xz = grad_transposed[2][0] - grad_transposed[0][2];
	const float skew_yz = grad_transposed[1][2] - grad_transposed[2][1];

	return vec4(
		twice_axis.z * skew_xy + twice_axis.y * skew_xz + twice_axis.x * skew_yz,
		twice_axis.y * symmetric_xy + twice_axis.z * symmetric_xz + twice_r * skew_yz
			- 4.f * q.y * (grad_transposed[2][2] + grad_transposed[1][1]),
		twice_axis.x * symmetric_xy + twice_r * skew_xz + twice_axis.z * symmetric_yz
			- 4.f * q.z * (grad_transposed[2][2] + grad_transposed[0][0]),
		twice_r * skew_xy + twice_axis.x * symmetric_xz + twice_axis.y * symmetric_yz
			- 4.f * q.w * (grad_transposed[1][1] + grad_transposed[0][0]));
}

__forceinline__ __device__ float viewDirInverseLength(const float x, const float y, const float z)
{
	return rsqrtApprox(__fmaf_rn(z, z, __fmaf_rn(y, y, __fmul_rn(x, x))));
}

__device__ __forceinline__ vec3 viewDirection(vec3 delta, float& inverse)
{
	inverse = viewDirInverseLength(delta.x, delta.y, delta.z);
	return delta * inverse;
}

template <class Add>
__device__ __forceinline__ void forEachRestCoefficient(int degree, Add add)
{
	if (degree > 0)
	{
		#pragma unroll
		for (int k = shRestCoefficients(0); k < shRestCoefficients(1); ++k)
			add(k);
	}
	if (degree > 1)
	{
		#pragma unroll
		for (int k = shRestCoefficients(1); k < shRestCoefficients(2); ++k)
			add(k);
	}
	if (degree > 2)
	{
		#pragma unroll
		for (int k = shRestCoefficients(2); k < shRestCoefficients(3); ++k)
			add(k);
	}
}

struct ShDirection
{
	float x, y, z;
	float xx, yy, zz, xy, yz, xz;
	__device__ __forceinline__ explicit ShDirection(const vec3 d)
		: x(d.x), y(d.y), z(d.z),
		xx(d.x * d.x), yy(d.y * d.y), zz(d.z * d.z), xy(d.x * d.y), yz(d.y * d.z), xz(d.x * d.z) {}
};

template <bool GRADIENT = false>
__device__ __forceinline__ auto shRestBasis(const int k, const ShDirection& d)
{
	const auto term = [](float coefficient, float value, vec3 derivative)
	{
		if constexpr (GRADIENT)
			return coefficient * derivative;
		else
			return coefficient * value;
	};
	switch (k)
	{
	case 0: return term(SH_C1, -d.y, vec3(0.0f, -1.0f, 0.0f));
	case 1: return term(SH_C1, d.z, vec3(0.0f, 0.0f, 1.0f));
	case 2: return term(SH_C1, -d.x, vec3(-1.0f, 0.0f, 0.0f));
	case 3: return term(SH_C2[0], d.xy, vec3(d.y, d.x, 0.0f));
	case 4: return term(SH_C2[1], d.yz, vec3(0.0f, d.z, d.y));
	case 5: return term(SH_C2[2], 2.0f * d.zz - d.xx - d.yy, vec3(-2.0f * d.x, -2.0f * d.y, 4.0f * d.z));
	case 6: return term(SH_C2[3], d.xz, vec3(d.z, 0.0f, d.x));
	case 7: return term(SH_C2[4], d.xx - d.yy, vec3(2.0f * d.x, -2.0f * d.y, 0.0f));
	case 8: return term(SH_C3[0], d.y * (3.0f * d.xx - d.yy), vec3(6.0f * d.xy, 3.0f * (d.xx - d.yy), 0.0f));
	case 9: return term(SH_C3[1], d.xy * d.z, vec3(d.yz, d.xz, d.xy));
	case 10: return term(SH_C3[2], d.y * (4.0f * d.zz - d.xx - d.yy),
		vec3(-2.0f * d.xy, 4.0f * d.zz - d.xx - 3.0f * d.yy, 8.0f * d.yz));
	case 11: return term(SH_C3[3], d.z * (2.0f * d.zz - 3.0f * d.xx - 3.0f * d.yy),
		vec3(-6.0f * d.xz, -6.0f * d.yz, 3.0f * (2.0f * d.zz - d.xx - d.yy)));
	case 12: return term(SH_C3[4], d.x * (4.0f * d.zz - d.xx - d.yy),
		vec3(4.0f * d.zz - 3.0f * d.xx - d.yy, -2.0f * d.xy, 8.0f * d.xz));
	case 13: return term(SH_C3[5], d.z * (d.xx - d.yy), vec3(2.0f * d.xz, -2.0f * d.yz, d.xx - d.yy));
	default: return term(SH_C3[6], d.x * (d.xx - 3.0f * d.yy), vec3(3.0f * (d.xx - d.yy), -6.0f * d.xy, 0.0f));
	}
}

__device__ __forceinline__ bool gaussianVisible(const unsigned int* __restrict__ visibility_filter_bits, const int idx)
{
	return ((visibility_filter_bits[idx >> 5] >> (idx & 31)) & 1u) != 0u;
}

__device__ __forceinline__ bool viewVisible(const unsigned int views, const int v)
{
	return ((views >> v) & 1u) != 0u;
}

__device__ __forceinline__ void quatToRotationRowMajor(const vec4 raw, float R[9])
{
	const mat3 M = quatToRotation(activateRotation(raw));
	#pragma unroll
	for (int i = 0; i < 3; ++i)
		#pragma unroll
		for (int j = 0; j < 3; ++j)
			R[i * 3 + j] = M[i][j];
}
