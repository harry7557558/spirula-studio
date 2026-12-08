#pragma once

// How splat_bridge.cpp hands decoded rows to viewer.cpp's packed splat store,
// which then reads the same as a parsed PLY.

#include <cstdint>
#include <string_view>

namespace ssv {

// A primitive tag as the page's select numbers it: 0 3DGS, 1 mip, 3 2DGS.
inline int primitive_code(std::string_view tag) { return tag == "mip" ? 1 : tag == "2dgs" ? 3 : 0; }

// Replaces the loaded model with n splats of `sh_degree` (0..4).
void splat_begin(uint64_t n, int sh_degree, int primitive, bool y_up);
// Row i as a PLY holds it: quat (w, x, y, z), log scales, logit opacity,
// rest SH [coeff][channel] for the degree splat_begin was given.
void splat_put(uint64_t i, const float* mean, const float* quat, const float* log_scale, float opacity,
               const float* dc, const float* rest);
// Morton-reorders the rows and makes them the loaded model.
void splat_end();
void splat_abandon();

}  // namespace ssv
