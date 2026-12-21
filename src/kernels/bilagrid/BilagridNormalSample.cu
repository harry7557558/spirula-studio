#include "kernels/bilagrid/BilagridNormalSampleFwd_kernel.cuh"
#include "kernels/bilagrid/BilagridNormalSampleBwdV1_kernel.cuh"
#include "kernels/bilagrid/BilagridNormalSampleBwdV2_kernel.cuh"  // non-PATCHED scatter
#include "kernels/bilagrid/BilagridTileBwd.cuh"

#define PATCHED
#include "kernels/bilagrid/BilagridNormalSampleFwd_kernel.cuh"
#include "kernels/bilagrid/BilagridNormalSampleBwdV1_kernel.cuh"


void bilagrid_normal_uniform_sample_forward(
    BilagridReader bilagrid,
    const float* rgb,
    float* output,
    int N, int L, int H, int W,
    int h, int w,
    cudaStream_t stream,
    const int* grid_indices
) {
    int total = N * h * w;
    int threads = 256;
    int blocks = (total + threads - 1) / threads;
    bilagrid_with_width(bilagrid, [&](auto wide) {
        bilagrid_normal_uniform_sample_forward_kernel<decltype(wide)::value><<<blocks, threads, 0, stream>>>(
            bilagrid, rgb, output,
            N, L, H, W, h, w,
            grid_indices
        );
    });
    CHECK_DEVICE_ERROR(cudaGetLastError());
    // cudaDeviceSynchronize();
}


void bilagrid_normal_patched_sample_forward(
    BilagridReader bilagrid,
    const float* rgb,
    const int* offsets,
    float* output,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    cudaStream_t stream
) {
    int total = N * m * h * w;
    int threads = 256;
    int blocks = (total + threads - 1) / threads;
    bilagrid_normal_patched_sample_forward_kernel<<<blocks, threads, 0, stream>>>(
        bilagrid, rgb, output,
        N, L, H, W, m, h, w, h0, w0, offsets
    );
    CHECK_DEVICE_ERROR(cudaGetLastError());
    // cudaDeviceSynchronize();
}


