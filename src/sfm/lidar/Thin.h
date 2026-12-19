// Thinning a sweep by its own neighbours rather than by a grid: a point is
// kept when no kept point lies within its spacing, and that spacing grows
// with its range, as the beams' own spacing does. A wall at 2 m and a facade
// at 80 m keep alike shares of their returns. docs/notes/lidar-slam.md.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "sfm/lidar/KdForest.h"

namespace sfm::lidar {

// The spacing at `range`: a share of it, between two bounds (metres).
struct Spacing {
    float share = 0.05f, least = 0.1f, most = 1.0f;
    float at(float range) const { return std::min(most, std::max(least, share * range)); }
};

// Indices of `xyz` ([n, 3]) kept, each `range[i]` from the sensor. Visits the
// points in a fixed scattered order, so the result does not follow scan lines.
inline std::vector<uint32_t> thinByRange(const float* xyz, const float* range, uint32_t n,
                                         const Spacing& s, KdTree& scratch) {
    std::vector<uint32_t> kept;
    if (n == 0) return kept;
    scratch.build(xyz, 0, n);
    std::vector<uint8_t> gone(n, 0);
    // A stride coprime with n visits every index once.
    uint32_t stride = (uint32_t)(n * 0.6180339887) | 1u;
    auto gcd = [](uint32_t a, uint32_t b) {
        while (b) {
            const uint32_t t = a % b;
            a = b;
            b = t;
        }
        return a;
    };
    while (gcd(stride, n) != 1) stride += 2;
    uint32_t i = 0;
    for (uint32_t step = 0; step < n; step++, i = (uint32_t)(((uint64_t)i + stride) % n)) {
        if (gone[i]) continue;
        kept.push_back(i);
        const float r = s.at(range[i]);
        scratch.within(xyz + 3 * (size_t)i, r * r, [&](uint32_t j, float) { gone[j] = 1; });
    }
    std::sort(kept.begin(), kept.end());
    return kept;
}

}  // namespace sfm::lidar
