#pragma once

// How many images a training step uses, from the number of training images.
// docs/notes/batch-size.md has the measurements.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace spirula {

struct BatchRule {
    double reference = 800.0;      // training images that one image per step is right for
    double exponent = 1.0;         // batch ~ (images / reference)^exponent; 0 keeps it at 1
};

inline double wanted_batch(const BatchRule& rule, double images) {
    if (!(images > 0.0)) return 1.0;
    const double batch = std::pow(images / std::max(rule.reference, 1e-3), std::max(rule.exponent, 0.0));
    return std::max(1.0, batch);
}

inline int limit_batch_size(double requested, int64_t images, int cap) {
    const int64_t limit = cap > 0 ? cap : std::numeric_limits<int>::max();
    const double most = std::clamp<int64_t>(images, 1, limit);
    return (int)std::clamp(requested, 1.0, most);
}

}  // namespace spirula
