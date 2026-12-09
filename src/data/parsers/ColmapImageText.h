#pragma once

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace spirula {

struct ColmapImageTextRow {
    int32_t image_id, camera_id;
    std::array<double, 4> qvec;
    std::array<double, 3> tvec;
    std::string_view name;
};

inline bool is_colmap_image_text_header(std::string_view line) {
    const size_t first = line.find_first_not_of(" \t\r\n\v\f");
    return first != std::string_view::npos && line[first] != '#';
}

// The backing string ends or has a line break at the end of the view.
inline bool parse_colmap_image_text_row(std::string_view line, ColmapImageTextRow& row) {
    if (!line.empty() && line.back() == '\n') line.remove_suffix(1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty()) return false;
    const char* at = line.data();
    const char* end = at + line.size();
    const auto separator = [](char c) { return std::isspace((unsigned char)c); };
    const auto skip_separator = [&] { while (at < end && separator(*at)) ++at; };
    const auto read = [&](auto& value, auto convert) {
        skip_separator();
        if (at == end) return false;
        char* next;
        value = convert(at, &next);
        if (next == at || next >= end || !separator(*next)) return false;
        at = next;
        return true;
    };
    const auto read_id = [&](int32_t& id) {
        long long value;
        const auto decimal = [](const char* p, char** next) { return std::strtoll(p, next, 10); };
        if (!read(value, decimal) || value < INT32_MIN || value > UINT32_MAX) return false;
        const uint32_t bits = (uint32_t)value;
        std::memcpy(&id, &bits, sizeof id);
        return true;
    };
    if (!read_id(row.image_id)) return false;
    for (auto& q : row.qvec) if (!read(q, std::strtod)) return false;
    for (auto& t : row.tvec) if (!read(t, std::strtod)) return false;
    if (!read_id(row.camera_id)) return false;
    skip_separator();
    row.name = std::string_view(at, (size_t)(end - at));
    return !row.name.empty();
}

}  // namespace spirula
