// The randomized draw's mask test, shared by the appearance chain and the
// skybox backwards, and the skybox's image gradient those rebuild from what
// the chain's backward leaves (kernels/background/SkyboxImageGrad.h).

#pragma once
#include "int8_compat.slang"

// Bit 1 of pixel (x, y)'s nearest texel in image b's mask: the draw leaves
// the base there. As core/Interpolation.cuh's nearest_sample_u8.
[ForceInline]
bool bg_mask_keeps_base(uint* mask, int mask_w, int mask_h, uint b, uint x, uint y,
                        uint W, uint H) {
    float u = (float(x) + 0.5f) * float(mask_w) / float(W) - 0.5f;
    float v = (float(y) + 0.5f) * float(mask_h) / float(H) - 0.5f;
    int mx = max(0, min(mask_w - 1, int(floor(u + 0.5f))));
    int my = max(0, min(mask_h - 1, int(floor(v + 0.5f))));
    uint i = (b * uint(mask_h) + uint(my)) * uint(mask_w) + uint(mx);
    return (u8_load(mask, i) & 2u) != 0u;
}

// T * v_render at flat pixel `pix` of image b, zero where the draw covered
// the skybox.
[ForceInline]
float3 skybox_image_grad(float* v_render, float* transmittance, bool draw, bool masked,
                         uint* mask, int mask_w, int mask_h, uint b, uint x, uint y,
                         uint W, uint H, uint pix) {
    if (draw && !(masked && bg_mask_keeps_base(mask, mask_w, mask_h, b, x, y, W, H)))
        return float3(0.0f);
    float t = transmittance[pix];
    return float3(t * v_render[3 * pix], t * v_render[3 * pix + 1], t * v_render[3 * pix + 2]);
}
