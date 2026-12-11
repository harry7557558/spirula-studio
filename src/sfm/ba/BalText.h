#pragma once

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace sfm::bal {

struct Observation {
    uint32_t camera, point;
    double x, y;
};

inline bool space(char c) {
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

inline bool readUint(const char*& text, uint32_t& value) {
    char* end;
    const auto parsed = std::strtoll(text, &end, 10);
    if (end == text || (*end && !space(*end)) || parsed < 0 || parsed > UINT32_MAX) return false;
    value = static_cast<uint32_t>(parsed);
    text = end;
    return true;
}

inline bool readDouble(const char*& text, double& value) {
    char* end;
    errno = 0;
    const double parsed = std::strtod(text, &end);
    if (errno == ERANGE && parsed == 0) return false;
    if (end == text || (*end && !space(*end)) || !std::isfinite(parsed)) return false;
    value = parsed;
    text = end;
    return true;
}

inline bool readObservation(const char*& text, uint32_t cameras, uint32_t points,
                            Observation& obs) {
    return readUint(text, obs.camera) && obs.camera < cameras &&
           readUint(text, obs.point) && obs.point < points &&
           readDouble(text, obs.x) && readDouble(text, obs.y);
}

}  // namespace sfm::bal
