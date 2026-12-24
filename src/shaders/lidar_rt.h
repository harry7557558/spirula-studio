#pragma once

// Shared CUDA / Slang ray traversal. Distances stay in training units until
// the range residual, so the 0.2 m clip also follows the dataset scale.
#include "shaders/lidar_params.h"

#ifdef __CUDACC__
#define SS_RT_FN __device__ __forceinline__
#define SS_RT_V3 make_float3
#define SS_RT_V4 make_float4
#define SS_RT_ADD atomicAdd
#define SS_RT_MAX(ptr, v) atomicMax(ptr, __float_as_uint(v))
#else
#define SS_RT_FN
#define SS_RT_V3 float3
#define SS_RT_V4 float4
#define SS_RT_ADD(ptr, v) atomic_add_f32(ptr, v)
#define SS_RT_MAX atomic_max_f32_nonneg
#endif

SS_RT_FN float3 lidar_xyz(float4 a) { return SS_RT_V3(a.x, a.y, a.z); }
SS_RT_FN float3 lidar_load(float* a, uint i) {
    return SS_RT_V3(a[3*i], a[3*i+1], a[3*i+2]);
}
SS_RT_FN void lidar_add(float* a, uint i, float3 v) {
    SS_RT_ADD(a + 3*i, v.x);
    SS_RT_ADD(a + 3*i+1, v.y);
    SS_RT_ADD(a + 3*i+2, v.z);
}
SS_RT_FN float lidar_sigmoid(float l) { return 1.f / (1.f + exp(-l)); }
SS_RT_FN float lidar_max3(float3 a) { return max(a.x, max(a.y, a.z)); }
SS_RT_FN float lidar_min3(float3 a) { return min(a.x, min(a.y, a.z)); }
SS_RT_FN float3 lidar_min(float3 a, float3 b) {
    return SS_RT_V3(min(a.x,b.x), min(a.y,b.y), min(a.z,b.z));
}
SS_RT_FN float3 lidar_max(float3 a, float3 b) {
    return SS_RT_V3(max(a.x,b.x), max(a.y,b.y), max(a.z,b.z));
}
SS_RT_FN float3 lidar_axis(uint k) {
    return SS_RT_V3(k == 0 ? 1.f : 0.f, k == 1 ? 1.f : 0.f, k == 2 ? 1.f : 0.f);
}
SS_RT_FN float lidar_at(float3 a, uint k) { return k == 0 ? a.x : (k == 1 ? a.y : a.z); }
SS_RT_FN float3 lidar_rotate(float3 v, float w, float3 a) {
    return a + 2.f * cross(v, cross(v, a) + w * a);
}

struct LidarFrame {
    float3 m, x, y, z, v;
    float w, inv_norm, opacity, sx, sy;
    uint ix, iy;
};

SS_RT_FN LidarFrame lidar_frame(LidarParams p, uint i) {
    LidarFrame f;
    f.m = lidar_load(p.means, i);
    f.opacity = lidar_sigmoid(p.opacity[i]);
    float3 s = lidar_load(p.scales, i);
    uint iz = s.z <= min(s.x,s.y) ? 2u : (s.y <= s.x ? 1u : 0u);
    f.ix = (iz + 1u) % 3u;
    f.iy = (iz + 2u) % 3u;
    f.sx = exp(lidar_at(s, f.ix));
    f.sy = exp(lidar_at(s, f.iy));
    f.w = p.quats[4*i];
    f.v = SS_RT_V3(p.quats[4*i+1],p.quats[4*i+2],p.quats[4*i+3]);
    f.inv_norm = 1.f / sqrt(max(f.w*f.w + dot(f.v,f.v), 1e-24f));
    f.w *= f.inv_norm;
    f.v = f.v * f.inv_norm;
    f.x = lidar_rotate(f.v, f.w, lidar_axis(f.ix));
    f.y = lidar_rotate(f.v, f.w, lidar_axis(f.iy));
    f.z = lidar_rotate(f.v, f.w, lidar_axis(iz));
    return f;
}

