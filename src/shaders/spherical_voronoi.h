#pragma once

// Spherical Voronoi skybox constants, shared verbatim by
// shaders/spherical_voronoi.slang and the host (core/SphericalVoronoi.h).
// Plain #defines so both preprocessors can read the same file.

// Cells are skipped where they cannot come within e^-14 = 8e-7 of the largest
// term; the cells past it add up to ~3e-6 at most, under the rounding of
// logits as large as tau itself.
#define SV_CULL_LOGIT 14.0f
// tau <= e^12: logits stay small enough that float keeps 1/64 of a unit.
#define SV_MAX_LOG_TAU 12.0f
// One reference logit serves a whole tile when its pixels' maxima span at
// most this: kept logits then lie within 78 of it, and e^-87 is FLT_MIN.
#define SV_FIXED_SPAN 64.0f
#define SV_MAX_CELLS 65536
#define SV_FLOATS_PER_CELL 7
