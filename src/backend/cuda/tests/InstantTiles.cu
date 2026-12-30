#include "rasterizer/kernels.h"
#include "rasterizer/tile_walk.cuh"
#include <cstdio>

namespace {
__device__ unsigned long long coverage(float2 p, float4 c, float m, unsigned* errors) {
    const dim3 grid(8,8);
    const auto g = prepareTileWalk(p,c,grid,m,{127.f,63.f});
    if (!g.valid) return 0;
    uint64_t keys[64];
    const auto count = processTiles<Count>(g,c,p,grid,{});
    const auto emitted = processTiles<Emit>(g,c,p,grid,{keys,0,0,0,64,1.f,1.f,6,38});
    if (count != emitted || count > 64) {
        atomicAdd(errors,1u);
        return 0;
    }
    unsigned long long mask = 0;
    for (unsigned i=0; i<count; ++i) mask |= 1ull << (keys[i] >> kPairKeyDepthBudget);
    if (__popcll(mask) != count) atomicAdd(errors,1u);
    return mask;
}

__global__ void checkTiles(unsigned* counts) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    const float2 p = {float((i*173u)%2240u)/16-6, float((i*239u)%1216u)/16-6};
    const float a = .003f * (1+(i%113)), b = .003f * (1+((i/113)%107));
    const float cross = (int(i%199)-99)*.01f*sqrtf(a*b);
    const float4 c = {a,cross,b,.01f + .98f*((i*13)%121)/120.f};
    const auto full = coverage(p,c,1.f,counts+2);
    const auto compact = coverage(p,c,i%3==0 ? .5f : i%3==1 ? .7f : .85f,counts+2);
    atomicAdd(counts,__popcll(full));
    atomicAdd(counts+1,__popcll(compact));
    if (compact & ~full) atomicAdd(counts+2,1u);
    for (auto dropped = full & ~compact; dropped; dropped &= dropped-1) {
        const int tile = __ffsll(dropped)-1;
        for (int j=0; j<128; ++j) {
            const float x = 16*(tile%8)+j%16-p.x, y = 8*(tile/8)+j/16-p.y;
            if (c.w*exp2f(-(x*x*a + 2*x*y*cross + y*y*b)) >= 1.f/kInverseMinAlpha)
                atomicAdd(counts+2,1u);
        }
    }
}
}

int main() {
    unsigned* counts = nullptr;
    requireCuda(cudaMallocManaged(&counts,3*sizeof(unsigned)),"tile test allocation");
    requireCuda(cudaMemset(counts,0,3*sizeof(unsigned)),"tile counters");
    checkTiles<<<1024,128>>>(counts);
    requireCuda(cudaDeviceSynchronize(),"tile coverage");
    std::printf("Tile pairs %u -> %u, coverage errors %u\n",counts[0],counts[1],counts[2]);
    const bool ok = counts[0] > counts[1] && counts[2] == 0;
    cudaFree(counts);
    return ok ? 0 : 1;
}