// Complete binary heap over small groups of Morton neighbours. A swept
// ellipse's coordinate extents bound every accepted hit, including grazing rays.
SS_RT_FN void lidar_box(LidarParams p, uint node) {
    float3 lo = SS_RT_V3(1e30f,1e30f,1e30f);
    float3 hi = -lo;
    if (node >= p.leaves) {
        uint first = (node - p.leaves) * SS_LIDAR_LEAF;
        for (uint j = first; j < min(first + SS_LIDAR_LEAF, p.n); ++j) {
            LidarFrame f = lidar_frame(p, p.perm[j]);
            if (!(f.opacity > 1.f/255.f)) continue;
            float r = sqrt(2.f * log(255.f * f.opacity)) + 0.01f;
            float3 a = f.x * f.sx, b = f.y * f.sy;
            float3 q = a*a + b*b;
            float3 d = SS_RT_V3(sqrt(q.x),sqrt(q.y),sqrt(q.z)) * r + 1e-6f;
            lo = lidar_min(lo, f.m - d);
            hi = lidar_max(hi, f.m + d);
        }
    } else {
        lo = lidar_min(lidar_xyz(p.boxes[4*node]), lidar_xyz(p.boxes[4*node+2]));
        hi = lidar_max(lidar_xyz(p.boxes[4*node+1]), lidar_xyz(p.boxes[4*node+3]));
    }
    p.boxes[2*node] = SS_RT_V4(lo.x,lo.y,lo.z,0.f);
    p.boxes[2*node+1] = SS_RT_V4(hi.x,hi.y,hi.z,0.f);
}

SS_RT_FN float lidar_recip(float v) { return v == 0.f ? 1e30f : 1.f/v; }
SS_RT_FN float lidar_alpha(LidarFrame f, float3 delta) {
    float u = dot(delta,f.x) / f.sx, v = dot(delta,f.y) / f.sy;
    return f.opacity * exp(-0.5f * (u*u + v*v));
}

SS_RT_FN void lidar_backward(LidarParams p, LidarFrame f, uint i, float3 origin,
                             float3 dir, float3 delta, float raw, float da, float dt) {
    float power_grad = raw < 0.99f ? raw * da : 0.f;
    float u = dot(delta,f.x) / f.sx, v = dot(delta,f.y) / f.sy;
    float3 g = -power_grad * (u/f.sx * f.x + v/f.sy * f.y);
    // Implicit derivative of dot(origin + t*dir - mean, normal) = 0.
    g = g - f.z * ((dt + dot(g,dir)) / dot(f.z,dir));
    lidar_add(p.gm, i, -g);
    SS_RT_ADD(p.gs + 3*i + f.ix, power_grad*u*u);
    SS_RT_ADD(p.gs + 3*i + f.iy, power_grad*v*v);
    SS_RT_ADD(p.go + i, power_grad*(1.f - f.opacity));
    float3 torque = cross(g,delta) * (2.f * f.inv_norm);
    float3 gv = f.w*torque + cross(torque, f.v);
    SS_RT_ADD(p.gq + 4*i, -dot(f.v,torque));
    SS_RT_ADD(p.gq + 4*i+1, gv.x);
    SS_RT_ADD(p.gq + 4*i+2, gv.y);
    SS_RT_ADD(p.gq + 4*i+3, gv.z);
    float3 offset = f.m - origin;
    float r = max(f.sx,f.sy) * sqrt(2.f * log(255.f * f.opacity));
    float dd = dot(offset,offset);
    float radius = r / (max(sqrt(dd),r) + sqrt(max(dd - r*r,0.f)));
    SS_RT_MAX(p.radii + i, radius);
}

SS_RT_FN float lidar_residual(LidarParams p, float total, float scale, float measured, float T) {
    float diff = total/scale - measured;
    float err = abs(diff);
    bool robust = p.weight < 0.f;
    float w = abs(p.weight)/(float)p.count;
    SS_RT_ADD(p.stats, w * (robust ? log(1.f+err) : err));
    SS_RT_ADD(p.stats+1, err/(float)p.count);
    if (T == 1.f) return 0.f;
    SS_RT_ADD(p.stats+2, 1.f);
    float grad = (diff > 0.f ? w : (diff < 0.f ? -w : 0.f)) * p.grad_scale / scale;
    return robust ? grad/(1.f+err) : grad;
}

#define SS_RT_CHUNK 16

