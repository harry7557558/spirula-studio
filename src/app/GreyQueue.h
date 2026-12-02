#pragma once

// The far side of a grey scan (app/FrameDecode.h): decoding is the GPU's and
// what reads the frames is the CPU's, so they overlap -- the decoder fills a
// short queue and one thread of this object's works through it.

#include "app/FrameDecode.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace app {

class GreyQueue {
public:
    using Consume = std::function<void(GreyInstant& instant)>;

    explicit GreyQueue(Consume consume, size_t depth = 4)
        : consume_(std::move(consume)), depth_(depth), worker_([this] { run(); }) {}
    ~GreyQueue() { finish(); }
    GreyQueue(const GreyQueue&) = delete;
    GreyQueue& operator=(const GreyQueue&) = delete;

    // What the decoder is handed: blocks while `depth` instants are waiting.
    GreySink sink() {
        return [this](GreyInstant& instant) {
            std::unique_lock<std::mutex> lk(mu_);
            room_.wait(lk, [&] { return queue_.size() < depth_; });
            queue_.push_back(std::move(instant));
            lk.unlock();
            work_.notify_one();
            return true;
        };
    }

    // Returns once everything handed in has been consumed. Idempotent.
    void finish() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            feeding_ = false;
        }
        work_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

private:
    void run() {
        for (;;) {
            GreyInstant s;
            {
                std::unique_lock<std::mutex> lk(mu_);
                work_.wait(lk, [&] { return !queue_.empty() || !feeding_; });
                if (queue_.empty()) return;
                s = std::move(queue_.front());
                queue_.pop_front();
            }
            room_.notify_one();
            consume_(s);
        }
    }

    Consume consume_;
    size_t depth_;
    std::deque<GreyInstant> queue_;
    std::mutex mu_;
    std::condition_variable room_, work_;
    bool feeding_ = true;
    std::thread worker_;
};

}  // namespace app
