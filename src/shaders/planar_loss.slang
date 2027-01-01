#pragma once

// suppress CudaDeviceExport to reduce code size
#ifdef CudaDeviceExport
#include "projection_utils.slang"
#else
#define CudaDeviceExport Differentiable
#include "projection_utils.slang"
#undef CudaDeviceExport
#endif

// Depth is the multiplier of a view's ray. Pinhole rays have z = 1, so it is
// optical-axis depth; every other model's rays are unit, so it is distance.
struct PlanarLens<D : ICameraDistortion> {
    int model;  // CameraModelType
    float4 intrinsics;
    float dist[D.kNumParams];
};

// A pixel's undistorted ray in two floats: (x/z, y/z) for a pinhole, equal-area
// azimuthal for the rest, which covers the sphere and decodes with one sqrt.
bool planar_encode<D : ICameraDistortion>(float2 pixel, PlanarLens<D> lens, out float2 code) {
    if (!undistort_point<D>((pixel - lens.intrinsics.zw) / lens.intrinsics.xy, lens.dist, 8, code))
        return false;
    if (lens.model == int(CameraModelType::FISHEYE)) {
        float theta = length(code);
        code *= theta < 1e-3f ? 1.f - theta*theta/24.f : 2.f*sin(0.5f*theta)/theta;
        return theta < 3.14159265358979f;
    }
    return lens.model == int(CameraModelType::PINHOLE) || dot(code, code) < 4.f;
}

float3 planar_decode(float2 code, int model) {
    return model == int(CameraModelType::PINHOLE) ? float3(code, 1.f) : equisolid_unproj(code);
}

// `rays` holds the codes of a lens whose distortion has no closed-form inverse.
float3 planar_ray<D : ICameraDistortion>(float2* rays, int x, int y, int width, PlanarLens<D> lens) {
    float2 code;
    if (D.kIsIdentity) planar_encode<D>(float2(x, y) + 0.5f, lens, code);
    else code = rays[y*width + x];
    return planar_decode(code, lens.model);
}

// The ray through a camera-space point, scaled as planar_decode scales it.
float3 planar_normalize(float3 point, int model) {
    return model == int(CameraModelType::PINHOLE)
        ? float3(point.xy / point.z, 1.f) : point * rsqrt(dot(point, point));
}

float3 planar_normalize_vjp(float3 point, int model, float3 gradient) {
    if (model == int(CameraModelType::PINHOLE)) {
        float2 xy = gradient.xy / point.z;
        return float3(xy, -dot(xy, point.xy) / point.z);
    }
    float inv = rsqrt(dot(point, point));
    float3 ray = point * inv;
    return (gradient - ray * dot(ray, gradient)) * inv;
}

bool planar_project<D : ICameraDistortion>(float3 point, PlanarLens<D> lens, out float2 pixel) {
    pixel = float2(0.f);
    if (lens.model == int(CameraModelType::PINHOLE))
        return point.z > 1e-5f && persp_proj<D, false>(point, lens.intrinsics, lens.dist, pixel);
    if (!(dot(point, point) > 1e-10f)) return false;
    return lens.model == int(CameraModelType::FISHEYE)
        ? fisheye_proj<D, false>(point, lens.intrinsics, lens.dist, pixel)
        : equisolid_proj<D, false>(point, lens.intrinsics, lens.dist, pixel);
}

float3 planar_project_vjp<D : ICameraDistortion>(float3 point, PlanarLens<D> lens, float2 gradient) {
    DifferentialPair<float3> dp = diffPair(point);
    if (lens.model == int(CameraModelType::PINHOLE))
        bwd_diff(persp_proj_uv<D>)(dp, lens.intrinsics, lens.dist, gradient);
    else if (lens.model == int(CameraModelType::FISHEYE))
        bwd_diff(fisheye_proj_uv<D>)(dp, lens.intrinsics, lens.dist, gradient);
    else
        bwd_diff(equisolid_proj_uv<D>)(dp, lens.intrinsics, lens.dist, gradient);
    return dp.d;
}

float planar_depth(float4 plane, float3 ray) {
    float denominator = -dot(plane.xyz, ray);
    if (!(denominator > 1e-3f * length(plane.xyz)) || !(denominator > 1e-5f))
        return 0.f;
    float depth = plane.w / denominator;
    return depth > 1e-5f && depth < 1e8f ? depth : 0.f;
}

[CudaDeviceExport]
float3 planar_rotate(float4 r0, float4 r1, float4 r2, float3 x) {
    return float3(dot(r0.xyz, x), dot(r1.xyz, x), dot(r2.xyz, x));
}

[CudaDeviceExport]
float3 planar_inverse(float4 r0, float4 r1, float4 r2, float3 x) {
    return r0.xyz * x.x + r1.xyz * x.y + r2.xyz * x.z;
}

