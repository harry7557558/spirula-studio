#pragma once

#include "cluster/Manifest.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <stdexcept>

namespace spirula::cluster {

inline constexpr std::uint64_t kFreeDiskFloor = 10'000'000'000ULL;

// Fill up to capacity bytes starting at offset. A zero return before the end is a disconnect.
using Fetch = std::function<std::size_t(const Blob&, std::uint64_t offset, void* dst, std::size_t capacity)>;
using PinnedFile = std::shared_ptr<const std::filesystem::path>;
using DiskReservation = std::shared_ptr<const void>;

class DiskCapacityError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Planning hint only. Transfers and admission always use the entire Blob.
std::uint64_t cache_hint(std::string_view sha256);

struct CacheUsage {
    std::uint64_t complete = 0, partial = 0, pinned = 0;
};

// Opened as <storage>/cache. Job results kept in <storage>/jobs count against the same limit,
// whether or not this process hosts a scheduler. They are never evicted, so a store can open over its limit.
class Store {
public:
    explicit Store(std::filesystem::path root, std::uint64_t limit_bytes);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    // A pin keeps the verified file out of eviction until the last consumer releases it.
    PinnedFile find(const Blob& blob);
    PinnedFile ensure_local(const Blob& blob, const Fetch& fetch);

    // Budget and protect declared blobs plus other task writes until the token is released.
    // Throws before admission if the cache limit or disk headroom cannot cover the task.
    DiskReservation reserve(const std::vector<Blob>& blobs, std::uint64_t other_bytes);
    // Output staging counts against the same cap but draws free space from its destination volume.
    // Name a result file that does not exist yet to keep it charged, once, for as long as it stays on disk.
    DiskReservation reserve_output(const std::filesystem::path& directory, std::uint64_t bytes,
                                   const std::filesystem::path& result = {});
    // Completed writes still count against the cap, but are already reflected in filesystem free space.
    void written(const DiskReservation& reservation, std::uint64_t bytes);
    // Finish an empty-blob workspace reservation, retaining only materialized files until receipt.
    void retain_written(const DiskReservation& reservation, std::uint64_t bytes);
    // Set the charge for already materialized bytes at an absolute path, even over the limit.
    void charge_existing(const std::filesystem::path& path, std::uint64_t bytes);
    CacheUsage usage(std::vector<std::uint64_t>* cached = nullptr) const;
    std::uint64_t result_bytes() const;
    // Stop charging for results and workspaces that were removed from disk.
    void drop_missing_results();
    // Pause new writes while workspace recovery cannot account for disk use.
    void block_admission(bool blocked);
    bool admission_blocked() const;
    void set_limit(std::uint64_t limit_bytes);
    void clear_unpinned();

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace spirula::cluster
