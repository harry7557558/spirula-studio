#pragma once

// Moves an earlier result out of the way of a new one instead of writing over it.

#include <filesystem>
#include <string>

namespace spirula {

// `path`_previous, then _previous_2, ...: the first that is free.
inline std::filesystem::path next_previous_path(std::filesystem::path path) {
    if (!path.has_filename()) path = path.parent_path();
    std::filesystem::path to = path;
    to += "_previous";
    for (int n = 2; std::filesystem::exists(std::filesystem::symlink_status(to)); n++) {
        to = path;
        to += "_previous_" + std::to_string(n);
    }
    return to;
}

// Renames `path` unless it is absent or an empty folder, and returns the new
// name (empty when nothing moved). Throws when the rename fails.
inline std::filesystem::path set_aside(std::filesystem::path path) {
    namespace fs = std::filesystem;
    if (!path.has_filename()) path = path.parent_path();
    const fs::file_status st = fs::symlink_status(path);
    if (!fs::exists(st) || (fs::is_directory(st) && fs::is_empty(path))) return {};
    const fs::path to = next_previous_path(path);
    fs::rename(path, to);
    return to;
}

}  // namespace spirula