// Grid gradient of v1's grid kernel, its per-pixel work done once per pixel.
template <bool Wide = false>
__global__ void bilagrid_normal_uniform_sample_backward_tile_kernel(
    BilagridReader bilagrid,              // [N,L,H,W,3]
    const float* __restrict__ normal_in,  // [N,h,w,3]
    const float* __restrict__ v_output,   // [N,h,w,3]
    float* __restrict__ v_bilagrid,       // [N,L,H,W,3]
    int L, int H, int W, int h, int w,
    const int* __restrict__ grid_indices  // [N], or nullptr -> identity
) {
    constexpr int C = 3;
    const int ni = (int)blockIdx.z;
    const int wi = (int)blockIdx.x * kBilagridTileBwd + (int)threadIdx.x % kBilagridTileBwd;
    const int hi = (int)blockIdx.y * kBilagridTileBwd + (int)threadIdx.x / kBilagridTileBwd;
    const int g_id = grid_indices != nullptr ? grid_indices[ni] : ni;

    bool has_grad = false;
    int x0 = 0, x1 = 0, y0 = 0, y1 = 0, z0 = 0, z1 = 0;
    float fx = 0.0f, fy = 0.0f, fz = 0.0f, g[C] = {0.0f, 0.0f, 0.0f};
    if (wi < w && hi < h) {
        const int g_off = ((ni * h + hi) * w + wi) * 3;
        const float dr = v_output[g_off + 0], dg = v_output[g_off + 1], db = v_output[g_off + 2];
        if (dr != 0.0f || dg != 0.0f || db != 0.0f) {
            float sr = normal_in[g_off + 0];
            float sg = normal_in[g_off + 1];
            float sb = normal_in[g_off + 2];
            float inv_norm = rsqrtf(sr * sr + sg * sg + sb * sb + 1e-20f);
            float x = (float)wi / (float)(w - 1) * (float)(W - 1);
            float y = (float)hi / (float)(h - 1) * (float)(H - 1);
            float z = 0.5f + 0.5f * sb * inv_norm;
            z = min(max(z, 0.0f), 1.0f) * (float)(L - 1);
            x0 = floorf(x); y0 = floorf(y); z0 = floorf(z);
            x1 = min(x0 + 1, W - 1); y1 = min(y0 + 1, H - 1); z1 = min(z0 + 1, L - 1);
            fx = x - x0; fy = y - y0; fz = z - z0;
            const auto base = BilagridIndex<Wide>(g_id) * L * H * W * C;
            float a[C];
            #pragma unroll
            for (int ci = 0; ci < C; ci++) {
                auto at = [&](int zz, int yy, int xx) {
                    return bilagrid[base + ((zz * H + yy) * W + xx) * C + ci];
                };
                float c00 = at(z0, y0, x0) * (1.0f - fx) + at(z0, y0, x1) * fx;
                float c01 = at(z0, y1, x0) * (1.0f - fx) + at(z0, y1, x1) * fx;
                float c10 = at(z1, y0, x0) * (1.0f - fx) + at(z1, y0, x1) * fx;
                float c11 = at(z1, y1, x0) * (1.0f - fx) + at(z1, y1, x1) * fx;
                float c0 = c00 * (1.0f - fy) + c01 * fy;
                float c1 = c10 * (1.0f - fy) + c11 * fy;
                a[ci] = c0 * (1.0f - fz) + c1 * fz;
            }
            float3 axis_angle = {a[0], a[1], a[2]};
            float3 normal = {sr * inv_norm, sg * inv_norm, sb * inv_norm};
            float3 grad_axis_angle = {0.0f, 0.0f, 0.0f};
            float3 grad_normal = {0.0f, 0.0f, 0.0f};
            axis_angle_rotate_bwd(axis_angle, normal, {dr, dg, db}, grad_axis_angle, grad_normal);
            g[0] = grad_axis_angle.x;
            g[1] = grad_axis_angle.y;
            g[2] = grad_axis_angle.z;
            has_grad = true;
        }
    }
    bilagrid_tile_reduce<C>(has_grad, x0, x1, y0, y1, z0, z1, fx, fy, fz, g, H, W,
                            v_bilagrid + (size_t)ni * L * H * W * C);
}


void bilagrid_normal_uniform_sample_backward_v1(
    BilagridReader bilagrid,
    const float* rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,              // null: skip the v_pre kernel (GT isn't trained)
    int N, int L, int H, int W,
    int h, int w,
    const int target_tile_size,
    cudaStream_t stream,
    const int* grid_indices
) {
    if (v_rgb == nullptr && bilagrid_tile_bwd_fits(L, H, W, h, w)) {
        dim3 grid = {(unsigned)((w + kBilagridTileBwd - 1) / kBilagridTileBwd),
                     (unsigned)((h + kBilagridTileBwd - 1) / kBilagridTileBwd), (unsigned)N};
        bilagrid_with_width(bilagrid, [&](auto wide) {
            bilagrid_normal_uniform_sample_backward_tile_kernel<decltype(wide)::value><<<grid, kBilagridTileBwdThreads, 0, stream>>>(
                bilagrid, rgb, v_output, v_bilagrid, L, H, W, h, w, grid_indices);
        });
        CHECK_DEVICE_ERROR(cudaGetLastError());
        return;
    }

    // v_bilagrid (always needed: trains the bilagrid normal grid)
    {
        dim3 block = { kBilagridBwdV1BlockX, kBilagridBwdV1BlockY, kBilagridBwdV1BlockZ };

        int mult_x = (2*w+W)/(block.x*W*target_tile_size);
        int mult_y = (2*h+H)/(block.y*H*target_tile_size);
        if (mult_x * mult_y < 4)
            mult_x = mult_y = 1;
        else {
            mult_x = max(mult_x, 1) * block.x;
            mult_y = max(mult_y, 1) * block.y;
        }

        dim3 bounds = {
            (W*mult_x +block.x-1)/block.x,
            (H*mult_y +block.y-1)/block.y,
            (N*L +block.z-1)/block.z
        };
        bilagrid_with_width(bilagrid, [&](auto wide) {
            bilagrid_normal_uniform_sample_backward_v1_kernel_bilagrid<decltype(wide)::value><<<bounds, block, 0, stream>>>(
                bilagrid, rgb, v_output, v_bilagrid,
                N, L, H, W, h, w, mult_x, mult_y,
                grid_indices
            );
        });
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }

    // v_rgb: gradient w.r.t. pre-bilagrid input normal (i.e., the raw GT
    // normal). Skipped when the caller passes null — GT isn't trainable.
    if (v_rgb != nullptr) {
        int total = N * h * w;
        int blocks = (total + kBilagridBwdV1RgbThreads - 1) / kBilagridBwdV1RgbThreads;
        bilagrid_with_width(bilagrid, [&](auto wide) {
            bilagrid_normal_uniform_sample_backward_v1_kernel_normal<decltype(wide)::value><<<blocks, kBilagridBwdV1RgbThreads, 0, stream>>>(
                bilagrid, rgb, v_output,
                v_rgb,
                N, L, H, W, h, w,
                grid_indices
            );
        });
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }
}


