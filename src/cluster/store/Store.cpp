#include "cluster/Store.h"

#include "cluster/Protocol.h"
#include "cluster/store/PathSafety.h"
#include "core/AtomicFile.h"
#include "core/Sha256.h"

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace spirula::cluster {
namespace {

namespace fs = std::filesystem;
enum class Content { Missing, Partial, Complete };
constexpr char workspace_cleanup_pending[] = "cluster workspace cleanup is pending; retry later";

std::string key_of(const Blob& blob) {
    validate_blob(blob);
    return blob.sha256 + '-' + std::to_string(blob.size);
}

std::uint64_t add_bytes(std::uint64_t a, std::uint64_t b) {
    if (b > std::numeric_limits<std::uint64_t>::max() - a)
        throw DiskCapacityError("cluster disk budget is out of range");
    return a + b;
}

std::uint64_t shortage(std::uint64_t required, std::uint64_t available) {
    return required > available ? required - available : 0;
}

std::uint64_t volume_of(const fs::path& path) {
#ifdef _WIN32
    const auto handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        throw fs::filesystem_error("cannot open cluster volume", path,
            std::error_code(static_cast<int>(GetLastError()), std::system_category()));
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok = GetFileInformationByHandle(handle, &info) != 0;
    const auto error = ok ? ERROR_SUCCESS : GetLastError();
    CloseHandle(handle);
    if (!ok)
        throw fs::filesystem_error("cannot identify cluster volume", path,
            std::error_code(static_cast<int>(error), std::system_category()));
    return info.dwVolumeSerialNumber;
#else
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0)
        throw fs::filesystem_error("cannot identify cluster volume", path,
            std::error_code(errno, std::generic_category()));
    return info.st_dev;
#endif
}

bool regular_or_missing(const fs::path& path) {
    const auto status = detail::plain_status(path);
    if (fs::is_directory(status)) throw std::runtime_error("cluster cache file is a directory");
    return fs::is_regular_file(status);
}

}  // namespace

struct Store::Impl {
    struct Entry {
        std::uint64_t size = 0, bytes = 0, access = 0;
        std::size_t claims = 0;
        Content content = Content::Missing;
        bool busy = false, writing = false, verified = false;
        fs::file_time_type stamp{};
        std::weak_ptr<const fs::path> pin;

        bool evictable() const { return !busy && !claims && pin.expired(); }
    };
    using Entries = std::map<std::string, Entry>;
    struct Result {
        std::uint64_t bytes = 0;
        std::size_t claims = 0;
    };
    using Results = std::map<fs::path, Result>;

    explicit Impl(fs::path directory, std::uint64_t cap) : limit(cap) {
        fs::create_directories(directory);
        root = detail::unlinked_root(std::move(directory));
        volume = volume_of(root);
        recover();
        recover_results();
        // The owner must still be able to open an overfull store to raise its limit.
        if (other_writes > limit) clear();
        else make_room(false);
    }

    fs::path path(const std::string& key, Content kind) const {
        return root / (key + (kind == Content::Complete ? ".blob" : ".part"));
    }

    void recover() {
        for (const auto& file : fs::directory_iterator(root)) {
            const auto name = file.path().filename().u8string();
            if (name.size() < 71 || name[64] != '-') continue;
            const auto ext = std::string_view(name).substr(name.size() - 5);
            if (ext != ".blob" && ext != ".part") continue;
            const auto digits = std::string_view(name).substr(65, name.size() - 70);
            if (digits.size() > 1 && digits.front() == '0') continue;
            std::uint64_t size = 0;
            const auto end = digits.data() + digits.size();
            const auto parsed = std::from_chars(digits.data(), end, size);
            if (parsed.ec != std::errc{} || parsed.ptr != end ||
                name.find_first_not_of("0123456789abcdef") != 64) continue;
            if (!regular_or_missing(file.path())) continue;
            const auto bytes = fs::file_size(file.path());
            const auto kind = ext == ".blob" ? Content::Complete : Content::Partial;
            if (bytes > size || (kind == Content::Complete && bytes != size)) {
                fs::remove(file.path());
                continue;
            }
            const auto key = name.substr(0, name.size() - 5);
            auto& entry = entries.try_emplace(key).first->second;
            if (entry.content == Content::Complete) {
                fs::remove(file.path());
                continue;
            }
            if (entry.content == Content::Partial) fs::remove(path(key, Content::Partial));
            entry.size = size;
            entry.bytes = bytes;
            entry.content = kind;
            entry.stamp = fs::last_write_time(file.path());
        }
        std::vector<Entry*> by_time;
        by_time.reserve(entries.size());
        for (auto& item : entries) by_time.push_back(&item.second);
        std::stable_sort(by_time.begin(), by_time.end(), [](const Entry* a, const Entry* b) { return a->stamp < b->stamp; });
        for (auto entry : by_time) entry->access = ++clock;
    }

