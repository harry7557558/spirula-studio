#pragma once

// The primitive instantiation a launch takes for a colour basis: rows with
// lobes the run-time one (kDynamicColor), SH-only rows one per degree, capped
// at the warmup degree. Host side; docs/notes/spherical-beta.md.

#include <cstdint>
#include <stdexcept>
#include <string>

#include "core/ColorBasis.h"

// Calls launch(PrimT<degree>{}) and returns what it does.
template<template<int> class PrimT, typename Launch>
inline auto dispatch_color(const ColorBasis& color, uint32_t row_coeffs, Launch&& launch) {
    const ColorSpec spec = color_spec(color, row_coeffs);
    if (color.sb_lobes > 0) {
        if (row_coeffs > (uint32_t)ColorBasis::kMaxCoeffs)
            throw std::runtime_error("a features_sh row of " + std::to_string(row_coeffs) +
                                     " coefficients is wider than the kernels hold");
        return launch(PrimT<kDynamicColor>{});
    }
    switch (spec.sh_degree) {
    case 0: return launch(PrimT<0>{});
    case 1: return launch(PrimT<1>{});
    case 2: return launch(PrimT<2>{});
    case 3: return launch(PrimT<3>{});
    default: return launch(PrimT<4>{});
    }
}
