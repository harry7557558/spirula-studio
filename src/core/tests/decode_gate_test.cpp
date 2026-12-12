// DecodeGate: the most that runs at once, and that an oversized job still runs.

#include "core/DecodeGate.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void expect(const char* name, bool ok) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", name);
    if (!ok) failures++;
}

// Runs `threads` jobs of `bytes` each through a gate; returns the most in flight at once.
int peak_in_flight(spirula::DecodeGate& gate, int threads, size_t bytes) {
    std::atomic<int> now{0}, peak{0};
    std::vector<std::thread> pool;
    for (int i = 0; i < threads; i++) {
        pool.emplace_back([&] {
            spirula::DecodeGate::Hold hold(gate, bytes);
            const int n = ++now;
            int seen = peak.load();
            while (n > seen && !peak.compare_exchange_weak(seen, n)) {}
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            --now;
        });
    }
    for (std::thread& t : pool) t.join();
    return peak.load();
}

}  // namespace

int main() {
    {
        spirula::DecodeGate gate(300, 100);
        expect("bytes: 100-byte jobs under a 300 budget run three at a time",
               peak_in_flight(gate, 12, 100) == 3);
    }
    {
        spirula::DecodeGate gate(1000000, 2);
        expect("count: small jobs under a count of 2 run two at a time",
               peak_in_flight(gate, 12, 1) == 2);
    }
    {
        spirula::DecodeGate gate(100, 4);
        expect("oversized: jobs above the budget run one at a time, and run",
               peak_in_flight(gate, 6, 500) == 1);
    }
    std::printf("\n%d failures\n", failures);
    return failures ? 1 : 0;
}
