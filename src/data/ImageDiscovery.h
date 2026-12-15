#pragma once

#include <filesystem>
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

inline bool skip_ignored(std::filesystem::recursive_directory_iterator& it) {
    return skip_cache(it) || skip_hidden(it);
}

template <class IsImage>
bool holds_images_outside(const std::filesystem::path& root,
                          const std::filesystem::path& nested, IsImage is_image) {
    namespace fs = std::filesystem;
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
