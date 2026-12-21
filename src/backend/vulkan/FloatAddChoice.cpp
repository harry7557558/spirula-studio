// Per-launch CAS / native float-add choice for the entries where the faster
// variant depends on the device (FloatAddSelector.h), and its GPU timing.
// A launch is one Auto resolve plus every dispatch recorded under it (a
// budgeted launch may be several ranges in several submissions): one
// timestamp pair per dispatch, summed, read once the timeline has passed it.
//
// SS_VK_FLOAT_ADD=auto (selector) | fixed (device list) | alt | cas | native;
// SS_VK_NATIVE_ATOMICS=0/1 pins every entry and wins.
// SS_VK_FLOAT_ADD_LOG=<csv>: one row per timed launch, summary at exit.

#include "backend/vulkan/VulkanPipelines.h"
#include "backend/vulkan/FloatAddSelector.h"

#include "core/Env.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace backend {
namespace vk {

namespace {

constexpr const char* kCandidates[] = {
    "rasterize_bwd.rasterize_bwd_2d",
    "appearance_chain.appearance_bwd",
    "multi_scale_loss.ppl_fwd",
};
constexpr int kNumCandidates = 3;
constexpr uint32_t kPairs = 1024;  // a split launch takes one per range
constexpr int kMaxUntimedLaunches = 3;

thread_local uint64_t t_key_size = 0;  // FloatAddSizeScope, 0 = workgroups

enum class Mode { Select, Fixed, Alternate, Cas, Native };

struct Launch {
    uint64_t index = 0;
    FloatAdd fadd = FloatAdd::Cas;
    FloatAddKey key;
    double work = 0;
    std::vector<uint32_t> pairs;
    uint32_t extent[3] = {0, 0, 0};  // grid, from the ranges seen
    bool lost = false;               // a range ran untimed
    StreamImpl* stream = nullptr;
    uint64_t before = 0;    // stream's last submit when the last range was recorded
    int ring = 0;           // its command buffer's slot in the stream's ring
    uint64_t begun = 0;     // that slot's StreamImpl::cb_begun then
};

struct EntryState {
    uint64_t launches = 0;
    int untimed = 0;  // reaching the limit disables exploration for this entry
    bool open = false;
    Launch cur;
    std::deque<Launch> pending;
    double ms[2] = {0, 0};  // summary: Cas, Native
    uint64_t n[2] = {0, 0};
};

struct State {
    std::mutex mu;
    Mode mode = Mode::Select;
    bool pinned_all = false;  // SS_VK_NATIVE_ATOMICS
    FILE* log = nullptr;
    VkQueryPool pool = VK_NULL_HANDLE;
    bool pool_failed = false;
    std::vector<uint32_t> free_pairs;
    EntryState entries[kNumCandidates];
    FloatAddBandit bandit = make_float_add_bandit();
};

State& state() {
    static State* s = [] {
        State* st = new State();  // leaked: runtime_shutdown tears it down
        if (const char* m = spirula::env("VK_FLOAT_ADD")) {
            if (!std::strcmp(m, "fixed")) st->mode = Mode::Fixed;
            else if (!std::strcmp(m, "alt")) st->mode = Mode::Alternate;
            else if (!std::strcmp(m, "cas")) st->mode = Mode::Cas;
            else if (!std::strcmp(m, "native")) st->mode = Mode::Native;
        }
        st->pinned_all = spirula::env("VK_NATIVE_ATOMICS") != nullptr;
        if (const char* path = spirula::env("VK_FLOAT_ADD_LOG"); path && path[0]) {
            st->log = std::fopen(path, "w");
            if (st->log)
                std::fprintf(st->log, "entry,launch,variant,gx,gy,gz,work,"
                                      "ranges,size_class,gpu_ms\n");
            else
                std::fprintf(stderr, "[spirula-vk] cannot write %s\n", path);
        }
        return st;
    }();
    return *s;
}

int candidate_index(const char* entry) {
    for (int i = 0; i < kNumCandidates; i++)
        if (!std::strcmp(entry, kCandidates[i])) return i;
    return -1;
}

bool ensure_pool(State& st) {
    if (st.pool != VK_NULL_HANDLE) return true;
    if (st.pool_failed) return false;
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2 * kPairs;
    VkQueryPool pool = VK_NULL_HANDLE;
    if (vkCreateQueryPool(Context::get().device(), &qci, nullptr, &pool) !=
        VK_SUCCESS) {
        st.pool_failed = true;
        return false;
    }
    st.pool = pool;
    for (uint32_t i = kPairs; i-- > 0;) st.free_pairs.push_back(i);
    return true;
}

void note_missing_timing(EntryState& e) {
    if (e.untimed < kMaxUntimedLaunches) ++e.untimed;
}

void release(State& st, Launch& l) {
    st.free_pairs.insert(st.free_pairs.end(), l.pairs.begin(), l.pairs.end());
    l.pairs.clear();
}

// Reads the launch if its last submission has completed; false = not yet.
bool try_read(State& st, int idx, Launch& l) {
    Context& ctx = Context::get();
    // A slot is begun again only once its submission completed; until then,
    // that submission is the slot's latest.
    if (l.stream->cb_begun[l.ring] == l.begun) {
        const uint64_t done = l.stream->cb_submitted[l.ring];
        if (done <= l.before || !ctx.reached(done)) return false;
    }
    double ms = 0;
    bool ok = !l.lost && !l.pairs.empty();
    const double ms_per_tick = ctx.caps().timestamp_period_ns * 1e-6;
    for (uint32_t p : l.pairs) {
        uint64_t ts[2] = {0, 0};
        if (vkGetQueryPoolResults(ctx.device(), st.pool, 2 * p, 2, sizeof(ts),
                                  ts, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT) != VK_SUCCESS ||
            ts[1] < ts[0]) {
            ok = false;
            break;
        }
        ms += (double)(ts[1] - ts[0]) * ms_per_tick;
    }
    EntryState& e = st.entries[idx];
    if (ok && ms > 0.0 && std::isfinite(ms)) {
        const int v = l.fadd == FloatAdd::Native ? kArmNative : kArmCas;
        if (e.untimed < kMaxUntimedLaunches) e.untimed = 0;
        e.ms[v] += ms;
        e.n[v]++;
        if (st.mode == Mode::Select) st.bandit.update(l.key, v, ms);
        if (st.log)
            std::fprintf(st.log, "%s,%llu,%s,%u,%u,%u,%.0f,%zu,%d,%.6f\n",
                         kCandidates[idx], (unsigned long long)l.index,
                         v ? "native" : "cas", l.extent[0], l.extent[1],
                         l.extent[2], l.work, l.pairs.size(),
                         l.key.size_class, ms);
    } else {
        note_missing_timing(e);
    }
    release(st, l);
    return true;
}

void close_launch(EntryState& e) {
    if (e.open) {
        if (!e.cur.pairs.empty()) e.pending.push_back(std::move(e.cur));
        else note_missing_timing(e);
    }
    e.cur = Launch{};
    e.open = false;
}

void harvest(State& st, int idx) {
    std::deque<Launch>& q = st.entries[idx].pending;
    bool wrote = false;
    while (!q.empty() && try_read(st, idx, q.front())) {
        q.pop_front();
        wrote = true;
    }
    if (wrote && st.log) std::fflush(st.log);
}

}  // namespace

FloatAddSizeScope::FloatAddSizeScope(uint64_t size) : saved_(t_key_size) {
    t_key_size = size;
}

FloatAddSizeScope::~FloatAddSizeScope() { t_key_size = saved_; }

FloatAdd choose_float_add(const char* entry_name, FloatAdd prior,
                          uint64_t groups, double work) {
    const int idx = candidate_index(entry_name);
    if (idx < 0) return prior;
    State& st = state();
    if (st.pinned_all) return prior;
    std::lock_guard<std::mutex> lock(st.mu);
    EntryState& e = st.entries[idx];
    const bool timed = (st.log || st.mode == Mode::Select) &&
                       Context::get().caps().timestamps && ensure_pool(st);
    const FloatAddKey key{idx,
                          float_add_size_class(t_key_size ? t_key_size : groups)};
    // The previous launch has normally finished: count it before choosing, or
    // a re-probed arm is picked twice.
    if (timed) {
        close_launch(e);
        harvest(st, idx);
    }
    FloatAdd fadd = prior;
    switch (st.mode) {
        case Mode::Select:
            // An entry's first launch runs unsplit (no rate yet, see
            // DispatchBudget.cpp): give it the variant it had before.
            if (timed && e.untimed < kMaxUntimedLaunches && e.launches > 0)
                fadd = st.bandit.sample(key) == kArmNative ? FloatAdd::Native
                                                           : FloatAdd::Cas;
            break;
        case Mode::Fixed: break;
        case Mode::Cas: fadd = FloatAdd::Cas; break;
        case Mode::Native: fadd = FloatAdd::Native; break;
        case Mode::Alternate:
            if (e.launches % 2)
                fadd = prior == FloatAdd::Cas ? FloatAdd::Native
                                              : FloatAdd::Cas;
            break;
    }
    if (timed && (st.log || e.untimed < kMaxUntimedLaunches)) {
        e.cur.index = e.launches;
        e.cur.fadd = fadd;
        e.cur.key = key;
        e.cur.work = work;
        e.open = true;
    }
    e.launches++;
    return fadd;
}

int float_add_ts_begin(VkCommandBuffer cb, const char* entry_name,
                       FloatAdd fadd) {
    const int idx = candidate_index(entry_name);
    if (idx < 0) return -1;
    State& st = state();
    std::lock_guard<std::mutex> lock(st.mu);
    EntryState& e = st.entries[idx];
    if (!e.open || e.cur.fadd != fadd) return -1;
    if (st.free_pairs.empty()) {
        e.cur.lost = true;
        return -1;
    }
    const uint32_t p = st.free_pairs.back();
    st.free_pairs.pop_back();
    e.cur.pairs.push_back(p);
    vkCmdResetQueryPool(cb, st.pool, 2 * p, 2);
    // BOTTOM, as gpu_ts_begin: the start waits for the previous dispatch.
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, st.pool,
                        2 * p);
    return (int)(idx * kPairs + p);
}

