// Modified for Spirula Studio: native CUDA storage and execution.
#pragma once
#include "NativeBuffer.h"
#include <array>
#include <cstdint>
#include "common/formats.h"

namespace instantgs {
struct GaussianParameters;
constexpr igs::ScalarType renderImageDtype(FORWARD::Variant variant)
{
	return variant == FORWARD::Variant::kRenderFP16 ? igs::kHalf : igs::kByte;
}

struct Camera;
struct ForwardScratch;

using RenderForward = igs::Tensor(const igs::Tensor& background, const GaussianParameters& parameters,
	const Camera& camera, int degree, float compact_box_mult,
	ForwardScratch& scratch, const igs::Tensor& out, float depth_scale);

template <FORWARD::Variant VARIANT>
RenderForward renderForward;
}

void ReserveStateBufferCUDA(igs::Tensor& buffer, const int64_t n, const char* field);
int64_t StateBufferBytesCUDA();
