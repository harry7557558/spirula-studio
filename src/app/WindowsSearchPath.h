#pragma once

#include <filesystem>
#include <string_view>
#include <vector>

namespace spirula {

inline std::vector<std::wstring_view> absolute_windows_path_entries(std::wstring_view path) {
    std::vector<std::wstring_view> entries;
    size_t start = 0;
    bool quoted = false;
    for (size_t i = 0; i <= path.size(); ++i) {
        if (i < path.size() && (path[i] != L';' || quoted)) {
            if (path[i] == L'"') quoted = !quoted;
            continue;
        }
        auto dir = path.substr(start, i - start);
        if (dir.size() >= 2 && dir.front() == L'"' && dir.back() == L'"') {
            dir.remove_prefix(1);
            dir.remove_suffix(1);
        }
        // CreateProcess treats semicolons as separators and does not unquote directories.
        if (dir.find_first_of(L"\";") == dir.npos && std::filesystem::path(dir).is_absolute())
            entries.push_back(dir);
        start = i + 1;
    }
    return entries;
}

}  // namespace spirula
