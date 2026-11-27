#pragma once

// An array that spills to a file once it outgrows its budget. Spilled records are read and
// written a block at a time, and appends gather in a tail buffer, so no access costs a system
// call of its own. Reads may run on several threads at once; a write needs the array to itself.

#include "dense/ExternalSort.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace spirula::dense {

template<class T> class DiskArray {
    static_assert(std::is_trivially_copyable_v<T>, "disk records must be trivially copyable");
    // Small blocks, and enough of them to hold a binary search's path as well as a scan.
    static constexpr size_t kBlocks = 16;
    static constexpr uint64_t kBlockBytes = 64u << 10, kTailBytes = 1u << 20;
public:
    DiskArray(std::filesystem::path file, uint64_t budget)
        : file_(std::move(file)), limit_(std::max<uint64_t>(1, budget / sizeof(T))),
          block_records_(std::clamp<uint64_t>(limit_ / (2 * kBlocks), 1, std::max<uint64_t>(1, kBlockBytes / sizeof(T)))),
          tail_limit_(std::clamp<uint64_t>(limit_ / 2, 1, std::max<uint64_t>(1, kTailBytes / sizeof(T)))) {}
    ~DiskArray() { clear(); }
    DiskArray(const DiskArray&) = delete;
    DiskArray& operator=(const DiskArray&) = delete;

    uint64_t size() const { return size_; }
    bool empty() const { return !size_; }
    bool spilled() const { return spilled_; }
    T front() const { return at(0); }

    void push_back(const T& value) {
        if (!spilled_) {
            if (values_.size() < limit_) {
                if (values_.size() == values_.capacity())
                    values_.reserve((size_t)std::min<uint64_t>(limit_, std::max<uint64_t>(1, values_.capacity() * 2)));
                values_.push_back(value); ++size_;
                return;
            }
            spill();
        }
        if (tail_.size() == tail_limit_) flush_tail();
        tail_.push_back(value); ++size_;
    }

    T at(uint64_t index) const {
        if (index >= size_) throw std::out_of_range("dense spill index");
        if (!spilled_) return values_[(size_t)index];
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (index >= stored_) return tail_[(size_t)(index - stored_)];
        return block(index).records[(size_t)(index % block_records_)];
    }
    T operator[](uint64_t index) const { return at(index); }

    void set(uint64_t index, const T& value) {
        if (index >= size_) throw std::out_of_range("dense spill index");
        if (!spilled_) { values_[(size_t)index] = value; return; }
        if (index >= stored_) { tail_[(size_t)(index - stored_)] = value; return; }
        auto& selected = block(index);
        selected.records[(size_t)(index % block_records_)] = value; selected.dirty = true;
    }

    void resize(uint64_t count) {
        if (count > size_) throw std::out_of_range("dense spill resize cannot add records");
        if (!count) { clear(); return; }
        if (!spilled_) values_.resize((size_t)count);
        else if (count >= stored_) tail_.resize((size_t)(count - stored_));
        else {
            tail_.clear(); close_stream();
            std::filesystem::resize_file(file_, count * sizeof(T));
            stored_ = count; open_stream(false);
        }
        size_ = count;
    }

    template<class Compare> void sort(Compare compare, uint64_t budget, const std::function<void()>& check = {}) {
        if (!spilled_) { std::stable_sort(values_.begin(),values_.end(),compare); return; }
        flush_tail(); close_stream();
        external_sort<T>(file_,ordered(),budget,compare,check);
        std::filesystem::remove(file_); std::filesystem::rename(ordered(),file_);
        open_stream(false);
    }

    void clear() noexcept {
        if (spilled_) {
            state_.reset();
            std::error_code error; std::filesystem::remove(file_, error);
            std::filesystem::remove(ordered(), error);
            std::vector<T>().swap(tail_);
        }
        values_.clear(); size_ = stored_ = 0; spilled_ = false;
    }

    struct Iterator {
        const DiskArray* array;
        uint64_t index;
        T operator*() const { return array->at(index); }
        Iterator& operator++() { ++index; return *this; }
        bool operator!=(const Iterator& other) const { return index != other.index; }
    };
    Iterator begin() const { return {this, 0}; }
    Iterator end() const { return {this, size_}; }

private:
    struct Block {
        uint64_t number = UINT64_MAX, used = 0;
        std::vector<T> records;
        bool dirty = false;
    };
    // Only a spilled array pays for a stream; most arrays hold one pixel's records and never spill.
    struct State {
        BufferedFileStream<std::fstream> stream;
        std::array<Block, kBlocks> blocks;
        uint64_t clock = 0;
        std::mutex mutex;
    };

    std::filesystem::path ordered() const { return file_.string() + ".ordered"; }

    void open_stream(bool create) {
        if (!state_) state_ = std::make_unique<State>();
        // One block per read: a stream's own default buffer would split it into 4 or 8 KiB calls.
        state_->stream.open(file_, std::ios::binary | std::ios::in | std::ios::out | (create ? std::ios::trunc : std::ios::openmode{}),
                            (size_t)(block_records_ * sizeof(T)));
        if (!state_->stream) throw std::runtime_error("cannot open dense spill file " + quoted_path(file_) + ": " + io_error_text());
    }

    // Writes changed blocks back; the cache is empty afterwards because the file is about to change.
    void close_stream() {
        for (auto& cached : state_->blocks) { write_block(cached); cached = Block{}; }
        state_->stream.close();
        if (!state_->stream) throw_write_failure(file_, 0, errno);
    }

    void write(uint64_t first, const T* records, size_t count) const {
        auto& stream = state_->stream;
        stream.clear(); stream.seekp((std::streamoff)(first * sizeof(T)));
        stream.write(reinterpret_cast<const char*>(records), (std::streamsize)(count * sizeof(T)));
        stream.flush();
        if (!stream) throw_write_failure(file_, count * sizeof(T), errno);
    }

    void spill() {
        open_stream(true); spilled_ = true;
        write(0, values_.data(), values_.size());
        stored_ = values_.size();
        std::vector<T>().swap(values_);
        tail_.reserve((size_t)tail_limit_);
    }

    void flush_tail() {
        if (tail_.empty()) return;
        write(stored_, tail_.data(), tail_.size());
        stored_ += tail_.size(); tail_.clear();
    }

    void write_block(Block& cached) const {
        if (!cached.dirty) return;
        write(cached.number * block_records_, cached.records.data(), cached.records.size());
        cached.dirty = false;
    }

    // The block holding `index`, which lies below `stored_`. A cached final block is read again
    // once the tail has been flushed past the records it holds.
    Block& block(uint64_t index) const {
        const uint64_t number = index / block_records_, offset = index % block_records_;
        Block* selected = nullptr;
        for (auto& cached : state_->blocks) {
            if (cached.number == number) { selected = &cached; break; }
            if (!selected || cached.used < selected->used) selected = &cached;
        }
        if (selected->number != number || offset >= selected->records.size()) {
            write_block(*selected);
            const uint64_t first = number * block_records_;
            selected->number = number;
            selected->records.resize((size_t)std::min(block_records_, stored_ - first));
            auto& stream = state_->stream;
            stream.clear(); stream.seekg((std::streamoff)(first * sizeof(T)));
            stream.read(reinterpret_cast<char*>(selected->records.data()), (std::streamsize)(selected->records.size() * sizeof(T)));
            if (!stream) { selected->number = UINT64_MAX; throw std::runtime_error("cannot read dense spill file"); }
        }
        selected->used = ++state_->clock;
        return *selected;
    }

    std::filesystem::path file_;
    uint64_t limit_, block_records_, tail_limit_, size_ = 0, stored_ = 0;
    std::vector<T> values_, tail_;
    bool spilled_ = false;
    std::unique_ptr<State> state_;
};

}  // namespace spirula::dense
