#pragma once

#include <cstdint>

namespace spirula {

// 0 = ignore, 1 = keep, 2 = segment.
inline constexpr uint8_t decode_mask_byte(uint8_t v, bool segment_and_ignore) {
    if (!segment_and_ignore) return v != 0;
    return v >= 251 ? 1 : (v >= 128 ? 2 : 0);
}

}  // namespace spirula
