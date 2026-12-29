#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace spirula { class HashLedger; }

namespace spirula::cluster {

struct Blob {
    std::string sha256;
    std::uint64_t size = 0;
};

enum class FileRole { Startup, View, Model, Checkpoint, Result };

struct ManifestEntry {
    std::string path;  // UTF-8, slash-separated, relative to the task root
    Blob blob;
    std::int64_t mtime_ns = 0;  // UTC, Unix epoch
    FileRole role = FileRole::Startup;
};

using Manifest = std::vector<ManifestEntry>;

void validate_blob(const Blob& blob);
void validate_manifest(const Manifest& files);
std::filesystem::path resolve_path(const std::filesystem::path& root, std::string_view relative);
// Excluding a directory prunes its subtree before any file is hashed.
Manifest build_manifest(const std::filesystem::path& root, HashLedger& hashes,
    const std::function<bool(const std::filesystem::path&, std::string_view relative, bool directory)>& exclude = {});
std::string encode_manifest(const Manifest& files);
Manifest decode_manifest(std::string_view bytes);

}  // namespace spirula::cluster
