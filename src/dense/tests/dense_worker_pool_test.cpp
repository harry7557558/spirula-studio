// WorkerPool: every index once, on a busy pool too; exceptions reach the caller; queued tasks finish.
#include "dense/WorkerPool.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>

using spirula::dense::WorkerPool;

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
}

int main() {
    try {
        for (unsigned threads : {1u, 3u, 8u}) {
            WorkerPool pool(threads);
            for (size_t count : {size_t{0}, size_t{1}, size_t{2}, size_t{1000}}) {
                std::vector<std::atomic<int>> seen(count);
                pool.run(count, [&](size_t i) { ++seen[i]; });
                for (auto& value : seen) require(value == 1, "an index did not run exactly once");
            }
            bool thrown = false;
            std::atomic<int> after{0};
            try { pool.run(64, [&](size_t i) { if (i == 5) throw std::runtime_error("row failed"); ++after; }); }
            catch (const std::runtime_error&) { thrown = true; }
            require(thrown, "an exception in a row did not reach the caller");
            pool.run(8, [&](size_t) { ++after; });
            require(after >= 8, "the pool did not survive a failed run");
        }
        {
            // Long tasks hold every thread: the caller still finishes its rows alone.
            WorkerPool pool(2);
            std::atomic<bool> release{false};
            std::vector<std::future<int>> held;
            for (int i = 0; i < 2; ++i)
                held.push_back(pool.submit([&, i] { while (!release) std::this_thread::yield(); return i; }));
            std::atomic<int> rows{0};
            for (int repeat = 0; repeat < 50; ++repeat) pool.run(16, [&](size_t) { ++rows; });
            require(rows == 800, "rows were lost while the pool was busy");
            release = true;
            require(held[0].get() == 0 && held[1].get() == 1, "a queued task returned the wrong value");
        }
        std::atomic<int> finished{0};
        {
            WorkerPool pool(1);
            for (int i = 0; i < 20; ++i) pool.submit([&] { std::this_thread::sleep_for(std::chrono::milliseconds(1)); ++finished; });
        }
        require(finished == 20, "the pool dropped queued tasks when it was destroyed");
        std::printf("PASS worker pool rows, failures, busy threads and shutdown\n");
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr, "FAIL: %s\n", error.what()); return 1; }
}
