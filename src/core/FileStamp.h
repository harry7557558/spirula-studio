#pragma once

// A file's size and modification time as text: tells a file rewritten in
// place without reading its bytes. Empty when the file cannot be stat'ed.

#include <filesystem>
#include <string>

namespace spirula {

inline std::string size_time_stamp(const std::filesystem::path& file) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec) return {};
    const auto time = std::filesystem::last_write_time(file, ec);
    if (ec) return {};
    return std::to_string(size) + ":" + std::to_string((long long)time.time_since_epoch().count());
}

}  // namespace spirula
