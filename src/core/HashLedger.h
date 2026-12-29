#pragma once

// SHA-256 of files, kept in a text file by size and modification time, so a
// file is read again only when either changes. Only a cache: a missing or
// unwritable ledger just means hashing again.

#include "core/AtomicFile.h"
#include "core/Sha256.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>

namespace spirula {

class HashLedger {
public:
    explicit HashLedger(std::filesystem::path file) : file_(std::move(file)) {
        std::ifstream in(file_);
        std::string line;
        while (std::getline(in, line)) {
            std::istringstream row(line);
            Entry entry;
            std::string path;
            if (row >> entry.sha >> entry.size >> entry.mtime && std::getline(row >> std::ws, path) &&
                entry.sha.size() == 64)
                entries_[path] = entry;
        }
    }

    // Lowercase hex, or empty when the file cannot be read. Thread-safe.
    std::string get(const std::filesystem::path& file) {
        namespace fs = std::filesystem;
        const auto path = fs::absolute(file).lexically_normal();
        const auto key = path.u8string();
        if (key.find_first_of("\r\n") != std::string::npos) return sha256_file(path);
        std::error_code error;
        const uint64_t size = fs::file_size(path, error);
        if (error) return {};
        const int64_t mtime = (int64_t)fs::last_write_time(path, error).time_since_epoch().count();
        if (error) return {};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto known = entries_.find(key);
            if (known != entries_.end() && known->second.size == size && known->second.mtime == mtime)
                return known->second.sha;
        }
        const auto sha = sha256_file(path);
        if (sha.empty()) return {};
        std::lock_guard<std::mutex> lock(mutex_);
        entries_[key] = {sha, size, mtime};
        dirty_ = true;
        return sha;
    }

    // For a hash just taken of `file`'s current bytes, such as a verified download.
    void remember(const std::filesystem::path& file, const std::string& sha) {
        namespace fs = std::filesystem;
        const auto path = fs::absolute(file).lexically_normal();
        const auto key = path.u8string();
        if (key.find_first_of("\r\n") != std::string::npos) return;
        std::error_code error;
        const uint64_t size = fs::file_size(path, error);
        if (error) return;
        const int64_t mtime = (int64_t)fs::last_write_time(path, error).time_since_epoch().count();
        if (error) return;
        std::lock_guard<std::mutex> lock(mutex_);
        entries_[key] = {sha, size, mtime};
        dirty_ = true;
    }

    void save() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!dirty_) return;
        std::ostringstream out;
        for (const auto& [path, entry] : entries_)
            out << entry.sha << ' ' << entry.size << ' ' << entry.mtime << ' ' << path << '\n';
        const std::string text = out.str();
        if (write_file_atomic(file_, text.data(), text.size())) dirty_ = false;
    }

private:
    struct Entry {
        std::string sha;
        uint64_t size = 0;
        int64_t mtime = 0;
    };
    std::filesystem::path file_;
    std::mutex mutex_;
    std::map<std::string, Entry> entries_;
    bool dirty_ = false;
};

}  // namespace spirula
