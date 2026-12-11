// Host-only unit test for the CAS / native float-add selector
// (backend/vulkan/FloatAddSelector.h). Simulated GPU times are the per-launch
// means of 30k-step runs on an R9700 (RADV) and an RTX 5070 Ti.
// Exit code 0 = all checks pass.

#include "backend/vulkan/FloatAddSelector.h"

#include <cstdio>
#include <limits>
#include <random>

using namespace backend::vk;

static int g_fail = 0;
#define CHECK(cond, msg)                                                  \
    do {                                                                  \
        std::fprintf(stderr, "  %s %s\n", (cond) ? "ok:  " : "FAIL:", msg); \
        if (!(cond)) g_fail++;                                            \
    } while (0)

struct Sim {
    std::mt19937_64 rng{12345};
    double time(double base) {
        std::uniform_real_distribution<double> jit(0.97, 1.03);
        return base * jit(rng);
    }
};

struct RunStats {
    int wrong = 0, wrong_tail = 0;
    int longest_burst = 0;  // consecutive slower-arm launches after launch 100
    double extra_ms = 0;    // GPU time lost to the slower arm
};

// `cas(i)` / `native(i)`: mean ms at launch i. `lag` 0: a launch is counted
// before the next choice, as on device; 1: one launch later.
template <typename Cas, typename Native>
static RunStats run(FloatAddBandit& b, FloatAddKey k, int n, Cas cas,
                    Native native, Sim& sim, double first_ms = 0,
                    int lag = 0) {
    RunStats r;
    int prev = -1, burst = 0;
    double prev_ms = 0;
    bool first[2] = {true, true};
    for (int i = 0; i < n; i++) {
        const int arm = b.sample(k);
        const double c = cas(i), nv = native(i);
        const int best = c < nv ? kArmCas : kArmNative;
        if (arm != best) {
            r.wrong++;
            if (i >= n - n / 10) r.wrong_tail++;
            r.extra_ms += c > nv ? c - nv : nv - c;
            if (i >= 100 && ++burst > r.longest_burst) r.longest_burst = burst;
        } else {
            burst = 0;
        }
        double ms = sim.time(arm == kArmCas ? c : nv);
        if (first[arm] && first_ms > 0) ms = first_ms;  // pipeline compile
        first[arm] = false;
        if (lag == 0) {
            b.update(k, arm, ms);
            continue;
        }
        if (prev >= 0) b.update(k, prev, prev_ms);
        prev = arm;
        prev_ms = ms;
    }
    return r;
}

static void test_measured(const char* label, double cas, double native,
                          int expect) {
    std::fprintf(stderr, "[%s: cas %.3f ms, native %.3f ms]\n", label, cas,
                 native);
    FloatAddBandit b = make_float_add_bandit();
    Sim sim;
    const FloatAddKey k{0, 20};
    RunStats r = run(b, k, 30000, [&](int) { return cas; },
                     [&](int) { return native; }, sim);
    std::fprintf(stderr, "  (wrong arm %d of 30000, +%.1f ms)\n", r.wrong,
                 r.extra_ms);
    CHECK(b.best_known(k) == expect, "converges to the faster arm");
    CHECK(r.wrong_tail <= 10, "last 3000 launches stay on it");
    // ~20 re-probes plus warmup; 100 slower launches cost < 2 s at 16.5 ms.
    CHECK(r.wrong <= 100, "explores the slower arm <= 100 times in 30k");
}

// 5070 Ti rasterize_bwd_2d drifts from 9x to 1.4x over a run: stays native.
static void test_drift() {
    std::fprintf(stderr, "[drift]\n");
    FloatAddBandit b = make_float_add_bandit();
    Sim sim;
    const FloatAddKey k{0, 30};
    auto ratio = [](int i) { return 9.0 - 7.6 * i / 30000.0; };
    RunStats r = run(b, k, 30000, [&](int i) { return 1.5 * ratio(i); },
                     [](int) { return 1.5; }, sim);
    CHECK(b.best_known(k) == kArmNative && r.wrong_tail <= 10,
          "drifting ratio above 1: stays native");
}

// A crossing mid-run (not seen on the two GPUs) is followed via re-probes.
static void test_crossing() {
    std::fprintf(stderr, "[crossing]\n");
    FloatAddBandit b = make_float_add_bandit();
    Sim sim;
    const FloatAddKey k{1, 30};
    RunStats r = run(b, k, 30000,
                     [](int i) { return i < 10000 ? 1.0 : 3.0; },
                     [](int) { return 2.0; }, sim);
    CHECK(b.best_known(k) == kArmNative && r.wrong_tail <= 10,
          "CAS fast, then slow: migrates to native");
}