    void recover_results() {
        const auto directory = root.parent_path() / "jobs";
        if (!fs::exists(directory)) return;
        const auto jobs = fs::canonical(directory);
        for (const char* name : {"blobs", "results"}) {
            if (!fs::exists(jobs / name)) continue;
            for (const auto& file : fs::recursive_directory_iterator(jobs / name)) {
                if (!file.is_regular_file()) continue;
                const auto bytes = file.file_size();
                const auto charged = add_bytes(other_writes, bytes);
                results.try_emplace(file.path(), Result{bytes, 0});
                other_writes = charged;
            }
        }
    }

    // An unclaimed result is charged exactly while its file exists.
    Results::iterator settle(Results::iterator it) {
        std::error_code error;
        if (it->second.claims || fs::exists(it->first, error) || error) return std::next(it);
        other_writes -= it->second.bytes;
        return results.erase(it);
    }

    void drop_missing_results() {
        for (auto it = results.begin(); it != results.end();) it = settle(it);
    }

    void clear() {
        for (auto it = entries.begin(); it != entries.end();) {
            if (it->second.evictable()) erase(it++);
            else ++it;
        }
    }

    void erase(Entries::iterator it) {
        if (it->second.content != Content::Missing) fs::remove(path(it->first, it->second.content));
        entries.erase(it);
    }

    std::vector<Entries::iterator> eviction_order() {
        std::vector<Entries::iterator> candidates;
        for (auto it = entries.begin(); it != entries.end(); ++it)
            if (it->second.evictable()) candidates.push_back(it);
        std::sort(candidates.begin(), candidates.end(), [](auto a, auto b) {
            return a->second.access != b->second.access ? a->second.access < b->second.access : a->first < b->first;
        });
        return candidates;
    }

    // Actual bytes plus the unwritten balance of each in-flight/reserved blob.
    // Free space already excludes actual bytes, so charge only the balance there.
    void make_room(bool check_disk, const fs::path& disk_path = {}) {
        const auto pending = unwritten.find(volume);
        std::uint64_t immovable = other_writes, remaining = pending == unwritten.end() ? 0 : pending->second, evictable = 0;
        for (const auto& item : entries) {
            const auto& e = item.second;
            const auto balance = (e.claims || e.writing) ? shortage(e.size, e.bytes) : 0;
            remaining = add_bytes(remaining, balance);
            if (e.evictable()) evictable = add_bytes(evictable, e.bytes);
            else immovable = add_bytes(add_bytes(immovable, e.bytes), balance);
        }
        if (immovable > limit) {
            const auto charged = other_writes;
            drop_missing_results();
            immovable -= charged - other_writes;
        }
        if (immovable > limit) throw DiskCapacityError("cluster disk limit cannot cover kept results and files in use");
        auto cache_short = shortage(evictable, limit - immovable);
        const auto& disk = disk_path.empty() ? root : disk_path;
        const auto disk_required = check_disk ? add_bytes(kFreeDiskFloor, remaining) : 0;
        auto disk_short = check_disk ? shortage(disk_required, fs::space(disk).available) : 0;
        if (disk_short > evictable) throw DiskCapacityError("cluster reservation would leave less than 10 GB free");
        if (!cache_short && !disk_short) return;

        for (const auto it : eviction_order()) {
            const auto bytes = it->second.bytes;
            erase(it);
            cache_short = shortage(cache_short, bytes);
            disk_short = shortage(disk_short, bytes);
            if (!cache_short && !disk_short) {
                // Logical length can be larger than the space a sparse file frees.
                if (!check_disk || fs::space(disk).available >= disk_required) return;
            }
        }
        throw DiskCapacityError("cluster reservation would leave less than 10 GB free");
    }