void float_add_ts_end(VkCommandBuffer cb, int handle, StreamImpl* s,
                      const uint32_t* base, uint32_t gx, uint32_t gy,
                      uint32_t gz) {
    if (handle < 0) return;
    State& st = state();
    std::lock_guard<std::mutex> lock(st.mu);
    Launch& l = st.entries[handle / kPairs].cur;
    const uint32_t p = (uint32_t)handle % kPairs;
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, st.pool,
                        2 * p + 1);
    const uint32_t count[3] = {gx, gy, gz};
    for (int i = 0; i < 3; i++)
        l.extent[i] = std::max(l.extent[i], (base ? base[i] : 0) + count[i]);
    l.stream = s;
    l.before = s->last_value;
    l.ring = s->cur;
    l.begun = s->cb_begun[s->cur];
}

void float_add_shutdown() {
    State& st = state();
    std::lock_guard<std::mutex> lock(st.mu);
    if (st.log) {
        for (int i = 0; i < kNumCandidates; i++) {
            close_launch(st.entries[i]);
            harvest(st, i);
        }
        st.bandit.for_each_key([](const FloatAddKey& k,
                                  const std::vector<FloatAddBandit::Stat>& a,
                                  int best) {
            std::fprintf(stderr,
                         "[spirula-vk] float add select %s class %d: cas "
                         "%.4f ms (n %.0f), native %.4f ms (n %.0f) -> %s\n",
                         kCandidates[k.entry], k.size_class, a[0].mean(),
                         a[0].count, a[1].mean(), a[1].count,
                         best == kArmNative ? "native"
                         : best == kArmCas  ? "cas"
                                            : "-");
        });
        std::fprintf(stderr, "[spirula-vk] float add, mean GPU ms per launch "
                             "(cas | native):\n");
        for (int i = 0; i < kNumCandidates; i++) {
            const EntryState& e = st.entries[i];
            if (!e.n[0] && !e.n[1]) continue;
            std::fprintf(stderr, "  %-34s %9.4f (%llu) | %9.4f (%llu)\n",
                         kCandidates[i], e.n[0] ? e.ms[0] / e.n[0] : 0.0,
                         (unsigned long long)e.n[0],
                         e.n[1] ? e.ms[1] / e.n[1] : 0.0,
                         (unsigned long long)e.n[1]);
        }
        std::fclose(st.log);
        st.log = nullptr;
    }
    if (st.pool != VK_NULL_HANDLE)
        vkDestroyQueryPool(Context::get().device(), st.pool, nullptr);
    st.pool = VK_NULL_HANDLE;
    st.free_pairs.clear();
    for (EntryState& e : st.entries) {
        close_launch(e);
        e.pending.clear();
    }
}

}  // namespace vk
}  // namespace backend
