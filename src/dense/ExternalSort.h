#pragma once

#include "core/BufferedFile.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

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
    if (!output) throw std::runtime_error("dense intermediate write failed");
}

template<class T>
void write_disk_record_to(std::ostream& output, const T& value, const std::filesystem::path& path) {
    output.write(reinterpret_cast<const char*>(&value), sizeof(T));
    if (!output) throw std::runtime_error("cannot write " + quoted_path(path) + ": " + io_error_text());
}

inline void flush_disk_output(std::ostream& output) {
    output.flush();
    if (!output) throw std::runtime_error("dense intermediate flush failed");
}

struct SortOptions {
    // Threads that sort one run; reading, writing and merging stay on the caller's thread.
    unsigned workers = 1;
    // Runs merged at once. Each holds a file open, so sorts that run side by side keep to two.
    unsigned fan_in = 2;
};

namespace detail {

// Uninitialized storage for trivially copyable records; a vector would zero gigabytes first.
template<class T> class RecordBuffer {
    static_assert(std::is_trivially_copyable_v<T>, "disk records must be trivially copyable");
public:
    RecordBuffer() = default;
    explicit RecordBuffer(size_t count) { reserve(count); }
    ~RecordBuffer() { std::free(data_); }
    RecordBuffer(const RecordBuffer&) = delete;
    RecordBuffer& operator=(const RecordBuffer&) = delete;
    void reserve(size_t count) {
        if (count <= capacity_) return;
        std::free(data_); data_ = nullptr; capacity_ = 0;
        data_ = static_cast<T*>(std::malloc(count * sizeof(T)));
        if (!data_) throw std::bad_alloc();
        capacity_ = count;
    }
    T* data() { return data_; }
    size_t capacity() const { return capacity_; }
private:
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

// Stable. Parts are sorted side by side, then merged pairwise between `data` and `scratch`,
// which together are the two record-sized buffers a stable sort needs anyway. Returns the result.
template<class T, class Compare, class Prepare>
T* sort_run(T* data, size_t count, RecordBuffer<T>& scratch, unsigned workers, Compare& compare, const Prepare& prepare) {
    const size_t parts = std::min<size_t>(std::max(1u, workers), std::max<size_t>(1, count / 4096));
    std::vector<size_t> bound(parts + 1);
    for (size_t i = 0; i <= parts; ++i) bound[i] = (size_t)((uint64_t)count * i / parts);
    sort_threads(parts, [&](size_t i) {
        if (prepare) for (size_t r = bound[i]; r < bound[i + 1]; ++r) prepare(data[r]);
        std::stable_sort(data + bound[i], data + bound[i + 1], compare);
    });
    if (parts == 1) return data;
    scratch.reserve(count);
    T* from = data; T* to = scratch.data();
    for (size_t width = 1; width < parts; width *= 2) {
        sort_threads((parts + 2 * width - 1) / (2 * width), [&](size_t pair) {
            const size_t first = pair * 2 * width, middle = std::min(first + width, parts), last = std::min(first + 2 * width, parts);
            std::merge(from + bound[first], from + bound[middle], from + bound[middle], from + bound[last], to + bound[first], compare);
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
            if (!output) throw std::runtime_error("cannot write " + quoted_path(path) + ": " + io_error_text());
            flush_disk_output(output);
            output.close();
            if (!output) throw std::runtime_error("cannot close dense sort run " + quoted_path(path));
            if (count < chunk_records) break;
        }
    }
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
                    if (!output) throw std::runtime_error("cannot write " + quoted_path(path) + ": " + io_error_text());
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
                if (!output) throw std::runtime_error("cannot close dense sort merge " + quoted_path(path));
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
