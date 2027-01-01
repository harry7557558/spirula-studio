#define CudaDeviceExport ForceInline
#include "shaders/planar.slang"
#undef CudaDeviceExport
#include "rgb_format.slang"
#include "atomic_float.slang"

struct InputParams {
    float4 intrinsics;
    float4 r0, r1, r2;
    float4* plane;
    float* transmittance;
    uint* rgb;
    uint* mask;
    float2* image;
    uint width, height, format, mask_width, mask_height, stride;
};

[shader("compute")]
[numthreads(128,1,1)]
void prepare(uint3 group: SV_GroupID, uint lane: SV_GroupThreadID, uniform InputParams p) {
    uint i = (group.y*p.stride + group.x)*128 + lane;
    if (i >= p.width*p.height) return;
    uint x = i%p.width, y = i/p.width;
    bool valid = p.mask_width == 0 ||
        u8_load(p.mask, (y*p.mask_height/p.height)*p.mask_width + x*p.mask_width/p.width) == 1;
    float3 rgb = rgb_load3(p.rgb, gindex_t(i), p.format);
    float3 ray = planar_ray(float2(x,y)+0.5f,p.intrinsics);
    float3 world_ray = planar_inverse(p.r0,p.r1,p.r2,ray);
    p.image[i] = planar_input(p.plane[i], world_ray, 1.f-p.transmittance[i],
                              dot(rgb,float3(0.2126f,0.7152f,0.0722f)), valid);
}

struct LossParams {
    float4 intrinsics, neighbor_intrinsics;
    float4 r0, r1, r2;
    float4 ref0, ref1, ref2;
    float2* image;
    float2* other;
    float4* plane;
    float* totals;
    float3 weights;
    float tau;
    int width, height, nw, nh;
    uint stride, pad;
};

groupshared float3 sums[128];

[shader("compute")]
[numthreads(128,1,1)]
void loss(uint3 group: SV_GroupID, uint lane: SV_GroupThreadID, uniform LossParams* params) {
    LossParams p = *params;
    int i = int((group.y*p.stride+group.x)*128+lane);
    float3 values = float3(0.f);
    if (i < p.width*p.height) {
        float4 plane = p.plane[i];
        float3 n = planar_rotate(p.ref0,p.ref1,p.ref2,plane.xyz);
        float4 g;
        values = planar_loss(p.image,p.other,i,p.width,p.height,p.nw,p.nh,
                             p.intrinsics,p.neighbor_intrinsics,p.r0,p.r1,p.r2,
                             float4(n,plane.w),p.weights,p.tau,g);
        // Safe in-place write: no thread reads another pixel's plane entry.
        p.plane[i] = float4(planar_inverse(p.ref0,p.ref1,p.ref2,g.xyz),g.w);
    }
    sums[lane] = values;
    for (uint offset = 64; offset > 0; offset >>= 1) {
        GroupMemoryBarrierWithGroupSync();
        if (lane < offset) sums[lane] += sums[lane+offset];
    }
    if (lane == 0) {
        atomic_add_f32(p.totals, sums[0].x);
        atomic_add_f32(p.totals+1, sums[0].y);
        atomic_add_f32(p.totals+2, sums[0].z);
    }
}
