#pragma once

#include "core/Common.cuh"
#include <core/Tensor.h>


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



float fused_ssim_forward(
    BufferView<4> img1,           // [B, H, W, 3]
    BufferView<4> img2,           // [B, H, W, 3]
    BufferView<4> dm_dmu1,        // [B, H, W, 3] output, or null
    BufferView<4> dm_dsigma1_sq,  // [B, H, W, 3] output, or null
    BufferView<4> dm_dsigma12,    // [B, H, W, 3] output, or null
    BufferView<4> ssim_loss_map,  // [B, H, W, 1] output, or null
    float ssim_loss_map_weight,
    bool inplace,
    bool is_l1
);


void fused_ssim_backward(
    BufferView<4> img1,           // [B, H, W, 3]
    BufferView<4> img2,           // [B, H, W, 3]
    float dL_dmap,
    BufferView<4> dm_dmu1,        // [B, H, W, 3] input, or null
    BufferView<4> dm_dsigma1_sq,  // [B, H, W, 3] input, or null
    BufferView<4> dm_dsigma12,    // [B, H, W, 3] input, or null
    BufferView<4> dL_dimg1,       // [B, H, W, 3] output
    bool inplace
);


const float* ssim_keep_coverage(
    BufferView<4> img1,           // [B, H, W, 3]
    BufferView<4> img2,           // [B, H, W, 3]
    BufferView<4> mask,           // [B, H, W] bool, or null
    float saturation_threshold
);


float fused_ssim_inplace(
    BufferView<4> img1,           // [B, H, W, 3]
    BufferView<4> img2,           // [B, H, W, 3]
    BufferView<4> mask,           // [B, H, W] bool, or null
    float dL_dmap,
    BufferView<4> dL_dimg1,       // [B, H, W, 3] output (accumulated)
    bool return_ssim_val,
    BufferView<4> ssim_loss_map,  // [B, H, W, 1] output, or null
    float ssim_loss_map_weight,
    int ssim_loss_map_mode,
    // Positive: a pixel whose photo `img2` reaches it in any channel drops
    // out, exactly as a masked one does.
    float saturation_threshold,
    // Positive: the blur sigma, in pixels, of blur-tolerant SSIM.
    float blur_tolerance,
    // ssim_keep_coverage of the same images, or null to compute it here.
    const float* clip_keep
);


float fused_ssim_inplace_async(
    BufferView<4> img1,
    BufferView<4> img2,
    BufferView<4> mask,
    float dL_dmap,
    BufferView<4> dL_dimg1,
    BufferView<4> ssim_loss_map,
    float ssim_loss_map_weight,
    int ssim_loss_map_mode,
    float saturation_threshold,
    float blur_tolerance,
    AsyncReadout<float>& readout,
    const float* clip_keep
);


float instant_ssim3_inplace(
    BufferView<4> rgb, BufferView<4> ref, BufferView<4> mask,
    float dL_dmap, BufferView<4> grad, BufferView<4> map,
    float map_weight, int map_mode, float saturation, AsyncReadout<float>* report
);


float fused_scielab_inplace(
    BufferView<4> img1,           // [B, H, W, 3], sRGB-encoded
    BufferView<4> img2,           // [B, H, W, 3]
    BufferView<4> mask,           // [B, H, W] bool, or null
    float dL_dmap,
    BufferView<4> dL_dimg1,       // [B, H, W, 3] output (accumulated)
    bool return_val,
    BufferView<4> loss_map,       // [B, H, W, 1] output (accumulated)
    float loss_map_weight,
    float saturation_threshold
);


float fused_scielab_inplace_async(
    BufferView<4> img1,
    BufferView<4> img2,
    BufferView<4> mask,
    float dL_dmap,
    BufferView<4> dL_dimg1,
    BufferView<4> loss_map,
    float loss_map_weight,
    float saturation_threshold,
    AsyncReadout<float>& readout
);


float fused_flip_inplace(
    BufferView<4> img1,           // [B, H, W, 3], sRGB-encoded
    BufferView<4> img2,           // [B, H, W, 3]
    BufferView<4> mask,           // [B, H, W] bool, or null
    float dL_dmap,
    BufferView<4> dL_dimg1,       // [B, H, W, 3] output (accumulated)
    bool return_val,
    BufferView<4> loss_map,       // [B, H, W, 1] output (accumulated)
    float loss_map_weight,
    bool map_features,
    float saturation_threshold
);


float fused_flip_inplace_async(
    BufferView<4> img1,
    BufferView<4> img2,
    BufferView<4> mask,
    float dL_dmap,
    BufferView<4> dL_dimg1,
    BufferView<4> loss_map,
    float loss_map_weight,
    bool map_features,
    float saturation_threshold,
    AsyncReadout<float>& readout
);
