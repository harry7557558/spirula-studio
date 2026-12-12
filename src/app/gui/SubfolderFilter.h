#pragma once

// Subfolder inclusion/exclusion filter for photo-folder inputs.

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace gui {

struct SubfolderFilter {
    bool include_subfolders = true;
    std::vector<std::string> excluded;

    bool unrestricted() const { return include_subfolders && excluded.empty(); }

    bool allows(const std::string& rel_dir) const {
        if (rel_dir.empty() || rel_dir == ".") return true;
        if (!include_subfolders) return false;
        return std::find(excluded.begin(), excluded.end(), rel_dir) == excluded.end();
    }

    std::string key() const {
        if (unrestricted()) return {};
        std::string k = include_subfolders ? "1:" : "0:";
        std::vector<std::string> s = excluded;
        std::sort(s.begin(), s.end());
        for (const std::string& d : s) k += d + '\n';
        return k;
    }

    bool operator==(const SubfolderFilter& o) const {
        if (include_subfolders != o.include_subfolders) return false;
        return excluded == o.excluded;
    }
    bool operator!=(const SubfolderFilter& o) const { return !(*this == o); }
};

inline std::string rel_folder(const std::filesystem::path& file,
                              const std::filesystem::path& root) {
    std::filesystem::path r = root;
    while (!r.empty() && r.filename().empty() && r != r.root_path())
        r = r.parent_path();
    const std::filesystem::path rel = file.lexically_relative(r);
    if (rel.empty() || *rel.begin() == "..") return {};
    std::string s = rel.parent_path().generic_string();
    return s == "." ? std::string() : s;
}

}  // namespace gui
