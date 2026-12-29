#pragma once

#include "data/StreamInput.h"

#include <algorithm>
#include <filesystem>
#include <string_view>
#include <system_error>

namespace image_discovery {

// Marks a `<name>_<digits>` folder of downscaled copies (data/DownscaleCache.h)
// so discovery never takes them for photographs.
inline constexpr const char* kDownscaleMarker = ".spirula-downscaled";

inline bool downscale_folder(const std::filesystem::path& dir) {
    const auto name = dir.filename().native();
    const size_t cut = name.rfind('_');
    if (cut == name.npos || cut == 0 || cut + 1 == name.size()) return false;
    for (size_t k = cut + 1; k < name.size(); ++k)
        if (name[k] < '0' || name[k] > '9') return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / kDownscaleMarker, ec);
}

// Whether `path` is inside, or is, such a folder.
inline bool generated_cache(const std::filesystem::path& path) {
    std::filesystem::path at;
    for (const auto& part : path) {
        at /= part;
        if (downscale_folder(at)) return true;
    }
    return false;
}

inline bool skip_cache(std::filesystem::recursive_directory_iterator& it) {
    if (!generated_cache(it->path())) return false;
    it.disable_recursion_pending();
    return true;
}

inline bool is_hidden(const std::filesystem::path& path) {
    const auto name = path.filename().native();
    return !name.empty() && name[0] == '.' &&
           !(name.size() == 1 || (name.size() == 2 && name[1] == '.'));
}

inline bool skip_hidden(std::filesystem::recursive_directory_iterator& it) {
    if (!is_hidden(it->path())) return false;
    it.disable_recursion_pending();
    return true;
}

inline constexpr std::string_view kCombinedMasks = "masks_combined";

// `base`, or `base`_<n>.
template <class Char>
inline bool numbered_name(std::basic_string_view<Char> name, std::string_view base) {
    if (name.size() < base.size() || !std::equal(base.begin(), base.end(), name.begin()))
        return false;
    name.remove_prefix(base.size());
    return name.empty() || (name.size() > 1 && name.front() == '_' &&
        std::all_of(name.begin() + 1, name.end(), [](Char c) { return c >= '0' && c <= '9'; }));
}

inline bool combined_masks_name(std::string_view name) {
    return numbered_name(name, kCombinedMasks);
}

inline bool combined_masks_path(const std::filesystem::path& path) {
    return numbered_name(std::basic_string_view<std::filesystem::path::value_type>(
        path.filename().native()), kCombinedMasks);
}

// A folder an earlier result was moved to (core/SetAside.h).
inline bool previous_result_path(const std::filesystem::path& path) {
    const auto file = path.filename();
    const std::basic_string_view<std::filesystem::path::value_type> name(file.native());
    for (const char* base : {"images_previous", "masks_previous", "depths_previous",
                             "normals_previous", "models_previous"})
        if (numbered_name(name, base)) return true;
    return false;
}

inline bool ignored_name(const std::filesystem::path& name) {
    return name == "masks" || combined_masks_path(name) || previous_result_path(name);
}

// Manifest listings already exclude hidden files and marked downscale caches.
inline bool ignored_relative(const std::filesystem::path& relative) {
    for (const auto& part : relative)
        if (ignored_name(part)) return true;
    return false;
}

inline bool skip_ignored(std::filesystem::recursive_directory_iterator& it) {
    return skip_cache(it) || skip_hidden(it);
}

template <class IsImage>
bool holds_images_outside(const std::filesystem::path& root,
                          const std::filesystem::path& nested, IsImage is_image) {
    namespace fs = std::filesystem;
    if (const auto* input = spirula::stream_input::active()) {
        if (const auto type = input->type(root)) {
            if (*type != fs::file_type::directory) return false;
            const auto base = fs::absolute(root).lexically_normal();
            const auto excluded = fs::absolute(nested).lexically_normal();
            for (const auto& path : input->list(base, true)) {
                const auto rel = path.lexically_relative(excluded);
                if (!rel.empty() && *rel.begin() != "..") continue;
                if (!ignored_relative(path.lexically_relative(base)) && is_image(path)) return true;
            }
            return false;
        }
    }
    std::error_code walk, ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::follow_directory_symlink, walk), end;
         !walk && it != end; it.increment(walk)) {
        if (skip_ignored(it)) continue;
        if (it->is_directory(ec)) {
            if (fs::equivalent(it->path(), nested, ec)) it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec) && is_image(it->path())) return true;
    }
    return false;
}

}  // namespace image_discovery
