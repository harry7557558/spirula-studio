#pragma once

// Worker-pool sizing for every subsystem, under one CPU thread limit: Settings >
// General in the GUI, --cpu-threads or SS_CPU_THREADS on the command line (see
// app/CpuThreads.h). On Windows std::thread::hardware_concurrency() is answered
// by the installed msvcp140.dll, and before 14.50 that counts only the calling
// thread's processor group (at most 64 logical processors, microsoft/STL#5453).
// Header-only like core/Env.h, and without <windows.h>, whose near/far macros
// break code that includes this.

#include <algorithm>
#include <atomic>
#include <thread>
#ifdef _OPENMP
#include <omp.h>
#endif

#ifdef _WIN32
extern "C" __declspec(dllimport) unsigned long __stdcall GetActiveProcessorCount(unsigned short);
#endif

namespace spirula {

namespace detail {
inline std::atomic<unsigned> cpu_thread_limit{0};
}

// Logical processors across all groups; 0 when unknown, as hardware_concurrency().
// Windows 10 and Server 2019 keep a process in one group, where the extra workers
// share it; spreading them with SetThreadGroupAffinity is the fix if that matters.
inline unsigned logical_processors() {
    static const unsigned count = [] {
#ifdef _WIN32
        if (const unsigned long n = GetActiveProcessorCount(0xffff)) return (unsigned)n;  // ALL_PROCESSOR_GROUPS
#endif
        return std::thread::hardware_concurrency();
    }();
    return count;
}

// 0 = every logical processor. Pools already running keep their size.
inline unsigned cpu_thread_limit() { return detail::cpu_thread_limit.load(std::memory_order_relaxed); }
inline void set_cpu_thread_limit(unsigned n) { detail::cpu_thread_limit.store(n, std::memory_order_relaxed); }

// The threads a pool may use: the limit, else every logical processor; 0 when
// unknown. Memory budgets cut further where a worker holds large buffers.
inline unsigned hardware_threads() {
    const unsigned hw = logical_processors(), limit = cpu_thread_limit();
    return limit && (!hw || limit < hw) ? limit : hw;
}

// An explicit count held to the limit; as given without one.
inline int limit_threads(int n) {
    const unsigned limit = cpu_thread_limit();
    return limit && n > (int)limit ? (int)limit : n;
}

// For num_threads() on every OpenMP parallel region: a thread's default team is
// its own (omp_set_num_threads reaches no other thread), so the limit is applied
// per region, to what omp_set_num_threads or OMP_NUM_THREADS left this thread.
inline int omp_threads() {
#ifdef _OPENMP
    return std::max(1, limit_threads(omp_get_max_threads()));
#else
    return (int)std::max(1u, hardware_threads());
#endif
}

}  // namespace spirula