SS_RT_FN void lidar_ray(LidarParams p, uint ray) {
    float3 origin = lidar_xyz(p.rays[0]);
    float scale = p.rays[0].w;
    float3 dir = lidar_xyz(p.rays[ray+1]);
#ifndef SS_LIDAR_OPTIX_DEVICE
    float3 inv = SS_RT_V3(lidar_recip(dir.x),lidar_recip(dir.y),lidar_recip(dir.z));
#endif
    float measured = p.rays[ray+1].w;
    float total = 0.f, grad = 0.f;
    // Replay intersections in increasing (distance, id) order. Only one page
    // is local to the thread; deeper layers are visited without a hit cap.
    float ts[SS_RT_CHUNK] = {};
    int ids[SS_RT_CHUNK] = {};
    int cached = 0;
    for (int pass = 0; pass < 2; ++pass) {
        float T = 1.f, sum = 0.f, cursor = 0.f;
        int last = -1;
        bool first_page = true;
        for (;;) {
            // Reuse the forward page when the entire ray fit in it.
            int hits = cached;
#ifdef SS_LIDAR_OPTIX_DEVICE
            if (!cached) hits = lidar_optix_page(origin, dir, cursor, last, ts, ids);
#else
            float limit = 1e30f;
            uint node = cached > 0 ? 0u : 1u;
            while (node != 0) {
                float3 lo = lidar_xyz(p.boxes[2*node]), hi = lidar_xyz(p.boxes[2*node+1]);
                float3 a = (lo - origin)*inv, b = (hi - origin)*inv;
                float entry = max(cursor, lidar_max3(lidar_min(a,b)));
                float exit_t = min(limit, lidar_min3(lidar_max(a,b)));
                if (lo.x <= hi.x && entry <= exit_t) {
                    if (node < p.leaves) { node *= 2; continue; }
                    uint start = (node - p.leaves) * SS_LIDAR_LEAF;
                    for (uint j = start; j < min(start + SS_LIDAR_LEAF,p.n); ++j) {
                        int id = p.perm[j];
                        LidarFrame f = lidar_frame(p,id);
                        float den = dot(dir,f.z);
                        if (abs(den) < 1e-7f || !(f.opacity > 1.f/255.f)) continue;
                        float t = dot(f.m - origin, f.z) / den;
                        if (!(t >= 0.2f*scale && t <= limit) || t < cursor || (t == cursor && id <= last)) continue;
                        if (!(lidar_alpha(f,origin + t*dir - f.m) >= 1.f/255.f)) continue;
                        int pos = hits;
                        while (pos > 0) {
                            int k = pos - 1;
                            if (ts[k] < t || (ts[k] == t && ids[k] < id)) break;
                            if (pos < SS_RT_CHUNK) { ts[pos] = ts[k]; ids[pos] = ids[k]; }
                            --pos;
                        }
                        if (pos < SS_RT_CHUNK) {
                            ts[pos] = t;
                            ids[pos] = id;
                            if (hits < SS_RT_CHUNK) ++hits;
                            if (hits == SS_RT_CHUNK) limit = ts[SS_RT_CHUNK-1];
                        }
                    }
                }
                // Strip trailing right turns in one instruction. A divergent
                // shift loop can skip subtrees on Vulkan.
#ifdef __CUDACC__
                node >>= __ffs(~node) - 1;
#else
                node >>= firstbitlow(~node);
#endif
                if (node != 0u) ++node;
            }
#endif
            bool stop = hits < SS_RT_CHUNK;
            for (int k = 0; k < hits; ++k) {
                last = ids[k];
                cursor = ts[k];
                LidarFrame f = lidar_frame(p,last);
                float3 delta = origin + cursor*dir - f.m;
                float raw = lidar_alpha(f,delta), alpha = min(0.99f,raw);
                float next = T * (1.f-alpha);
                if (next < 1e-4f) { stop = true; break; }
                sum += T*alpha*cursor;
                if (pass != 0) {
                    float da = grad * (T*cursor - (total-sum)/(1.f-alpha));
                    lidar_backward(p,f,last,origin,dir,delta,raw,da,grad*T*alpha);
                }
                T = next;
            }
            if (stop) {
                if (pass == 0 && first_page && hits < SS_RT_CHUNK) cached = hits;
                break;
            }
            first_page = false;
        }
        if (pass == 0) {
            total = sum;
            grad = lidar_residual(p, total, scale, measured, T);
            if (grad == 0.f) break;
        }
    }
}