    using Keys = std::map<std::string, std::uint64_t>;
    struct Reservation {
        std::shared_ptr<Impl> store;
        Keys keys;
        mutable std::uint64_t other = 0, pending = 0;
        std::uint64_t volume = 0;
        fs::path result;
        bool armed = false;

        ~Reservation() {
            if (!armed) return;
            const std::lock_guard<std::mutex> lock(store->mutex);
            store->release(keys.begin(), keys.end());
            store->other_writes -= other;
            store->commit_bytes(*this, pending);
            if (result.empty()) return;
            const auto kept = store->results.find(result);
            --kept->second.claims;
            store->settle(kept);
        }
    };

    void commit_bytes(const Reservation& reservation, std::uint64_t bytes) {
        if (!bytes) return;
        auto it = unwritten.find(reservation.volume);
        it->second -= bytes;
        if (!it->second) unwritten.erase(it);
        reservation.pending -= bytes;
    }

    void release(Keys::const_iterator first, Keys::const_iterator last) {
        for (; first != last; ++first) {
            auto it = entries.find(first->first);
            --it->second.claims;
            forget_empty(it);
        }
    }

    void forget_empty(Entries::iterator it) {
        if (it->second.content == Content::Missing && it->second.evictable()) entries.erase(it);
    }

    DiskReservation reserve(const std::shared_ptr<Impl>& self, const std::vector<Blob>& blobs,
                            std::uint64_t other, const fs::path& target, const fs::path& result = {}) {
        auto reservation = std::make_shared<Reservation>();
        reservation->store = self;
        reservation->result = result;
        const auto disk = target.empty() ? volume : volume_of(target);
        reservation->volume = disk;
        for (const auto& blob : blobs) reservation->keys.emplace(key_of(blob), blob.size);
        const std::lock_guard<std::mutex> lock(mutex);
        if (blocked) throw std::runtime_error(workspace_cleanup_pending);
        if (const auto kept = results.find(result); kept != results.end()) {
            settle(kept);
            // Concurrent writers of one result share its charge.
            if (results.count(result)) other = 0;
        }
        const auto pledged = add_bytes(other_writes, other);
        if (other) {
            auto& pending = unwritten[disk];
            pending = add_bytes(pending, other);
            reservation->pending = other;
        }
        auto first = reservation->keys.begin();
        auto current = first;
        other_writes = pledged;
        try {
            if (disk != volume) {
                const auto pending = unwritten.find(disk);
                const auto remaining = pending == unwritten.end() ? 0 : pending->second;
                if (add_bytes(kFreeDiskFloor, remaining) > fs::space(target).available)
                    throw DiskCapacityError("cluster publication would leave less than 10 GB free on its destination");
            }
            for (; current != reservation->keys.end(); ++current) {
                auto& e = entries.try_emplace(current->first).first->second;
                e.size = current->second;
                ++e.claims;
            }
            make_room(disk == volume, target);
            if (!result.empty()) ++results.try_emplace(result, Result{other, 0}).first->second.claims;
        } catch (...) {
            release(first, current);
            other_writes -= other;
            commit_bytes(*reservation, reservation->pending);
            throw;
        }
        // A result entry, not its token, owns the charge that outlasts the write.
        reservation->other = result.empty() ? other : 0;
        reservation->armed = true;
        return reservation;
    }

    const Reservation& output_claim(const DiskReservation& token) {
        const auto& reservation = *static_cast<const Reservation*>(token.get());
        if (reservation.store.get() != this || !reservation.keys.empty())
            throw std::logic_error("not a cluster write reservation for this store");
        return reservation;
    }

    PinnedFile pin(const fs::path& file, Entry& e) {
        auto existing = e.pin.lock();
        if (existing) return existing;
        auto consumer = std::make_shared<const fs::path>(file);
        e.pin = consumer;
        return consumer;
    }

    void drop(const fs::path& file, Entry& e) {
        fs::remove(file);
        e.content = Content::Missing;
        e.bytes = 0;
        e.verified = false;
    }

