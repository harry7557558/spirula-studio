// PGSR view preparation and losses. kCameraModel and kDistortion (declared last)
// are specialization constants. Both structs match backend/vulkan/kernels/Planar.cpp.

#define CudaDeviceExport ForceInline
#include "int64_compat.slang"
#include "shaders/planar_loss.slang"
#undef CudaDeviceExport
#include "dist_spec.slang"
#include "rgb_format.slang"
#include "atomic_float.slang"

[SpecializationConstant]
const int kCameraModel = 0;

struct ViewLens {
    float4 intrinsics;
    float dist[8];
};

PlanarLens<D> load_lens<D : ICameraDistortion>(ViewLens view) {
    PlanarLens<D> lens;
    lens.model = kCameraModel;
    lens.intrinsics = view.intrinsics;
    [ForceUnroll]
    for (int i = 0; i < D.kNumParams; ++i) lens.dist[i] = view.dist[i];
    return lens;
}

struct InputParams {
    ViewLens lens;
    float4 r0, r1, r2;
    float4* plane;
    float* transmittance;
    uint* rgb;
    uint* mask;
    float2* image;
    float2* rays;
    uint width, height, format, mask_width, mask_height, stride, store_rays, pad;
};

[shader("compute")]
[numthreads(128,1,1)]
void prepare(uint3 group: SV_GroupID, uint lane: SV_GroupThreadID, uniform InputParams* params) {
    InputParams p = *params;
    uint i = (group.y*p.stride + group.x)*128 + lane;
    if (i >= p.width*p.height) return;
    uint x = i%p.width, y = i/p.width;
    bool valid = p.mask_width == 0 ||
        u8_load(p.mask, (y*p.mask_height/p.height)*p.mask_width + x*p.mask_width/p.width) == 1;
    float gray = dot(rgb_load3(p.rgb, gindex_t(i), p.format), float3(0.2126f,0.7152f,0.0722f));
    float2 image = float2(0.f), ray = float2(0.f);
#define SS_PREPARE(D)                                                                    \
    image = planar_input<D>(p.plane[i], float2(x,y)+0.5f, load_lens<D>(p.lens), p.r0, p.r1, p.r2, \
                            1.f-p.transmittance[i], gray, valid, ray)
    SS_DISPATCH_DIST(SS_PREPARE)
    p.image[i] = image;
    if (p.store_rays != 0) p.rays[i] = ray;
}

struct LossParams {
    ViewLens lens, neighbor_lens;
    float4 r0, r1, r2;
    float4 ref0, ref1, ref2;
    float2* image;
    float2* other;
    float2* rays;
    float4* plane;
    float* totals;
    uint stride, pad;
    float3 weights;
    float tau;
    int width, height, nw, nh;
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
        plane.xyz = planar_rotate(p.ref0,p.ref1,p.ref2,plane.xyz);
        float4 g = float4(0.f);
#define SS_LOSS(D)                                                                       \
        values = planar_loss<D>(p.image, p.other, p.rays, i, p.width, p.height, p.nw, p.nh, \
                                load_lens<D>(p.lens), load_lens<D>(p.neighbor_lens),     \
                                p.r0, p.r1, p.r2, plane, p.weights, p.tau, g)
        SS_DISPATCH_DIST(SS_LOSS)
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

// Declared last: spec IDs follow declaration order (see dist_spec.slang).
[SpecializationConstant]
const int kDistortion = 0;
