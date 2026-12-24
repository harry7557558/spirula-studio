#pragma once

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace spirula::cloud {

struct LasLayout {
    uint64_t offset = 0, count = 0;
    uint32_t record = 0;
    int format = 0;
    double scale[3] = {}, shift[3] = {};

    template<class T> static T get(const uint8_t* p) {
        T value;
        std::memcpy(&value, p, sizeof value);
        return value;
    }

    void parse(const uint8_t* h, size_t bytes, const std::string& path) {
        if (bytes < 227 || std::memcmp(h, "LASF", 4) != 0)
            throw std::runtime_error(path + ": not a LAS file");
        offset = get<uint32_t>(h + 96);
        if (h[104] & 0xC0) throw std::runtime_error(path + ": decompress LAZ to LAS first");
        format = h[104] & 0x3F;
        record = get<uint16_t>(h + 105);
        count = get<uint32_t>(h + 107);
        if (h[25] >= 4 && bytes >= 255) {
            const uint64_t n = get<uint64_t>(h + 247);
            if (n) count = n;
        }
        static constexpr int sizes[] = {20, 28, 26, 34, 57, 63, 30, 36, 38, 59, 67};
        if (format > 10 || (int)record < sizes[format])
            throw std::runtime_error(path + ": invalid LAS point format " + std::to_string(format));
        for (int a = 0; a < 3; a++) {
            scale[a] = get<double>(h + 131 + 8 * a);
            shift[a] = get<double>(h + 155 + 8 * a);
        }
    }
};

}  // namespace spirula::cloud
