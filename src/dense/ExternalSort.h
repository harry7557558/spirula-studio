#pragma once

#include "core/BufferedFile.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <new>
#include <ostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#ifndef _WIN32
#include <sys/mman.h>
#endif

namespace spirula::dense {

// A stream's buffer is a thirty-second of its owner's budget, at most 16 MiB. A worker's share
// of a small budget still buys 64 KiB or more, where the standard 4-8 KiB buffer costs a
// system call per page; below that the standard buffer stays.
inline size_t disk_io_buffer_bytes(uint64_t budget) {
    const uint64_t share = budget / 32;
    if (share >= kFileBufferBytes) return kFileBufferBytes;
    if (share < (64u << 10)) return 0;
    size_t bytes = 64u << 10;
    while (bytes * 2 <= share) bytes *= 2;
    return bytes;
}

// A bare "write failed" cannot say whether the volume filled, the directory vanished or the
// handle was lost; the CRT's errno can, and it is the first thing a bug report needs.
inline std::string io_error_text() {
    const int code = errno;
    return code ? std::string(std::strerror(code)) : std::string("stream state failed");
}

inline std::string quoted_path(const std::filesystem::path& path) {
    return "'" + path.string() + "'";
}

inline std::string byte_text(uint64_t bytes) {
    char text[32];
    if (bytes < (1ull << 20)) std::snprintf(text, sizeof text, "%llu bytes", (unsigned long long)bytes);
    else if (bytes < (1ull << 30)) std::snprintf(text, sizeof text, "%.1f MiB", (double)bytes / (double)(1ull << 20));
    else std::snprintf(text, sizeof text, "%.1f GiB", (double)bytes / (double)(1ull << 30));
    return text;
}

// A failed write as one sentence: how much, to which file, how large that file had grown, how
// much room its volume has left, and the system's reason. `code` is errno as the write left it.
[[noreturn]] inline void throw_write_failure(const std::filesystem::path& path, uint64_t bytes, int code) {
    std::error_code ignored;
    std::string text = bytes ? "cannot write " + byte_text(bytes) + " to " : "cannot finish writing ";
    if (path.empty()) text += "a dense work file";
    else {
        text += quoted_path(path);
        const auto written = std::filesystem::file_size(path, ignored);
        const auto room = std::filesystem::space(path.parent_path(), ignored);
        text += " (";
        if (written != static_cast<std::uintmax_t>(-1)) text += byte_text(written) + " written, ";
        text += room.available != static_cast<std::uintmax_t>(-1) ? byte_text(room.available) + " free on its volume)" : "free space unknown)";
    }
    throw std::runtime_error(text + ": " + (code ? std::string(std::strerror(code)) : std::string("stream state failed")));
}

// The same for a stream: one of ours knows its file, any other can only give the reason.
[[noreturn]] inline void throw_write_failure(std::ostream& output, uint64_t bytes) {
    const int code = errno;
    const auto* file = dynamic_cast<const BufferedOutputFile*>(&output);
    throw_write_failure(file ? file->path() : std::filesystem::path(), bytes, code);
}

template<class Stream>
void open_disk_file(Stream& stream, const std::filesystem::path& path, std::ios::openmode mode,
                    size_t buffer_bytes, const char* what) {
    errno = 0;
    stream.open(path, mode, buffer_bytes);
    if (!stream.is_open())
        throw std::runtime_error(std::string("cannot open ") + what + " " + quoted_path(path) +
                                 ": " + io_error_text());
}

template<class T> bool read_disk_record(std::istream& input, T& value) {
    input.read(reinterpret_cast<char*>(&value), sizeof(T));
    if (!input.gcount() && input.eof()) return false;
    if (input.gcount() != sizeof(T)) throw std::runtime_error("truncated dense intermediate");
    return true;
}

template<class T> void write_disk_record(std::ostream& output, const T& value) {
    output.write(reinterpret_cast<const char*>(&value), sizeof(T));
    if (!output) throw_write_failure(output, sizeof(T));
}

template<class T>
void write_disk_record_to(std::ostream& output, const T& value, const std::filesystem::path& path) {
    output.write(reinterpret_cast<const char*>(&value), sizeof(T));
    if (!output) throw_write_failure(path, sizeof(T), errno);
}

inline void flush_disk_output(std::ostream& output) {
    output.flush();
    if (!output) throw_write_failure(output, 0);
}

struct SortOptions {
    // Threads that sort one run; reading, writing and merging stay on the caller's thread.
    unsigned workers = 1;
    // Runs merged at once. Each holds a file open, so sorts that run side by side keep to two.
    unsigned fan_in = 2;
    // Removes the source once its runs are written, so that it and the result never coexist.
    bool consume_source = false;
};

namespace detail {

// Storage for trivially copyable records, mapped rather than allocated where the platform
// allows: a run is gigabytes, and an allocator may keep that resident after it is freed.
template<class T> class RecordBuffer {
    static_assert(std::is_trivially_copyable_v<T>, "disk records must be trivially copyable");
public:
    RecordBuffer() = default;
    explicit RecordBuffer(size_t count) { reserve(count); }
    ~RecordBuffer() { release(); }
    RecordBuffer(const RecordBuffer&) = delete;
    RecordBuffer& operator=(const RecordBuffer&) = delete;
    void reserve(size_t count) {
        if (count <= capacity_) return;
        release();
#ifdef _WIN32
        data_ = static_cast<T*>(std::malloc(count * sizeof(T)));
        if (!data_) throw std::bad_alloc();
#else
        void* mapped = mmap(nullptr, count * sizeof(T), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (mapped == MAP_FAILED) throw std::bad_alloc();
        data_ = static_cast<T*>(mapped);
#endif
        capacity_ = count;
    }
    T* data() { return data_; }
    size_t capacity() const { return capacity_; }
private:
    void release() {
#ifdef _WIN32
        std::free(data_);
#else
        if (data_) munmap(data_, capacity_ * sizeof(T));
#endif
        data_ = nullptr; capacity_ = 0;
    }
    T* data_ = nullptr;
    size_t capacity_ = 0;
};

// Runs `body(0..count-1)`, one thread each beyond the first, and rethrows the first exception.
template<class Body> void sort_threads(size_t count, const Body& body) {
    std::mutex mutex;
    std::exception_ptr failure;
    auto guarded = [&](size_t index) {
        try { body(index); }
        catch (...) { std::lock_guard<std::mutex> lock(mutex); if (!failure) failure = std::current_exception(); }
    };
    std::vector<std::thread> threads;
    for (size_t i = 1; i < count; ++i) threads.emplace_back(guarded, i);
    if (count) guarded(0);
    for (auto& thread : threads) thread.join();
    if (failure) std::rethrow_exception(failure);
}

// How many records of `a` precede output position `k` when sorted `a` and `b` merge stably
// (`a` first among equals). It lets one merge be cut into pieces that threads fill independently.
template<class T, class Compare> size_t merge_split(const T* a, size_t na, const T* b, size_t nb, size_t k, Compare& compare) {
    size_t low = k > nb ? k - nb : 0, high = std::min(k, na);
    while (low < high) {
        const size_t i = low + (high - low) / 2, j = k - i;
        // Too few of `a` while the last record taken from `b` does not sort before a[i].
        if (j > 0 && !compare(b[j - 1], a[i])) low = i + 1; else high = i;
    }
    return low;
}

// Stable merge sort between `data` and `scratch`, the only two record-sized buffers it uses.
// Leaves are sorted and every pass is merged on `workers` threads. Returns where the result is.
template<class T, class Compare, class Prepare>
T* sort_run(T* data, size_t count, RecordBuffer<T>& scratch, unsigned workers, Compare& compare, const Prepare& prepare) {
    constexpr size_t kLeaf = 1024;
    const size_t threads = std::max(1u, workers);
    // body(first, last) over [0, items), claimed a block at a time.
    auto spread = [&](size_t items, size_t block, const auto& body) {
        std::atomic<size_t> next{0};
        sort_threads(std::min(threads, (items + block - 1) / block), [&](size_t) {
            for (size_t first; (first = next.fetch_add(block)) < items;) body(first, std::min(items, first + block));
        });
    };
    const size_t leaves = (count + kLeaf - 1) / kLeaf;
    spread(leaves, std::max<size_t>(1, leaves / (threads * 8)), [&](size_t first, size_t last) {
        for (size_t leaf = first; leaf < last; ++leaf) {
            T* begin = data + leaf * kLeaf; T* end = data + std::min(count, (leaf + 1) * kLeaf);
            if (prepare) for (T* record = begin; record != end; ++record) prepare(*record);
            std::stable_sort(begin, end, compare);
        }
    });
    if (leaves <= 1) return data;
    scratch.reserve(count);
    T* from = data; T* to = scratch.data();
    for (size_t width = kLeaf; width < count; width *= 2) {
        const size_t pairs = (count + 2 * width - 1) / (2 * width);
        // Each pair is cut into pieces of about this many output records, so the last passes, with
        // fewer pairs than threads, still use every thread.
        const size_t piece = std::max<size_t>(kLeaf, count / (threads * 4));
        struct Piece { size_t a, a_end, b, b_end, out; };
        std::vector<Piece> pieces;
        for (size_t pair = 0; pair < pairs; ++pair) {
            const size_t first = pair * 2 * width, middle = std::min(first + width, count), last = std::min(first + 2 * width, count);
            const size_t na = middle - first, nb = last - middle, cuts = (na + nb + piece - 1) / piece;
            size_t taken = 0;
            for (size_t cut = 1; cut <= cuts; ++cut) {
                const size_t k = cut == cuts ? na + nb : cut * piece;
                const size_t i = cut == cuts ? na : merge_split(from + first, na, from + middle, nb, k, compare);
                const size_t before = taken, previous = cut == 1 ? 0 : (cut - 1) * piece;
                pieces.push_back({first + before, first + i, middle + previous - before, middle + k - i, first + previous});
                taken = i;
            }
        }
        spread(pieces.size(), 1, [&](size_t first, size_t last) {
            for (size_t index = first; index < last; ++index) {
                const Piece& p = pieces[index];
                std::merge(from + p.a, from + p.a_end, from + p.b, from + p.b_end, to + p.out, compare);
            }
        });
        std::swap(from, to);
    }
    return from;
}

}  // namespace detail

// Stable. `progress(done, total)` counts records read into runs and written by each merge
// pass; the total is known up front from the file size and the run capacity. `prepare`, when
// set, edits each record once before it is compared, on the sorting threads.
template<class T, class Compare> void external_sort(const std::filesystem::path& source,
    const std::filesystem::path& destination, uint64_t budget, Compare compare, const std::function<void()>& check = {},
    const std::function<void(uint64_t,uint64_t)>& progress = {}, const SortOptions& options = {},
    const std::function<void(T&)>& prepare = {}) {
    namespace fs = std::filesystem;
    const size_t buffer_bytes = disk_io_buffer_bytes(budget);
    // A run and the scratch of its stable sort take half the budget between them.
    const uint64_t capacity = std::max<uint64_t>(1, (budget - 3 * buffer_bytes) / (4 * sizeof(T)));
    const uint64_t fan_in = std::max(2u, options.fan_in);
    std::error_code size_error;
    const uint64_t records = fs::file_size(source, size_error) / sizeof(T);
    uint64_t passes = 0;
    for (uint64_t runs = (records + capacity - 1) / capacity; runs > 1; runs = (runs + fan_in - 1) / fan_in) ++passes;
    const uint64_t total = std::max<uint64_t>(1, records * (1 + passes));
    uint64_t done = 0;
    auto advance = [&](uint64_t n) {
        const uint64_t before = done; done += n;
        if (progress && (done >> 16) != (before >> 16)) progress(std::min(done, total), total);
    };
    uint64_t run_count = 0;
    auto run_file = [&](uint64_t pass,uint64_t index) -> fs::path {
        return destination.string() + ".sort-" + std::to_string(pass) + "-" + std::to_string(index);
    };
    {
        BufferedInputFile input;
        open_disk_file(input, source, std::ios::binary, buffer_bytes, "dense sort input");
        BufferedOutputFile output;
        const size_t chunk_records = (size_t)std::min(capacity, std::max<uint64_t>(1, records));
        detail::RecordBuffer<T> chunk(chunk_records), scratch;
        for (;;) {
            if (check) check();
            input.read(reinterpret_cast<char*>(chunk.data()), (std::streamsize)(chunk_records * sizeof(T)));
            const auto bytes = (uint64_t)input.gcount();
            if (bytes % sizeof(T)) throw std::runtime_error("truncated dense intermediate");
            const size_t count = (size_t)(bytes / sizeof(T));
            if (!count) break;
            advance(count);
            const T* sorted = detail::sort_run(chunk.data(), count, scratch, options.workers, compare, prepare);
            if (check) check();
            const auto path = run_file(0,run_count++);
            open_disk_file(output, path, std::ios::binary | std::ios::trunc, buffer_bytes, "dense sort run");
            output.write(reinterpret_cast<const char*>(sorted), (std::streamsize)(count * sizeof(T)));
            if (!output) throw_write_failure(path, count * sizeof(T), errno);
            flush_disk_output(output);
            output.close();
            if (!output) throw_write_failure(path, 0, errno);
            if (count < chunk_records) break;
        }
    }
    if (options.consume_source) std::filesystem::remove(source);
    // Each stream owns a block of records and a stream buffer of the same size, within half the budget.
    struct Cursor {
        BufferedInputFile file;
        detail::RecordBuffer<T> block;
        size_t position = 0, count = 0;
    };
    uint64_t pass = 0;
    while (run_count > 1) {
        const uint64_t groups = (run_count + fan_in - 1) / fan_in;
        for (uint64_t group = 0; group < groups; ++group) {
            if (check) check();
            const uint64_t first = group * fan_in, width = std::min(fan_in, run_count - first);
            const auto path = run_file(pass + 1,group);
            if (width == 1) {
                advance(fs::file_size(run_file(pass,first), size_error) / sizeof(T));
                fs::rename(run_file(pass,first),path); continue;
            }
            {
                const size_t block_records = (size_t)std::clamp<uint64_t>(budget / (4 * (width + 1) * sizeof(T)), 1,
                                                                          std::max<uint64_t>(1, (8u << 20) / sizeof(T)));
                const size_t stream_bytes = block_records * sizeof(T) >= (64u << 10) ? block_records * sizeof(T) : 0;
                std::vector<Cursor> runs((size_t)width);
                auto refill = [&](Cursor& run) {
                    run.file.read(reinterpret_cast<char*>(run.block.data()), (std::streamsize)(block_records * sizeof(T)));
                    const auto bytes = (uint64_t)run.file.gcount();
                    if (bytes % sizeof(T)) throw std::runtime_error("truncated dense intermediate");
                    run.count = (size_t)(bytes / sizeof(T)); run.position = 0;
                };
                for (uint64_t i = 0; i < width; ++i) {
                    open_disk_file(runs[(size_t)i].file, run_file(pass,first + i), std::ios::binary, stream_bytes, "dense sort run");
                    runs[(size_t)i].block.reserve(block_records); refill(runs[(size_t)i]);
                }
                BufferedOutputFile output;
                open_disk_file(output, path, std::ios::binary | std::ios::trunc, stream_bytes, "dense sort merge");
                detail::RecordBuffer<T> merged(block_records);
                size_t pending = 0;
                auto flush = [&] {
                    if (check) check();
                    output.write(reinterpret_cast<const char*>(merged.data()), (std::streamsize)(pending * sizeof(T)));
                    if (!output) throw_write_failure(path, pending * sizeof(T), errno);
                    advance(pending); pending = 0;
                };
                // A tree of losers: one comparison per level to find the next record. An emptied
                // run loses to every other, and equal records leave in run order, which keeps the sort stable.
                auto before = [&](size_t a, size_t b) {
                    if (!runs[a].count || !runs[b].count) return runs[a].count != 0;
                    const T& x = runs[a].block.data()[runs[a].position]; const T& y = runs[b].block.data()[runs[b].position];
                    return compare(x, y) || (!compare(y, x) && a < b);
                };
                const size_t leaves = (size_t)width;
                std::vector<size_t> loser(leaves);
                std::function<size_t(size_t)> play = [&](size_t node) {
                    if (node >= leaves) return node - leaves;
                    const size_t a = play(2 * node), b = play(2 * node + 1);
                    loser[node] = before(a, b) ? b : a;
                    return loser[node] == a ? b : a;
                };
                size_t winner = play(1);
                while (runs[winner].count) {
                    auto& run = runs[winner];
                    merged.data()[pending++] = run.block.data()[run.position++];
                    if (pending == block_records) flush();
                    if (run.position == run.count) refill(run);
                    for (size_t node = (winner + leaves) / 2; node > 0; node /= 2)
                        if (before(loser[node], winner)) std::swap(loser[node], winner);
                }
                flush();
                flush_disk_output(output);
                output.close();
                if (!output) throw_write_failure(path, 0, errno);
            }
            for (uint64_t i = 0; i < width; ++i) fs::remove(run_file(pass,first + i));
        }
        run_count = groups; ++pass;
    }
    if (!run_count) {
        BufferedOutputFile output;
        open_disk_file(output, destination, std::ios::binary | std::ios::trunc, buffer_bytes, "dense sort output");
        flush_disk_output(output);
        output.close();
    } else fs::rename(run_file(pass,0),destination);
    if (progress) progress(total, total);
}

}  // namespace spirula::dense
