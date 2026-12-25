#include <optix.h>
#include <optix_device.h>
#include "core/Common.cuh"
#include "backend/cuda/optix/LidarLaunch.h"

extern "C" {
__constant__ LidarLaunch ss_launch;
}

struct HitPage {
    float* ts;
    int* ids;
    float cursor;
    int last;
    int hits;
};

static __forceinline__ __device__ int lidar_optix_page(float3 origin, float3 dir, float cursor,
                                                       int last, float* ts, int* ids) {
    HitPage page{ts, ids, cursor, last, 0};
    auto ptr = reinterpret_cast<unsigned long long>(&page);
    unsigned lo = (unsigned)ptr, hi = (unsigned)(ptr >> 32), gather = 0;
    optixTrace(ss_launch.gas, origin, dir, 0.f, 1e30f, 0.f, 255,
               OPTIX_RAY_FLAG_DISABLE_CLOSESTHIT, 0, 1, 0, lo, hi, gather);
    return page.hits;
}

#define SS_LIDAR_OPTIX_DEVICE
#include "shaders/lidar_rt.h"

extern "C" __global__ void __raygen__lidar() {
    const auto& p = ss_launch.p;
    const uint ray = optixGetLaunchIndex().x;
    unsigned count = 0, unused = 0, gather = 1;
    optixTrace(ss_launch.gas, lidar_xyz(p.rays[0]), lidar_xyz(p.rays[ray+1]), 0.f, 1e30f, 0.f,
               255, OPTIX_RAY_FLAG_DISABLE_CLOSESTHIT, 0, 1, 0, count, unused, gather);
    // A triangle can cover more than the ellipse. Compact exact hits on
    // overflow before paying for ordered multi-pass traversal.
    if (count >= p.groups) {
        count = 0;
        gather = 2;
        optixTrace(ss_launch.gas, lidar_xyz(p.rays[0]), lidar_xyz(p.rays[ray+1]), 0.f, 1e30f, 0.f,
                   255, OPTIX_RAY_FLAG_DISABLE_CLOSESTHIT, 0, 1, 0, count, unused, gather);
    }
    p.perm[ray*p.groups] = (int)count;
    if (count < p.groups) return;
    // Oversized rays keep all layers via ordered replay.
    lidar_ray(p, ray);
}

extern "C" __global__ void __miss__lidar() {}

static __forceinline__ __device__ void gather_hit() {
    const unsigned slot = optixGetPayload_0();
    optixSetPayload_0(slot + 1);
    if (slot + 1 >= ss_launch.p.groups) optixTerminateRay();
    ss_launch.p.perm[optixGetLaunchIndex().x*ss_launch.p.groups + 1 + slot] = optixGetPrimitiveIndex();
    optixIgnoreIntersection();
}

extern "C" __global__ void __anyhit__lidar() {
    const unsigned mode = optixGetPayload_2();
    if (mode == 1) gather_hit();
    const int id = (int)optixGetPrimitiveIndex();
    const auto& p = ss_launch.p;
    const LidarFrame f = lidar_frame(p, id);
    const float3 origin = optixGetWorldRayOrigin(), dir = optixGetWorldRayDirection();
    const float den = dot(dir, f.z);
    const float t = dot(f.m - origin, f.z) / den;
    if (!(abs(den) >= 1e-7f && t >= 0.2f * p.rays[0].w && t <= 1e30f &&
          lidar_alpha(f, origin + t * dir - f.m) >= 1.f / 255.f))
        optixIgnoreIntersection();
    if (mode == 2) gather_hit();
    const auto ptr = ((unsigned long long)optixGetPayload_1() << 32) | optixGetPayload_0();
    auto& page = *reinterpret_cast<HitPage*>(ptr);
    if (t > page.cursor || (t == page.cursor && id > page.last)) {
        // Accept a strictly farther hit to tighten OptiX's traversal bound.
        if (page.hits == SS_RT_CHUNK && optixGetRayTmax() > page.ts[SS_RT_CHUNK-1]*1.001f &&
            t > page.ts[SS_RT_CHUNK-1]) return;
        int pos = page.hits;
        while (pos > 0) {
            const int k = pos - 1;
            if (page.ts[k] < t || (page.ts[k] == t && page.ids[k] < id)) break;
            if (pos < SS_RT_CHUNK) {
                page.ts[pos] = page.ts[k];
                page.ids[pos] = page.ids[k];
            }
            --pos;
        }
        if (pos < SS_RT_CHUNK) {
            page.ts[pos] = t;
            page.ids[pos] = id;
            if (page.hits < SS_RT_CHUNK) ++page.hits;
        }
    }
    optixIgnoreIntersection();
}
