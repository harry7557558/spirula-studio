// early_stopping_test.cpp -- CPU unit tests for ValidationTracker.

#include "app/EarlyStopping.h"

#include <cmath>
#include <cstdio>
#include <limits>

using spirula::EarlyStopMetric;
using spirula::ValidationTracker;

static int failures = 0;

static void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

static void test_monitor_only_never_stops() {
    ValidationTracker t(/*patience=*/0, /*psnr_delta=*/0.05f);
    check(!t.observe(500, 24.0f, 0.80f).should_stop, "first check never stops");
    check(t.has_best && t.best_step == 500 && t.best_psnr == 24.0f, "records best");
    for (int step = 1000; step <= 4000; step += 500) {
        const auto u = t.observe(step, 23.5f, 0.78f);
        check(!u.improved && !u.should_stop, "patience=0 never stops early");
    }
    check(!t.stopped && t.best_step == 500, "monitor-only keeps running");
}

static void test_patience_and_min_delta() {
    ValidationTracker t(/*patience=*/3, /*psnr_delta=*/0.05f);
    auto u = t.observe(500, 25.00f, 0.82f);
    check(u.tracked && u.improved && !u.should_stop, "initial check sets best");

    // Gains smaller than min_delta must count against patience.
    u = t.observe(1000, 25.04f, 0.83f);
    check(!u.improved && !u.should_stop && t.stale_checks == 1, "sub-delta gain stale 1");

    u = t.observe(1500, 25.06f, 0.84f);
    check(u.improved && !u.should_stop && t.stale_checks == 0 && t.best_step == 1500,
          "delta >= min_delta resets patience");

    u = t.observe(2000, 25.00f, 0.83f);
    check(!u.improved && !u.should_stop && t.stale_checks == 1, "drop 1");
    u = t.observe(2500, 24.90f, 0.82f);
    check(!u.improved && !u.should_stop && t.stale_checks == 2, "drop 2");
    u = t.observe(3000, 24.80f, 0.81f);
    check(!u.improved && u.should_stop && t.stopped && t.best_step == 1500,
          "3rd stale check triggers early stop with preserved best_step");
}

static void test_progressive_resolution_coarse_reset() {
    ValidationTracker t(/*patience=*/2, /*psnr_delta=*/0.01f);
    for (int step = 500; step <= 2500; step += 500) {
        const auto u = t.observe(step, 20.0f, 0.70f, /*divisor=*/4);
        check(!u.tracked && !u.improved && !u.should_stop,
              "coarse stage does not trigger early stop or claim best");
    }
    check(!t.has_best && t.stale_checks == 0, "no best locked during coarse stage");

    const auto full0 = t.observe(3000, 22.0f, 0.75f, /*divisor=*/1);
    check(full0.coarse_reset && full0.tracked && full0.improved,
          "first full-resolution check resets and records best");
    check(t.best_step == 3000 && t.stale_checks == 0, "best starts at full-res step");
}

static void test_non_finite_values() {
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    ValidationTracker t(/*patience=*/2, /*psnr_delta=*/0.01f);

    auto u = t.observe(500, inf, 1.0f);
    check(u.improved && std::isinf(t.best_psnr), "first +inf becomes best");
    u = t.observe(1000, inf, 1.0f);
    check(!u.improved && !u.should_stop && t.stale_checks == 1,
          "repeated +inf does not trigger NaN comparison or false reset");
    u = t.observe(1500, nan, 0.5f);
    check(!u.improved && u.should_stop && std::isinf(t.best_psnr),
          "NaN counts as stale without corrupting best_psnr");
    check(!t.holds_up(nan, 1.0f), "a NaN final score is restored over");
}

// psnr gains alone, ssim gains alone, then neither, under each rule.
static void test_metric_rules() {
    struct Case { EarlyStopMetric m; bool p_only, s_only; } cases[] = {
        {EarlyStopMetric::Psnr,   true,  false},
        {EarlyStopMetric::Ssim,   false, true},
        {EarlyStopMetric::Both,   true,  true},
        {EarlyStopMetric::Either, false, false},
    };
    for (const Case& c : cases) {
        ValidationTracker t(/*patience=*/5, 0.01f, 0.001f, c.m);
        check(t.observe(500, 25.0f, 0.80f).improved, "first check sets best");
        check(t.observe(1000, 25.5f, 0.80f).improved == c.p_only, "a PSNR-only gain");
        const float p = t.best_psnr;
        check(t.observe(1500, p, t.best_ssim + 0.01f).improved == c.s_only, "an SSIM-only gain");
        check(t.observe(2000, t.best_psnr + 1.0f, t.best_ssim + 0.01f).improved,
              "both gaining always counts");
    }
    ValidationTracker t(/*patience=*/5, 0.0f, 0.001f, EarlyStopMetric::Ssim);
    t.observe(500, 25.0f, 0.800f);
    check(!t.observe(1000, 30.0f, 0.8005f).improved, "SSIM below its own delta stalls");
}

static void test_final_model_kept_or_restored() {
    ValidationTracker t(/*patience=*/2, /*psnr_delta=*/0.3f);
    t.observe(1000, 22.59f, 0.528f);
    t.observe(1200, 22.75f, 0.555f);   // a gain under min_delta: best stays at 1000
    check(t.best_step == 1000 && t.holds_up(22.72f, 0.57f),
          "a final model above the best is kept even when best did not move");
    check(!t.holds_up(22.40f, 0.57f), "a final model below the best is restored over");

    ValidationTracker e(/*patience=*/2, 0.0f, 0.0f, EarlyStopMetric::Either);
    e.observe(1000, 23.0f, 0.60f);
    check(!e.holds_up(23.5f, 0.59f), "either: one worse score restores the best");
    ValidationTracker b(/*patience=*/2, 0.0f, 0.0f, EarlyStopMetric::Both);
    b.observe(1000, 23.0f, 0.60f);
    check(b.holds_up(23.5f, 0.59f), "both: one score holding keeps the final model");
}

int main() {
    test_monitor_only_never_stops();
    test_patience_and_min_delta();
    test_progressive_resolution_coarse_reset();
    test_non_finite_values();
    test_metric_rules();
    test_final_model_kept_or_restored();
    if (failures) return 1;
    std::puts("early_stopping_test: OK");
    return 0;
}
