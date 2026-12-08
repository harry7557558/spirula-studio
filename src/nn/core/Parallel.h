#pragma once
// Host thread sizing for inference.

#include "core/HardwareThreads.h"
#include "core/Parallel.h"

#include <algorithm>
#include <atomic>
#include <cstdint>

namespace nn {

namespace detail {
inline std::atomic<unsigned> parallel_thread_limit{0};
}

// Process-local cap, including the calling thread; zero restores automatic sizing.
inline void set_parallel_threads(unsigned threads) {
    detail::parallel_thread_limit.store(threads, std::memory_order_relaxed);
}

inline unsigned configured_parallel_threads() {
    return detail::parallel_thread_limit.load(std::memory_order_relaxed);
}

inline unsigned parallel_threads() {
    const unsigned limit = configured_parallel_threads();
    const unsigned hw = std::max(1u, spirula::hardware_threads());
    return limit ? std::min(limit, hw) : hw;
}

template <typename F>
void parallel_for(int64_t n, const F& body, int64_t min_chunk = 1) {
    if (n <= 0) return;
    spirula::parallel_for(n, body, parallel_threads(), min_chunk);
}

}  // namespace nn
