#pragma once

#include "core/BufferedFile.h"

#include <algorithm>
#include <filesystem>
#include <iomanip>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace gui::dataset_ownership {

namespace fs = std::filesystem;
inline constexpr char kMarker[] = ".spirula-made";
using Sources = std::map<fs::path, std::vector<fs::path>>;

struct SourceStamp {
    uintmax_t size = 0;
    long long time = 0;
    bool operator==(const SourceStamp& other) const {
        return size == other.size && time == other.time;
    }
};

inline bool stamp_source(const fs::path& file, SourceStamp& out) {
    std::error_code ec;
    out.size = fs::file_size(file, ec);
    if (ec) return false;
    const auto time = fs::last_write_time(file, ec);
    out.time = (long long)time.time_since_epoch().count();
    return !ec;
}

inline bool under(const fs::path& path, const fs::path& root) {
    const fs::path rel = path.lexically_relative(root);
    return !rel.empty() && std::find(rel.begin(), rel.end(), "..") == rel.end();
}

inline bool marked(const fs::path& dir) {
    std::error_code ec;
    return fs::is_directory(fs::symlink_status(dir, ec)) &&
           fs::is_regular_file(fs::symlink_status(dir / kMarker, ec));
}

inline bool only_marker(const fs::path& dir) {
    std::error_code ec;
    fs::directory_iterator it(dir, ec), end;
    return !ec && it != end && it->path().filename() == kMarker &&
           it.increment(ec) == end && !ec;
}

inline void write_marker(const fs::path& dir) {
    std::ofstream file(dir / kMarker, std::ios::binary);
    file << "spirula-made-1\n";
    file.close();
    if (!file) throw fs::filesystem_error("write marker", dir, std::make_error_code(std::errc::io_error));
}

inline void prepare_directory(const fs::path& root, const fs::path& dir) {
    if (!under(dir, root))
        throw fs::filesystem_error("prepare directory", dir, std::make_error_code(std::errc::invalid_argument));
    if (dir != root) prepare_directory(root, dir.parent_path());
    if (fs::create_directory(dir)) write_marker(dir);
    if (!fs::is_directory(fs::symlink_status(dir)))
        throw fs::filesystem_error("prepare directory", dir, std::make_error_code(std::errc::not_a_directory));
}

// Sibling video extractors can append to a common output directory.
inline std::mutex marker_mutex;

inline void add_sources(const fs::path& root, const Sources& sources) {
    const std::lock_guard lock(marker_mutex);
    spirula::BufferedOutputFile file;
    for (const auto& [dir, paths] : sources) {
        prepare_directory(root.lexically_normal(), dir.lexically_normal());
        if (paths.empty() || !marked(dir)) continue;
        file.open(dir / kMarker, std::ios::binary | std::ios::app,
                  paths.size() < 256 ? 0 : spirula::kFileBufferBytes);
        for (const fs::path& path : paths) {
            const fs::path absolute = fs::absolute(path).lexically_normal();
            SourceStamp stamp;
            if (!stamp_source(absolute, stamp))
                throw fs::filesystem_error("stamp source", absolute, std::make_error_code(std::errc::io_error));
            const auto utf8 = absolute.generic_u8string();
            file << stamp.size << ' ' << stamp.time << ' '
                 << std::quoted(std::string_view(reinterpret_cast<const char*>(utf8.data()), utf8.size())) << '\n';
        }
        file.close();
        if (!file) throw fs::filesystem_error("append marker", dir, std::make_error_code(std::errc::io_error));
    }
}

// A folder a step has just rebuilt without taking ownership of its parent.
inline void add_rebuilt(const fs::path& root, const fs::path& dir, const std::vector<fs::path>& sources) {
    if (!fs::is_directory(fs::symlink_status(root))) return;
    write_marker(dir);
    add_sources(root, {{dir, sources}});
}

inline void drop_on_move(const fs::path& output_root, fs::path dir) {
    const fs::path root = output_root.lexically_normal();
    dir = dir.lexically_normal();
    if (!under(dir, root)) return;
    const std::lock_guard lock(marker_mutex);
    for (;;) {
        if (marked(dir)) fs::remove(dir / kMarker);
        if (dir == root) break;
        dir = dir.parent_path();
    }
}

inline bool read_marker(spirula::BufferedInputFile& file, const fs::path& dir,
                        const fs::path& root, const fs::path& resolved,
                        std::vector<fs::path>* paths) {
    std::error_code ec;
    const fs::path marker = dir / kMarker;
    const auto size = fs::file_size(marker, ec);
    if (ec) return false;
    file.open(marker, std::ios::binary, size < 65536 ? 0 : spirula::kFileBufferBytes);
    std::string header;
    bool valid = bool(std::getline(file, header)) && !file.eof() && header == "spirula-made-1";
    std::string path;
    while (valid && file.peek() != std::char_traits<char>::eof()) {
        SourceStamp expected, current;
        if (!(file >> expected.size >> expected.time) || file.get() != ' ' || file.peek() != '"' ||
            !(file >> std::quoted(path)) || file.get() != '\n') { valid = false; break; }
        fs::path source;
        try {
            source = fs::u8path(path).lexically_normal();
        } catch (const std::system_error&) {
            valid = false;
            break;
        }
        if (!source.is_absolute() || under(source, root)) { valid = false; break; }
        const fs::path canonical = fs::canonical(source, ec);
        valid = !ec && !under(canonical, resolved) && stamp_source(source, current) && current == expected;
        if (valid && paths) paths->push_back(std::move(source));
    }
    valid = valid && !file.bad();
    file.close();
    file.clear();
    return valid;
}

inline bool may_delete(const fs::path& dir, Sources* sources = nullptr) {
    std::error_code ec;
    const fs::path root = fs::absolute(dir, ec).lexically_normal();
    if (ec || !marked(root)) return false;
    const fs::path resolved = fs::canonical(root, ec);
    if (ec) return false;
    spirula::BufferedInputFile file;
    if (!read_marker(file, root, root, resolved, sources ? &(*sources)[root] : nullptr)) return false;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const auto status = it->symlink_status(ec);
        if (ec || fs::is_symlink(status)) return false;
        if (fs::is_directory(status) &&
            (!marked(it->path()) || !read_marker(file, it->path(), root, resolved,
                                               sources ? &(*sources)[it->path()] : nullptr)))
            return false;
    }
    return !ec;
}

}  // namespace gui::dataset_ownership
