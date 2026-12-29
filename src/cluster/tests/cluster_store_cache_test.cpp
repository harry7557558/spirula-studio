#include "cluster/Protocol.h"
#include "cluster/Store.h"
#include "core/AtomicFile.h"
#include "core/Sha256.h"

#include <chrono>
#include <cstring>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>

namespace fs = std::filesystem;
using namespace spirula::cluster;
using namespace std::chrono_literals;

namespace {

void require(bool condition, const char* diagnostic) {
    if (!condition) throw std::runtime_error(diagnostic);
}

template<class Operation>
void refused(Operation operation, const char* diagnostic) {
    try { operation(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(diagnostic);
}

struct Scratch {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-cache");
    ~Scratch() {
        std::error_code error;
        fs::remove_all(root, error);
    }
};

struct Sample {
    std::string bytes;
    Blob blob;

    explicit Sample(std::string contents) : bytes(std::move(contents)) {
        spirula::Sha256 hash;
        hash.update(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
        blob = {hash.hex(), bytes.size()};
    }

    std::size_t read(const Blob& b, std::uint64_t offset, void* dst, std::size_t capacity) const {
        require(b.sha256 == blob.sha256 && b.size == blob.size, "wrong blob in fetch request");
        require(capacity && capacity <= kChunkBytes && offset < b.size && capacity <= b.size - offset,
            "fetch request exceeded bounds");
        std::memcpy(dst, bytes.data() + static_cast<std::size_t>(offset), capacity);
        return capacity;
    }

    Fetch fetch() const {
        return [&](const Blob& b, std::uint64_t offset, void* dst, std::size_t capacity) {
            return read(b, offset, dst, capacity);
        };
    }
};

void resume_and_damage(const fs::path& root) {
    const Sample source(std::string(kChunkBytes + 73, 'v'));
    const Sample empty("");
    const auto& blob = source.blob;
    const auto limit = blob.size + 1;
    fs::path published;
    {
        Store cache(root, limit);
        refused([&] {
            cache.ensure_local(blob, [&](const Blob& b, std::uint64_t offset, void* dst, std::size_t capacity) {
                if (offset > kChunkBytes) return std::size_t{0};
                // Disconnect after the first full chunk and part of the second.
                return source.read(b, offset, dst, offset == kChunkBytes ? std::size_t{17} : capacity);
            });
        }, "interrupted transfer published a file");
        require(!cache.find(blob) && cache.usage().partial == kChunkBytes && cache.usage().complete == 0,
            "partial became visible or did not checkpoint at the chunk boundary");
    }
    {
        Store cache(root, limit);
        require(cache.usage().partial == kChunkBytes, "partial did not survive reopening the cache");
        const auto task = cache.reserve({blob}, 1);
        cache.clear_unpinned();
        bool resumed = false;
        const auto pin = cache.ensure_local(blob, [&](const Blob& b, std::uint64_t offset, void* dst, std::size_t capacity) {
            require(offset == kChunkBytes && !resumed, "resume did not request only the missing tail");
            resumed = true;
            return source.read(b, offset, dst, capacity);
        });
        require(resumed && pin && fs::file_size(*pin) == blob.size && spirula::sha256_file(*pin) == blob.sha256 &&
            cache.usage().partial == 0 && cache.usage().pinned == blob.size, "resumed content was not verified and pinned");
        published = *pin;
        const auto hit = cache.ensure_local(blob, [](const Blob&, std::uint64_t, void*, std::size_t) -> std::size_t {
            throw std::runtime_error("unexpected fetch on cache hit");
        });
        require(hit == pin, "second consumer did not retain the same file pin");
        const auto zero = cache.ensure_local(empty.blob, [](const Blob&, std::uint64_t, void*, std::size_t) -> std::size_t {
            throw std::runtime_error("unexpected fetch for an empty blob");
        });
        require(zero && fs::file_size(*zero) == 0, "empty blob did not publish");
    }
    {
        // Keep the size and mtime unchanged: files recovered from disk must still be verified.
        const auto stamp = fs::last_write_time(published);
        std::fstream out(published, std::ios::binary | std::ios::in | std::ios::out);
        out.put('!');
        out.close();
        require(static_cast<bool>(out), "could not damage the stored fixture");
        fs::last_write_time(published, stamp);
    }
    {
        Store cache(root, limit);
        require(!cache.find(blob) && !fs::exists(published), "damaged complete blob was handed to a consumer");
        refused([&] {
            cache.ensure_local(blob, [&](const Blob& b, std::uint64_t offset, void* dst, std::size_t capacity) {
                const auto count = source.read(b, offset, dst, capacity);
                if (!offset) static_cast<char*>(dst)[0] ^= 1;
                return count;
            });
        }, "damaged chunk was accepted");
        require(!cache.find(blob) && cache.usage().partial == 0 && !fs::exists(published),
            "damaged bytes remained resumable or became visible");
        refused([&] {
            cache.ensure_local(blob, [](const Blob&, std::uint64_t, void*, std::size_t capacity) { return capacity + 1; });
        }, "oversized callback result was accepted");
        bool fresh = false;
        const auto recovered = cache.ensure_local(blob, [&](const Blob& b, std::uint64_t offset, void* dst, std::size_t capacity) {
            if (offset == 0) fresh = true;
            return source.read(b, offset, dst, capacity);
        });
        require(fresh && recovered && spirula::sha256_file(*recovered) == blob.sha256, "a fresh transfer did not recover from damage");
    }
}

void eviction(const fs::path& root) {
    const Sample a("aaaa"), b("bbbb"), c("cccc");
    const Sample large(std::string(kChunkBytes + 4, 'L'));
    Store cache(root, 8);
    cache.ensure_local(a.blob, a.fetch());
    cache.ensure_local(b.blob, b.fetch());
    require(static_cast<bool>(cache.find(a.blob)), "could not touch older blob");
    auto pin = cache.ensure_local(c.blob, c.fetch());
    require(cache.find(a.blob) && !cache.find(b.blob) && fs::exists(*pin) && cache.usage().complete == 8,
        "least-recently-used complete blob was not evicted");
    cache.clear_unpinned();
    require(!cache.find(a.blob) && cache.usage().complete == 4 && cache.usage().pinned == 4 && fs::exists(*pin),
        "clear evicted a pin or retained an unpinned file");
    refused([&] { cache.set_limit(3); }, "limit was reduced below live pins");
    pin.reset();
    cache.clear_unpinned();
    require(cache.usage().complete == 0, "released pin still prevented eviction");

    cache.set_limit(kChunkBytes + 8);
    refused([&] {
        cache.ensure_local(large.blob, [&](const Blob& blob, std::uint64_t offset, void* dst, std::size_t capacity) {
            return offset ? 0 : large.read(blob, offset, dst, capacity);
        });
    }, "large transfer did not interrupt");
    cache.ensure_local(a.blob, a.fetch());
    require(cache.usage().partial == kChunkBytes && cache.usage().complete == 4, "partial and full bytes were not accounted together");
    cache.set_limit(4);
    require(cache.usage().partial == 0 && cache.usage().complete == 4 && cache.find(a.blob),
        "shrinking the cache did not evict its oldest partial");
}

void scarce_cache(const fs::path& root) {
    const Sample a("aaaaa"), b("bbbb"), common("ccc"), unexpected("unexpected");
    Store cache(root, 19);
    auto task_a = cache.reserve({a.blob, common.blob, a.blob}, 5);
    std::promise<void> entered, release;
    const auto gate = release.get_future().share();
    auto first = std::async(std::launch::async, [&] {
        return cache.ensure_local(a.blob, [&](const Blob& blob, std::uint64_t offset, void* dst, std::size_t capacity) {
            entered.set_value();
            gate.wait();
            return a.read(blob, offset, dst, capacity);
        });
    });
    if (entered.get_future().wait_for(5s) != std::future_status::ready) {
        release.set_value();
        first.get();
        throw std::runtime_error("first task did not start its fetch");
    }

    std::future<DiskReservation> second;
    std::future<PinnedFile> same_blob;
    try {
        second = std::async(std::launch::async, [&] {
            require(!cache.find(a.blob), "an in-flight blob was published");
            refused([&] { cache.reserve({b.blob, common.blob}, 3); }, "task was not refused before scarce-cache work started");
            cache.set_limit(20);
            auto task_b = cache.reserve({b.blob, common.blob}, 3);
            require(cache.ensure_local(b.blob, b.fetch()) && cache.ensure_local(common.blob, common.fetch()),
                "admitted task did not finish independently");
            refused([&] { cache.ensure_local(unexpected.blob, unexpected.fetch()); }, "unexpected transfer stole admitted task space");
            cache.clear_unpinned();
            require(cache.find(b.blob) && cache.find(common.blob), "clearing cache revoked an admitted task's reservation");
            return task_b;
        });
        same_blob = std::async(std::launch::async, [&] {
            return cache.ensure_local(a.blob, [](const Blob&, std::uint64_t, void*, std::size_t) -> std::size_t {
                throw std::runtime_error("two consumers downloaded the same blob concurrently");
            });
        });
    } catch (...) {
        release.set_value();
        throw;
    }
    const bool independent = second.wait_for(5s) == std::future_status::ready;
    release.set_value();
    auto pin_a = first.get();
    auto task_b = second.get();
    auto pin_same = same_blob.get();
    require(independent && pin_a && pin_a == pin_same && cache.usage().complete == 12,
        "blocked fetch slowed another task or same-blob consumers failed to share publication");
    task_a.reset();
    task_b.reset();
    pin_a.reset();
    pin_same.reset();
    cache.clear_unpinned();
    require(cache.usage().complete == 0 && cache.reserve({unexpected.blob}, 0), "released tasks still consume their reservation");
}

void existing_workspace(const fs::path& root) {
    Store cache(root / "cache", 8);
    const auto workspace = fs::absolute(root / "w-leftover");
    fs::create_directory(workspace);
    const auto output = workspace / "output";
    std::ofstream(output).close();
    const auto resize = [&](std::uint64_t bytes) {
        fs::resize_file(output, bytes);
        cache.charge_existing(workspace, bytes);
    };

    resize(10);
    refused([&] { cache.reserve({}, 1); }, "overfull workspace allowed admission");
    resize(11);
    require(cache.result_bytes() == 11, "overfull workspace charge did not grow");

    resize(5);
    cache.charge_existing(workspace, 5);
    {
        const auto admitted = cache.reserve({}, 3);
        refused([&] { cache.charge_existing(workspace, std::numeric_limits<std::uint64_t>::max()); },
            "workspace charge overflow was accepted");
        refused([&] { cache.reserve({}, 1); }, "overflow lost part of the live disk budget");
    }

    fs::remove_all(workspace);
    const auto admitted = cache.reserve({}, 8);
    require(cache.result_bytes() == 0, "removed workspace stayed charged after admission");
}

void free_disk_floor(const fs::path& root) {
    Store cache(root, std::numeric_limits<std::uint64_t>::max());
    const auto available = fs::space(root).available;
    require(kFreeDiskFloor == 10'000'000'000ULL, "disk floor differs from 10 GB");
    refused([&] { cache.reserve({}, available); }, "admission budget did not enforce the free-disk floor");
}

}  // namespace

int main() {
    try {
        const Scratch scratch;
        resume_and_damage(scratch.root / "resume");
        eviction(scratch.root / "eviction");
        scarce_cache(scratch.root / "scarce");
        existing_workspace(scratch.root / "workspace");
        free_disk_floor(scratch.root / "floor");
        std::cout << "Store verified resume, corruption, eviction, pins, workspace charges and concurrent admission passed\n";
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
