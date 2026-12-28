// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#pragma once
#include <cuda_runtime_api.h>
#include "common/formats.h"

enum class GatherMode { Copy, ZeroResetGaussians, ResetGradientWindow, ResetStructureWindow, ShRest };
struct DensityEventKinds;

namespace STORAGE
{
constexpr int kBoxFaces = 6;
template <typename Integer>
constexpr Integer bboxFaceCells(Integer grid) { return kBoxFaces * grid * grid; }
constexpr int kMaxFields = 32;
constexpr int kZeroTensorThreads = 256;
constexpr int kGatherGaussiansThreads = 256;
constexpr int kGatherAdamThreads = 256;
constexpr int kGatherAdamWarps = kGatherAdamThreads / kExponentBlockGaussians;
constexpr int kCopyStorageThreads = 256;
constexpr int kCompactProbeThreads = 256;
constexpr int kOpacityUpdateThreads = 256;
template <typename Field, int N>
struct FieldPlan
{
	Field fields[N];
	int count;
};
struct ZeroField
{
	unsigned int* data;
	long long elements;
	long long block_begin;
};
using ZeroPlan = FieldPlan<ZeroField, kMaxFields>;
template <typename Integer>
__host__ __device__ __forceinline__ Integer zeroWindowCount(Integer bytes, Integer residue)
{
	return (bytes + residue + 15) >> 4;
}

__host__ __device__ __forceinline__ long long zeroWindows16(const uintptr_t begin, const long long elements)
{
	return (long long)zeroWindowCount((uintptr_t)elements * 4u, begin & 15u);
}
struct IndexedGaussianField
{
	const unsigned char* src;
	unsigned char* dst;
	unsigned int block_begin;
	unsigned int total;
	unsigned int element_bytes;
	unsigned int chunk;
	Divisor chunks_per_gaussian;
};
struct ShRestSourceMap
{
	const long long* clone_sources;
	const long long* split_parents;
	long long append_start;
	long long clone_count;
};
struct MomentResetField : IndexedGaussianField
{
	GatherMode mode;
	unsigned int coefficients;
};
using MomentResetPlan = FieldPlan<MomentResetField, kMaxFields>;
struct ShAdamMomentResetPlan : MomentResetPlan
{
	const signed char* sh_adam_src_exponents;
	signed char* sh_adam_dst_exponents;
	int sh_adam_field;
};
template <bool SH_ADAM> struct GatherPlanOf { using type = MomentResetPlan; };
template <> struct GatherPlanOf<true> { using type = ShAdamMomentResetPlan; };
struct AdamGatherPair
{
	const std::make_unsigned_t<STORAGE::AdamElementWord>* src_words;
	const signed char* src_exponents;
	std::make_unsigned_t<STORAGE::AdamElementWord>* dst_words;
	signed char* dst_exponents;
	int components;
	int moment_reset;
	unsigned int block_begin;
};
constexpr int kAdamGatherMaxPairs = 8;
using AdamGatherPlan = FieldPlan<AdamGatherPair, kAdamGatherMaxPairs>;
struct CopyStorageRangeField
{
	const unsigned char* src;
	unsigned char* dst;
	unsigned long long copy_bytes;
	unsigned int total;
	unsigned int chunk;
};
constexpr int kProbeCompactMaxFields = 8;
struct CompactProbeTensorsField
{
	const unsigned char* src;
	unsigned char* dst;
	unsigned int element_bytes;
	unsigned int chunk;
	unsigned int block_begin;
	unsigned int total;
};
using CompactProbeTensorsPlan = FieldPlan<CompactProbeTensorsField, kProbeCompactMaxFields>;

void zeroTensors(const ZeroPlan& plan, unsigned int blocks, cudaStream_t stream);
void encodeMomentResetIndices(const long long* indices, unsigned int moment_reset_from,
	unsigned int m,
	long long* out, cudaStream_t stream);
void gatherGaussians(const MomentResetPlan& plan, const long long* indices, unsigned int m,
	const ShRestSourceMap& sh_rest_sources, unsigned int step, unsigned int blocks, cudaStream_t stream);
void gatherGaussians(const ShAdamMomentResetPlan& plan, const long long* indices, unsigned int m,
	const ShRestSourceMap& sh_rest_sources, unsigned int step, unsigned int blocks, cudaStream_t stream);
void gatherGaussianAdamStates(const AdamGatherPlan& plan, const long long* indices, unsigned int m, unsigned int step,
	unsigned int blocks, cudaStream_t stream);
void copyStorageRange(const CopyStorageRangeField& field, unsigned int blocks, cudaStream_t stream);
void compactProbeTensors(const CompactProbeTensorsPlan& plan, int* slot, unsigned int n, unsigned int tail_slots,
	unsigned int gather_blocks, unsigned int blocks, cudaStream_t stream);
void updateOpacityAndZeroMoments(bool ceiling, const ZeroPlan& plan, unsigned int value_blocks,
	float* opacity, float value, unsigned int n, int* slot, unsigned int blocks, cudaStream_t stream);
void assignProbeSlots(int* slot, int slot_base, unsigned int k, cudaStream_t stream);
void createFromPcd(const float* colors, const float* dist2, unsigned int n, unsigned int gaussian_count,
	float min_dist2,
	float opacity, float inv_sh_c0, float* features_dc, signed char* sh_rest, float* scaling, float* rotation,
	float* opacity_logit, cudaStream_t stream);
struct BboxFaceGaussians
{
	float* xyz;
	float* features_dc;
	signed char* sh_rest;
	float* scaling;
	float* rotation;
	float* opacity;
	long long start, end, exponent_start;
};
void appendBboxFaces(const BboxFaceGaussians& gaussians, float3 low, float3 high, int grid, float opacity,
	cudaStream_t stream);
void loadEventKernels(const DensityEventKinds& events);

void packFeatures(const float* sh, int8_t* packed, int count, int coefficients, cudaStream_t stream);
void readFeatures(const int8_t* sh_rest, const float* dc, int64_t gaussians, float* out,
                  cudaStream_t stream, int coefficients);
void readCovariance(const float* scales, const float* rotation, float modifier, int64_t gaussians,
					float* out, cudaStream_t stream);
}
