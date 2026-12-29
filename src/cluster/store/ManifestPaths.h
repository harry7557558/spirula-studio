#pragma once

#include "cluster/Manifest.h"

#include <map>

namespace spirula::cluster {

struct ManifestPath {
    std::string path;  // Task-root relative, including when listed from a subdirectory.
    bool directory;
};

// Owns the task's immutable namespace. Queries never depend on cache residency.
class ManifestPaths {
public:
    explicit ManifestPaths(Manifest files);

    const Manifest& files() const { return files_; }
    const ManifestEntry* file(std::string_view relative) const;
    bool is_directory(std::string_view relative) const;
    std::vector<ManifestPath> list(std::string_view directory, bool recursive = false) const;

    // Call from the existing parser at each embedded file reference, before any read.
    // The base directory is relative to the task root; an empty base means the root.
    // Membership is required even if an undeclared file happens to exist on disk.
    std::filesystem::path resolve_reference(const std::filesystem::path& root,
        std::string_view base_directory, std::string_view reference) const;

private:
    struct Less {
        using is_transparent = void;
        bool operator()(std::string_view a, std::string_view b) const;
    };
    using Index = std::map<std::string, std::size_t, Less>;
    static Index index(const Manifest& files);
    const ManifestEntry* find_file(std::string_view canonical) const;
    friend void validate_manifest(const Manifest& files);

    Manifest files_;
    Index index_;
};

}  // namespace spirula::cluster
