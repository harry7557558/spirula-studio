#include "core/ExrOffsetTable.h"

#include <cstdio>
#include <limits>

int main() {
    const int64_t parts[] = {2, 3, 1};
    struct Case {
        const char* name;
        size_t remaining;
        uint64_t count;
        size_t parts;
        bool fits;
        size_t skip_bytes;
    };
    const Case cases[] = {
        {"exact-fit scanline", 16, 2, 0, true, 0},
        {"unbacked scanline count", 15, 2, 0, false, 0},
        {"exact-fit multipart", 48, 3, 3, true, 16},
        {"unbacked trailing part", 47, 3, 3, false, 0},
        {"unbacked preceding part", 32, 3, 3, false, 0},
        {"multipart shape mismatch", 48, 2, 3, false, 0},
    };
    int failures = 0;
    for (const auto& c : cases) {
        const auto plan = exr::detail::plan_offset_table(c.remaining, c.count, parts, c.parts, 1);
        const bool pass = c.fits ? plan && plan->skip_bytes == c.skip_bytes && plan->count == c.count
                                 : !plan;
        std::printf("%s: %s\n", pass ? "PASS" : "FAIL", c.name);
        failures += !pass;
    }

    struct TileCase {
        const char* name;
        int mode;
        bool round_up;
        size_t count;
    };
    const TileCase tiles[] = {
        {"one-level tiled table", 0, false, 6},
        {"round-down mipmap table", 1, false, 9},
        {"round-up mipmap table", 1, true, 11},
        {"round-down ripmap table", 2, false, 24},
        {"round-up ripmap table", 2, true, 40},
    };
    for (const auto& c : tiles) {
        const size_t bytes = c.count * 8;
        const auto exact = exr::detail::tiled_offset_count(bytes, 9, 5, 4, 3, c.mode, c.round_up);
        const auto short_table =
            exr::detail::tiled_offset_count(bytes - 1, 9, 5, 4, 3, c.mode, c.round_up);
        const bool pass = exact && *exact == c.count && !short_table;
        std::printf("%s: %s\n", pass ? "PASS" : "FAIL", c.name);
        failures += !pass;
    }

    const int first = std::numeric_limits<int>::min() / 2;
    const int last = std::numeric_limits<int>::max() / 2;
    const int64_t exact = exr::detail::window_extent(first, last - 1);
    const int64_t beyond = exr::detail::window_extent(first, last);
    const bool exact_width = exr::detail::window_extents_fit(exact, 2, 3, 2);
    const bool beyond_width = !exr::detail::window_extents_fit(beyond, 2, 3, 2);
    const bool beyond_height = !exr::detail::window_extents_fit(3, beyond, 3, 2);
    std::printf("representable data width with small display: %s\n", exact_width ? "PASS" : "FAIL");
    std::printf("unrepresentable data width with small display: %s\n", beyond_width ? "PASS" : "FAIL");
    std::printf("unrepresentable data height with small display: %s\n", beyond_height ? "PASS" : "FAIL");
    failures += !exact_width + !beyond_width + !beyond_height;
    return failures != 0;
}
