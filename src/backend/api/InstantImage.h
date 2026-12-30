#pragma once

#include "kernels/loss/PerPixelLoss.cuh"

namespace spirula {
LossValues instant_rgb_bt(BufferView<4> rgb, BufferView<4> ref, BufferView<4> mask,
                          float l1, float l2, float ssim, float* grad, float* map,
                          DensifyLossMapMode mode, float grad_weight = 1.f, int pass = 0);

bool instant_grid_supported();
void instant_grid_compact(uint16_t* grid, float2* bounds, uint8_t* accum, float2* log_bounds,
                          const float* grad, const int* indices, int cameras, int batch, float lr, float tv,
                          float scale, int* applied, int target, bool flush);
void instant_grid_step(float* grid, float* accum, const float* grad, const int* indices,
                       int cameras, int batch, float lr, float tv, float scale,
                       int* applied = nullptr, int target = 1, bool flush = true);
}
