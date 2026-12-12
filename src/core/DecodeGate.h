#pragma once

// Limits how much decode work runs at once: a byte budget and a count. A job
// larger than the budget still runs, alone. Header-only like HostMemory.h.

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <mutex>

namespace spirula {

class DecodeGate {
public:
    DecodeGate(size_t budget_bytes, int max_jobs) : budget_(budget_bytes), max_jobs_(max_jobs) {}

    // Held for the lifetime of the object; blocks in the constructor.
    class Hold {
    public:
        Hold(DecodeGate& gate, size_t bytes) : gate_(gate), bytes_(bytes) { gate_.enter(bytes_); }
        ~Hold() { gate_.leave(bytes_); }
        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;

    private:
        DecodeGate& gate_;
        size_t bytes_;
    };

private:
    void enter(size_t bytes) {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait(lock, [&] {
            if (jobs_ == 0) return true;
            return jobs_ < max_jobs_ && used_ + bytes <= budget_;
        });
        jobs_++;
        used_ += bytes;
    }

    void leave(size_t bytes) {
        {
            std::lock_guard<std::mutex> lock(mu_);
            jobs_--;
            used_ -= std::min(used_, bytes);
        }
        cv_.notify_all();
    }

    std::mutex mu_;
    std::condition_variable cv_;
    const size_t budget_;
    const int max_jobs_;
    size_t used_ = 0;
    int jobs_ = 0;
};

}  // namespace spirula
