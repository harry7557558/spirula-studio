#pragma once

#include <cstdint>
#include <cuda_runtime_api.h>
#include <type_traits>
#include "common/batch.h"

struct DensificationStats;
struct DetailPass {
	const float* errors = nullptr;
	float2* attribution = nullptr;
	DensificationStats* stats = nullptr;
	int count = 0;
};

// Tile keys keep dense view-major IDs. Only visible projection records use packed rows.
struct ProjectionRows {
	uint32_t* slots = nullptr;
	uint32_t* counter = nullptr;
	unsigned capacity = 0;

	__host__ __device__ unsigned size(unsigned dense) const { return slots ? capacity : dense; }
	__device__ unsigned operator()(unsigned id) const { return slots ? slots[id] : id; }
};

namespace STORAGE
{
using Parameter = float;
using ShRestValue = std::int8_t;

using AdamElementWord = std::int16_t;
using AdamRgbWord = std::int32_t;
using AdamExponent = std::int8_t;
using AdamRgbBits = unsigned int;

static_assert(sizeof(Parameter) == 4 && sizeof(ShRestValue) == 1);
static_assert(sizeof(AdamElementWord) == 2);
static_assert(sizeof(AdamRgbWord) == 4 && sizeof(AdamRgbBits) == 4);
static_assert(sizeof(AdamExponent) == 1);
}

constexpr int kExponentBlockGaussians = 32;
constexpr int kGroupExponentBytes = 8;
constexpr int kShMaxDegree = 3;
constexpr int kShChannels = 3;
constexpr int shRestCoefficients(int degree) { return (degree + 1) * (degree + 1) - 1; }
constexpr int kShRestCoefficients = shRestCoefficients(kShMaxDegree);
constexpr int kShRestValues = kShRestCoefficients * kShChannels;
// SH values, SH moments and their exponents are tensors of [Gaussians, rows] stored in records: the rows of one
// 32-Gaussian block follow each other, 32 elements per row (recordRow in quantization.cuh).
// Exponent rows pack one word per coefficient. Parameter words use three exponent bytes. Moment words use all four.
constexpr int kShExponentWordBytes = sizeof(std::uint32_t);
constexpr int kShExponentWordsPerRow = kExponentBlockGaussians / kShExponentWordBytes;
constexpr int shExponentRows(int words) { return (words + kShExponentWordsPerRow - 1) / kShExponentWordsPerRow; }
constexpr int kShRestExponentRows = shExponentRows(kShRestCoefficients);
constexpr int kShRestRows = kShRestValues + kShRestExponentRows;
constexpr int kFloatMantissaMask = 0x7fffff;
constexpr int kShRestExponentMantissaCutoff = 0x7e0000;
constexpr int kFloatExponentShift = 23;
constexpr int kFloatExponentBias = 127;
constexpr int kShRestSmallMantissaShift = 6;
constexpr int kShRestLargeMantissaShift = 5;

namespace ADAM
{
namespace e4m3
{
constexpr unsigned kExponentMantissaCutoff = 0x600000u;
constexpr float kMaxFinite = 448.0f;
constexpr float kMinSubnormal = 0.001953125f;
constexpr int kMinBlockExponent = -126;
}

// Appearance Adam keeps one word per SH coefficient (0 is DC) and packs the block exponents into two rows.
namespace sh_rest
{
constexpr int kStateRows = kShRestCoefficients + 1;
constexpr int kExponentRows = shExponentRows(kStateRows);
}
}

constexpr float kHalfMaxFinite = 65504.0f;
constexpr float kHalfColorScale = 128.0f;
constexpr float kHalfColorInvScale = 1.0f / kHalfColorScale;

constexpr int kPairKeyDepthBudget = 32;
constexpr int kTieDepthBits = 8;
constexpr int kMortonAxisBits = 21;

namespace FORWARD
{
	enum class Variant { kTraining, kTrainingBatch, kRender, kRenderFP16 };
	constexpr bool storesTraining(Variant v) { return v == Variant::kTraining || v == Variant::kTrainingBatch; }
}

constexpr int NUM_CHANNELS = kShChannels;
static_assert(NUM_CHANNELS == 3);
constexpr int kImageByteMax = 255;
constexpr double kImageRoundingOffset = 0.5;
#define BLOCK_X 16
#define BLOCK_Y 8
#define BLOCK_SIZE (BLOCK_X * BLOCK_Y)
struct CameraImageIndices { int index[kMaxBatchViews]; };

template <typename Integer>
constexpr Integer horizontalTiles(Integer width) { return (width + BLOCK_X - 1) / BLOCK_X; }

template <typename Integer>
constexpr Integer verticalTiles(Integer height) { return (height + BLOCK_Y - 1) / BLOCK_Y; }

// cov2D_depth statistics per projected Gaussian: covariance xx, xy, yy, sort depth, max-T flag
// (the centre is in means2D_conic_opacity).
constexpr int kCov2DXX = 0, kCov2DXY = 1, kCov2DYY = 2, kViewDepth = 3, kCov2DMaxTHit = 4;
constexpr int kCov2DDepthFloats = kCov2DMaxTHit + 1;
constexpr int kDensificationStatsWords = 8;

// Rows of vertical pixel pairs in an H-row pixel-pair image: two pixel rows per half2 word.
template <typename Integer>
constexpr Integer pixel2Rows(const Integer H) { return (H + 1) >> 1; }

struct Divisor { uint32_t d, reciprocal; };
inline Divisor divisor(const uint32_t d) { return {d, d != 0u ? 0xFFFFFFFFu / d : 0u}; }

constexpr float pixelGradientScale(const int pixels)
{
	int shift = -8;
	for (int p = pixels; p > 1; p >>= 1)
		++shift;
	return (float)(1 << (shift > 0 ? shift : 0));
}

// Convert batch-averaged gradients to per-view magnitudes for half storage and probes.
constexpr float packedGradientScale(int pixels, int views)
{
	return views * pixelGradientScale(pixels);
}
