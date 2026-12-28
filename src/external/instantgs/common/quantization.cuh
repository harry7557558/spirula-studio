#pragma once

#include "common/cuda.cuh"
#include "common/gaussian.cuh"
#include <cuda_fp8.h>

template <int ROWS, typename T>
__host__ __device__ __forceinline__ T* recordRow(T* records, const int row, const long long gaussian)
{
	return records + exponentBlockFirstGaussian(gaussian) * ROWS + row * kExponentBlockGaussians;
}

// Each SH coefficient stores a row pair of interleaved red and green values, then a blue row.
template <typename T>
__host__ __device__ __forceinline__ T* shRestRow(T* sh_rest, const int coefficient, const long long gaussian)
{
	return recordRow<kShRestRows>(sh_rest, coefficient * kShChannels, gaussian);
}
constexpr int kShBlueOffset = 2 * kExponentBlockGaussians;

__forceinline__ __device__ float shRestScale(const unsigned int word, const int k)
{
	const int exponent = (int)(signed char)(unsigned char)(word >> (8 * k));
	return __int_as_float((kFloatExponentBias + exponent) << kFloatExponentShift);
}

__device__ __forceinline__ unsigned short packShRedGreen(const signed char red, const signed char green)
{
	return (unsigned char)red | ((unsigned short)(unsigned char)green << 8);
}

__device__ __forceinline__ signed char unpackShRedGreen(const unsigned short red_green, const int channel)
{
	return (signed char)(unsigned char)(red_green >> (8 * channel));
}

struct ShRestReader {
	const signed char* sh_rest;
	int idx;
	__forceinline__ __device__ ShRestReader(const signed char* sh_rest_, int idx_) : sh_rest(sh_rest_), idx(idx_) {}
	__forceinline__ __device__ vec3 operator[](int c) const {
		const unsigned int word = *reinterpret_cast<const unsigned int*>(
			recordRow<kShRestRows>(sh_rest, kShRestValues, idx) + c * kShExponentWordBytes);
		const signed char* const coefficient = shRestRow(sh_rest, c, idx);
		const int lane = idx & (kExponentBlockGaussians - 1);
		const unsigned short red_green = reinterpret_cast<const unsigned short*>(coefficient)[lane];
		return vec3(__fmul_rn((float)unpackShRedGreen(red_green, 0), shRestScale(word, 0)),
			__fmul_rn((float)unpackShRedGreen(red_green, 1), shRestScale(word, 1)),
			__fmul_rn((float)coefficient[kShBlueOffset + lane], shRestScale(word, 2)));
	}
};

__device__ __forceinline__ float hashUniform(const unsigned int h)
{
	return (float)(h >> 8) * 5.9604644775390625e-8f;
}

__device__ __forceinline__ float roundingUniform(const unsigned int step, const unsigned int stream,
	const unsigned int gaussian)
{
	return hashUniform(pcgHash(step) + gaussian * 2882110345u + stream * 2360945575u);
}

