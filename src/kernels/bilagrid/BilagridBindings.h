#pragma once

// The bilagrid launchers ported from fused-bilagrid/fused_bilagrid/bindings.h,
// on raw pointers into caller-allocated buffers; each backend defines them.

#include <cstdint>

#include "core/PixelFormat.h"
#include "core/Tensor.h"
#include "kernels/bilagrid/BilagridReader.cuh"


// ============================================================================
// Raw launchers (operate on float* / int* pointers).
// ============================================================================

void bilagrid_sample_forward(
    BilagridReader bilagrid,
    const float* coords,
    const float* rgb,
    float* output,
    int N, int L, int H, int W,
    int m, int h, int w,
    backend::Stream stream
);

void bilagrid_sample_backward(
    BilagridReader bilagrid,
    const float* coords,
    const float* rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_coords,
    float* v_rgb,
    int N, int L, int H, int W,
    int m, int h, int w,
    backend::Stream stream
);

void bilagrid_uniform_sample_forward(
    BilagridReader bilagrid,
    PixelPtr rgb,
    PixelOut output,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_patched_sample_forward(
    BilagridReader bilagrid,
    const float* rgb,
    const int* offsets,
    float* output,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    backend::Stream stream
);

void bilagrid_uniform_sample_backward_v1(
    BilagridReader bilagrid,
    PixelPtr rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    const int target_tile_size,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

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
    backend::Stream stream
);

void bilagrid_uniform_sample_backward_v2(
    BilagridReader bilagrid,
    PixelPtr rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_patched_sample_backward_v2(
    BilagridReader bilagrid,
    const float* rgb,
    const int* offsets,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    backend::Stream stream
);

void bilagrid_ppisp_sample_forward(
    BilagridReader bilagrid,
    const float* coords,
    const float* rgb,
    float* output,
    int N, int L, int H, int W,
    int m, int h, int w,
    backend::Stream stream
);

void bilagrid_ppisp_sample_backward(
    BilagridReader bilagrid,
    const float* coords,
    const float* rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_coords,
    float* v_rgb,
    int N, int L, int H, int W,
    int m, int h, int w,
    backend::Stream stream
);

void bilagrid_ppisp_packed_sample_forward(
    BilagridReader bilagrid,
    const int64_t* image_indices,
    const float* coords,
    const float* rgb,
    float* output,
    int N, int L, int H, int W,
    int nnz,
    backend::Stream stream
);

void bilagrid_ppisp_packed_sample_backward(
    BilagridReader bilagrid,
    const int64_t* image_indices,
    const float* coords,
    const float* rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_coords,
    float* v_rgb,
    int N, int L, int H, int W,
    int nnz,
    backend::Stream stream
);

void bilagrid_ppisp_uniform_sample_forward(
    BilagridReader bilagrid,
    PixelPtr rgb,
    PixelOut output,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_ppisp_patched_sample_forward(
    BilagridReader bilagrid,
    const float* rgb,
    const int* offsets,
    float* output,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    backend::Stream stream
);

void bilagrid_ppisp_uniform_sample_backward_v1(
    BilagridReader bilagrid,
    PixelPtr rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    const int target_tile_size,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

// v2 = thread-per-pixel SCATTER alternative to the v1 gather (see
// BilagridBackwardSelection.md). Fuses grid- and image-gradient into one pass;
// v_rgb == nullptr skips the image-gradient write (GT-side depth/normal use).
void bilagrid_ppisp_uniform_sample_backward_v2(
    BilagridReader bilagrid,
    PixelPtr rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_ppisp_patched_sample_backward_v1(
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
    backend::Stream stream
);

void bilagrid_loglinear_uniform_sample_forward(
    BilagridReader bilagrid,
    PixelPtr rgb,
    PixelOut output,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_loglinear_patched_sample_forward(
    BilagridReader bilagrid,
    const float* rgb,
    const int* offsets,
    float* output,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    backend::Stream stream
);

void bilagrid_loglinear_uniform_sample_backward_v1(
    BilagridReader bilagrid,
    PixelPtr rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    const int target_tile_size,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

// v2 = thread-per-pixel scatter (fused grid + image grad). See
// BilagridBackwardSelection.md.
void bilagrid_loglinear_uniform_sample_backward_v2(
    BilagridReader bilagrid,
    PixelPtr rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_loglinear_patched_sample_backward_v1(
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
    backend::Stream stream
);

void bilagrid_depth_uniform_sample_forward(
    BilagridReader bilagrid,
    const float* depth,
    const float* scalars,
    float* output,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_depth_patched_sample_forward(
    BilagridReader bilagrid,
    const float* depth,
    const float* scalars,
    const int* offsets,
    float* output,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    backend::Stream stream
);

void bilagrid_depth_uniform_sample_backward_v1(
    BilagridReader bilagrid,
    const float* depth,
    const float* scalars,
    const float* v_output,
    float* v_bilagrid,
    float* v_depth,
    int N, int L, int H, int W,
    int h, int w,
    const int target_tile_size,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_depth_patched_sample_backward_v1(
    BilagridReader bilagrid,
    const float* depth,
    const float* scalars,
    const int* offsets,
    const float* v_output,
    float* v_bilagrid,
    float* v_depth,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    const int target_tile_size,
    const int mi_batch_size,
    backend::Stream stream
);

// v2 = thread-per-pixel scatter (grid-grad only; depth grids are GT-side so
// there is no input gradient). See BilagridBackwardSelection.md.
void bilagrid_depth_uniform_sample_backward_v2(
    BilagridReader bilagrid,
    const float* depth,
    const float* scalars,
    const float* v_output,
    float* v_bilagrid,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_normal_uniform_sample_forward(
    BilagridReader bilagrid,
    const float* rgb,
    float* output,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void bilagrid_normal_patched_sample_forward(
    BilagridReader bilagrid,
    const float* rgb,
    const int* offsets,
    float* output,
    int N, int L, int H, int W,
    int m, int h, int w, int h0, int w0,
    backend::Stream stream
);

void bilagrid_normal_uniform_sample_backward_v1(
    BilagridReader bilagrid,
    const float* rgb,
    const float* v_output,
    float* v_bilagrid,
    float* v_rgb,
    int N, int L, int H, int W,
    int h, int w,
    const int target_tile_size,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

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
    backend::Stream stream
);

// v2 = thread-per-pixel scatter (grid-grad only; normal grids are GT-side).
void bilagrid_normal_uniform_sample_backward_v2(
    BilagridReader bilagrid,
    const float* rgb,
    const float* v_output,
    float* v_bilagrid,
    int N, int L, int H, int W,
    int h, int w,
    backend::Stream stream,
    const int* grid_indices = nullptr
);

void tv_loss_forward(
    BilagridReader bilagrid,
    float* tv_loss,
    int N, int C, int L, int H, int W,
    backend::Stream stream
);

void tv_loss_backward(
    BilagridReader bilagrid,
    const float v_tv_loss,
    float* v_bilagrid,
    int N, int C, int L, int H, int W, bool inplace,
    backend::Stream stream
);

void channel_mean_forward(
    BilagridReader bilagrid,
    float* channel_mean,
    int N, int C, int L, int H, int W,
    backend::Stream stream
);

void channel_mean_backward(
    BilagridReader bilagrid,
    const float* v_channel_mean,
    float* v_bilagrid,
    int N, int C, int L, int H, int W, bool inplace,
    backend::Stream stream
);


// One median per image of a [B, H, W] depth map into output[b], or one over
// the whole batch into output[0] when `patched`.
void compute_depth_scalars(const DeviceTensor3D<float>& depth, bool patched,
                           const DeviceVector<float>& output);
