#pragma once

#include "cluster/store/PathSafety.h"
#include "core/Ascii.h"
#include "core/PortablePath.h"
#include "data/Json.h"

#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace spirula {

// A shard may know every name in the capture but only have its own files.
// Check all spellings, including directory prefixes, without walking the tree.
struct ImageSelection {
    std::set<std::string> names;

    void add(const std::filesystem::path& root, const std::string& name, bool selected) {
        namespace fs = std::filesystem;
        fs::path path;
        if (selected) {
            if (base.empty()) {
                base = cluster::detail::unlinked_root(root);
                source = root;
            } else if (source != root) {
                throw std::invalid_argument("--file-list: images must share one root");
            }
            path = base;
        }
        portable_path::scan(name, true, [&](std::string_view part) {
            const auto end = static_cast<size_t>(part.data() - name.data()) + part.size();
            const bool file = end == name.size();
            auto [it, added] = spelling.try_emplace(ascii_lower(name.substr(0, end)), part, file);
            if (!added && (file || it->second.file || it->second.part != part))
                throw std::invalid_argument("--file-list: duplicate or conflicting name: " + name);
            if (!selected) return;
            path /= fs::u8path(part.begin(), part.end());
            if (it->second.checked) return;
            const auto status = cluster::detail::named_status(path);
            if (file ? !fs::is_regular_file(status) : !fs::is_directory(status))
                throw std::invalid_argument("--file-list: missing or linked image: " + name);
            it->second.checked = true;
        });
        if (selected) names.insert(name);
    }

private:
    struct Entry {
        Entry(std::string_view name, bool leaf) : part(name), file(leaf) {}
        std::string part;
        bool file;
        bool checked = false;
    };
    std::filesystem::path source, base;
    std::map<std::string, Entry> spelling;
};

inline std::set<std::string> selected_images(const std::filesystem::path& root,
                                             const std::string& file) {
    const auto list = json_parse_file(file);
    if (!list.is_array() || list.arr.empty())
        throw std::invalid_argument("--file-list: expected a nonempty JSON array of image names");
    ImageSelection selection;
    for (const auto& item : list.arr) selection.add(root, item.as_string(), true);
    return std::move(selection.names);
}

}  // namespace spirula