    void download(const fs::path& part, const Blob& blob, const Fetch& fetch, Entry& e, std::uint64_t offset) {
        std::ofstream stream(part, std::ios::binary | std::ios::app);
        if (!stream) throw std::runtime_error("cannot open cluster partial");
        {
            const std::lock_guard<std::mutex> lock(mutex);
            e.content = Content::Partial;
        }
        const auto capacity = static_cast<std::size_t>(std::min<std::uint64_t>(kChunkBytes, blob.size - offset));
        std::unique_ptr<char[]> buffer(capacity ? new char[capacity] : nullptr);
        while (offset < blob.size) {
            const auto chunk = static_cast<std::size_t>(std::min<std::uint64_t>(kChunkBytes, blob.size - offset));
            std::size_t filled = 0;
            while (filled < chunk) {
                const auto got = fetch(blob, offset + filled, buffer.get() + filled, chunk - filled);
                if (!got) throw std::runtime_error("cluster transfer disconnected");
                if (got > chunk - filled) throw std::runtime_error("cluster fetch exceeded chunk capacity");
                filled += got;
            }
            stream.write(buffer.get(), static_cast<std::streamsize>(chunk));
            stream.flush();
            if (!stream) throw std::runtime_error("cannot write cluster partial");
            offset += chunk;
            const std::lock_guard<std::mutex> lock(mutex);
            e.bytes = offset;
        }
        stream.close();
        if (!stream) throw std::runtime_error("cannot close cluster partial");
    }

    PinnedFile load(const std::string& key, Entry& e, const Blob& blob, const Fetch* fetch) {
        const auto complete = path(key, Content::Complete);
        if (e.content == Content::Complete) {
            if (regular_or_missing(complete) && fs::file_size(complete) == blob.size) {
                const auto stamp = fs::last_write_time(complete);
                if ((e.verified && stamp == e.stamp) || sha256_file(complete) == blob.sha256) {
                    const std::lock_guard<std::mutex> lock(mutex);
                    e.verified = true;
                    e.stamp = stamp;
                    return pin(complete, e);
                }
            }
            const std::lock_guard<std::mutex> lock(mutex);
            if (!e.pin.expired()) throw std::runtime_error("a pinned cluster cache file changed");
            drop(complete, e);
        }
        if (!fetch) return {};

        const auto part = path(key, Content::Partial);
        const bool exists = regular_or_missing(part);
        const auto bytes = exists ? fs::file_size(part) : 0;
        // Ignore an incomplete trailing chunk left by a failed write or process exit.
        const auto offset = bytes == blob.size ? bytes : bytes < blob.size ? bytes - bytes % kChunkBytes : 0;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            if (!e.claims && blocked) throw std::runtime_error(workspace_cleanup_pending);
            if (offset != bytes) fs::resize_file(part, offset);
            e.content = exists ? Content::Partial : Content::Missing;
            e.bytes = offset;
            e.writing = true;
            try {
                // Already admitted tasks spend their budget here, even if some of
                // their other writes are now reflected in the filesystem free space.
                if (!e.claims) make_room(true);
            } catch (...) {
                e.writing = false;
                throw;
            }
        }
        try {
            download(part, blob, *fetch, e, offset);
        } catch (...) {
            // A failed write can have persisted part of its final chunk.
            std::error_code error;
            const auto actual = fs::file_size(part, error);
            if (!error) {
                const std::lock_guard<std::mutex> lock(mutex);
                e.content = Content::Partial;
                e.bytes = actual;
            }
            throw;
        }
        if (fs::file_size(part) != blob.size || sha256_file(part) != blob.sha256) {
            const std::lock_guard<std::mutex> lock(mutex);
            drop(part, e);
            throw std::runtime_error("cluster transfer failed SHA-256 verification");
        }
        const auto stamp = fs::last_write_time(part);
        sync_file(part);
        replace_file(part, complete);
        const std::lock_guard<std::mutex> lock(mutex);
        e.content = Content::Complete;
        e.verified = true;
        e.stamp = stamp;
        return pin(complete, e);
    }

    PinnedFile get(const Blob& blob, const Fetch* fetch) {
        const auto key = key_of(blob);
        std::unique_lock<std::mutex> lock(mutex);
        Entries::iterator it;
        for (;;) {
            it = entries.find(key);
            if (!fetch && (it == entries.end() || it->second.content != Content::Complete)) return {};
            if (it == entries.end()) it = entries.try_emplace(key).first;
            if (!it->second.busy) break;
            changed.wait(lock);
        }
        auto& e = it->second;
        e.size = blob.size;
        e.busy = true;
        lock.unlock();
        const auto finish = [&] {
            lock.lock();
            e.access = ++clock;
            e.writing = e.busy = false;
            forget_empty(it);
            changed.notify_all();
        };
        PinnedFile result;
        try {
            result = load(key, e, blob, fetch);
        } catch (...) {
            finish();
            throw;
        }
        finish();
        return result;
    }

    fs::path root;
    mutable std::mutex mutex;
    bool blocked = false;
    std::condition_variable changed;
    Entries entries;
    Results results;
    std::map<std::uint64_t, std::uint64_t> unwritten;
    std::uint64_t volume, limit, other_writes = 0, clock = 0;
};