// Depth and luma of one pixel, zero depth where it is unusable. r0..r2 are the
// view's world-to-camera rows; `code` is what planar_ray reads back.
float2 planar_input<D : ICameraDistortion>(
    float4 plane, float2 pixel, PlanarLens<D> lens, float4 r0, float4 r1, float4 r2,
    float alpha, float gray, bool valid, out float2 code
) {
    bool seen = planar_encode<D>(pixel, lens, code);
    if (!seen) code = float2(0.f);
    if (!seen || !valid || !(alpha >= 0.5f) || !isfinite(gray)) return float2(0.f);
    return float2(planar_depth(plane, planar_inverse(r0, r1, r2, planar_decode(code, lens.model))), gray);
}

// Local plane-prediction residual: exact zero on any tilted plane and
// scale-invariant across foreground and background depths.
float planar_edge<D : ICameraDistortion>(
    float2 a, float4 plane, int x, int y, int width, int height,
    float2* reference, float2* rays, PlanarLens<D> lens, out float4 gradient
) {
    gradient = float4(0.f);
    float loss = 0.f;
    float len = length(plane.xyz);
    for (int k = 0; k < 4; ++k) {
        int nx = x + (k == 0 ? -1 : (k == 1 ? 1 : 0));
        int ny = y + (k == 2 ? -1 : (k == 3 ? 1 : 0));
        if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
        float2 b = reference[ny * width + nx];
        if (b.x <= 0.f) continue;
        float3 ray_q = planar_ray<D>(rays, nx, ny, width, lens);
        float denom_q = -dot(plane.xyz, ray_q);
        if (!(denom_q > 1e-3f * len) || !(denom_q > 1e-5f)) continue;
        float pred = plane.w / denom_q;
        if (!(pred > 1e-5f && pred < 1e8f)) continue;
        float diff = pred - b.x;
        float sum = pred + b.x;
        float weight = 0.25f * exp(-10.f * abs(a.y - b.y));
        loss += weight * (2.f * abs(diff) / sum);
        if (abs(diff) > 1e-6f * sum) {
            float v_pred = weight * (diff > 0.f ? 4.f : -4.f) * b.x / (sum * sum);
            gradient += float4(ray_q * pred, 1.f) * (v_pred / denom_q);
        }
    }
    return loss;
}

bool planar_sample(float2* image, int width, int height, float2 pixel,
                   out float2 value, out float2 dx, out float2 dy) {
    value = dx = dy = float2(0.f);
    float2 xy = pixel - 0.5f;
    if (!all(xy >= 0.f) || !all(xy < float2(width - 1, height - 1))) return false;
    int2 base = int2(xy);
    int i = base.y * width + base.x;
    float2 a = image[i], b = image[i+1], c = image[i+width], d = image[i+width+1];
    if (min(min(a.x, b.x), min(c.x, d.x)) <= 0.f) return false;
    float2 f = xy - float2(base);
    value = lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
    dx = lerp(b-a, d-c, f.y);
    dy = lerp(c-a, d-b, f.x);
    return true;
}

float planar_ncc<D : ICameraDistortion>(
    float2* reference, float2* neighbor, float2* rays, int index, int width, int height,
    int nw, int nh, PlanarLens<D> lens, PlanarLens<D> other, float3 normal, float distance,
    float4 r0, float4 r1, float4 r2, out float4 gradient
) {
    gradient = float4(0.f);
    int x = index % width, y = index / width;
    if (x < 2 || y < 2 || x+2 >= width || y+2 >= height) return 0.f;
    float2 samples[25];
    float2 derivatives[25];
    float2 mean = float2(0.f);
    float3 translation = float3(r0.w, r1.w, r2.w);
    for (int k = 0; k < 25; ++k) {
        int2 offset = int2(k%5-2, k/5-2);
        float2 a = reference[index + offset.y*width + offset.x];
        if (a.x <= 0.f) return 0.f;
        float3 ray = planar_ray<D>(rays, x + offset.x, y + offset.y, width, lens);
        float depth = planar_depth(float4(normal, distance), ray);
        if (depth <= 0.f) return 0.f;
        float2 pixel, b, dx, dy;
        if (!planar_project<D>(planar_rotate(r0,r1,r2, ray*depth) + translation, other, pixel) ||
            !planar_sample(neighbor, nw, nh, pixel, b, dx, dy))
            return 0.f;
        samples[k] = float2(a.y, b.y);
        mean += samples[k];
        derivatives[k] = float2(dx.y,dy.y);
    }
    mean /= 25.f;
    float2 variance = float2(0.f);
    float covariance = 0.f;
    for (int k = 0; k < 25; ++k) {
        samples[k] -= mean;
        variance += samples[k]*samples[k];
        covariance += samples[k].x*samples[k].y;
    }
    if (!all(variance > 25.f*1e-5f)) return 0.f;
    float inv = rsqrt(variance.x*variance.y);
    float ncc = covariance * inv;
    if (!(abs(ncc) < 1.f)) return 0.f;
    for (int k = 0; k < 25; ++k) {
        int2 offset = int2(k%5-2, k/5-2);
        float3 ray = planar_ray<D>(rays, x + offset.x, y + offset.y, width, lens);
        float denominator = -dot(normal, ray);
        float depth = distance / denominator;
        float3 point = planar_rotate(r0,r1,r2, ray*depth) + translation;
        float v_gray = ncc*samples[k].y/variance.y - inv*samples[k].x;
        float3 v_point = planar_project_vjp<D>(point, other, derivatives[k]*v_gray);
        float v_depth = dot(planar_rotate(r0,r1,r2,ray), v_point);
        gradient += float4(ray*depth, 1.f) * (v_depth / denominator);
    }
    return 1.f - ncc;
}

