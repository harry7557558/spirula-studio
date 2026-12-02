// Host-only unit test for the CAS / native float-add selector
// (backend/vulkan/FloatAddSelector.h). Simulated GPU times are the per-launch
// means of 30k-step runs on an R9700 (RADV) and an RTX 5070 Ti.
// Exit code 0 = all checks pass.

#include "backend/vulkan/FloatAddSelector.h"

#include <cstdio>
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
    double extra_ms = 0;  // GPU time lost to the slower arm
};

// `cas(i)` / `native(i)`: mean ms at launch i. One harvest lag, as on device.
template <typename Cas, typename Native>
static RunStats run(FloatAddBandit& b, FloatAddKey k, int n, Cas cas,
                    Native native, Sim& sim, double first_ms = 0) {
    RunStats r;
    int prev = -1;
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
        }
        double ms = sim.time(arm == kArmCas ? c : nv);
        if (first[arm] && first_ms > 0) ms = first_ms;  // pipeline compile
        first[arm] = false;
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

// One key per resolution; near sizes share one.
static void test_keys() {
    std::fprintf(stderr, "[keys]\n");
    CHECK(float_add_size_class(4256) == float_add_size_class(4300),
          "near sizes share a class");
    CHECK(float_add_size_class(4 * 4256) - float_add_size_class(4256) == 4,
          "4x the pixels is 4 classes up");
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
    test_keys();
    std::fprintf(stderr, g_fail ? "\n== %d CHECK(s) FAILED ==\n"
                                : "\n== all checks passed ==\n", g_fail);
    return g_fail ? 1 : 0;
}
