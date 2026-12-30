#pragma once

// What one row of features_sh holds: the SH bands past the DC, then
// spherical-beta lobes, each two float3 -- (r, g, b) raw amplitude, then
// (theta, phi, beta). The model, its PLY layout and rotation are in
// docs/notes/spherical-beta.md.

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>

struct ColorBasis {
    // A launch evaluates `sh_degree` bands of the stored ones, which can be
    // more during the SH warmup; the lobes always sit at the row's end.
    int sh_degree = 0;
    int sb_lobes = 0;
    // Lobes a launch evaluates, the row's first ones; not part of its layout.
    int sb_active = kMaxSbLobes;

    // Bound by the kernels' register arrays (proj_bwd_common.slang,
    // primitives/PrimitiveBase3DGS.cuh).
    static constexpr int kMaxShDegree = 4;
    static constexpr int kMaxSbLobes = 8;
    static constexpr int kSbCoeffsPerLobe = 2;

    static constexpr int sh_coeffs_of(int degree) { return degree * (degree + 2); }
    static constexpr int kMaxCoeffs =
        kMaxShDegree * (kMaxShDegree + 2) + kSbCoeffsPerLobe * kMaxSbLobes;
    constexpr int sh_coeffs() const { return sh_coeffs_of(sh_degree); }
    constexpr int sb_coeffs() const { return kSbCoeffsPerLobe * sb_lobes; }
    constexpr int coeffs() const { return sh_coeffs() + sb_coeffs(); }

    constexpr bool operator==(const ColorBasis& o) const {
        return sh_degree == o.sh_degree && sb_lobes == o.sb_lobes;
    }
    constexpr bool operator!=(const ColorBasis& o) const { return !(*this == o); }
};

// The lobes of a features_sh row for the per-cell optimizers: every row's
// cells from `first_cell` on step at `lr`, with no colour trust region and
// `reg` (--sb-reg) on the amplitudes only. first_cell < 0: the rows have none.
struct SbOptimCells {
    int32_t first_cell = -1;
    float lr = 0.0f;
    float reg = 0.0f;

    // sb_reg_grad's weight, per RGB amplitude as --sh-reg's.
    float reg_weight(int64_t num_splats) const {
        return first_cell < 0 ? 0.0f : 2.0f * reg / (float)(3 * num_splats);
    }

    // The first lobe cell of rows `stride` cells wide; UINT32_MAX, which no
    // cell reaches, when they hold none.
    uint32_t first_in(int64_t stride) const {
        if (first_cell < 0) return 0xffffffffu;
        if (first_cell > stride ||
            (stride - first_cell) % (3 * ColorBasis::kSbCoeffsPerLobe) != 0)
            throw std::runtime_error(
                "optimizer: spherical-beta cells " + std::to_string(first_cell) +
                ".." + std::to_string(stride) + " are not whole lobes");
        return (uint32_t)first_cell;
    }
};

// What a launch evaluates on rows of `row_coeffs` float3: the bands `color`
// asks for, capped at those the row stores (the SH warmup), and its active
// lobes from float3 coefficient sb_base on.
struct ColorSpec {
    uint32_t sh_degree = 0, sb_lobes = 0, sb_base = 0;
};

inline ColorSpec color_spec(const ColorBasis& color, int64_t row_coeffs) {
    if (color.sb_lobes < 0 || color.sb_lobes > ColorBasis::kMaxSbLobes)
        throw std::runtime_error(
            "spherical beta: " + std::to_string(color.sb_lobes) +
            " lobes is outside 0.." +
            std::to_string(ColorBasis::kMaxSbLobes));
    const int64_t sh_row = row_coeffs - 2 * (int64_t)color.sb_lobes;
    if (sh_row < 0)
        throw std::runtime_error(
            "spherical beta: a features_sh row of " +
            std::to_string(row_coeffs) + " coefficients cannot hold " +
            std::to_string(color.sb_lobes) + " lobes");
    int stored = 0;
    while (stored < ColorBasis::kMaxShDegree &&
           ColorBasis::sh_coeffs_of(stored + 1) <= sh_row)
        stored++;
    return {(uint32_t)std::max(0, std::min(stored, color.sh_degree)),
            (uint32_t)std::max(0, std::min(color.sb_lobes, color.sb_active)),
            (uint32_t)sh_row};
}

// The SH-degree argument of the CUDA primitives that read their basis from a
// ColorSpec at run time: every row with lobes takes it, SH-only rows keep a
// kernel per degree (primitives/PrimitiveBase3DGS.cuh).
constexpr int kDynamicColor = -1;
