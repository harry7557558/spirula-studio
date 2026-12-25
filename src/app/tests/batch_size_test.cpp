// batch_size_test.cpp -- CPU unit tests for the images-per-step rule.

#include "app/BatchSize.h"

#include <cmath>
#include <cstdio>

using namespace spirula;

static int failures = 0;

static void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

static void test_rule() {
    const BatchRule rule;
    check(wanted_batch(rule, 0.0) == 1.0 && wanted_batch(rule, rule.reference * 0.5) == 1.0,
          "never under one image");
    check(wanted_batch(rule, rule.reference * 16.0) > wanted_batch(rule, rule.reference * 4.0),
          "grows with the image count");
    const auto picked = [&](double images) { return std::lround(wanted_batch(rule, images)); };
    check(picked(150) == 1 && picked(800) == 1 && picked(1600) == 2 && picked(2400) == 3,
          "one image up to the reference, in proportion beyond it");
    const double large = std::round(wanted_batch(rule, 8000));
    check(limit_batch_size(large, 8000, -1) == 10, "the default allows more than eight images");
    check(limit_batch_size(large, 8000, 4) == 4, "a positive cap limits the automatic batch");
    check(limit_batch_size(large, 3, -1) == 3, "the available images bound the batch");
    check(wanted_batch({12.0, 0.5}, 24.0) < wanted_batch({6.0, 0.5}, 24.0), "a higher reference asks for fewer");
    check(std::fabs(wanted_batch({6.0, 1.0}, 24.0) - 4.0) < 1e-9 && wanted_batch({6.0, 0.0}, 24.0) == 1.0,
          "the exponent sets the growth, 0 none");
    for (double reference : {0.0, -1.0})
        for (double exponent : {-2.0, 50.0}) {
            const double batch = wanted_batch({reference, exponent}, 24.0);
            check(std::isfinite(batch) && batch >= 1.0, "settings out of range still give a number");
        }
}

int main() {
    test_rule();
    if (failures) return 1;
    std::printf("batch_size_test: all checks passed\n");
    return 0;
}