// r0..r2 take reference-camera points to the neighbor, whose lens has the
// reference's model and distortion tier. `plane` is in the reference's frame.
float3 planar_loss<D : ICameraDistortion>(
    float2* reference, float2* neighbor, float2* rays, int index, int width, int height,
    int nw, int nh, PlanarLens<D> lens, PlanarLens<D> other, float4 r0, float4 r1, float4 r2,
    float4 plane, float3 weights, float tau, out float4 gradient
) {
    gradient = float4(0.f);
    float3 losses = float3(0.f);
    float2 a = reference[index];
    if (a.x <= 0.f) return losses;
    int x = index % width, y = index / width;
    float3 ray = planar_ray<D>(rays, x, y, width, lens);
    float v_depth = 0.f;
    if (weights.x > 0.f) {
        float4 v_plane_local;
        losses.x = planar_edge<D>(a, plane, x, y, width, height, reference, rays, lens, v_plane_local);
        gradient += weights.x * v_plane_local;
    }
    if (nw > 0 && (weights.y > 0.f || weights.z > 0.f)) {
        float3 t = float3(r0.w,r1.w,r2.w);
        float3 direction = planar_rotate(r0,r1,r2,ray);
        float3 point = direction*a.x + t;
        float2 pixel, b, dx, dy;
        if (planar_project<D>(point, other, pixel) &&
            planar_sample(neighbor, nw, nh, pixel, b, dx, dy)) {
            float3 neighbor_ray = planar_normalize(point, lens.model);
            float3 back = planar_inverse(r0,r1,r2,neighbor_ray*b.x - t);
            float2 returned;
            bool visible = planar_project<D>(back, lens, returned);
            float2 error = returned - (float2(x,y) + 0.5f);
            float magnitude = length(error);
            if (visible && magnitude < tau) {
                if (weights.y > 0.f && magnitude > 1e-5f) {
                    losses.y = magnitude;
                    float3 v_back = planar_project_vjp<D>(back, lens, error*(weights.y/magnitude));
                    float3 v_hit = planar_rotate(r0,r1,r2,v_back);
                    float v_z = dot(v_hit, neighbor_ray);
                    float3 v_point = planar_project_vjp<D>(point, other, v_z*float2(dx.x,dy.x))
                                   + planar_normalize_vjp(point, lens.model, b.x*v_hit);
                    v_depth += dot(direction, v_point);
                }
                if (weights.z > 0.f) {
                    float4 v_patch;
                    losses.z = planar_ncc<D>(reference, neighbor, rays, index, width, height, nw, nh,
                                             lens, other, plane.xyz, plane.w, r0, r1, r2, v_patch);
                    gradient += weights.z*v_patch;
                }
            }
        }
    }
    gradient += float4(ray*a.x, 1.f) * (v_depth / -dot(plane.xyz, ray));
    if (!all(isfinite(gradient))) gradient = float4(0.f);
    return losses * weights;
}

// slangc cannot export a generic; kernels/loss/Planar.cu picks one per tier.
#define _DEF_PLANAR_ENTRIES(suffix, D, NC) \
    [CudaDeviceExport] \
    float2 planar_input##suffix( \
        float4 plane, float2 pixel, int model, float4 intrinsics, float dist[NC], \
        float4 r0, float4 r1, float4 r2, float alpha, float gray, bool valid, out float2 code \
    ) { \
        PlanarLens<D> lens = { model, intrinsics, dist }; \
        return planar_input<D>(plane, pixel, lens, r0, r1, r2, alpha, gray, valid, code); \
    } \
    [CudaDeviceExport] \
    float3 planar_loss##suffix( \
        float2* reference, float2* neighbor, float2* rays, int index, int width, int height, \
        int nw, int nh, int model, float4 intrinsics, float dist[NC], \
        float4 other_intrinsics, float other_dist[NC], float4 r0, float4 r1, float4 r2, \
        float4 plane, float3 weights, float tau, out float4 gradient \
    ) { \
        PlanarLens<D> lens = { model, intrinsics, dist }; \
        PlanarLens<D> other = { model, other_intrinsics, other_dist }; \
        return planar_loss<D>(reference, neighbor, rays, index, width, height, nw, nh, \
                              lens, other, r0, r1, r2, plane, weights, tau, gradient); \
    }

_DEF_PLANAR_ENTRIES(_none, DistNone, 1)
_DEF_PLANAR_ENTRIES(_opencv, DistOpenCV, 4)
_DEF_PLANAR_ENTRIES(_prism, DistThinPrism, 8)

#undef _DEF_PLANAR_ENTRIES
