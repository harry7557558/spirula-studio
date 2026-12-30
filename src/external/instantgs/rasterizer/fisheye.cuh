#pragma once

#include "rasterizer/projection.cuh"
#include "generated/slang.cuh"

namespace instant_lens {
#include "generated/set_namespace.cuh"
#include "generated/primitive_3dgs.cuh"

__device__ inline Matrix<float, 3, 3> rotationOf(const float* m)
{
    Matrix<float, 3, 3> r;
    for (int i = 0; i < 3; ++i) r[i] = make_float3(m[i], m[4+i], m[8+i]);
    return r;
}

__device__ inline FixedArray<float, 8> distortionOf(const ViewIntrinsics& v)
{
    FixedArray<float, 8> d;
    for (int i = 0; i < 8; ++i) d[i] = v.coeffs[i];
    return d;
}

__device__ inline bool project(const ViewIntrinsics& v, float2 centre, const float* m,
    float3 mean, vec4 q, vec3 s, float raw, float2& pixel, float3& conic, float& sortDepth)
{
    float4 box;
    float radius, depth, opacity, key;
    projection_3dgs_fisheye_prism(false, mean, make_float4(q.x,q.y,q.z,q.w), make_float3(s.x,s.y,s.z),
        raw, rotationOf(m), make_float3(m[12],m[13],m[14]), v.focal_x, v.focal_y,
        centre.x + .5f, centre.y + .5f, distortionOf(v), v.width, v.height,
        &box, &key, &radius, &pixel, &depth, &conic, &opacity);
    if (!(box.z > box.x && box.w > box.y && key > 0.f && isfinite(key))) return false;
    pixel.x -= .5f;
    pixel.y -= .5f;
    // Preserve the standard order in distance units for packed tile keys.
    sortDepth = sqrtf(sqrtf(key));
    return true;
}

__device__ inline float3 backward(const ViewIntrinsics& v, const float* m, float3 mean,
    vec4 q, vec3 s, float raw, float2 g, float3 gc, vec3& gs, vec4& gq)
{
    float3 dm{}, ds{}, dt{};
    float4 dq{};
    float da{};
    Matrix<float,3,3> dr{};
    // NDC gradients to pixels. InstantGS stores half of the symmetric cross derivative.
    projection_3dgs_fisheye_prism_vjp(false, mean, make_float4(q.x,q.y,q.z,q.w), make_float3(s.x,s.y,s.z),
        raw, rotationOf(m), make_float3(m[12],m[13],m[14]), v.focal_x, v.focal_y,
        0.f, 0.f, distortionOf(v), v.width, v.height, make_float2(2*g.x/v.width, 2*g.y/v.height),
        0.f, make_float3(gc.x,2*gc.y,gc.z), 0.f, &dm, &dq, &ds, &da, &dr, &dt);
    gs += vec3(ds.x,ds.y,ds.z);
    gq.x += dq.x;
    gq.y += dq.y;
    gq.z += dq.z;
    gq.w += dq.w;
    return dm;
}
}
