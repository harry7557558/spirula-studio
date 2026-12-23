#pragma once

// How the per-cell optimizers treat the lobe cells of a features_sh row
// (core/ColorBasis.h, SbOptimCells): their own rate, no colour trust region,
// and `--sb-reg` on the amplitudes only.

#include "shaders/spherical_beta.slang"

static const uint kSbNoLobes = 0xffffffffu;

// `--sb-reg` couples a lobe's three amplitudes, so a cell reads its siblings.
// They may have taken this step already: off by one learning-rate step.
#define SB_CELL_REG_GRAD(k, value, idx, weight)                              \
    ((k) % 6 < 3 ? sb_reg_grad(float3(value((idx) - (k) % 6),                \
                                      value((idx) - (k) % 6 + 1),            \
                                      value((idx) - (k) % 6 + 2)),           \
                               weight)[(k) % 6]                              \
                 : 0.0f)
