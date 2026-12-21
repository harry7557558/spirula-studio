#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace exr::detail {

inline int64_t window_extent(int first, int last) {
    return (int64_t)last - first + 1;
}

inline bool window_extents_fit(int64_t data_w, int64_t data_h, int64_t display_w, int64_t display_h) {
    return std::max({data_w, data_h, display_w, display_h}) <= std::numeric_limits<int>::max();
}

struct OffsetTablePlan {
    size_t skip_bytes;
    size_t count;
};

inline std::optional<OffsetTablePlan> plan_offset_table(size_t remaining_bytes, uint64_t count,
                                                       const int64_t* part_counts,
                                                       size_t parts, size_t selected) {
    const size_t capacity = remaining_bytes / sizeof(uint64_t);
    if (count == 0 || count > capacity) return std::nullopt;
    size_t left = capacity - (size_t)count;
    size_t before = 0;
    for (size_t i = 0; i < parts; ++i) {
        if (part_counts[i] <= 0) return std::nullopt;
        const uint64_t n = (uint64_t)part_counts[i];
        if (i == selected) {
            if (n != count) return std::nullopt;
        } else {
            if (n > left) return std::nullopt;
            left -= (size_t)n;
            if (i < selected) before += (size_t)n;
        }
    }
    return OffsetTablePlan{before * sizeof(uint64_t), (size_t)count};
}

inline uint64_t div_ceil(uint64_t n, uint64_t d) {
    return n / d + (n % d != 0);
}

inline std::optional<size_t> tiled_offset_count(size_t remaining_bytes, uint64_t width,
                                               uint64_t height, uint32_t tile_w, uint32_t tile_h,
                                               int level_mode, bool round_up) {
    const size_t capacity = remaining_bytes / sizeof(uint64_t);
    size_t count = 0;
    auto add_level = [&](uint64_t w, uint64_t h) {
        const uint64_t nx = div_ceil(w, tile_w), ny = div_ceil(h, tile_h);
        if (nx > (capacity - count) / ny) return false;
        count += (size_t)(nx * ny);
        return true;
    };
    auto next_size = [round_up](uint64_t n) {
        return std::max(uint64_t{1}, n / 2 + (round_up && n % 2 != 0));
    };

    if (level_mode <= 1) {
        for (;;) {
            if (!add_level(width, height)) return std::nullopt;
            if (level_mode == 0 || (width == 1 && height == 1)) return count;
            width = next_size(width);
            height = next_size(height);
        }
    }
    for (uint64_t h = height;; h = next_size(h)) {
        for (uint64_t w = width;; w = next_size(w)) {
            if (!add_level(w, h)) return std::nullopt;
            if (w == 1) break;
        }
        if (h == 1) return count;
    }
}

}  // namespace exr::detail
