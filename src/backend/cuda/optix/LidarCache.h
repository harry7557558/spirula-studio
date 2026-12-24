#pragma once

#include <algorithm>
#include <cstdint>

namespace spirula::lidar {
inline constexpr unsigned kSmallRay = 256;
inline constexpr unsigned kLargeRay = 2048;

inline unsigned candidate_stride(uint32_t splats, uint32_t rays) {
    constexpr unsigned budget = (128u << 20) / sizeof(int);
    return std::min({kLargeRay + 1, splats + 1, budget / rays});
}
}