Store::Store(fs::path root, std::uint64_t limit_bytes) : impl_(std::make_shared<Impl>(std::move(root), limit_bytes)) {}
Store::~Store() = default;
PinnedFile Store::find(const Blob& blob) { return impl_->get(blob, nullptr); }
PinnedFile Store::ensure_local(const Blob& blob, const Fetch& fetch) { return impl_->get(blob, &fetch); }

DiskReservation Store::reserve(const std::vector<Blob>& blobs, std::uint64_t other_bytes) {
    return impl_->reserve(impl_, blobs, other_bytes, {});
}

DiskReservation Store::reserve_output(const fs::path& directory, std::uint64_t bytes, const fs::path& result) {
    return impl_->reserve(impl_, {}, bytes, directory, result);
}

void Store::written(const DiskReservation& token, std::uint64_t bytes) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto& reservation = impl_->output_claim(token);
    if (bytes > reservation.pending) throw std::logic_error("cluster output exceeds its reservation");
    impl_->commit_bytes(reservation, bytes);
}

void Store::retain_written(const DiskReservation& token, std::uint64_t bytes) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto& reservation = impl_->output_claim(token);
    if (bytes > reservation.other) throw DiskCapacityError("cluster workspace exceeded its disk reservation");
    impl_->commit_bytes(reservation, reservation.pending);
    impl_->other_writes -= reservation.other - bytes;
    reservation.other = bytes;
}

void Store::charge_existing(const fs::path& path, std::uint64_t bytes) {
    if (!path.is_absolute()) throw std::invalid_argument("cluster charge requires an absolute path");
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    auto it = impl_->results.lower_bound(path);
    const bool exists = it != impl_->results.end() && it->first == path;
    const auto total = add_bytes(impl_->other_writes - (exists ? it->second.bytes : 0), bytes);
    if (exists) it->second.bytes = bytes;
    else impl_->results.emplace_hint(it, path, Impl::Result{bytes, 0});
    impl_->other_writes = total;
}

std::uint64_t cache_hint(std::string_view sha256) {
    std::uint64_t value = 0;
    if (sha256.size() < 16 || std::from_chars(sha256.data(), sha256.data() + 16, value, 16).ec != std::errc{})
        throw std::invalid_argument("invalid cache fingerprint");
    return value;
}

CacheUsage Store::usage(std::vector<std::uint64_t>* cached) const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    CacheUsage used;
    if (cached) cached->clear();
    for (const auto& item : impl_->entries) {
        const auto& e = item.second;
        if (e.content == Content::Partial) used.partial += e.bytes;
        if (e.content == Content::Complete) {
            used.complete += e.bytes;
            if (cached && cached->size() < 4096) cached->push_back(cache_hint(item.first));
            if (!e.pin.expired()) used.pinned += e.bytes;
        }
    }
    return used;
}

std::uint64_t Store::result_bytes() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    std::uint64_t bytes = 0;
    for (const auto& item : impl_->results) bytes += item.second.bytes;
    return bytes;
}

void Store::drop_missing_results() {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->drop_missing_results();
}

void Store::block_admission(bool blocked) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->blocked = blocked;
}

bool Store::admission_blocked() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->blocked;
}

void Store::set_limit(std::uint64_t limit_bytes) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto old = impl_->limit;
    impl_->limit = limit_bytes;
    if (limit_bytes >= old) return;  // Nothing to evict, and an overfull store may be raised in steps.
    try {
        impl_->make_room(false);
    } catch (...) {
        impl_->limit = old;
        throw;
    }
}

void Store::clear_unpinned() {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->clear();
}

}  // namespace spirula::cluster