// The first launch of each arm compiles its pipeline; it must not decide.
static void test_discard_first() {
    std::fprintf(stderr, "[discard-first]\n");
    FloatAddBandit b = make_float_add_bandit();
    Sim sim;
    const FloatAddKey k{2, 10};
    run(b, k, 200, [](int) { return 0.3; }, [](int) { return 0.5; }, sim,
        /*first_ms=*/500.0);
    CHECK(b.best_known(k) == kArmCas, "500 ms first launch is discarded");
}

static void test_constant_timings() {
    std::fprintf(stderr, "[constant timings]\n");
    FloatAddBandit b = make_float_add_bandit();
    const FloatAddKey k{2, 42};
    for (int i = 0; i < 10000; ++i) {
        const int arm = b.sample(k);
        b.update(k, arm, arm == kArmNative ? 0.125 : 0.25);
    }
    b.update(k, kArmNative, std::numeric_limits<double>::quiet_NaN());
    b.update(k, kArmNative, std::numeric_limits<double>::infinity());
    b.update(k, kArmNative, 0.0);
    CHECK(b.best_known(k) == kArmNative && b.arm_mean(k, kArmNative) == 0.125,
          "constant timings converge and invalid samples leave the mean intact");
}

// A re-probe is one launch once the previous launch is counted before the
// next choice; counted a launch late, the stale arm is picked twice.
static void test_reprobe_bursts() {
    std::fprintf(stderr, "[re-probe bursts]\n");
    int longest[2];
    for (int lag = 0; lag < 2; lag++) {
        FloatAddBandit b = make_float_add_bandit();
        Sim sim;
        longest[lag] = run(b, FloatAddKey{0, 32}, 30000,
                           [](int) { return 6.064; },
                           [](int) { return 22.585; }, sim, 0, lag)
                           .longest_burst;
    }
    std::fprintf(stderr, "  (longest slower-arm burst: %d counted at once, "
                         "%d a launch late)\n", longest[0], longest[1]);
    CHECK(longest[0] == 1, "re-probes are single launches");
}

// Keys on image size; the raster grid is padded to the binning tile, which
// would split one resolution into several keys during the tile search.
static void test_keys() {
    std::fprintf(stderr, "[keys]\n");
    const int k779 = float_add_size_class(float_add_raster_size(1, 779, 520));
    int split_at = 0;
    for (uint64_t px = 8; px <= 128; px *= 2) {
        const uint64_t tw = (779 + px - 1) / px, th = (520 + px - 1) / px;
        if (!split_at && float_add_size_class(tw * th * (px / 8) * (px / 8)) != k779)
            split_at = (int)px;
    }
    CHECK(split_at == 64, "779x520: the padded grid would change key at 64 px");
    CHECK(float_add_size_class(1297 * 840) == float_add_size_class(1300 * 840),
          "near sizes share a class");
    CHECK(float_add_size_class(2594 * 1681) - float_add_size_class(1297 * 840) ==
              4 &&
              float_add_size_class(float_add_raster_size(1, 2594, 1681)) -
                      float_add_size_class(float_add_raster_size(1, 1297, 840)) ==
                  4,
          "images_2 is 4 classes above images_4");
    FloatAddBandit b = make_float_add_bandit();
    Sim sim;
    const FloatAddKey lo{1, 24}, hi{1, 28};
    run(b, lo, 2000, [](int) { return 0.07; }, [](int) { return 0.035; }, sim);
    run(b, hi, 2000, [](int) { return 0.15; }, [](int) { return 0.2; }, sim);
    CHECK(b.num_keys() == 2 && b.best_known(lo) == kArmNative &&
              b.best_known(hi) == kArmCas,
          "each resolution keeps its own winner");
}

int main() {
    std::fprintf(stderr, "== float add selector unit test ==\n");
    test_measured("R9700 rasterize_bwd_2d images_2", 6.064, 22.585, kArmCas);
    test_measured("R9700 appearance_bwd images_2", 0.225, 0.325, kArmCas);
    test_measured("R9700 ppl_fwd", 0.438, 0.289, kArmNative);
    test_measured("5070 Ti rasterize_bwd_2d", 2.967, 1.653, kArmNative);
    test_measured("5070 Ti appearance_bwd images_2", 0.200, 0.172, kArmNative);
    test_measured("5070 Ti ppl_fwd", 1.516, 0.085, kArmNative);
    test_drift();
    test_crossing();
    test_discard_first();
    test_constant_timings();
    test_reprobe_bursts();
    test_keys();
    std::fprintf(stderr, g_fail ? "\n== %d CHECK(s) FAILED ==\n"
                                : "\n== all checks passed ==\n", g_fail);
    return g_fail ? 1 : 0;
}
