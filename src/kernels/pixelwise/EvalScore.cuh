#pragma once

// Held-out view scoring on the device (engine/EngineEvalScore.cpp): the colour
// fit's sums and its apply, per-pixel error sums, SSIM, and a view's mask at
// the render's size. Every sum is a float partial per workgroup, which the
// host adds up in double. Images are [H, W, 3]; masks [H, W] bytes, bit 0.

#include <core/Tensor.h>

#include <stdexcept>
#include <string>

constexpr int kEvalScoreBlock = 256;     // threads per workgroup
constexpr int kEvalScorePixels = 4096;   // pixels a summing workgroup covers, 16 a thread
constexpr int kEvalCcSums = 45;          // 35 monomials, then 10 rows times the reference
constexpr int kEvalSsimTile = 16;        // SSIM output tile side

// Workgroups of the summing launches over `pixels` pixels.
inline int64_t eval_score_groups(int64_t pixels) {
    return (pixels + kEvalScorePixels - 1) / kEvalScorePixels;
}
// SSIM tiles of an H x W view.
inline int64_t eval_ssim_tiles(int64_t H, int64_t W) {
    return ((H + kEvalSsimTile - 1) / kEvalSsimTile) * ((W + kEvalSsimTile - 1) / kEvalSsimTile);
}


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void eval_mask_bit0(const DeviceTensor2D<uint8_t>& src, const DeviceTensor2D<uint8_t>& dst,
                    const DeviceVector<float>& counts);


void eval_clamp(const DeviceTensor2D<float3>& rgb);


void eval_cc_sums(const DeviceTensor2D<float3>& cur, const DeviceTensor2D<float3>& img,
                  const BufferView<3>& ref, const DeviceTensor2D<uint8_t>& mask, float lo,
                  float hi, float center,
                  const DeviceTensor3D<float>& partials);


void eval_cc_apply(const DeviceTensor2D<float3>& cur, const DeviceVector<float>& warp,
                   float center);


void eval_diff_sums(const BufferView<3>& ref, const DeviceTensor2D<float3>& pred,
                    const DeviceTensor2D<uint8_t>& mask,
                    const DeviceTensor2D<float>& partials);


void eval_ssim(const BufferView<3>& ref, const DeviceTensor2D<float3>& pred,
               const DeviceTensor2D<uint8_t>& mask,
               const DeviceVector<float>& partials);
