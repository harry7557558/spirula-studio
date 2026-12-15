#include "kernels/bilagrid/BilagridUniformSampleFwd_kernel.cuh"
#include "kernels/bilagrid/BilagridUniformSampleBwdV1_kernel.cuh"
#include "kernels/bilagrid/BilagridUniformSampleBwdV2_kernel.cuh"

#define PATCHED
#include "kernels/bilagrid/BilagridUniformSampleFwd_kernel.cuh"
#include "kernels/bilagrid/BilagridUniformSampleBwdV1_kernel.cuh"
#include "kernels/bilagrid/BilagridUniformSampleBwdV2_kernel.cuh"


void bilagrid_uniform_sample_forward(
    BilagridReader bilagrid,
    PixelPtr rgb,
    PixelOut output,
    int N, int L, int H, int W,
    int h, int w,
    cudaStream_t stream,
    const int* grid_indices  // [N], or nullptr -> identity
) {
    int total = N * h * w;
    int threads = 256;
    int blocks = (total + threads - 1) / threads;
    bilagrid_with_width(bilagrid, [&](auto wide) {
        bilagrid_uniform_sample_forward_kernel<decltype(wide)::value><<<blocks, threads, 0, stream>>>(
            bilagrid, rgb, output,
            N, L, H, W, h, w,
            grid_indices
        );
    });
    CHECK_DEVICE_ERROR(cudaGetLastError());
    // cudaDeviceSynchronize();
}


void bilagrid_patched_sample_forward(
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
    bilagrid_patched_sample_forward_kernel<<<blocks, threads, 0, stream>>>(
        bilagrid, rgb, output,
        N, L, H, W, m, h, w, h0, w0, offsets
    );
    CHECK_DEVICE_ERROR(cudaGetLastError());
    // cudaDeviceSynchronize();
}


void bilagrid_uniform_sample_backward_v1(
    BilagridReader bilagrid,
    PixelPtr rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    const int target_tile_size,
    cudaStream_t stream,
    const int* grid_indices  // [N], or nullptr -> identity
) {
    // v_bilagrid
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
        bilagrid_with_format(rgb.f, [&](auto fmt) {
            bilagrid_uniform_sample_backward_v1_kernel_bilagrid<decltype(fmt)::value><<<bounds, block, 0, stream>>>(
                rgb, v_output, v_bilagrid,
                N, L, H, W, h, w, mult_x, mult_y,
                grid_indices
            );
        });
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }

    // v_coords and v_rgb
    {
        int total = N * h * w;
        int blocks = (total + kBilagridBwdV1RgbThreads - 1) / kBilagridBwdV1RgbThreads;
        bilagrid_with_format_width(rgb.f, bilagrid, [&](auto fmt, auto wide) {
            bilagrid_uniform_sample_backward_v1_kernel_rgb<decltype(fmt)::value, decltype(wide)::value><<<blocks, kBilagridBwdV1RgbThreads, 0, stream>>>(
                bilagrid, rgb, v_output,
                v_rgb,
                N, L, H, W, h, w,
                grid_indices
            );
        });
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }
}


void bilagrid_patched_sample_backward_v1(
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

        // int W1 = min(W, (W*w + w0-1)/w0 + 3);
        // int H1 = min(H, (H*h + h0-1)/h0 + 3);
        int W1 = W, H1 = H;

        int num_m_batches = (m+mi_batch_size-1) / mi_batch_size;

        dim3 bounds = {
            (W1*mult_x +block.x-1)/block.x,
            (H1*mult_y +block.y-1)/block.y,
            (N*num_m_batches*L +block.z-1)/block.z
        };
        bilagrid_patched_sample_backward_v1_kernel_bilagrid<<<bounds, block, 0, stream>>>(
            rgb, v_output, v_bilagrid,
            N, L, H, W, m, h, w, h0, w0, offsets, mult_x, mult_y, num_m_batches
        );
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }

    // v_rgb
    {
        int total = N * m * h * w;
        int blocks = (total + kBilagridBwdV1RgbThreads - 1) / kBilagridBwdV1RgbThreads;
        bilagrid_patched_sample_backward_v1_kernel_rgb<<<blocks, kBilagridBwdV1RgbThreads, 0, stream>>>(
            bilagrid, rgb, v_output, v_rgb,
            N, L, H, W, m, h, w, h0, w0, offsets
        );
        CHECK_DEVICE_ERROR(cudaGetLastError());
    }
}


void bilagrid_uniform_sample_backward_v2(
    BilagridReader bilagrid,
    PixelPtr rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    cudaStream_t stream,
    const int* grid_indices
) {
    dim3 block = { 16, 16, 1 };
    dim3 bounds = {
        (w +block.x-1)/block.x,
        (h +block.y-1)/block.y,
        (N +block.z-1)/block.z
    };
    bilagrid_with_format_width(rgb.f, bilagrid, [&](auto fmt, auto wide) {
        bilagrid_uniform_sample_backward_v2_kernel<decltype(fmt)::value, decltype(wide)::value><<<bounds, block, 0, stream>>>(
            bilagrid, rgb, v_output,
            v_bilagrid, v_rgb,
            N, L, H, W, h, w, grid_indices
        );
    });
    CHECK_DEVICE_ERROR(cudaGetLastError());
}


void bilagrid_patched_sample_backward_v2(
    BilagridReader bilagrid,
    const float* rgb,
    const int* offsets,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    cudaStream_t stream
) {
    // dim3 block = { 16, 16, 1 };
    // dim3 bounds = {
    //     (w +block.x-1)/block.x,
    //     (h +block.y-1)/block.y,
    //     (N*m +block.z-1)/block.z
    // };
    unsigned block = 256;
    unsigned bounds = (w*h*N*m +block-1)/block;
    bilagrid_patched_sample_backward_v2_kernel<<<bounds, block, 0, stream>>>(
        bilagrid, rgb, v_output,
        v_bilagrid, v_rgb,
        N, L, H, W, m, h, w, h0, w0, offsets
    );
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
