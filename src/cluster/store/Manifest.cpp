#include "cluster/store/ManifestPaths.h"

#include "cluster/store/PathSafety.h"
#include "core/Ascii.h"
#include "core/HashLedger.h"
#include "core/PortablePath.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <stdexcept>

#ifndef _WIN32
#include <cerrno>
#include <sys/stat.h>
#endif

namespace spirula::cluster {
namespace {

namespace fs = std::filesystem;
constexpr std::size_t directory_index = std::numeric_limits<std::size_t>::max();
constexpr std::string_view manifest_header = "spirula-manifest-v1\n";

std::string relative_name(std::string_view path, bool allow_root = false) {
    std::string name;
    if (!path.empty()) {
        name.reserve(path.size());
        portable_path::scan(path, false, [&](std::string_view part) {
            if (!name.empty()) name += '/';
            name += part;
        });
    }
    if (name.empty() && !allow_root) throw std::invalid_argument("cluster path names the root");
    return name;
}

struct FileInfo {
    std::uint64_t size;
    std::int64_t mtime_ns;
};

FileInfo file_info(const fs::path& path) {
    constexpr auto max = std::numeric_limits<std::int64_t>::max();
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info))
        throw fs::filesystem_error("cannot stat cluster file", path,
            std::error_code(static_cast<int>(GetLastError()), std::system_category()));
    const auto& t = info.ftLastWriteTime;
    constexpr std::uint64_t unix_epoch = 116444736000000000ULL;
    const auto ticks = (std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    const auto distance = ticks >= unix_epoch ? ticks - unix_epoch : unix_epoch - ticks;
    if (distance > static_cast<std::uint64_t>(max / 100))
        throw std::runtime_error("cluster file mtime is out of range");
    const auto ns = static_cast<std::int64_t>(distance * 100);
    return {(std::uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow, ticks >= unix_epoch ? ns : -ns};
#else
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0)
        throw fs::filesystem_error("cannot stat cluster file", path, std::error_code(errno, std::generic_category()));
#ifdef __APPLE__
    const auto t = info.st_mtimespec;
#else
    const auto t = info.st_mtim;
#endif
    constexpr std::int64_t billion = 1'000'000'000;
    if (t.tv_sec > (max - t.tv_nsec) / billion ||
        t.tv_sec < std::numeric_limits<std::int64_t>::min() / billion)
        throw std::runtime_error("cluster file mtime is out of range");
    return {static_cast<std::uint64_t>(info.st_size), t.tv_sec * billion + t.tv_nsec};
#endif
}

template<class Integer>
Integer parse_integer(std::string_view value) {
    Integer number{};
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::invalid_argument("invalid manifest integer");
    return number;
}

std::string_view take(std::string_view& row, char separator) {
    const auto end = row.find(separator);
    if (end == std::string_view::npos) throw std::invalid_argument("truncated manifest");
    const auto field = row.substr(0, end);
    row.remove_prefix(end + 1);
    return field;
}

}  // namespace

void validate_blob(const Blob& blob) {
    if (blob.sha256.size() != 64 ||
        !std::all_of(blob.sha256.begin(), blob.sha256.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        }))
        throw std::invalid_argument("invalid SHA-256 blob id");
}

bool ManifestPaths::Less::operator()(std::string_view a, std::string_view b) const {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
        [](char x, char y) { return static_cast<unsigned char>(ascii_lower(x)) < static_cast<unsigned char>(ascii_lower(y)); });
}

ManifestPaths::Index ManifestPaths::index(const Manifest& files) {
    Index result;
    std::map<std::string_view, std::uint64_t> sizes;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const auto& entry = files[i];
        validate_blob(entry.blob);
        const auto size = sizes.emplace(entry.blob.sha256, entry.blob.size);
        if (!size.second && size.first->second != entry.blob.size)
            throw std::invalid_argument("conflicting sizes for one manifest blob");
        if (static_cast<unsigned>(entry.role) > static_cast<unsigned>(FileRole::Result))
            throw std::invalid_argument("invalid manifest file role");
        const std::string_view path = entry.path;
        portable_path::scan(path, true, [&](std::string_view part) {
            const auto prefix = path.substr(0, static_cast<std::size_t>(part.data() - path.data()) + part.size());
            const bool file = prefix.size() == path.size();
            const auto it = result.lower_bound(prefix);
            if (it == result.end() || Less{}(prefix, it->first))
                result.emplace_hint(it, prefix, file ? i : directory_index);
            else if (file || it->second != directory_index || it->first != prefix)
                throw std::invalid_argument("conflicting manifest path: " + entry.path);
        });
    }
    return result;
}

void validate_manifest(const Manifest& files) { ManifestPaths::index(files); }

