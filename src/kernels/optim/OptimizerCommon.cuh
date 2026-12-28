#pragma once

// Shared device helpers for optimizer launchers.

#include "kernels/optim/Optimizer.cuh"

#include "generated/slang.cuh"
namespace SlangProjectionUtils {
#include "generated/set_namespace.cuh"
#include "generated/projection_utils.cuh"
}
namespace SlangPixelWise {
#include "generated/set_namespace.cuh"
#include "generated/pixel_wise.cuh"
}
namespace SlangPerSplatLosses {
#include "generated/set_namespace.cuh"
#include "generated/per_splat_losses.cuh"
}

namespace SlangProjectiveDepth {
#include "generated/set_namespace.cuh"
#include "generated/projective_depth.cuh"
}

namespace SlangServ {
#include "generated/set_namespace.cuh"
#include "generated/serv.cuh"
}

#include "kernels/optim/SbRegularizer.cuh"
#include <core/Common.cuh>
#include <core/Tensor.h>
#include "core/NonShQuantState.h"
#include "core/GradQuant.cuh"
#include "kernels/projection/ProjectionBwdQuantGrad.cuh"   // GradQuantBuffers
#include <stdexcept>
#include <string>

#include <cooperative_groups.h>
namespace cg = cooperative_groups;

#if defined(__INTEL_COMPILER) || defined(__GNUC__) || defined(__clang__) || defined(_MSC_VER)
#if defined(__AVX2__) || defined(__SSE2__)
#include <immintrin.h>
#endif
#endif




inline constexpr float kSh0 = 0.28209479177387814f;

__forceinline__ __device__ float3 fmaxf(float3 v, float k) {
    return {
        fmaxf(v.x, k),
        fmaxf(v.y, k),
        fmaxf(v.z, k)
    };
}
__forceinline__ __device__ float3 sqrtf(float3 v) {
    return {
        sqrtf(fmaxf(v.x, 0.0f)),
        sqrtf(fmaxf(v.y, 0.0f)),
        sqrtf(fmaxf(v.z, 0.0f))
    };
}

__forceinline__ __device__ float4 sqrtf(float4 v) {
    return {
        sqrtf(fmaxf(v.x, 0.0f)),
        sqrtf(fmaxf(v.y, 0.0f)),
        sqrtf(fmaxf(v.z, 0.0f)),
        sqrtf(fmaxf(v.w, 0.0f))
    };
}