void bilagrid_normal_patched_sample_backward_v1(
    BilagridReader bilagrid,
    const float* rgb,
    const int* offsets,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    const int target_tile_size,
    const int mi_batch_size,
    cudaStream_t stream
) {
    // v_bilagrid
    {
        dim3 block = { kBilagridBwdV1BlockX, kBilagridBwdV1BlockY, kBilagridBwdV1BlockZ };
    
        int mult_x = (2*w0+W)/(block.x*W*target_tile_size);
        int mult_y = (2*h0+H)/(block.y*H*target_tile_size);
        if (mult_x * mult_y < 4)
            mult_x = mult_y = 1;
        else {
            mult_x = max(mult_x, 1) * block.x;
            mult_y = max(mult_y, 1) * block.y;
        }
        // printf("mult_x: %d, mult_y: %d\n", mult_x, mult_y);

        // int W1 = min(W, (W*w + w0-1)/w0 + 3);
        // int H1 = min(H, (H*h + h0-1)/h0 + 3);
        int W1 = W, H1 = H;

        int num_m_batches = (m+mi_batch_size-1) / mi_batch_size;

        dim3 bounds = {
            (W1*mult_x +block.x-1)/block.x,
            (H1*mult_y +block.y-1)/block.y,
            (N*num_m_batches*L +block.z-1)/block.z
        };
        // printf("bounds: %u %u %u\n", bounds.x, bounds.y, bounds.z);
        bilagrid_normal_patched_sample_backward_v1_kernel_bilagrid<<<bounds, block, 0, stream>>>(
            bilagrid, rgb, v_output, v_bilagrid,
            N, L, H, W, m, h, w, h0, w0, offsets, mult_x, mult_y, num_m_batches
        );
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }

    // v_rgb
    {
        int total = N * m * h * w;
        int blocks = (total + kBilagridBwdV1RgbThreads - 1) / kBilagridBwdV1RgbThreads;
        bilagrid_normal_patched_sample_backward_v1_kernel_normal<<<blocks, kBilagridBwdV1RgbThreads, 0, stream>>>(
            bilagrid, rgb, v_output, v_rgb,
            N, L, H, W, m, h, w, h0, w0, offsets
        );
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }
}


void bilagrid_normal_uniform_sample_backward_v2(
    BilagridReader bilagrid,
    const float* rgb,   // = normal_in
    const float* v_output,
    float* v_bilagrid,
    int N, int L, int H, int W,
    int h, int w,
    cudaStream_t stream,
    const int* grid_indices
) {
    int total = N * h * w;
    int threads = kBilagridBwdV1RgbThreads;
    int blocks = (total + threads - 1) / threads;
    bilagrid_with_width(bilagrid, [&](auto wide) {
        bilagrid_normal_uniform_sample_backward_v2_kernel<decltype(wide)::value><<<blocks, threads, 0, stream>>>(
            bilagrid, rgb, v_output, v_bilagrid,
            N, L, H, W, h, w, grid_indices);
    });
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
