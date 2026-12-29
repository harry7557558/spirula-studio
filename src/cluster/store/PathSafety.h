#pragma once

#include <filesystem>
#include <stdexcept>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace spirula::cluster::detail {

// The roots are owned by the local process. Refuse any linked or special entry
// in the untrusted relative namespace, including Windows junctions and hard links.
inline std::filesystem::file_status plain_status(const std::filesystem::path& path) {
    namespace fs = std::filesystem;
    std::error_code error;
    const auto status = fs::symlink_status(path, error);
    if (error && error != std::errc::no_such_file_or_directory)
        throw fs::filesystem_error("cannot inspect cluster path", path, error);
    if (status.type() == fs::file_type::not_found) return status;
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        throw fs::filesystem_error("cannot inspect cluster path", path,
            std::error_code(static_cast<int>(GetLastError()), std::system_category()));
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
        throw fs::filesystem_error("cluster path is a reparse point", path,
            std::make_error_code(std::errc::invalid_argument));
#endif
    if ((!fs::is_directory(status) && !fs::is_regular_file(status)) ||
        (fs::is_regular_file(status) && fs::hard_link_count(path) != 1))
        throw fs::filesystem_error("cluster path is linked or not a regular file or directory", path,
            std::make_error_code(std::errc::invalid_argument));
    return status;
}

// NTFS can resolve an undeclared case variant or an 8.3 alias to a different name.
inline std::filesystem::file_status named_status(const std::filesystem::path& path) {
    const auto status = plain_status(path);
#ifdef _WIN32
    if (std::filesystem::exists(status)) {
        WIN32_FIND_DATAW entry{};
        const auto handle = FindFirstFileW(path.c_str(), &entry);
        if (handle == INVALID_HANDLE_VALUE)
            throw std::filesystem::filesystem_error("cannot examine path spelling", path,
                std::error_code(static_cast<int>(GetLastError()), std::system_category()));
        FindClose(handle);
        if (path.filename().native() != entry.cFileName)
            throw std::invalid_argument("path aliases an existing filename: " + path.u8string());
    }
#endif
    return status;
}

inline std::filesystem::path unlinked_root(std::filesystem::path path) {
    namespace fs = std::filesystem;
    if (path.empty()) throw std::invalid_argument("cluster root is empty");
    // A trailing slash or '/.' otherwise makes lstat follow a final symlink.
    while (path.has_relative_path() && (path.filename().empty() || path.filename() == ".")) path = path.parent_path();
    if (path.empty()) path = ".";
    if (!fs::is_directory(plain_status(path)))
        throw std::invalid_argument("cluster root must be an existing unlinked directory");
    return fs::canonical(path);
}

}  // namespace spirula::cluster::detail