std::filesystem::path resolve_path(const fs::path& root, std::string_view relative) {
    const auto name = relative_name(relative);
    auto path = detail::unlinked_root(root);
    auto status = fs::file_status(fs::file_type::directory);
    portable_path::scan(name, true, [&](std::string_view part) {
        if (fs::is_regular_file(status)) throw std::invalid_argument("cluster path crosses a file");
        path /= fs::u8path(part.begin(), part.end());
        if (!fs::exists(status)) return;
        status = detail::named_status(path);
    });
    return path;
}

Manifest build_manifest(const fs::path& root, HashLedger& hashes,
    const std::function<bool(const fs::path&, std::string_view, bool)>& exclude) {
    const auto absolute = detail::unlinked_root(root);
    Manifest files;
    for (fs::recursive_directory_iterator it(absolute), end; it != end; ++it) {
        const auto& path = it->path();
        const auto status = detail::plain_status(path);
        const auto relative = path.lexically_relative(absolute).generic_u8string();
        portable_path::scan(relative, true, [](std::string_view) {});
        const bool directory = fs::is_directory(status);
        if (exclude && exclude(path, relative, directory)) {
            if (directory) it.disable_recursion_pending();
            continue;
        }
        if (directory) continue;
        const auto before = file_info(path);
        auto sha = hashes.get(path);
        const auto after = file_info(path);
        if (sha.empty() || before.size != after.size || before.mtime_ns != after.mtime_ns)
            throw std::runtime_error("cannot hash stable manifest input: " + relative);
        files.push_back({relative, {std::move(sha), after.size}, after.mtime_ns, FileRole::Startup});
    }
    std::sort(files.begin(), files.end(), [](const ManifestEntry& a, const ManifestEntry& b) { return a.path < b.path; });
    validate_manifest(files);
    hashes.save();
    return files;
}

std::string encode_manifest(const Manifest& files) {
    validate_manifest(files);
    // Relative paths exclude control characters, so a tab-separated row is unambiguous.
    std::string bytes(manifest_header);
    for (const auto& file : files) {
        bytes += std::to_string(static_cast<unsigned>(file.role)) + '\t' +
            std::to_string(file.blob.size) + '\t' + std::to_string(file.mtime_ns) + '\t';
        bytes += file.blob.sha256;
        bytes += '\t';
        bytes += file.path;
        bytes += '\n';
    }
    return bytes;
}

Manifest decode_manifest(std::string_view bytes) {
    if (bytes.substr(0, manifest_header.size()) != manifest_header)
        throw std::invalid_argument("unknown manifest header");
    bytes.remove_prefix(manifest_header.size());
    Manifest files;
    while (!bytes.empty()) {
        auto row = take(bytes, '\n');
        const auto role = parse_integer<unsigned>(take(row, '\t'));
        if (role > static_cast<unsigned>(FileRole::Result)) throw std::invalid_argument("invalid manifest file role");
        const auto size = parse_integer<std::uint64_t>(take(row, '\t'));
        const auto mtime = parse_integer<std::int64_t>(take(row, '\t'));
        std::string sha(take(row, '\t'));
        files.push_back({std::string(row), {std::move(sha), size}, mtime, static_cast<FileRole>(role)});
    }
    validate_manifest(files);
    return files;
}

ManifestPaths::ManifestPaths(Manifest files) : files_(std::move(files)), index_(index(files_)) {}

const ManifestEntry* ManifestPaths::file(std::string_view relative) const {
    return find_file(relative_name(relative, true));
}

const ManifestEntry* ManifestPaths::find_file(std::string_view canonical) const {
    const auto it = index_.find(canonical);
    return it == index_.end() || it->first != canonical || it->second == directory_index ? nullptr : &files_[it->second];
}

bool ManifestPaths::is_directory(std::string_view relative) const {
    const auto name = relative_name(relative, true);
    if (name.empty()) return true;
    const auto it = index_.find(name);
    return it != index_.end() && it->first == name && it->second == directory_index;
}

std::vector<ManifestPath> ManifestPaths::list(std::string_view directory, bool recursive) const {
    auto prefix = relative_name(directory, true);
    if (!is_directory(prefix)) throw std::invalid_argument("directory is not in the task manifest");
    if (!prefix.empty()) prefix += '/';
    std::vector<ManifestPath> files;
    for (auto it = index_.lower_bound(prefix); it != index_.end(); ++it) {
        const std::string_view path = it->first;
        if (path.substr(0, prefix.size()) != prefix) break;
        if (recursive || path.find('/', prefix.size()) == std::string_view::npos)
            files.push_back({it->first, it->second == directory_index});
    }
    return files;
}

std::filesystem::path ManifestPaths::resolve_reference(const fs::path& root, std::string_view base_directory,
                                                       std::string_view reference) const {
    auto name = relative_name(base_directory, true);
    if (!name.empty()) name += '/';
    name += relative_name(reference);
    if (!find_file(name)) throw std::invalid_argument("file is not in the task manifest: " + name);
    const auto path = resolve_path(root, name);
    if (fs::is_directory(detail::plain_status(path)))
        throw std::invalid_argument("manifest file path names a directory on disk: " + name);
    return path;
}

}  // namespace spirula::cluster
