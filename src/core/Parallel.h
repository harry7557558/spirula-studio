#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

namespace spirula {

// Calls body(begin, end) on disjoint ranges and joins before returning.
template <typename F>
void parallel_for(int64_t n, const F& body, unsigned thread_limit, int64_t min_chunk = 1) {
    if (n <= 0) return;
    const int64_t workers = std::min<int64_t>(thread_limit, 1 + (n - 1) / min_chunk);
    if (workers <= 1) {
        body(int64_t{0}, n);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve((size_t)workers - 1);

    std::mutex err_mu;
    std::exception_ptr err;
    auto run = [&](int64_t lo, int64_t hi) {
        try {
            body(lo, hi);
        } catch (...) {
            std::lock_guard<std::mutex> lock(err_mu);
            if (!err) err = std::current_exception();
        }
    };

    const int64_t chunk = 1 + (n - 1) / workers;
    int64_t lo = chunk;
    try {
        while (lo < n) {
            const int64_t hi = lo + std::min(chunk, n - lo);
            pool.emplace_back([&run, lo, hi] { run(lo, hi); });
            lo = hi;
        }
    } catch (const std::system_error&) {
        // Thread creation can exhaust stack space or the process's thread quota.
        run(lo, n);
    } catch (...) {
        for (auto& t : pool) t.join();
        throw;
    }
    run(0, chunk);
    for (auto& t : pool) t.join();
    if (err) std::rethrow_exception(err);
}

}  // namespace spirula
