#pragma once

// `--sb-reg` on a spherical-beta lobe's cells (docs/notes/spherical-beta.md).
// Include after namespace SlangPixelWise is populated.

// The gradient at lobe cell `k` of a row, counted from its first
// (SbOptimCells). It couples a lobe's three amplitudes: `value(j)` is the raw
// value `j` cells on from this one.
template<typename Value>
__forceinline__ __device__ float _sb_cell_reg_grad(uint32_t k, float weight, Value value) {
    const int ch = (int)(k % 6u);
    if (ch >= 3) return 0.0f;
    const float3 g = SlangPixelWise::sb_lobe_reg_grad(
        make_float3(value(-ch), value(1 - ch), value(2 - ch)), weight);
    return ch == 0 ? g.x : ch == 1 ? g.y : g.z;
}
