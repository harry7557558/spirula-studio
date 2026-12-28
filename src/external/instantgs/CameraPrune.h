#pragma once

#include "NativeBuffer.h"

namespace instantgs {
struct CameraNode {
    float3 lo;
    int next;
    float3 hi;
    float radius2;
};

void suppressIsolatedSeeds(const float* centres, int count, const float* xyz, int n,
                           float extent, const float* mean_d2, float* logits);
igs::Tensor cameraTree(const float* centres, int count, const float* positions, int n, float extent);
igs::Tensor cameraPruneMask(const igs::Tensor& tree, const float* xyz, int n);
}
