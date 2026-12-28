// Shared RGB / geometry rasterization and the independent ray reference path.
#include <algorithm>
#include "training/execution.h"
#include "rasterizer/buffers.h"
#include "rasterizer/projection.cuh"

namespace {
constexpr unsigned chunkSize = 512;
static_assert(chunkSize % BLOCK_SIZE == 0);
struct RayPrefix {
    unsigned tile, first, last[BLOCK_SIZE];
    float T[BLOCK_SIZE], sum[BLOCK_SIZE];
    float3 rgb[BLOCK_SIZE];
};

struct Inputs {
    int w, h, n;
    const uint2* ranges;
    const unsigned* ids;
    unsigned* contributors;
    ProjectionView projected;
    const float3* means;
    const float3* centres;
    const float* opacity;
    const RGBOpacity* colors = nullptr;
    const __half* gradient = nullptr;
    float* statistics = nullptr;
    float gate = 0.f;
    const float* errors = nullptr;
    float2* attribution = nullptr;
    DensificationStats* stats = nullptr;
    RayPrefix* prefixes = nullptr;
    unsigned* prefixCount = nullptr;
    unsigned* firstSlot = nullptr;
    unsigned* lastStart = nullptr;
    unsigned capacity = 0;
    int views = 0;
};

struct TileSplat {
    float2 xy;
    float4 conic;
    float distance;
};

__device__ __forceinline__ float3 unpackColor(const RGBOpacity c) {
    return {__low2float(c.rg),__high2float(c.rg),__low2float(c.bo)};
}

__device__ __forceinline__ float dotRGB(float3 a, float3 b) {
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

// One warp streams a tile or tile segment in groups of 32 splats.
constexpr int warps = 4;
template<bool Depth, bool Fused = false, bool Split = false>
__global__ void rayBackward(Inputs in, RayChannels rays, Mean2DConicColorGrad* gradients,
                            float2* absolute, float* opacity_grad) {
    struct Tile {
        unsigned last[BLOCK_SIZE];
        float depth[Depth ? BLOCK_SIZE : 1], vd[Depth ? BLOCK_SIZE : 1], vt[BLOCK_SIZE];
        float T[BLOCK_SIZE], sum[Depth ? BLOCK_SIZE : 1];
        float3 grad[Fused ? BLOCK_SIZE : 1];
        float residual[Fused ? BLOCK_SIZE : 1];
        float errors[Fused ? BLOCK_SIZE : 1];
    };
    __shared__ Tile scratch[warps];
    const int warp = threadIdx.x / 32, lane = threadIdx.x % 32;
    const int cols = (in.w+BLOCK_X-1)/BLOCK_X, rows = (in.h+BLOCK_Y-1)/BLOCK_Y;
    int tile = blockIdx.x * warps + warp, row = blockIdx.y, view = blockIdx.z;
    unsigned start = 0;
    const RayPrefix* prefix = nullptr;
    if constexpr (Split) {
        const int total = cols*rows*in.views;
        if (tile >= total) {
            const unsigned slot = tile-total;
            if (slot >= in.capacity || slot >= *in.prefixCount) return;
            prefix = in.prefixes+slot;
            tile = prefix->tile;
            start = prefix->first;
        }
        view = tile/(cols*rows);
        row = tile/cols%rows;
        tile %= cols;
    } else if (tile >= cols) return;
    Tile& p = scratch[warp];
    const int index = (view*rows+row)*cols+tile;
    const auto range = in.ranges[index];
    if (range.x == range.y) return;
    unsigned active = 0;
    #pragma unroll
    for (int j=lane; j<BLOCK_SIZE; j+=32) {
        const int x = tile*BLOCK_X + j%BLOCK_X, y = row*BLOCK_Y + j/BLOCK_X;
        float vt = 0.f, vd = 0.f, depth = 0.f;
        unsigned last = 0;
        bool needed = false;
        if constexpr (Fused) p.residual[j] = 0.f;
        if (x < in.w && y < in.h) {
            const int i = (view*in.h+y)*in.w+x;
            const int pair = ((view*((in.h+1)/2)+y/2)*in.w+x)*2+(y&1);
            const float end = rays.transmission[i];
            vt = rays.v_transmission[i]*end;
            if constexpr (Depth) {
                depth = rays.depth[i];
                vd = rays.v_depth[i]/fmaxf(1.f-end,1e-10f);
            }
            if constexpr (Fused) {
                const int plane = ((in.h+1)/2)*in.w*2;
                const __half* src = in.gradient + pair + 2*view*plane;
                const float inv = 1.f/packedGradientScale(in.h*in.w,Split ? in.views : gridDim.z);
                p.grad[j] = {__half2float(src[0])*inv, __half2float(src[plane])*inv,
                             __half2float(src[2*plane])*inv};
                p.residual[j] = -dotRGB(p.grad[j],rays.rgb[i]);
                // Frequency probes need visibility even where all pixel gradients are zero.
                p.errors[j] = in.errors ? in.errors[i] : 0.f;
                needed = p.errors[j] > 0.f || in.statistics || p.grad[j].x != 0.f || p.grad[j].y != 0.f || p.grad[j].z != 0.f;
            }
            if (needed || vd != 0.f || vt != 0.f)
                last = min(range.y-range.x, in.contributors[2*pair]);
        }
        if constexpr (Split) {
            if (prefix) {
                p.T[j] = prefix->T[j];
                p.sum[j] = prefix->sum[j]-depth*(1.f-p.T[j]);
                if (last > start) p.residual[j] += dotRGB(p.grad[j],prefix->rgb[j]);
            }
        }
        active = max(active,last);
        p.last[j] = last;
        p.vt[j] = vt;
        if constexpr (Depth) {
            p.vd[j] = vd;
            p.depth[j] = depth;
        }
    }
#if __CUDA_ARCH__ >= 800
    active = __reduce_max_sync(0xffffffffu, active);
#else
    for (int i=16; i; i>>=1)
        active = max(active, __shfl_xor_sync(0xffffffffu,active,i));
#endif
    if (active <= start) return;
    // The last reserved segment owns the entire tail if the scratch space fills.
    if constexpr (Split) {
        if (start < in.lastStart[index]) active = min(active,start+chunkSize);
    }
    const float3 centre = in.centres[view];
    for (unsigned first=start; first<active; first+=32) {
        const unsigned rank = first+lane;
        const bool carry = active-first > 32;
        const unsigned id = in.ids[range.x+min(rank,active-1)];
        const int idx = id-view*in.n;
        const unsigned g = in.projected.rows(id);
        const auto projection = in.projected.data[g];
        const auto c = unpackConicOpacity(projection);
        const float peak = fminf(c.w,kMaxAlpha);
        float3 dir{};
        float distance = 0;
        if constexpr (Depth) {
            const float3 u = in.means[idx];
            dir = {u.x-centre.x,u.y-centre.y,u.z-centre.z};
            distance = sqrtf(dir.x*dir.x+dir.y*dir.y+dir.z*dir.z);
        }
        float3 color{}, dc{};
        float weighted = 0.f, coverage = 0.f, max_weight = 0.f;
        float residual = 0.f;
        bool visible = false;
        if constexpr (Fused) color = unpackColor(in.colors[g]);
        float T=1, sum=0, mx=0, my=0, xx=0, xy=0, yy=0, op=0, gx=0, gy=0, dz=0;
        // Lane 0 reads a pixel prefix 31 diagonals before lane 31 replaces it.
        // Synchronize at most 16 diagonals apart to reuse the same slots.
        #pragma unroll 4
        for (int k=0; k<BLOCK_SIZE+31; ++k) {
            if ((k & 15) == 0) __syncwarp();
            const unsigned j = unsigned(k-lane);
            const unsigned slot = j % BLOCK_SIZE;
            T = __shfl_up_sync(0xffffffffu,T,1);
            if constexpr (Depth) sum = __shfl_up_sync(0xffffffffu,sum,1);
            if constexpr (Fused) residual = __shfl_up_sync(0xffffffffu,residual,1);
            if (lane == 0 && k < BLOCK_SIZE) {
                if constexpr (Fused) residual = p.residual[slot];
                T = first ? p.T[slot] : 1.f;
                if constexpr (Depth) sum = first ? p.sum[slot] : 0.f;
            }
            const float dx = (tile*BLOCK_X + slot%BLOCK_X) - projection.xy.x;
            const float dy = (row*BLOCK_Y + slot/BLOCK_X) - projection.xy.y;
            const float ax = dx*c.x+dy*c.y, ay = dy*c.z+dx*c.y;
            const float a = peak*exp2Approx(fminf(0.f,dx*ax+dy*ay));
            if (j < BLOCK_SIZE && rank < p.last[slot] && a >= 1.f/kInverseMinAlpha) {
                const float delta = Depth ? distance-p.depth[slot] : 0.f;
                const float factor = a/(1.f-a);
                const float geom = factor*((Depth ? p.vd[slot]*(T*delta+sum) : 0.f)-p.vt[slot]);
                float photo = 0.f;
                if constexpr (Fused) {
                    // residual starts at -dot(dL/dRGB, final RGB) and adds the visible prefix.
                    const float3 grad = p.grad[slot];
                    const float value = dotRGB(grad,color);
                    photo = factor*(T*value+residual);
                    residual += (T*a)*value;
                    if (p.errors[slot] > 0.f) {
                        weighted += (T*a)*p.errors[slot];
                        coverage += T*a;
                        max_weight = fmaxf(max_weight,T*a);
                    }
                    dc.x += (T*a)*grad.x;
                    dc.y += (T*a)*grad.y;
                    dc.z += (T*a)*grad.z;
                    visible |= T > in.gate;
                }
                const float power = geom+photo;
                if constexpr (Depth) {
                    sum += (T*a)*delta;
                    dz += (T*a)*p.vd[slot];
                }
                T *= 1.f-a;
                const float u = -power*ax, v = -power*ay;
                mx += u;
                my += v;
                // Densification uses the two absolute contributions before cancellation.
                const float magnitude = fabsf(geom)+fabsf(photo);
                gx += magnitude*fabsf(ax);
                gy += magnitude*fabsf(ay);
                op += power;
                xx += power*dx*dx;
                xy += power*dx*dy;
                yy += power*dy*dy;
            }
            if (lane == 31 && carry && j < BLOCK_SIZE) {
                if constexpr (Fused) p.residual[slot] = residual;
                p.T[slot] = T;
                if constexpr (Depth) p.sum[slot] = sum;
            }
        }
        if (rank >= active) continue;
        if constexpr (Fused) {
            if (coverage > 0.f) {
                atomicAdd(&in.attribution[idx].x,weighted);
                atomicAdd(&in.attribution[idx].y,coverage);
                atomicMax(reinterpret_cast<unsigned*>(&in.stats[idx].max_weight),__float_as_uint(max_weight));
            }
            if (in.statistics && visible)
                atomicExch(in.statistics+g*kCov2DDepthFloats+kCov2DMaxTHit,1.f);
            auto& dst = gradients[g].dL_dcolors;
            if (dc.x != 0.f) atomicAdd(&dst.x,dc.x);
            if (dc.y != 0.f) atomicAdd(&dst.y,dc.y);
            if (dc.z != 0.f) atomicAdd(&dst.z,dc.z);
        }
        if (gx == 0.f && gy == 0.f && op == 0.f && dz == 0.f && xx == 0.f && xy == 0.f && yy == 0.f) continue;
        float* dst = reinterpret_cast<float*>(gradients+g);
        atomicAdd(dst, mx*kLn2*in.w);
        atomicAdd(dst+1, my*kLn2*in.h);
        atomicAdd(dst+2, -.5f*xx);
        atomicAdd(dst+3, -.5f*xy);
        atomicAdd(dst+4, -.5f*yy);
        atomicAdd(opacity_grad+idx,op/fmaxf(sigmoidApprox(in.opacity[idx]),1e-8f));
        if (absolute) {
            atomicAdd(&absolute[g].x,gx*kLn2*in.w);
            atomicAdd(&absolute[g].y,gy*kLn2*in.h);
        }
        if constexpr (Depth) {
            const float scale = dz/fmaxf(distance,1e-8f);
            atomicAdd(&rays.v_xyz[idx].x,scale*dir.x);
            atomicAdd(&rays.v_xyz[idx].y,scale*dir.y);
            atomicAdd(&rays.v_xyz[idx].z,scale*dir.z);
        }
    }
}

constexpr unsigned replayCutoff = ~0u;
constexpr float stopT = kStopTransmittance*kHalfColorInvScale;

__global__ void planRaySegments(Inputs in, unsigned tiles) {
    const unsigned tile = blockIdx.x*blockDim.x+threadIdx.x;
    if (tile >= tiles) return;
    const auto range = in.ranges[tile];
    const unsigned length = range.y-range.x;
    unsigned count = length ? (length-1)/chunkSize : 0;
    if (count) {
        const unsigned base = atomicAdd(in.prefixCount,count);
        count = min(count,in.capacity-min(base,in.capacity));
        in.firstSlot[tile] = base;
        for (unsigned j=0; j<count; ++j) {
            auto& p = in.prefixes[base+j];
            p.tile = tile;
            p.first = (j+1)*chunkSize;
        }
    }
    in.lastStart[tile] = count*chunkSize;
}

__device__ __forceinline__ float rayAlpha(float2 xy, float4 conic, int x, int y) {
    const float dx = x-xy.x, dy = y-xy.y;
    const float ax = dx*conic.x+dy*conic.y;
    const float ay = dy*conic.z+dx*conic.y;
    return conic.w*exp2Approx(fminf(0.f,dx*ax+dy*ay));
}

// Segment zero lives in the output buffers. Replace each later segment's
// local result with its incoming prefix for the backward warps.
__global__ void composeRaySegments(Inputs in, RayChannels rays, const float* background) {
    const unsigned tile = (blockIdx.z*gridDim.y+blockIdx.y)*gridDim.x+blockIdx.x;
    const unsigned count = in.lastStart[tile]/chunkSize;
    if (!count) return;
    const int lane = threadIdx.x, view = blockIdx.z;
    const int x = blockIdx.x*BLOCK_X+lane%BLOCK_X, y = blockIdx.y*BLOCK_Y+lane/BLOCK_X;
    if (x >= in.w || y >= in.h) return;
    const int i = (view*in.h+y)*in.w+x;
    const int pair = ((view*((in.h+1)/2)+y/2)*in.w+x)*2+(y&1);
    float T = rays.transmission[i], sum = rays.depth[i];
    float3 rgb = rays.rgb[i];
    unsigned last = in.contributors[2*pair];
    RayPrefix* slots = in.prefixes+in.firstSlot[tile];
    for (unsigned j=0; j<count && T>stopT; ++j) {
        auto& p = slots[j];
        const float t = p.T[lane], d = p.sum[lane];
        const float3 c = p.rgb[lane];
        p.T[lane] = T;
        p.sum[lane] = sum;
        p.rgb[lane] = rgb;
        if (T < 1.f && T*t <= stopT) {
            // One block replays the crossing lanes together from this prefix.
            p.last[lane] = replayCutoff;
            return;
        }
        rgb.x += T*c.x;
        rgb.y += T*c.y;
        rgb.z += T*c.z;
        sum += T*d;
        T *= t;
        last = max(last,p.last[lane]);
    }
    rays.transmission[i] = T;
    rays.depth[i] = sum/fmaxf(1.f-T,1e-10f);
    rays.rgb[i] = {rgb.x+T*background[0],rgb.y+T*background[1],rgb.z+T*background[2]};
    in.contributors[2*pair] = last;
}

enum class RayPass { Direct, Local, Cutoff };

template<bool Depth, bool Fused = false, bool Score = false, RayPass Pass = RayPass::Direct>
__global__ void rayForward(Inputs in, RayChannels rays,
                           FORWARD::TileOrderTable order, const float* background) {
    constexpr bool Split = Pass != RayPass::Direct;
    __shared__ float3 colors[Fused ? BLOCK_SIZE : 1];
    __shared__ TileSplat splats[BLOCK_SIZE];
    __shared__ int ids[Score ? BLOCK_SIZE : 1];
    const int lane = threadIdx.x;
    unsigned cols = gridDim.x, rows = gridDim.y, view = blockIdx.z;
    unsigned tile = blockIdx.y*cols+blockIdx.x;
    RayPrefix* segment = nullptr;
    unsigned start = 0;
    if constexpr (Split) {
        cols = (in.w+BLOCK_X-1)/BLOCK_X;
        rows = (in.h+BLOCK_Y-1)/BLOCK_Y;
        const unsigned tiles = cols*rows*in.views;
        if constexpr (Pass == RayPass::Cutoff) tile += tiles;
        if (tile >= tiles) {
            const unsigned slot = tile-tiles;
            if (slot >= *in.prefixCount) return;
            segment = in.prefixes+slot;
            tile = segment->tile;
            start = segment->first;
        }
        view = tile/(cols*rows);
        tile %= cols*rows;
    } else if constexpr (Fused) {
        if (order.order[view]) tile = order.order[view][tile];
    }
    const int x = (tile % cols)*BLOCK_X + lane % BLOCK_X;
    const int y = (tile / cols)*BLOCK_Y + lane / BLOCK_X;
    const int i = (view * in.h + y) * in.w + x;
    bool live = x < in.w && y < in.h;
    if constexpr (Pass == RayPass::Cutoff) live = live && segment->last[lane] == replayCutoff;
    const int pair = ((view * ((in.h+1)/2) + y/2)*in.w + x)*2 + (y&1);
    if constexpr (!Fused && !Depth && !Score) {
        if (live) rays.transmission[i] = __half2float(__ushort_as_half(in.contributors[2*pair+1]))*kHalfColorInvScale;
        return;
    }
    const unsigned index = view*rows*cols+tile;
    const auto range = in.ranges[index];
    unsigned end = range.y-range.x;
    if constexpr (Split) {
        if (start < in.lastStart[index]) end = start+chunkSize;
    }
    unsigned last = Fused ? range.y-range.x : live ? min(range.y-range.x,in.contributors[2*pair]) : 0;
    unsigned contributor = 0;
    float3 rgb{};
    bool done = !live;
    float error = 0.f;
    if constexpr (Score) {
        if (live) error = in.errors[i];
        // Keep a complete warp for the reduction, including masked pixels and partial tiles.
        if (!(error > 0.f && isfinite(error))) { last = 0; error = 0.f; }
        done = false;
    }
    const float3 centre = in.centres[view];
    float T = 1.f, sum = 0.f;
    if constexpr (Pass == RayPass::Cutoff) {
        T = segment->T[lane];
        sum = segment->sum[lane];
        rgb = segment->rgb[lane];
    }
#if __CUDA_ARCH__ >= 800
    const unsigned warp_last = __reduce_max_sync(0xffffffffu, last);
#else
    unsigned warp_last = last;
    for (int j=16; j; j>>=1)
        warp_last = max(warp_last, __shfl_xor_sync(0xffffffffu, warp_last, j));
#endif
    for (unsigned first=start; first < end; first+=BLOCK_SIZE) {
        if (!__syncthreads_count(Fused ? !done : first < warp_last)) break;
        const unsigned count = min(unsigned(BLOCK_SIZE), end-first);
        if (lane < count) {
            const unsigned g = in.ids[range.x+first+lane];
            const int idx = g-view*in.n;
            if constexpr (Score) ids[lane] = idx;
            const auto p = in.projected[g];
            TileSplat s{};
            s.xy = p.xy;
            s.conic = unpackConicOpacity(p);
            s.conic.w = fminf(s.conic.w, kMaxAlpha);
            if constexpr (Depth) {
                const float3 u = in.means[idx];
                const float a = u.x-centre.x, b = u.y-centre.y, c = u.z-centre.z;
                s.distance = sqrtf(a*a+b*b+c*c);
            }
            if constexpr (Fused) colors[lane] = unpackColor(in.colors[in.projected.rows(g)]);
            splats[lane] = s;
        }
        __syncthreads();
        const unsigned stop = warp_last > first ? min(count, warp_last-first) : 0;
        for (unsigned k=0; k<stop && !done; ++k) {
            const auto s = splats[k];
            const float a = rayAlpha(s.xy,s.conic,x,y);
            const bool hit = first+k < last && a >= 1.f/kInverseMinAlpha;
            const float alpha = hit ? a : 0.f;
            const float weight = T*alpha;
            if constexpr (Score) {
                float coverage = weight, residual = weight*error, peak = weight;
                const unsigned contributing = __ballot_sync(0xffffffffu, weight > 0.f);
                if (__popc(contributing) > 4) {
                    // All pixels in the warp visit the same splat at k.
                    #pragma unroll
                    for (int j=16; j; j>>=1) {
                        residual += __shfl_down_sync(0xffffffffu, residual, j);
                        coverage += __shfl_down_sync(0xffffffffu, coverage, j);
                        peak = fmaxf(peak, __shfl_down_sync(0xffffffffu, peak, j));
                    }
                    if (lane & 31) coverage = 0.f;
                }
                if (coverage > 0.f) {
                    auto& dst = in.attribution[ids[k]];
                    atomicMax(reinterpret_cast<unsigned*>(&in.stats[ids[k]].max_weight), __float_as_uint(peak));
                    atomicAdd(&dst.x, residual);
                    atomicAdd(&dst.y, coverage);
                }
            }
            if constexpr (Fused) {
                const float3 c = colors[k];
                rgb.x += weight*c.x;
                rgb.y += weight*c.y;
                rgb.z += weight*c.z;
                contributor = hit ? first+k+1 : contributor;
            }
            if constexpr (Depth) sum += weight*s.distance;
            T *= 1.f-alpha;
            if constexpr (Fused) done = T <= kStopTransmittance*kHalfColorInvScale;
        }
    }
    if constexpr (Pass == RayPass::Local) {
        if (segment) {
            segment->T[lane] = T;
            segment->sum[lane] = sum;
            segment->rgb[lane] = rgb;
            segment->last[lane] = contributor;
            return;
        }
        if (live && in.lastStart[index]) {
            rays.transmission[i] = T;
            rays.depth[i] = sum;
            rays.rgb[i] = rgb;
            in.contributors[2*pair] = contributor;
            return;
        }
    }
    if (live && !Score) {
        rays.transmission[i] = T;
        if constexpr (Depth) rays.depth[i] = sum/fmaxf(1.f-T,1e-10f);
        if constexpr (Fused) {
            rays.rgb[i] = {rgb.x+T*background[0],rgb.y+T*background[1],rgb.z+T*background[2]};
            in.contributors[2*pair] = contributor;
        }
    }
}

__global__ void mapSummary(const float* map, int n, float2* total, float* copy) {
    float sum = 0.f, count = 0.f;
    for (int i = blockIdx.x*blockDim.x + threadIdx.x; i < n; i += gridDim.x*blockDim.x) {
        const float v = map[i];
        if (copy) copy[i] = v > 0.f && isfinite(v) ? v : 0.f;
        if (v > 0.f && isfinite(v)) {
            sum += v;
            count += 1.f;
        }
    }
    for (int j = 16; j; j >>= 1) {
        sum += __shfl_down_sync(0xffffffffu, sum, j);
        count += __shfl_down_sync(0xffffffffu, count, j);
    }
    if (!(threadIdx.x & 31)) {
        atomicAdd(&total->x, sum);
        atomicAdd(&total->y, count);
    }
}

__global__ void detailVotes(int n, const float2* attribution, DensificationStats* stats, unsigned step) {
    const int i = blockIdx.x*blockDim.x + threadIdx.x;
    if (i >= n) return;
    const float2 local = attribution[i], total = attribution[n];
    if (local.y > 0.f) stats[i].last_hit = step;
    if (!(local.x > 0.f && total.y > 0.f && isfinite(local.x) && isfinite(total.x))) return;
    // Require an excess over the batch mean plus a quarter pixel of support.
    const float expected = (local.y + .25f) * (total.x / total.y);
    if (local.x > expected) {
        const float excess = (local.x - expected) / (local.x + expected);
        if (excess >= 1.f/3.f) ++stats[i].detail_hits;
        stats[i].detail = max(unsigned(stats[i].detail), __float2uint_rn(8191.f*excess));
    }
}

Inputs inputsFor(const ForwardContext& ctx) {
    using namespace CudaRasterizer;
    const auto& d = ctx.draw;
    const auto& s = ctx.scene;
    const int w = d.image_width, h = d.image_height, b = d.image_indices.size(), n = s.means3D.size(0);
    const dim3 grid(horizontalTiles(w),verticalTiles(h),b);
    auto pc = reinterpret_cast<uintptr_t>(s.geomBuffer.data_ptr());
    auto bc = reinterpret_cast<uintptr_t>(s.binningBuffer.data_ptr());
    auto ic = reinterpret_cast<uintptr_t>(s.imgBuffer.data_ptr());
    const auto geom = GeometryState::fromChunk(pc, size_t(b)*n, s.rows);
    const auto bin = BinningState::fromChunk(bc, ctx.sort_capacity);
    const auto img = ImageState::fromChunk(ic, contributorWords(b,w,h), b*grid.x*grid.y, b==1);
    return {w,h,n,img.ranges,bin.point_list,img.n_contrib,{geom.means2D_conic_opacity,s.rows},
                    s.means3D.data_ptr<float3>(),d.campos.data_ptr<float3>(),s.opacity.data_ptr<float>()};
}
}

DetailPass prepareDetail(const float* errors, float* copy, int pixels, float2* scratch,
                         DensificationStats* stats, int n, bool first) {
    if (first) SS_IGS_CUDA(cudaMemsetAsync(scratch, 0, sizeof(float2)*(n+1)));
    mapSummary<<<std::min(1024,(pixels+255)/256),256>>>(errors, pixels, scratch+n, copy);
    SS_IGS_CUDA(cudaGetLastError());
    return {copy,scratch,stats,n};
}

void finishDetail(DetailPass detail, unsigned step) {
    detailVotes<<<(detail.count+255)/256,256>>>(detail.count,detail.attribution,detail.stats,step);
    SS_IGS_CUDA(cudaGetLastError());
}

void accumulateDetail(const ForwardContext& ctx, const float* map, float2* scratch, DensificationStats* stats,
                      bool first, bool last, unsigned step) {
    auto in = inputsFor(ctx);
    const int b = ctx.draw.image_indices.size(), pixels = in.w*in.h*b;
    const dim3 grid(horizontalTiles(in.w),verticalTiles(in.h),b);
    in.errors = map;
    in.attribution = scratch;
    in.stats = stats;
    if (first) SS_IGS_CUDA(cudaMemsetAsync(scratch, 0, sizeof(float2)*(in.n+1)));
    mapSummary<<<std::min(1024,(pixels+255)/256),256>>>(map, pixels, scratch+in.n, nullptr);
    rayForward<false,false,true><<<grid,BLOCK_SIZE>>>(in, {}, {}, nullptr);
    if (last) detailVotes<<<(in.n+255)/256,256>>>(in.n, scratch, stats, step);
    SS_IGS_CUDA(cudaGetLastError());
}

void renderRayChannels(const ForwardContext& ctx, float* projected, float2* absolute, float* opacity,
                       launch_graph::List* chain) {
    const auto in = inputsFor(ctx);
    const auto& d = ctx.draw;
    const int b = d.image_indices.size();
    const dim3 grid(horizontalTiles(in.w),verticalTiles(in.h),b);
    auto* g = reinterpret_cast<Mean2DConicColorGrad*>(projected);
    const dim3 bwd((grid.x+warps-1)/warps,grid.y,b);
    if (chain) {
        SS_IGS_CHECK(g, "expected ray gradients");
        if (d.rays.depth) chain->add(rayBackward<true>,bwd,32*warps,0,in,d.rays,g,absolute,opacity);
        else chain->add(rayBackward<false>,bwd,32*warps,0,in,d.rays,g,absolute,opacity);
    } else if (g) {
        if (d.rays.depth) rayBackward<true><<<bwd,32*warps>>>(in,d.rays,g,absolute,opacity);
        else rayBackward<false><<<bwd,32*warps>>>(in,d.rays,g,absolute,opacity);
    } else {
        if (d.rays.depth) rayForward<true><<<grid,BLOCK_SIZE>>>(in,d.rays,{},nullptr);
        else rayForward<false><<<grid,BLOCK_SIZE>>>(in,d.rays,{},nullptr);
    }
    SS_IGS_CUDA(cudaGetLastError());
}

namespace CudaRasterizer {
static Inputs fusedInputs(const Rasterizer::Cameras& cams, const Rasterizer::GaussianInputs& scene,
                          const Rasterizer::ImageSettings& image, const GeometryState& geom,
                          const BinningState& bin, const ImageState& img) {
    Inputs in{image.width,image.height,scene.P,img.ranges,bin.point_list,img.n_contrib,
            {geom.means2D_conic_opacity,scene.rows},reinterpret_cast<const float3*>(scene.means3D),
            reinterpret_cast<const float3*>(cams.campos),scene.opacities,geom.rgb_opacity};
    // Pair offsets expire after sorting. The fused renderer also owns the cleared
    // render counter and does not need the RGB renderer's per-tile maxima.
    const unsigned tiles = cams.B*horizontalTiles(in.w)*verticalTiles(in.h);
    const unsigned capacity = size_t(cams.B)*scene.P*sizeof(unsigned)/sizeof(RayPrefix);
    if (image.fused->depth && capacity >= tiles && geom.point_offsets) {
        in.prefixes = reinterpret_cast<RayPrefix*>(geom.point_offsets);
        in.prefixCount = &bucketStatusTail(img.bucket_scan_status,tiles)->render_work_counter;
        in.firstSlot = img.tile_split_first;
        in.lastStart = img.max_contrib;
        in.capacity = capacity;
        in.views = cams.B;
    }
    return in;
}

void recordFusedForward(const Rasterizer::Cameras& cams, const Rasterizer::GaussianInputs& scene,
                        const Rasterizer::ImageSettings& image, const GeometryState& geom,
                        const BinningState& bin, const ImageState& img, const FORWARD::TileOrderTable& order,
                        launch_graph::List& list) {
    const auto in = fusedInputs(cams,scene,image,geom,bin,img);
    const dim3 grid(horizontalTiles(in.w),verticalTiles(in.h),cams.B);
    const RayChannels rays = *image.fused;
    auto kernel = rays.depth ? rayForward<true,true> : rayForward<false,true>;
    if (in.prefixes) {
        const unsigned tiles = grid.x*grid.y*grid.z;
        list.add(planRaySegments,dim3((tiles+127)/128),128,0,in,tiles);
        list.add(rayForward<true,true,false,RayPass::Local>,dim3(tiles+in.capacity),
                 BLOCK_SIZE,0,in,rays,order,image.background);
        list.add(composeRaySegments,grid,BLOCK_SIZE,0,in,rays,image.background);
        list.add(rayForward<true,true,false,RayPass::Cutoff>,dim3(in.capacity),
                 BLOCK_SIZE,0,in,rays,order,image.background);
        return;
    }
    list.add(kernel,grid,BLOCK_SIZE,0,in,rays,order,image.background);
}

void recordFusedBackward(const Rasterizer::Cameras& cams, const Rasterizer::GaussianInputs& scene,
                         const Rasterizer::ImageSettings& image, const GeometryState& geom,
                         const BinningState& bin, const ImageState& img, const uint32_t* packed,
                         float* gradients, float* absolute, float* opacity, float* stats,
                         uint32_t gate, launch_graph::List& list) {
    auto in = fusedInputs(cams,scene,image,geom,bin,img);
    in.gradient = reinterpret_cast<const __half*>(packed);
    in.statistics = stats;
    in.errors = image.detail.errors;
    in.attribution = image.detail.attribution;
    in.stats = image.detail.stats;
    in.gate = __half2float(__ushort_as_half(static_cast<unsigned short>(gate)))*kHalfColorInvScale;
    dim3 grid((horizontalTiles(in.w)+warps-1)/warps,verticalTiles(in.h),cams.B);
    const RayChannels rays = *image.fused;
    auto kernel = rays.depth ? rayBackward<true,true> : rayBackward<false,true>;
    if (in.prefixes) {
        kernel = rayBackward<true,true,true>;
        const unsigned tiles = cams.B*horizontalTiles(in.w)*verticalTiles(in.h);
        grid = dim3((tiles+in.capacity+warps-1)/warps);
    }
    list.add(kernel,grid,32*warps,0,in,rays,reinterpret_cast<Mean2DConicColorGrad*>(gradients),
             reinterpret_cast<float2*>(absolute),opacity);
}
}