namespace ADAM
{
namespace e4m3
{
__device__ __forceinline__ float pow2(const int exponent)
{
	return __int_as_float((kFloatExponentBias + exponent) << kFloatExponentShift);
}

__device__ __forceinline__ int blockExponent(const float amax)
{
	const unsigned int bits = __float_as_uint(amax);
	const int e = (int)(bits >> kFloatExponentShift) - kFloatExponentBias;
	return max((bits & kFloatMantissaMask) <= kExponentMantissaCutoff ? e - 8 : e - 7, kMinBlockExponent);
}

__device__ __forceinline__ int exponentByte(const unsigned int word, const int c)
{
	const int s = (int)(STORAGE::AdamExponent)(unsigned char)(word >> (8 * c));
	return max(s, kMinBlockExponent);
}

__device__ __forceinline__ unsigned int packExponents(const int s0, const int s1, const int s2, const int s3)
{
	return ((unsigned int)(s0 & 0xff)) | ((unsigned int)(s1 & 0xff) << 8)
		| ((unsigned int)(s2 & 0xff) << 16) | ((unsigned int)(s3 & 0xff) << 24);
}

__device__ __forceinline__ void dequantizeWord(const unsigned int word, const unsigned int exponents, float (&value)[4])
{
	const float2 lo = __half22float2(__half2(__nv_cvt_fp8x2_to_halfraw2(
		(__nv_fp8x2_storage_t)(word & 0xffffu), __NV_E4M3)));
	const float2 hi = __half22float2(__half2(__nv_cvt_fp8x2_to_halfraw2(
		(__nv_fp8x2_storage_t)(word >> 16), __NV_E4M3)));
	value[0] = __fmul_rn(lo.x, pow2(exponentByte(exponents, 0)));
	value[1] = __fmul_rn(lo.y, pow2(exponentByte(exponents, 1)));
	value[2] = __fmul_rn(hi.x, pow2(exponentByte(exponents, 2)));
	value[3] = __fmul_rn(hi.y, pow2(exponentByte(exponents, 3)));
}

__device__ __forceinline__ unsigned int quantizePairRne(const float x, const float y)
{
	return (unsigned int)__nv_cvt_float2_to_fp8x2(make_float2(x, y), __NV_SATFINITE, __NV_E4M3);
}

__device__ __forceinline__ float keepNonZero(const float q, const float y)
{
	return y > 0.0f ? fmaxf(q, kMinSubnormal) : q;
}

__device__ __forceinline__ float roundStochasticNonNegative(const float y, const float u)
{
	const int e = max((int)(__float_as_uint(y) >> 23) - 127, -6);
	return keepNonZero(fminf(__fmul_rn(floorf(__fmaf_rd(y, pow2(3 - e), u)), pow2(e - 3)), kMaxFinite), y);
}

__device__ __forceinline__ unsigned int reblockWord(const unsigned int word, const unsigned int exponents,
	const bool live, const float u, unsigned int& next_exponents)
{
	float value[4];
	dequantizeWord(word, exponents, value);
	int exponent[4];
	float scaled[4];
	#pragma unroll
	for (int c = 0; c < 4; ++c)
	{
		exponent[c] = blockExponent(warpMaxAbsLive(value[c], live));
		scaled[c] = __fmul_rn(value[c], pow2(-exponent[c]));
	}
	scaled[3] = roundStochasticNonNegative(scaled[3], u);
	next_exponents = packExponents(exponent[0], exponent[1], exponent[2], exponent[3]);
	return quantizePairRne(scaled[0], scaled[1]) | (quantizePairRne(scaled[2], scaled[3]) << 16);
}

}

__device__ __forceinline__ int shRestExponent(const float amax)
{
	const unsigned int bits = __float_as_uint(amax);
	const int e = (int)(bits >> kFloatExponentShift) - kFloatExponentBias;
	return max((bits & kFloatMantissaMask) <= kShRestExponentMantissaCutoff
		? e - kShRestSmallMantissaShift : e - kShRestLargeMantissaShift, e4m3::kMinBlockExponent);
}


__device__ __forceinline__ signed char quantizeShRest(const float value, const int exponent, const float u)
{
	return (signed char)(int)floorf(__fmaf_rd(value, e4m3::pow2(-exponent), u));
}

namespace main_groups
{
using e4m3::packExponents;

// Records are 8-byte words, so the exponent storage tensor must be 8-byte aligned.
__device__ __forceinline__ uint2 loadGroupExponents(const STORAGE::AdamExponent* __restrict__ exponents,
	const long long block_first_gaussian)
{
	return *reinterpret_cast<const uint2*>(exponents + recordOffset(block_first_gaussian));
}

__device__ __forceinline__ void storeGroupExponents(STORAGE::AdamExponent* __restrict__ exponents,
	const long long block_first_gaussian, const uint2 record)
{
	*reinterpret_cast<uint2*>(exponents + recordOffset(block_first_gaussian)) = record;
}

__device__ __forceinline__ void dequantize(const std::make_unsigned_t<STORAGE::AdamElementWord> word, const uint2 record,
	const int k, float& moment1, float& root)
{
	const float2 value = __half22float2(__half2(__nv_cvt_fp8x2_to_halfraw2((__nv_fp8x2_storage_t)word, __NV_E4M3)));
	moment1 = __fmul_rn(value.x, e4m3::pow2(e4m3::exponentByte(record.x, k)));
	root = __fmul_rn(value.y, e4m3::pow2(e4m3::exponentByte(record.y, k)));
}

__device__ __forceinline__ std::make_unsigned_t<STORAGE::AdamElementWord> quantize(const float moment1,
	const int m1_exponent, const float root_scaled)
{
	return (std::make_unsigned_t<STORAGE::AdamElementWord>)(e4m3::quantizePairRne(
		__fmul_rn(moment1, e4m3::pow2(-m1_exponent)), root_scaled) & 0xffffu);
}
}
}
