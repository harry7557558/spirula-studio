#pragma once
// Backend-neutral device runtime, covering exactly the CUDA runtime surface
// the engine layer and Tensor.h use today (audited 2026-07: cudaMemcpy[Async],
// cudaMemset[Async], cudaMalloc/Free, cudaMallocHost/FreeHost, cudaEvent*,
// cudaDeviceSynchronize, streams). Engine .cpp files call these instead of
// cuda* directly; the ~54 existing call sites migrate mechanically.
//
// CUDA backend (the default; anything except -DSS_BACKEND_VULKAN):
// inline wrappers over cudart (zero-cost), included at the bottom of this
// header. Vulkan backend: suballocating pool + staging-buffer copies + fence
// waits (VkSplat model, see backend/README.md).
//
// Device memory is addressed by plain pointers. On Vulkan this presumes
// VK_KHR_buffer_device_address (core 1.2, supported by MoltenVK) so that a
// 64-bit device address behaves pointer-like end to end, including inside
// Slang kernels. The fallback — opaque buffer handle + offset — would ripple
// through Tensor.h and is documented as a rejected-unless-forced alternative.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/Env.h"

struct CUstream_st;

namespace backend {

enum class MemcpyKind {
    HostToDevice,
    DeviceToHost,
    DeviceToDevice,
    Auto,  // cudaMemcpyDefault; Vulkan resolves by address range
};

// Opaque queue/stream token. Under the CUDA backend this IS cudaStream_t
// (forward-declared, so this header stays CUDA-include-free): declarations
// using backend::Stream and .cu definitions using cudaStream_t are the same
// type — no casts anywhere. Vulkan: command-batch handle (single compute
// queue; batches delimit submission like VkSplat's DEVICE_GUARD scopes).
#ifndef SS_BACKEND_VULKAN
using Stream = struct CUstream_st*;  // == cudaStream_t
#else
using Stream = void*;
#endif
inline constexpr Stream kDefaultStream = nullptr;

// --- device enumeration / selection ---
// A process runs on ONE device, picked lazily on the first device operation.
// Enumeration is side-effect-free (it does not initialize the backend), so
// apps can list devices and call device_select before starting work.

// A GPU + driver that passes the feature checks yet is known to fail training.
enum class DeviceIssue {
    NoneKnown,
    // AMD's Windows driver without native fp32 buffer atomic add (Radeon RX
    // 6000 series and older) and without fp32 atomic exchange to work around
    // it: training crashes or diverges. Issue #23.
    AmdWindowsFloatAtomics,
};

struct DeviceInfo {
    char name[256];       // human-readable device name ("" if index invalid)
    const char* type;     // "discrete"|"integrated"|"virtual"|"cpu"|"other"
                          // (static storage)
    std::string uuid;     // canonical uuid:<hex>; empty when unavailable
    uint64_t vram_bytes;  // device-local memory
    bool usable;          // meets the backend's feature requirements
    DeviceIssue issue = DeviceIssue::NoneKnown;
#ifdef SS_BACKEND_VULKAN
    const char* driver = "";  // reported name and version (static storage)
#endif
};
// Number of devices visible to the backend (0: none / no driver).
int device_count();
// Info for device `index` in [0, device_count()).
DeviceInfo device_info(int index);
// Selects the device used by all subsequent backend work. Call before the
// first device operation. Returns false if `index` is out of range or not
// usable, or if the backend already initialized on a different device.
bool device_select(int index);
#ifndef SS_BACKEND_VULKAN
// CUDA current-device state is per thread; each worker must bind before device
// work. Returns false when the selected device can no longer be made current.
bool device_bind();
#endif
#ifdef SS_BACKEND_VULKAN
// Fresh device-local allocation headroom for an enumerated ordinal. Does not
// select or initialize a device. Zero means exhausted or unavailable.
uint64_t device_vram_headroom(int index);
// Selects by a Vulkan selector; prefer it over device_select, since an ordinal
// is reinterpreted by every enumeration. Returns false on an unknown,
// ambiguous or unusable selector.
bool device_select_identity(const char* selector);
// Detail from the last failed identity selection, or empty after success.
std::string device_selection_error();
// Canonical selector of device `index`, "" when the index is invalid or the
// driver reported no UUID (the only case a caller must fall back to an ordinal).
std::string device_selector(int index);
// Canonical selector of the device in use -- or, before initialization, of the
// one that would be picked.
std::string device_current_selector();
// True when `selector` resolves to the device already in use. False before the
// backend initializes.
bool device_identity_matches_current(const char* selector);
// Index of the device a request would select, without selecting it: `selector`
// as the user gave it ("" is Auto), or with `explicit_set` false SS_VK_DEVICE
// first. -1 when nothing usable matches.
int device_resolve(const std::string& selector, bool explicit_set);
#endif
// Index of the device in use — or, before the backend initializes, the one
// it would pick (explicit selection, then backend env override, then
// auto-score). -1 if no usable device.
int device_current();

// --- device memory usage (best-effort, for status/telemetry UIs) ---
// Snapshot of VRAM usage on the current device. Each field is independently
// optional: a backend leaves a value at 0 with its has_* flag false when the
// corresponding query is unavailable (no driver support, extension missing,
// no device selected yet). Callers must fall back on the flags rather than
// treat 0 as "empty". Never throws; cheap enough to poll per frame.
struct MemoryUsage {
    uint64_t process_bytes = 0;  // device memory allocated by THIS process
    uint64_t process_peak_bytes = 0;  // process_bytes' high-water since memory_peak_reset
    uint64_t used_bytes = 0;     // device memory in use system-wide (all apps)
    uint64_t total_bytes = 0;    // device-local memory capacity
    // System commit still free, where device allocations are charged to it
    // (Windows): a second ceiling, below the VRAM when the page file is small.
    uint64_t commit_free_bytes = 0;
    bool has_process = false;
    bool has_used = false;
    bool has_total = false;
    bool has_commit = false;
};
MemoryUsage memory_usage();
// Restarts process_peak_bytes from what the process holds now.
void memory_peak_reset();

// --- memory ---
void* device_malloc(size_t bytes);
// CONTRACT: device_free must ensure all in-flight device work that may
// reference the allocation completes before the memory is reclaimed
// (cudaFree's implicit sync). DeviceScratch::acquire relies on this when
// growing under a live queue.
void  device_free(void* ptr);
void* host_malloc_pinned(size_t bytes);  // cudaMallocHost / persistently-mapped staging
void  host_free_pinned(void* ptr);

const char* last_error();

// --- out-of-memory reporting ---
// device_malloc returns null on failure (cudaMalloc semantics), and most call
// sites cannot recover -- they need to abort with a message a user can act on
// rather than dereference the null. These helpers build that message from
// memory_usage()/device_info() so it names the size that failed and what the
// device already holds, and works identically on both backends.
inline std::string _fmt_bytes(uint64_t bytes) {
    char buf[32];
    double mib = (double)bytes / (1024.0 * 1024.0);
    if (mib >= 1024.0) std::snprintf(buf, sizeof buf, "%.2f GiB", mib / 1024.0);
    else               std::snprintf(buf, sizeof buf, "%.0f MiB", mib);
    return buf;
}
// `what` optionally names the buffer being allocated (for diagnostics).
[[noreturn]] inline void throw_out_of_memory(size_t bytes,
                                             const char* what = nullptr) {
    const char* err = last_error();
    MemoryUsage m = memory_usage();
    DeviceInfo d = device_info(device_current());
    std::string msg = err ? std::string("GPU allocation failed: ") + err +
                                "; could not allocate " + _fmt_bytes(bytes)
                          : "out of GPU memory: could not allocate " +
                                _fmt_bytes(bytes);
    if (what && what[0]) { msg += " for "; msg += what; }
    if (d.name[0]) { msg += " on "; msg += d.name; }
    msg += ".";
    if (m.has_used && m.has_total)
        msg += " Device memory in use: " + _fmt_bytes(m.used_bytes) + " / " +
               _fmt_bytes(m.total_bytes) + ".";
    if (m.has_process)
        msg += " Used by this process: " + _fmt_bytes(m.process_bytes) + ".";
    if (m.has_commit && m.commit_free_bytes < (uint64_t)bytes + (1ull << 30))
        msg += " Windows has only " + _fmt_bytes(m.commit_free_bytes) +
               " of commit charge left, and every GPU allocation reserves commit:"
               " a larger page file or closing other applications raises the"
               " effective VRAM limit.";
    msg += err ? " If the device is out of memory, try"
               : " Try";
    msg += " a smaller model (fewer splats / SH), a lower "
           "training image resolution, or a GPU with more memory.";
    throw std::runtime_error(msg);
}
// SS_VRAM_TRACE=<MiB>: print every checked allocation at least that large, with
// the process total it brings, to find the step that sets the peak.
inline size_t vram_trace_bytes() {
    static const size_t v = [] {
        const char* e = spirula::env("VRAM_TRACE");
        return e && e[0] ? (size_t)(std::strtod(e, nullptr) * 1048576.0) : SIZE_MAX;
    }();
    return v;
}
// device_malloc that throws the friendly OOM error above instead of returning
// null. A zero-byte request still returns null (a valid no-op allocation).
inline void* device_malloc_checked(size_t bytes, const char* what = nullptr) {
    void* ptr = device_malloc(bytes);
    if (!ptr && bytes > 0) throw_out_of_memory(bytes, what);
    if (bytes >= vram_trace_bytes()) {
        const MemoryUsage m = memory_usage();
        std::fprintf(stderr, "[vram] +%.1f MiB %s -> %.1f MiB (peak %.1f)\n",
                     bytes / 1048576.0, what ? what : "?",
                     m.process_bytes / 1048576.0, m.process_peak_bytes / 1048576.0);
    }
    return ptr;
}

void memcpy_sync(void* dst, const void* src, size_t bytes, MemcpyKind kind);
void memcpy_async(void* dst, const void* src, size_t bytes, MemcpyKind kind,
                  Stream stream = kDefaultStream);
void memset_sync(void* dst, int value, size_t bytes);
void memset_async(void* dst, int value, size_t bytes,
                  Stream stream = kDefaultStream);

// True if `ptr` is a device (or managed) address; false for null and pageable
// host pointers, which engine inputs get staged from. Vulkan: an address-range
// check against the pool's buffer-device-address spans.
bool is_device_pointer(const void* ptr);

// --- synchronization ---
void device_synchronize();
void stream_synchronize(Stream stream = kDefaultStream);

// --- events (async-readback fencing and perf timing) ---
struct Event;  // opaque per-backend
Event* event_create(bool enable_timing);
Event* try_create_timing_event();  // nullptr if optional timing is unavailable
void   event_record(Event* event, Stream stream = kDefaultStream);
void   event_synchronize(Event* event);
void   event_destroy(Event* event);
float  event_elapsed_ms(Event* start, Event* end);  // requires enable_timing

// --- per-dispatch timing (the step breakdown, docs/notes/step-timing.md) ---
// While armed, each kernel dispatch, fill and copy is bracketed by device
// timestamps and tagged with its recording thread's tag. Vulkan only.
struct DispatchTime {
    const char* entry;   // "module.entry", "@fill" or "@copy"; static storage
    uint16_t tag;
    bool foreign;        // recorded by a thread other than the one that armed
    double ms;
};
void dispatch_timing_arm();
// Drains the device, appends what the armed span recorded and disarms; false
// when nothing could be timed (no timestamps, or the CUDA backend).
bool dispatch_timing_collect(std::vector<DispatchTime>& out);

namespace detail {
inline thread_local uint16_t g_dispatch_tag = 0;
}
inline void dispatch_timing_set_tag(uint16_t tag) { detail::g_dispatch_tag = tag; }
inline uint16_t dispatch_timing_tag() { return detail::g_dispatch_tag; }

}  // namespace backend

#ifndef SS_BACKEND_VULKAN
#include "backend/cuda/BackendRuntimeCuda.h"
#endif
