#include <cuda_runtime.h>
#include "common/cuda.h"

namespace instantgs {
namespace {
__global__ void limitLogScale(float* scales, int size, float offset, float maximum) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < size) scales[i] = fminf(scales[i] + offset, maximum);
}

__global__ void seedShape(int n, float3* scales, float4* rotations, const float* dist2,
                          float scale_init, float maximum, unsigned seed) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    if (dist2) {
        const float s = fminf(logf(scale_init * sqrtf(dist2[i]) + 1.e-8f), maximum);
        scales[i] = make_float3(s,s,s);
    } else {
        const float3 s = scales[i];
        scales[i] = make_float3(fminf(s.x, maximum), fminf(s.y, maximum), fminf(s.z, maximum));
    }
    // Uniform frame on S3 keeps anisotropic scale updates independent of the world axes.
    auto uniform = [&](unsigned j) { return float(pcgHash((3u*i+j) ^ seed) >> 8) * 0x1p-24f; };
    const float u = uniform(0), a = sqrtf(1.f-u), b = sqrtf(u);
    float x, y, z, w;
    sincosf(6.28318530718f * uniform(1), &x, &y);
    sincosf(6.28318530718f * uniform(2), &z, &w);
    rotations[i] = make_float4(b*w,a*x,a*y,b*z);
}

}
void boundScales(float* scales, int n, float offset, float maximum) {
    limitLogScale<<<(3*n+255)/256,256>>>(scales, 3*n, offset, maximum);
    requireCuda(cudaGetLastError(), "InstantGS scale bound");
}

void initializeShape(int n, float3* scales, float4* rotations, const float* dist2,
                     float scale_init, float maximum, uint64_t seed) {
    seedShape<<<(n+255)/256,256>>>(n,scales,rotations,dist2,scale_init,maximum,unsigned(seed ^ (seed>>32)));
    requireCuda(cudaGetLastError(), "InstantGS seed shape");
}
}
