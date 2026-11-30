#pragma once

// A skybox's image gradient, rebuilt where the appearance chain's backward
// leaves it rather than stored: that backward rewrites v_render to
// dL/d(pre-blend render), and the blend makes the skybox's gradient
// T * v_render, zero where the randomized draw covered it.

#include <cstdint>

struct SkyboxImageGrad {
    const float* v_render = nullptr;       // [B, H, W, 3]
    const float* transmittance = nullptr;  // [B, H, W]
    int draw = 0;                          // the randomized draw is on
    const uint8_t* draw_mask = nullptr;    // [B, mask_h, mask_w]; bit 1 keeps the skybox
    int mask_h = 0, mask_w = 0;
};

#ifdef __CUDACC__
#include "core/Interpolation.cuh"

// At pixel (x, y) of image b, flat index `pix`; as kernels/pixelwise/AppearanceChain.cu.
__device__ __forceinline__ float3 skybox_image_grad(const SkyboxImageGrad& g, int b, int x,
                                                    int y, int W, int H, int64_t pix) {
    if (g.draw && !(g.draw_mask && (nearest_sample_u8(g.draw_mask, b, x, y, W, H, g.mask_w,
                                                      g.mask_h) & 2)))
        return make_float3(0.0f, 0.0f, 0.0f);
    const float t = g.transmittance[pix];
    const float* v = g.v_render + 3 * pix;
    return make_float3(t * v[0], t * v[1], t * v[2]);
}
#endif
