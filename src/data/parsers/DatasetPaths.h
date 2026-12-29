#pragma once

#include "data/StreamInput.h"

#include <algorithm>

namespace dsparse::paths {

namespace fs = std::filesystem;

// A candidate can be a directory or lack its final extension. Reject escapes
// before joining/probing; only reference() authorizes the selected file.
inline fs::path candidate(const fs::path& base, const std::string& name) {
    if (!spirula::stream_input::active()) return base / name;
    if ((!name.empty() && (name.front() == '/' || name.front() == '\\')) ||
        name.find(':') != name.npos || name.find('\0') != name.npos)
        throw std::invalid_argument("dataset path must be relative: " + name);
    std::string relative = name;
    std::replace(relative.begin(), relative.end(), '\\', '/');
    const auto path = fs::u8path(relative);
    for (const auto& part : path)
        if (part == "..") throw std::invalid_argument("dataset path contains '..': " + name);
    auto joined = (base / path).lexically_normal();
    if (!joined.has_filename()) joined = joined.parent_path();
    return joined;
}

inline fs::path reference(const fs::path& base, const std::string& name) {
    if (const auto* input = spirula::stream_input::active()) return input->reference(base, name);
    return base / name;
}

inline bool regular(const fs::path& file) {
    if (const auto* input = spirula::stream_input::active())
        return input->type(file) == fs::file_type::regular;
    return fs::is_regular_file(file);
}

inline bool directory(const fs::path& path) {
    if (const auto* input = spirula::stream_input::active())
        return input->type(path) == fs::file_type::directory;
    return fs::is_directory(path);
}

}  // namespace dsparse::paths
