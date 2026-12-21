#pragma once
// Chooses the bilateral-grid grid-gradient backward implementation at runtime
// per (family, resolution, grid shape): the arm tables and the SS_BILAGRID_BWD
// pin over core/ContextualBandit.h. Host-only, header-only; reward is GPU ms
// (backend::event_elapsed_ms).

#include <cstdio>
#include <cstdlib>
#include <string>
#include <tuple>
#include <vector>
#include "core/ContextualBandit.h"
#include "core/Env.h"

namespace spirula {
namespace bilagrid {

// ---------------------------------------------------------------------------
// Arms
// ---------------------------------------------------------------------------

enum class BwdImpl : int { V1Gather = 0, V2Scatter = 1 };

// One arm = one concrete backward launch config.
struct BwdArm {
    BwdImpl impl;
    // Footprint-split tuning for V1Gather (feeds mult_x/mult_y in the launcher;
    // small -> aggressive split / more parallelism + atomics, large -> collapses
    // to the no-split path / minimal atomics + max serial work). Ignored (-1)
    // for V2Scatter.
    int target_tile_size;
    // Never explored by the bandit; reachable only by pinning SS_BILAGRID_BWD.
    bool opt_in = false;
};

// Arm sets are PER BILAGRID TYPE and TUNABLE: edit these tables after profiling
// on real hardware/datasets.
//
// v1 tile sizes span the useful range 2..8. The optimum is BOTH resolution- and
// hardware-dependent and is often NON-power-of-2: benchmarks show tile=3 winning
// at low resolution (everywhere), tile=5 at mid, tile=5/8 at high (NVIDIA/AMD
// differ) -- so 4 and 6 are included to fill the 3-5 and 5-8 gaps. Tiles >=13
// collapse to mult=1 (one thread serially scans a whole cell footprint) at all
// but extreme resolutions and never won, so they are dropped.

// PPISP (9-channel, nonlinear): tile-only. v2's atomic scatter was measured
// slower than v1 at every tested resolution/GPU (catastrophic on AMD: up to
// 384 ms), so it is opt-in -- exploring it only wastes warmup.
inline const std::vector<BwdArm>& ppisp_arms() {
    static const std::vector<BwdArm> arms = {
        { BwdImpl::V1Gather, 2 }, { BwdImpl::V1Gather, 3 },
        { BwdImpl::V1Gather, 4 }, { BwdImpl::V1Gather, 5 },
        { BwdImpl::V1Gather, 6 }, { BwdImpl::V1Gather, 8 },
        { BwdImpl::V2Scatter, -1, true },
    };
    return arms;
}

// Affine (12-channel, LINEAR): tiles + opt-in v2. v2 fires 8x12 atomics per
// pixel into a 2048-cell table: seconds at full resolution on an iGPU, which
// outlives the 2 s Windows GPU watchdog and loses the device (Strix Halo).
inline const std::vector<BwdArm>& affine_arms() {
    static const std::vector<BwdArm> arms = {
        { BwdImpl::V1Gather, 2 }, { BwdImpl::V1Gather, 3 },
        { BwdImpl::V1Gather, 4 }, { BwdImpl::V1Gather, 5 },
        { BwdImpl::V1Gather, 6 }, { BwdImpl::V1Gather, 8 },
        { BwdImpl::V2Scatter, -1, true },
    };
    return arms;
}

// Log-linear (9-channel, nonlinear exp-diagonal): shares PPISP's table, and its
// v2 loses the same way (8 ms NV / 173 ms AMD vs tile ~0.6-0.9 ms).
inline const std::vector<BwdArm>& loglinear_arms() { return ppisp_arms(); }

// Depth (2-channel) / normal (3-channel): GT-side grids, needs_image_grad=false.
// v2 loses worst of all here -- the tiny geometry grid (4x8x8) puts thousands of
// pixels on every cell, ~50x the v1 gather.
inline const std::vector<BwdArm>& depth_arms() { return ppisp_arms(); }
inline const std::vector<BwdArm>& normal_arms() { return ppisp_arms(); }

// Unit tests only: the shipping tables keep v2 opt-in, which would leave the
// bandit's v2 paths uncovered.
inline const std::vector<BwdArm>& default_arms() {
    static const std::vector<BwdArm> arms = {
        { BwdImpl::V1Gather, 2 }, { BwdImpl::V1Gather, 3 },
        { BwdImpl::V1Gather, 4 }, { BwdImpl::V1Gather, 5 },
        { BwdImpl::V1Gather, 6 }, { BwdImpl::V1Gather, 8 },
        { BwdImpl::V2Scatter, -1 },
    };
    return arms;
}

// ---------------------------------------------------------------------------
// Context key: what the fast/slow choice depends on
// ---------------------------------------------------------------------------

// family: 0 affine, 1 ppisp, 2 loglinear, 3 depth, 4 normal (caller's mapping).
struct ContextKey {
    int family = 0;
    int H = 0, W = 0;        // sample resolution
    int L = 0, gH = 0, gW = 0;  // grid shape
    bool operator<(const ContextKey& o) const {
        return std::tie(family, H, W, L, gH, gW) <
               std::tie(o.family, o.H, o.W, o.L, o.gH, o.gW);
    }
};

// ---------------------------------------------------------------------------
// Selector
// ---------------------------------------------------------------------------

class BilagridBwdSelector {
public:
    using Params = BanditParams;
    using Stat = ContextualBandit<ContextKey>::Stat;

