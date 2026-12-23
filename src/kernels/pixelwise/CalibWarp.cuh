#pragma once

// Per-image smooth warp of the ground truth onto the render, absorbing a
// camera's calibration residual (docs/notes/calib-warp.md). The table holds,
// per image, an n x n grid of control points spanning the image corner to
// corner, each D floats: a displacement in milliradians (x fx/1000 -> pixels),
// then with D = 4 a parallax term that is divided by the rendered depth.
// The gradient and Hessian tables are per image of the batch, not per table row.
// calib_warp_aux_forward moves a uint8 mask (nearest, 0 off the image), a depth
// or a normal map (bilinear over valid taps) through the table at its own size;
// cut_by_source keeps a mask inside its unwarped self, for skipped tiles.

#include <core/Tensor.h>

#include <stdexcept>
#include <string>

// Floats of lumped Gauss-Newton Hessian per control point: (A, B, C) of the
// 2x2 pixel-space block, times 1, e, e^2 for the parallax term e = 1/depth.
inline int calib_warp_hess_floats(int D) { return D == 4 ? 9 : 3; }


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void calib_warp_gt_forward(
    const BufferView<4>& gt_rgb, const BufferView<4>& render_rgb,
    const DeviceTensor3D<float>& render_depth, const DeviceTensor3D<float>& render_Ts,
    const DeviceTensor2D<float>& params, const DeviceVector<float4>& intrins,
    const DeviceVector<int32_t>& cam_indices, int grid_n, int D, const BufferView<4>& out_rgb,
    const DeviceTensor3D<uint8_t>& mask
);


void calib_warp_aux_forward(
    const BufferView<4>& src, const DeviceTensor3D<float>& render_depth,
    const DeviceTensor3D<float>& render_Ts, const DeviceTensor2D<float>& params,
    const DeviceVector<float4>& intrins, const DeviceVector<int32_t>& cam_indices,
    int grid_n, int D, int render_H, int render_W, bool cut_by_source,
    const BufferView<4>& out  // src's shape and type
);


void calib_warp_accumulate(
    const BufferView<4>& gt_rgb, const BufferView<4>& render_rgb,
    const DeviceTensor3D<float>& render_depth, const DeviceTensor3D<float>& render_Ts,
    const DeviceTensor3D<float3>& v_render_rgb, float v_scale,
    const DeviceTensor2D<float>& params, const DeviceVector<float4>& intrins,
    const DeviceVector<int32_t>& cam_indices, const DeviceTensor3D<uint8_t>& mask, int grid_n,
    int D, float robust_eps, float f_scale, bool gt_is_warped,
    const DeviceTensor2D<float>& grad, const DeviceTensor2D<float>& hess
);


void calib_warp_update(
    const DeviceTensor2D<float>& params, const DeviceTensor2D<float>& grad,
    const DeviceTensor2D<float>& hess, const DeviceVector<int32_t>& cam_indices,
    const DeviceVector<float4>& intrins, float f_scale, int batch, int grid_n,
    int D, float step, float damping, float smooth, float prior, float max_step
);


void calib_warp_downsample2(const BufferView<4>& in_rgb, const DeviceTensor3D<float3>& out_rgb);
