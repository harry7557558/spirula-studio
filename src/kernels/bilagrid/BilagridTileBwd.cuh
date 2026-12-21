#pragma once

#include <climits>

#include "kernels/bilagrid/BilagridConfig.cuh"

// Tile-reduced grid gradient (Vulkan bg_tile_reduce): a 16x16 tile's pixels
// stage their cells and gradients once, then each warp sums one (cell, level)
// row over the tile. Needs a tile to span at most two cells per axis.
constexpr int kBilagridTileBwd = 16;
constexpr int kBilagridTileBwdMaxL = 8;
constexpr int kBilagridTileBwdThreads = kBilagridTileBwd * kBilagridTileBwd;

// Exact for any grid, but rows grow with cells a tile and levels.
inline bool bilagrid_tile_bwd_fits(int L, int H, int W, int h, int w) {
    return L <= kBilagridTileBwdMaxL && W > 1 && H > 1 && w > 1 && h > 1 &&
           (long long)(kBilagridTileBwd - 1) * (W - 1) <= w - 1 &&
           (long long)(kBilagridTileBwd - 1) * (H - 1) <= h - 1;
}

#ifdef __CUDACC__

__device__ __forceinline__ float bilagrid_tile_axis_w(int k, int k0, int k1, float f) {
    return (k == k0 ? 1.0f - f : 0.0f) + (k == k1 ? f : 0.0f);
}

// Every thread of the block must call it; v_bilagrid points at this image's grid.
template <int C>
__device__ __forceinline__ void bilagrid_tile_reduce(
    bool has_grad, int x0, int x1, int y0, int y1, int z0, int z1,
    float fx, float fy, float fz, const float (&g)[C],
    int H, int W, float* __restrict__ v_bilagrid
) {
    __shared__ int s_box[6];  // min x0, max x1, min y0, max y1, min z0, max z1
    __shared__ unsigned s_code[kBilagridTileBwdThreads];
    __shared__ float s_f[3][kBilagridTileBwdThreads];
    __shared__ float s_g[C][kBilagridTileBwdThreads];

    const int tid = (int)threadIdx.x;
    if (tid < 6) s_box[tid] = (tid & 1) ? -1 : INT_MAX;
    __syncthreads();
    if (has_grad) {
        atomicMin(&s_box[0], x0); atomicMax(&s_box[1], x1);
        atomicMin(&s_box[2], y0); atomicMax(&s_box[3], y1);
        atomicMin(&s_box[4], z0); atomicMax(&s_box[5], z1);
    }
    __syncthreads();
    const int bx = s_box[0], by = s_box[2], bz = s_box[4];
    if (bx == INT_MAX) return;  // no pixel of the tile has a gradient

    unsigned code = 0u;
    if (has_grad)
        code = (unsigned)(x0 - bx) | (unsigned)(x1 - bx) << 4 |
               (unsigned)(y0 - by) << 8 | (unsigned)(y1 - by) << 12 |
               (unsigned)(z0 - bz) << 16 | (unsigned)(z1 - bz) << 24;
    s_code[tid] = code;
    s_f[0][tid] = has_grad ? fx : 0.0f;
    s_f[1][tid] = has_grad ? fy : 0.0f;
    s_f[2][tid] = has_grad ? fz : 0.0f;
    #pragma unroll
    for (int ci = 0; ci < C; ci++)
        s_g[ci][tid] = has_grad && isfinite(g[ci]) ? g[ci] : 0.0f;
    __syncthreads();

    const int npx = s_box[1] - bx + 1, npy = s_box[3] - by + 1, npz = s_box[5] - bz + 1;
    const int rows = npx * npy * npz;
    const int warp = tid >> 5, lane = tid & 31;
    for (int row = warp; row < rows; row += kBilagridTileBwdThreads / 32) {
        const int kz = row % npz, pos = row / npz;
        const int kx = pos % npx, ky = pos / npx;
        float acc[C];
        #pragma unroll
        for (int ci = 0; ci < C; ci++) acc[ci] = 0.0f;
        #pragma unroll
        for (int k = 0; k < kBilagridTileBwdThreads / 32; k++) {
            const int q = lane + 32 * k;
            const unsigned c = s_code[q];
            const float wgt =
                bilagrid_tile_axis_w(kx, (int)(c & 15u), (int)((c >> 4) & 15u), s_f[0][q]) *
                bilagrid_tile_axis_w(ky, (int)((c >> 8) & 15u), (int)((c >> 12) & 15u), s_f[1][q]) *
                bilagrid_tile_axis_w(kz, (int)((c >> 16) & 255u), (int)(c >> 24), s_f[2][q]);
            #pragma unroll
            for (int ci = 0; ci < C; ci++) acc[ci] += wgt * s_g[ci][q];
        }
        #pragma unroll
        for (int ci = 0; ci < C; ci++) {
            #pragma unroll
            for (int o = 16; o > 0; o >>= 1)
                acc[ci] += __shfl_xor_sync(0xffffffffu, acc[ci], o);
        }
        if (lane == 0) {
            const int out = (((bz + kz) * H + (by + ky)) * W + (bx + kx)) * C;
            #pragma unroll
            for (int ci = 0; ci < C; ci++)
                if (acc[ci] != 0.0f && isfinite(acc[ci]))
                    atomicAdd(v_bilagrid + out + ci, acc[ci]);
        }
    }
}

#endif  // __CUDACC__