    // Delegating ctors keep the historical overload set.
    BilagridBwdSelector() : BilagridBwdSelector(default_arms(), Params{}) {}

    explicit BilagridBwdSelector(std::vector<BwdArm> arms)
        : BilagridBwdSelector(std::move(arms), Params{}) {}

    BilagridBwdSelector(std::vector<BwdArm> arms, Params p)
        : arms_(std::move(arms)), bandit_(opt_in_flags(arms_), p) {
        parse_override();
    }

    const std::vector<BwdArm>& arms() const { return arms_; }
    int num_arms() const { return (int)arms_.size(); }

    // Pick an arm index for `key`. Honors the SS_BILAGRID_BWD override.
    int sample(const ContextKey& key) { return bandit_.sample(key); }

    // Feed back the measured GPU time (ms) for the arm returned by sample().
    void update(const ContextKey& key, int arm, double gpu_ms) {
        bandit_.update(key, arm, gpu_ms);
    }

    int best_known(const ContextKey& key) const {
        return bandit_.best_known(key);
    }
    double arm_mean(const ContextKey& key, int arm) const {
        return bandit_.arm_mean(key, arm);
    }
    bool pinned() const { return bandit_.pinned(); }
    int forced_arm() const { return bandit_.forced_arm(); }
    size_t num_keys() const { return bandit_.num_keys(); }

    // Per-key, per-arm mean cost (ms), best arm marked (SS_BILAGRID_PROFILE).
    void dump(std::FILE* f) const {
        bandit_.for_each_key([&](const ContextKey& key,
                                 const std::vector<Stat>& stats, int best) {
            std::fprintf(f, "[bilagrid-sel] fam=%d res=%dx%d grid=%dx%dx%d\n",
                         key.family, key.W, key.H, key.L, key.gH, key.gW);
            for (int i = 0; i < (int)stats.size(); i++) {
                const BwdArm& a = arms_[i];
                std::fprintf(f,
                    "    arm%d %-2s tile=%-3d  mean=%.4f ms  n=%.0f%s\n", i,
                    a.impl == BwdImpl::V2Scatter ? "v2" : "v1",
                    a.target_tile_size, stats[i].mean(), stats[i].count,
                    i == best ? "   <== best" : "");
            }
        });
    }

private:
    static std::vector<bool> opt_in_flags(const std::vector<BwdArm>& arms) {
        std::vector<bool> f;
        for (const BwdArm& a : arms) f.push_back(a.opt_in);
        return f;
    }

    // SS_BILAGRID_BWD = auto (default) | v1 | v2 | v1:<tile> | #<arm-index>
    void parse_override() {
        const char* e = spirula::env("BILAGRID_BWD");
        if (!e || !*e) return;
        std::string s(e);
        if (s == "auto") return;
        if (!s.empty() && s[0] == '#') {  // raw arm index
            bandit_.pin(std::atoi(s.c_str() + 1));
            return;
        }
        if (s == "v2") {
            bandit_.pin(find_impl(BwdImpl::V2Scatter, -1));
            return;
        }
        if (s.rfind("v1", 0) == 0) {  // "v1" or "v1:<tile>"
            int tile = -1;  // -1 = first v1 arm
            auto colon = s.find(':');
            if (colon != std::string::npos) tile = std::atoi(s.c_str() + colon + 1);
            bandit_.pin(find_impl(BwdImpl::V1Gather, tile));
            return;
        }
        // unknown token -> leave auto
    }

    int find_impl(BwdImpl impl, int tile) const {
        int first = -1;
        for (int i = 0; i < num_arms(); i++) {
            if (arms_[i].impl != impl) continue;
            if (first < 0) first = i;
            if (tile < 0 || arms_[i].target_tile_size == tile) return i;
        }
        return first;  // requested tile absent -> first arm of that impl
    }

    std::vector<BwdArm> arms_;
    ContextualBandit<ContextKey> bandit_;
};

}  // namespace bilagrid
}  // namespace spirula
