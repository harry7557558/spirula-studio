#pragma once

#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <type_traits>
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

// The feature file of each image, both relative: <stem>.bin, or <name.ext>.bin
// for all images whose stems differ at most in case.
inline std::vector<std::filesystem::path> featureFileNames(
    const std::vector<std::filesystem::path>& images) {
    using Char = std::filesystem::path::value_type;
    const auto key = [](const std::filesystem::path& p) {
        auto s = p.native();
        for (Char& c : s) c = (Char)std::towlower((std::wint_t)(std::make_unsigned_t<Char>)c);
        return s;
    };
    std::vector<std::filesystem::path> names = images;
    std::map<std::filesystem::path::string_type, int> uses;
    for (auto& p : names) uses[key(p.replace_extension())]++;
    // A full name can in turn be another image's stem, so repeat until none is.
    std::set<std::filesystem::path::string_type> taken;
    std::vector<char> full(images.size());
    for (bool more = true; more;) {
        more = false;
        for (size_t i = 0; i < images.size(); i++) {
            const auto stem = key(names[i]);
            if (full[i] || (uses[stem] < 2 && !taken.count(stem))) continue;
            names[i] = images[i];
            full[i] = 1;
            taken.insert(key(images[i]));
            more = true;
        }
    }
    for (auto& p : names) p += ".bin";
    return names;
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
