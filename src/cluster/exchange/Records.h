#pragma once

#include "cluster/Exchange.h"
#include "cluster/jobs/TaskFields.h"
#include "core/Ascii.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <set>
#include <tuple>

namespace spirula::cluster::exchange_detail {

constexpr unsigned kSlots = 1024;
constexpr unsigned kProgressBytes = 1024;
constexpr unsigned kTaskBytes = 16 * 1024;
constexpr unsigned kHardwareNameBytes = 256;
constexpr unsigned kGpuDriverBytes = 512;
constexpr unsigned kCachedFingerprints = 4096;

inline void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

struct AttemptLess {
    bool operator()(const Attempt& a, const Attempt& b) const {
        return std::tie(a.job, a.task, a.number) < std::tie(b.job, b.task, b.number);
    }
};
using Attempts = std::set<Attempt, AttemptLess>;

inline bool same_attempt(const Attempt& a, const Attempt& b) {
    return a.number == b.number && a.job == b.job && a.task == b.task;
}

// Fixed-width network order keeps byte counts and request IDs exact; only task
// and result bodies use the existing closed JSON schemas.
struct Writer {
    std::string bytes;
    void number(std::uint64_t n, unsigned count = 8) {
        while (count) bytes.push_back(static_cast<char>((n >> (--count * 8)) & 255));
    }
    void text(std::string_view s) {
        number(s.size(), 4);
        bytes.append(s);
    }
    void real(double n) {
        static_assert(sizeof(n) == 8 && std::numeric_limits<double>::is_iec559);
        std::uint64_t bits;
        std::memcpy(&bits, &n, sizeof(bits));
        number(bits);
    }
    void attempt(const Attempt& a) {
        text(a.job); text(a.task); number(a.number, 1);
    }
    void blob(const Blob& b) {
        text(b.sha256); number(b.size);
    }
    template<class T, class Put>
    void optional(const std::optional<T>& value, Put put) {
        number(value.has_value(), 1);
        if (value) put(*value);
    }
};

struct Reader {
    std::string_view bytes;
    std::uint64_t number(unsigned count = 8) {
        require(count <= bytes.size(), "truncated cluster exchange number");
        std::uint64_t out = 0;
        for (unsigned i = 0; i < count; ++i) out = (out << 8) | static_cast<unsigned char>(bytes[i]);
        bytes.remove_prefix(count);
        return out;
    }
    unsigned bounded(unsigned max, unsigned width = 4) {
        const auto n = number(width);
        require(n <= max, "cluster exchange count out of bounds");
        return static_cast<unsigned>(n);
    }
    bool flag() { return bounded(1, 1) != 0; }
    std::string_view text(unsigned max) {
        const auto size = bounded(max);
        require(size <= bytes.size(), "truncated cluster exchange text");
        const auto out = bytes.substr(0, size);
        bytes.remove_prefix(size);
        return out;
    }
    double real() {
        const auto bits = number();
        double out;
        std::memcpy(&out, &bits, sizeof(out));
        return out;
    }
    Attempt attempt() {
        Attempt a{std::string(text(64)), std::string(text(64)), bounded(kMaxAttempts, 1)};
        jobs_detail::validate_attempt(a);
        return a;
    }
    Blob blob() {
        Blob b{std::string(text(64)), number()};
        validate_blob(b);
        return b;
    }
    void end() const { require(bytes.empty(), "trailing cluster exchange bytes"); }
    template<class Get>
    auto optional(Get get) -> std::optional<decltype(get())> {
        if (flag()) return get();
        return std::nullopt;
    }
};

inline bool printable(std::string_view s) {
    return std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

inline void validate_inventory(const Inventory& i, std::string_view expected) {
    const auto& r = i.resources;
    require(!r.id.empty() && r.id.size() <= 128 && r.id == expected && printable(r.id) && valid_utf8(r.id),
        "cluster inventory node does not match authenticated peer");
    const auto slots = r.gpu_vram.size();
    require(slots <= kSlots && i.gpu_names.size() <= slots &&
        r.cores <= 65535 && i.total_cores <= 65535 && i.active.size() <= kSlots &&
        i.cached.size() <= kCachedFingerprints, "cluster inventory count out of bounds");
    for (const auto size : {i.gpu_uuids.size(), i.gpu_drivers.size(), i.gpu_totals.size()})
        require(!size || size == slots, "cluster GPU inventory does not match ordinal count");
    require((!i.total_cores || r.cores <= i.total_cores) &&
        (!i.total_ram || r.ram_bytes <= i.total_ram) &&
        (!i.total_disk || r.disk_bytes <= i.total_disk), "cluster available capacity exceeds total");
    for (std::size_t gpu = 0; gpu < i.gpu_totals.size(); ++gpu)
        require(r.gpu_vram[gpu] <= i.gpu_totals[gpu], "cluster GPU headroom exceeds total");
    for (const auto n : {r.work_per_second, r.bytes_per_second, r.queue_seconds})
        require(std::isfinite(n) && n >= 0, "invalid cluster inventory estimate");
    std::set<TaskKind> kinds;
    for (const auto k : r.capabilities)
        require(static_cast<unsigned>(k) <= static_cast<unsigned>(TaskKind::Benchmark) &&
            kinds.insert(k).second, "invalid cluster capability");
    require(i.cpu_name.size() <= kHardwareNameBytes && printable(i.cpu_name) && valid_utf8(i.cpu_name),
        "invalid cluster CPU name");
    for (const auto& n : i.gpu_names)
        require(n.size() <= kHardwareNameBytes && printable(n) && valid_utf8(n), "invalid cluster GPU name");
    for (const auto& uuid : i.gpu_uuids)
        require(uuid.size() <= kHardwareNameBytes && printable(uuid) && valid_utf8(uuid), "invalid cluster GPU UUID");
    for (const auto& driver : i.gpu_drivers)
        require(driver.size() <= kGpuDriverBytes && printable(driver) && valid_utf8(driver), "invalid cluster GPU driver");
    require(i.cache.pinned <= i.cache.complete, "invalid cluster cache usage");
    Attempts active;
    for (const auto& a : i.active) {
        jobs_detail::validate_attempt(a.attempt);
        require(a.progress.size() <= kProgressBytes && printable(a.progress) && valid_utf8(a.progress) &&
            active.insert(a.attempt).second,
            "invalid cluster activity");
    }
}

inline std::string encode_inventory(const Inventory& i) {
    Writer w;
    const auto& r = i.resources;
    w.text(r.id); w.number(r.disk_bytes); w.number(r.ram_bytes); w.number(r.cores, 4);
    w.real(r.work_per_second); w.real(r.bytes_per_second); w.real(r.queue_seconds);
    w.number(r.capabilities.size(), 4);
    for (const auto k : r.capabilities) w.number(static_cast<unsigned>(k), 1);
    w.number(r.gpu_vram.size(), 4);
    for (const auto n : r.gpu_vram) w.number(n);
    w.number(i.gpu_names.size(), 4);
    for (const auto& n : i.gpu_names) w.text(n);
    w.number(i.cache.complete); w.number(i.cache.partial); w.number(i.cache.pinned); w.number(i.paused, 1);
    w.number(i.active.size(), 4);
    for (const auto& a : i.active) { w.attempt(a.attempt); w.text(a.progress); }
    w.text(i.cpu_name); w.number(i.total_cores, 4); w.number(i.total_ram); w.number(i.total_disk);
    w.number(i.gpu_uuids.size(), 4);
    for (const auto& uuid : i.gpu_uuids) w.text(uuid);
    w.number(i.gpu_drivers.size(), 4);
    for (const auto& driver : i.gpu_drivers) w.text(driver);
    w.number(i.gpu_totals.size(), 4);
    for (const auto total : i.gpu_totals) w.number(total);
    w.number(i.cached.size(), 4);
    for (const auto fingerprint : i.cached) w.number(fingerprint);
    return std::move(w.bytes);
}

inline Inventory decode_inventory(std::string_view bytes, std::string_view expected) {
    Reader v{bytes};
    Inventory i;
    auto& r = i.resources;
    r.id = v.text(128); r.disk_bytes = v.number(); r.ram_bytes = v.number(); r.cores = v.bounded(65535);
    r.work_per_second = v.real(); r.bytes_per_second = v.real(); r.queue_seconds = v.real();
    for (auto n = v.bounded(static_cast<unsigned>(TaskKind::Benchmark) + 1); n; --n)
        r.capabilities.push_back(static_cast<TaskKind>(v.bounded(static_cast<unsigned>(TaskKind::Benchmark), 1)));
    for (auto n = v.bounded(kSlots); n; --n) r.gpu_vram.push_back(v.number());
    for (auto n = v.bounded(kSlots); n; --n) i.gpu_names.emplace_back(v.text(kHardwareNameBytes));
    i.cache = {v.number(), v.number(), v.number()}; i.paused = v.flag();
    for (auto n = v.bounded(kSlots); n; --n) i.active.push_back({v.attempt(), std::string(v.text(kProgressBytes))});
    i.cpu_name = v.text(kHardwareNameBytes); i.total_cores = v.bounded(65535);
    i.total_ram = v.number(); i.total_disk = v.number();
    const auto slots = static_cast<unsigned>(r.gpu_vram.size());
    for (auto n = v.bounded(slots); n; --n) i.gpu_uuids.emplace_back(v.text(kHardwareNameBytes));
    for (auto n = v.bounded(slots); n; --n) i.gpu_drivers.emplace_back(v.text(kGpuDriverBytes));
    for (auto n = v.bounded(slots); n; --n) i.gpu_totals.push_back(v.number());
    const auto cached = v.bounded(kCachedFingerprints);
    i.cached.reserve(cached);
    for (auto n = cached; n; --n) i.cached.push_back(v.number());
    v.end();
    validate_inventory(i, expected);
    return i;
}

inline void validate_commands(const Commands& c, const NodeResources& resources) {
    require(c.offers.size() <= kSlots && c.stop.size() <= kSlots &&
        (!c.limits.cores || *c.limits.cores <= 65535), "cluster command count out of bounds");
    if (c.limits.gpus) {
        require(c.limits.gpus->size() <= kSlots, "too many cluster GPU limits");
        std::set<unsigned> indices;
        for (const auto gpu : *c.limits.gpus)
            require(gpu < kSlots && indices.insert(gpu).second, "invalid cluster GPU limit");
    }
    Attempts stops, offers;
    for (const auto& a : c.stop) {
        jobs_detail::validate_attempt(a);
        require(stops.insert(a).second, "duplicate cluster stop");
    }
    for (const auto& a : c.offers) {
        jobs_detail::validate_attempt(a.task.attempt);
        require(a.node == resources.id && a.gpu_index.has_value() == a.task.needs.gpu &&
            std::find(resources.capabilities.begin(), resources.capabilities.end(), a.task.kind) !=
                resources.capabilities.end() &&
            (!a.gpu_index || *a.gpu_index < resources.gpu_vram.size()) &&
            offers.insert(a.task.attempt).second && !stops.count(a.task.attempt), "invalid cluster assignment");
        if (a.checkpoint) validate_blob(*a.checkpoint);
    }
}

inline std::string encode_controls(const Commands& c) {
    Writer w;
    const auto quantity = [&](auto n) { w.number(n); };
    w.optional(c.limits.disk_bytes, quantity); w.optional(c.limits.ram_bytes, quantity);
    w.optional(c.limits.cores, [&](auto n) { w.number(n, 4); });
    w.optional(c.limits.gpus, [&](const auto& gpus) {
        w.number(gpus.size(), 4);
        for (const auto gpu : gpus) w.number(gpu, 4);
    });
    w.number(c.paused, 1); w.number(c.clear_cache);
    return std::move(w.bytes);
}

inline Commands decode_controls(std::string_view bytes) {
    Reader v{bytes};
    Commands c;
    const auto quantity = [&] { return v.number(); };
    c.limits.disk_bytes = v.optional(quantity); c.limits.ram_bytes = v.optional(quantity);
    c.limits.cores = v.optional([&] { return v.bounded(65535); });
    c.limits.gpus = v.optional([&] {
        std::vector<unsigned> gpus;
        for (auto n = v.bounded(kSlots); n; --n) gpus.push_back(v.bounded(kSlots - 1));
        return gpus;
    });
    c.paused = v.flag(); c.clear_cache = v.number();
    v.end();
    return c;
}

inline std::string encode_offer(const Assignment& a) {
    Writer w;
    w.text(a.node);
    w.optional(a.gpu_index, [&](auto n) { w.number(n, 4); });
    w.optional(a.checkpoint, [&](const auto& b) { w.blob(b); });
    w.number(a.estimated, 1); w.text(encode_task(a.task));
    return std::move(w.bytes);
}

inline Assignment decode_offer(std::string_view bytes) {
    Reader v{bytes};
    auto node = std::string(v.text(128));
    auto gpu = v.optional([&] { return v.bounded(kSlots - 1); });
    auto checkpoint = v.optional([&] { return v.blob(); });
    const auto estimated = v.flag();
    auto task = decode_task(v.text(kTaskBytes));
    v.end();
    return {std::move(task), std::move(node), gpu, std::move(checkpoint), estimated};
}

struct Range {
    Attempt attempt;
    Blob blob;
    std::uint64_t offset;
    std::size_t capacity;
};

inline void validate_range(const Range& r) {
    jobs_detail::validate_attempt(r.attempt);
    validate_blob(r.blob);
    require(r.capacity && r.capacity <= kChunkBytes && r.offset < r.blob.size &&
        r.capacity <= r.blob.size - r.offset, "invalid cluster blob range");
}

inline std::string encode_range(const Range& r) {
    Writer w;
    w.attempt(r.attempt); w.blob(r.blob); w.number(r.offset); w.number(r.capacity, 4);
    return std::move(w.bytes);
}

inline Range decode_range(std::string_view bytes) {
    Reader v{bytes};
    Range r{v.attempt(), v.blob(), v.number(), v.bounded(static_cast<unsigned>(kChunkBytes))};
    v.end();
    validate_range(r);
    return r;
}

inline std::string encode_receipt(const Attempt& a, Receipt receipt) {
    Writer w;
    w.attempt(a); w.number(static_cast<unsigned>(receipt), 1);
    return std::move(w.bytes);
}

} // namespace spirula::cluster::exchange_detail
