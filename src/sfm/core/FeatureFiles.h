#pragma once

#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>

namespace sfm {

inline constexpr char kFeatureMagic[] = "VKFT";

inline bool hasFeatureMagic(const std::filesystem::path& path, bool strict = false) {
    std::ifstream file(path, std::ios::binary);
    char magic[sizeof kFeatureMagic - 1];
    file.read(magic, sizeof magic);
    if (strict && (!file.is_open() || file.bad()))
        throw std::filesystem::filesystem_error("read feature header", path,
                                                 std::make_error_code(std::errc::io_error));
    return file && std::memcmp(magic, kFeatureMagic, sizeof magic) == 0;
}

inline bool isStoredFeature(const std::filesystem::directory_entry& entry, bool strict = false) {
    if (entry.path().extension() != ".bin") return false;
    std::error_code ec;
    const auto status = strict ? entry.symlink_status() : entry.symlink_status(ec);
    return std::filesystem::is_regular_file(status) && hasFeatureMagic(entry.path(), strict);
}

inline bool canWriteFeatureFile(const std::filesystem::path& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::file_status status = fs::symlink_status(path, ec);
    if (status.type() == fs::file_type::not_found)
        return !ec || ec == std::errc::no_such_file_or_directory;
    return fs::is_regular_file(status) && hasFeatureMagic(path);
}

inline bool isFeatureDirectoryLink(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    const auto status = fs::symlink_status(dir);
#ifdef _MSVC_STL_VERSION
    if (status.type() == fs::file_type::junction) return true;
#endif
    return fs::is_symlink(status);
}

inline void sweepStaleFeatures(const std::filesystem::path& dir,
                               const std::set<std::filesystem::path>& live = {}) {
    namespace fs = std::filesystem;
    if (!fs::exists(dir)) return;
    std::vector<fs::path> stale;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        if (!live.count(entry.path()) && isStoredFeature(entry, true))
            stale.push_back(entry.path());
    }
    for (const fs::path& path : stale) fs::remove(path);
}

}  // namespace sfm
