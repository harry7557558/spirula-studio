#pragma once

// The dense step's CPU threads: whole references run as queued tasks, and the rows of the
// pair being added borrow whichever threads are idle. One pool, so `cpu_workers` bounds both.

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace spirula::dense {

class WorkerPool {
public:
    explicit WorkerPool(unsigned threads) {
        for (unsigned i = 0; i < threads; ++i) threads_.emplace_back([this] { serve(); });
    }
    ~WorkerPool() {
        { std::lock_guard<std::mutex> lock(mutex_); quit_ = true; }
        wake_.notify_all();
        for (auto& thread : threads_) thread.join();
    }
    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;

    unsigned threads() const { return (unsigned)threads_.size(); }

    // Queued behind earlier tasks. The destructor runs what is still queued, so a future never dangles.
    template<class Function> auto submit(Function function) -> std::future<decltype(function())> {
        auto task = std::make_shared<std::packaged_task<decltype(function())()>>(std::move(function));
        auto result = task->get_future();
        push([task] { (*task)(); }, false);
        return result;
    }

    // body(0..count-1) on the caller and on idle threads; returns once every call has, and
    // rethrows the first exception. Calls are unordered: `body` owns any ordering it needs.
    void run(size_t count, const std::function<void(size_t)>& body) {
        auto job = std::make_shared<Job>();
        job->count = count; job->body = &body;
        const size_t helpers = std::min<size_t>(threads_.size(), count ? count - 1 : 0);
        for (size_t i = 0; i < helpers; ++i) push([job] { job->help(); }, true);
        job->work();
        std::unique_lock<std::mutex> lock(job->mutex);
        // A helper that starts after this sees `closed` and never touches `body`.
        job->closed = true;
        job->idle.wait(lock, [&] { return !job->active; });
        if (job->failure) std::rethrow_exception(job->failure);
    }

private:
    struct Job {
        size_t count = 0;
        const std::function<void(size_t)>* body = nullptr;
        std::mutex mutex;
        std::condition_variable idle;
        size_t next = 0, active = 0;
        bool closed = false;
        std::exception_ptr failure;

        void work() {
            for (;;) {
                size_t index;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if (failure || next >= count) return;
                    index = next++;
                }
                try { (*body)(index); }
                catch (...) {
                    std::lock_guard<std::mutex> lock(mutex);
                    if (!failure) failure = std::current_exception();
                }
            }
        }
        void help() {
            { std::lock_guard<std::mutex> lock(mutex); if (closed) return; ++active; }
            work();
            { std::lock_guard<std::mutex> lock(mutex); --active; }
            idle.notify_all();
        }
    };

    // Row helpers go first: they are short, and the pair they belong to feeds every reference.
    void push(std::function<void()> task, bool first) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (first) tasks_.push_front(std::move(task)); else tasks_.push_back(std::move(task));
        }
        wake_.notify_one();
    }

    void serve() {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [&] { return quit_ || !tasks_.empty(); });
                if (tasks_.empty()) return;
                task = std::move(tasks_.front()); tasks_.pop_front();
            }
            task();
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> tasks_;
    std::vector<std::thread> threads_;
    bool quit_ = false;
};

}  // namespace spirula::dense
