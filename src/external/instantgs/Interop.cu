#include "common/formats.h"
#include "common/cuda.h"
#include "common/launch_graph.h"
#include <cuda_fp16.h>
#include <cstring>

namespace instantgs {
namespace {
struct Batch {
    const uint8_t* images[8];
    uint32_t camera[29*8];
};

template<class Word>
__global__ void gather(Batch batch, Word* out, int words, uint32_t* cameras) {
    const int idx = blockIdx.x*blockDim.x + threadIdx.x;
    const int v = blockIdx.y;
    if (!v && idx < 29*int(gridDim.y)) cameras[idx] = batch.camera[idx];
    if (idx < words) out[size_t(v)*words+idx] = reinterpret_cast<const Word*>(batch.images[v])[idx];
}

template<bool gradient>
__global__ void convert(float* interleaved, __half2* packed, int h, int w, int views, float scale) {
    const int idx = blockDim.x * blockIdx.x + threadIdx.x;
    const int rows = (h+1)/2;
    if (idx >= views * rows * w) return;
    const int view = idx / (rows*w), y = idx / w % rows;
    const int pixel = (view*h+2*y)*w + idx%w;
    const bool bottom = 2*y+1 < h;
    #pragma unroll
    for (int c = 0; c < 3; ++c) {
        const int offset = idx + (2*view+c)*rows*w;
        if (gradient) {
            const float a = interleaved[3*pixel+c];
            const float b = bottom ? interleaved[3*(pixel+w)+c] : 0.f;
            packed[offset] = __floats2half2_rn(a*scale,b*scale);
        } else {
            const float2 pair = __half22float2(packed[offset]);
            interleaved[3*pixel+c] = pair.x;
            if (bottom) interleaved[3*(pixel+w)+c] = pair.y;
        }
    }
}

__global__ void packTarget(const uint8_t* bytes, const float* floats, uint8_t* planes, int pixels, int views) {
    int i = blockDim.x * blockIdx.x + threadIdx.x;
    if (i >= views * pixels) return;
    for (int c = 0; c < 3; ++c)
        planes[(i/pixels*3+c)*pixels+i%pixels] = bytes ? bytes[i*3+c]
            : (uint8_t)fminf(255.f, fmaxf(0.f, floats[i*3+c]*255.f+0.5f));
}
}

void gatherBatch(const uint8_t* const* images, uint8_t* target, int bytes, int b, const float* vm,
                 const float* k, const float* dist, const int32_t* ids, float* cameras) {
    // Pass the small camera arrays by value, so a cache hit needs no host transfers or stream waits.
    Batch batch{};
    std::memcpy(batch.images, images, b*sizeof(*images));
    std::memcpy(batch.camera, vm, b*16*sizeof(float));
    std::memcpy(batch.camera+16*b, k, b*4*sizeof(float));
    std::memcpy(batch.camera+20*b, dist, b*8*sizeof(float));
    std::memcpy(batch.camera+28*b, ids, b*sizeof(int32_t));
    auto* cam = reinterpret_cast<uint32_t*>(cameras);
    if (bytes%16 == 0 && uintptr_t(target)%16 == 0)
        gather<<<dim3((bytes/16+255)/256,b),256>>>(batch,reinterpret_cast<uint4*>(target),bytes/16,cam);
    else
        gather<<<dim3((bytes+255)/256,b),256>>>(batch,target,bytes,cam);
    requireCuda(cudaGetLastError(), "InstantGS RGB batch");
}

void recordUnpack(launch_graph::List& list, float* rgb, void* packed, int h, int w, int views) {
    list.add(convert<false>, dim3((w*((h+1)/2)*views+255)/256), dim3(256), 0,
             rgb, static_cast<__half2*>(packed), h, w, views, 1.f);
}

void convertPixels(float* rgb, void* packed, int h, int w, int views, bool gradient) {
    const int blocks = (w*((h+1)/2)*views+255)/256;
    if (gradient) convert<true><<<blocks,256>>>(rgb, (__half2*)packed, h,w,views,packedGradientScale(h*w,views));
    else convert<false><<<blocks,256>>>(rgb, (__half2*)packed, h,w,views,1.f);
    requireCuda(cudaGetLastError(), "InstantGS pixel conversion");
}
void planarTarget(const void* target, int bytes, uint8_t* out, int pixels, int views) {
    packTarget<<<(pixels*views+255)/256,256>>>(bytes == 1 ? (const uint8_t*)target : nullptr,
        bytes == 4 ? (const float*)target : nullptr, out,pixels,views);
    requireCuda(cudaGetLastError(), "InstantGS target conversion");
}
}
