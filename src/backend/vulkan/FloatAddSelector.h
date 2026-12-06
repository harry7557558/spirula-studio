#pragma once
// CAS loop vs native float add, chosen per (entry, launch size) from measured
// GPU time over core/ContextualBandit.h. Host-only, so the unit test runs
// without a device; FloatAddChoice.cpp owns the timing.

#include "core/ContextualBandit.h"

#include <cmath>
#include <cstdint>
#include <tuple>

namespace backend {
namespace vk {

enum FloatAddArm : int { kArmCas = 0, kArmNative = 1 };

struct FloatAddKey {
    int entry = 0;       // caller's candidate index
    int size_class = 0;  // float_add_size_class of the launch's workgroups
    bool operator<(const FloatAddKey& o) const {
        return std::tie(entry, size_class) < std::tie(o.entry, o.size_class);
    }
};

// Half-octave class of a launch's workgroup count: one key per resolution,
// near sizes share one. 30k-step runs on two GPUs saw the ratio move with
// resolution, never with splat count.
inline int float_add_size_class(uint64_t groups) {
    return groups ? (int)std::lround(2.0 * std::log2((double)groups)) : 0;
}

using FloatAddBandit = spirula::ContextualBandit<FloatAddKey>;

inline FloatAddBandit make_float_add_bandit(
    spirula::BanditParams p = spirula::BanditParams{}) {
    return FloatAddBandit({false, false}, p);
}

}  // namespace vk
}  // namespace backend
