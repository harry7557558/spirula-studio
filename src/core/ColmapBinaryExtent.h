#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>

namespace spirula::colmap_binary {

// COLMAP wire sizes, without in-memory struct padding.
inline constexpr uint64_t kCameraMinBytes = 2 * sizeof(uint32_t) + 2 * sizeof(uint64_t) + 2 * sizeof(double);
inline constexpr uint64_t kImageMinBytes = 2 * sizeof(uint32_t) + 7 * sizeof(double) + 1 + sizeof(uint64_t);
inline constexpr uint64_t kPointMinBytes = 2 * sizeof(uint64_t) + 4 * sizeof(double) + 3;
inline constexpr uint64_t kObservationBytes = 2 * sizeof(double) + sizeof(uint64_t);
inline constexpr uint64_t kTrackEntryBytes = 2 * sizeof(uint32_t);

class ByteBudget {
    std::string path_;
    uint64_t remaining_;

public:
    ByteBudget(const std::string& path, uint64_t bytes) : path_(path), remaining_(bytes) {}

    uint64_t remaining() const { return remaining_; }

    [[noreturn]] void truncated() const {
        throw std::runtime_error("truncated COLMAP file " + path_);
    }

    uint64_t require(uint64_t count, uint64_t width = 1, uint64_t tail = 0) const {
        if (tail > remaining_ || count > (remaining_ - tail) / width) truncated();
        return count * width;
    }

    uint64_t take(uint64_t count, uint64_t width = 1, uint64_t tail = 0) {
        const uint64_t bytes = require(count, width, tail);
        remaining_ -= bytes;
        return bytes;
    }

    template<class Allocate>
    void allocate(uint64_t count, uint64_t width, uint64_t tail, Allocate allocation) const {
        require(count, width, tail);
        allocation(count);
    }

    template<class Advance>
    void skip(uint64_t count, uint64_t width, uint64_t tail, Advance advance) {
        advance(take(count, width, tail));
    }
};

} // namespace spirula::colmap_binary
