#include "kernels/loss/LidarRt.cuh"
#include "core/Common.cuh"
#include "shaders/lidar_rt.h"

#ifdef SS_LIDAR_OPTIX
#include "backend/cuda/optix/LidarOptix.h"
#include "backend/cuda/optix/LidarCache.h"
#endif

namespace {
#ifdef SS_LIDAR_OPTIX
// One circumscribed triangle covers the alpha cutoff ellipse. A single
// primitive avoids counting both sides of a quad's diagonal.
__global__ void lidar_triangles(LidarParams p, float3* vertices) {
    const uint i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= p.n) return;
    const LidarFrame f = lidar_frame(p, i);
    float3* v = vertices + 3*i;
    if (!(f.opacity > 1.f / 255.f)) {
        v[0] = v[1] = v[2] = f.m;
        return;
    }
    const float radius = sqrtf(2.f * logf(255.f * f.opacity)) + 0.01f;
    const float3 x = f.x * (f.sx * radius * 1.73205081f);
    const float3 y = f.y * (f.sy * radius);
    v[0] = f.m + 2.f * y;
    v[1] = f.m - y - x;
    v[2] = f.m - y + x;
}

// One block per ray. Positive float distance bits and primitive ID define
// the same total order as the software traversal, including coplanar ties.
template<unsigned Capacity>
__global__ void lidar_composite(LidarParams p) {
    using namespace spirula::lidar;
    const unsigned ray = blockIdx.x, lane = threadIdx.x;
    const int* candidates = p.perm + ray*p.groups;
    const unsigned n = candidates[0];
    if (n >= p.groups || (n <= kSmallRay) != (Capacity == kSmallRay)) return;
    const float3 origin = lidar_xyz(p.rays[0]), dir = lidar_xyz(p.rays[ray+1]);
    const float scale = p.rays[0].w;
    __shared__ unsigned long long keys[Capacity];
    __shared__ float raw[Capacity], trans[Capacity], prefix[Capacity];
    __shared__ float total, grad;
    __shared__ unsigned used;
    const unsigned size = 1u << (32 - __clz(max(n, 2u) - 1));
    for (unsigned i = lane; i < size; i += blockDim.x) {
        unsigned long long key = ~0ull;
        if (i < n) {
            const unsigned id = candidates[i+1];
            const LidarFrame f = lidar_frame(p, id);
            const float den = dot(dir, f.z);
            const float t = dot(f.m - origin, f.z) / den;
            if (fabsf(den) >= 1e-7f && t >= 0.2f*scale && t <= 1e30f &&
                lidar_alpha(f, origin + t*dir - f.m) >= 1.f/255.f)
                key = ((unsigned long long)__float_as_uint(t) << 32) | id;
        }
        keys[i] = key;
    }
    __syncthreads();
    for (unsigned width = 2; width <= size; width *= 2) {
        for (unsigned j = width/2; j; j /= 2) {
            for (unsigned pair = lane; pair < size/2; pair += blockDim.x) {
                const unsigned a = pair * 2 - (pair & (j-1)), b = a+j;
                const auto x = keys[a], y = keys[b];
                const bool ascending = (a & width) == 0;
                keys[a] = ascending ? min(x, y) : max(x, y);
                keys[b] = ascending ? max(x, y) : min(x, y);
            }
            __syncthreads();
        }
    }
    for (unsigned i = lane; i < n; i += blockDim.x) {
        if (keys[i] == ~0ull) break;
        const LidarFrame f = lidar_frame(p, (unsigned)keys[i]);
        const float t = __uint_as_float((unsigned)(keys[i] >> 32));
        raw[i] = lidar_alpha(f, origin + t*dir - f.m);
    }
    __syncthreads();
    if (!lane) {
        float T = 1.f, sum = 0.f;
        unsigned k = 0;
        for (; k < n && keys[k] != ~0ull; ++k) {
            const float a = min(0.99f, raw[k]), next = T * (1.f-a);
            if (next < 1e-4f) break;
            sum += T * a * __uint_as_float((unsigned)(keys[k] >> 32));
            prefix[k] = sum;
            trans[k] = T;
            T = next;
        }
        total = sum;
        used = k;
        grad = lidar_residual(p, sum, scale, p.rays[ray+1].w, T);
    }
    __syncthreads();
    if (grad == 0.f) return;
    for (unsigned i = lane; i < used; i += blockDim.x) {
        const unsigned id = (unsigned)keys[i];
        const float t = __uint_as_float((unsigned)(keys[i] >> 32));
        const float a = min(0.99f, raw[i]), T = trans[i];
        const float da = grad * (T*t - (total-prefix[i])/(1.f-a));
        const LidarFrame f = lidar_frame(p, id);
        lidar_backward(p, f, id, origin, dir, origin + t*dir - f.m, raw[i], da, grad*T*a);
    }
}
#endif
__global__ void lidar_boxes(LidarParams p, uint level) {
    const uint i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < level) lidar_box(p, level + i);
}
__global__ void lidar_trace(LidarParams p) {
    const uint i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < p.count) lidar_ray(p, i);
}
}

/*[AutoHeaderGeneratorExport]*/
size_t lidar_rt_accel_bytes(uint32_t n, uint32_t count) {
#ifdef SS_LIDAR_OPTIX
    return spirula::lidar::optix_bytes(n, count);
#else
    return 0;
#endif
}

/*[AutoHeaderGeneratorExport]*/
bool lidar_rt_tensor(LidarParams p, void* accel, uint64_t epoch) {
#ifdef SS_LIDAR_OPTIX
    if (accel) {
        lidar_triangles<<<(p.n + 255)/256, 256>>>(p, static_cast<float3*>(accel));
        CHECK_DEVICE_ERROR(cudaGetLastError());
        using namespace spirula::lidar;
        p.groups = candidate_stride(p.n, p.count);
        p.perm = static_cast<int*>(accel);
        const bool rebuilt = spirula::lidar::optix_trace(p, accel, epoch);
        lidar_composite<kSmallRay><<<p.count, 128>>>(p);
        if (p.groups > kSmallRay + 1) lidar_composite<kLargeRay><<<p.count, 256>>>(p);
        CHECK_DEVICE_ERROR(cudaGetLastError());
        return rebuilt;
    }
#endif
    for (uint level = p.leaves; level; level >>= 1)
        lidar_boxes<<<(level + 127) / 128, 128>>>(p, level);
    lidar_trace<<<(p.count + 63) / 64, 64>>>(p);
    CHECK_DEVICE_ERROR(cudaGetLastError());
    return true;
}
