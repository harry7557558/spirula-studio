#pragma once

// Aligning two models of one scene that do not share coordinates: a sparse
// cloud, splat centres or points on a mesh, in any mix. No initial guess.
// docs/notes/cloud-registration.md has the method and its measurements.

#include "core/Similarity.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace spirula {

struct RegisterOptions {
    bool estimate_scale = true;       // false: a rigid move, scale 1
    const std::atomic<bool>* cancel = nullptr;
};

struct RegisterResult {
    Sim3 T;                           // src coordinates into dst's
    bool ok = false;                  // false: none fits, or two fit alike
    // How much of the two surfaces coincides under T, 0..1.
    double overlap = 0.0;
};

// `src` and `dst` are [n, 3]; non-finite points are skipped. Deterministic.
RegisterResult register_clouds(const float* src, int64_t n_src,
                               const float* dst, int64_t n_dst,
                               const RegisterOptions& opt = {});

// [m, 3] points on a triangle mesh, m near `count`. Three quarters go by
// triangle, which follows the detail, and the rest by area, so that a floor of
// two triangles is still there. Face indices must be in range.
std::vector<float> surface_samples(const std::vector<std::array<float, 3>>& vertices,
                                   const std::vector<std::array<int, 3>>& faces, int64_t count);

}  // namespace spirula
