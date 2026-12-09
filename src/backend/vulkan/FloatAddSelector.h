#pragma once
// CAS loop vs native float add, chosen per (entry, image size) from measured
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
    int size_class = 0;  // float_add_size_class of the launch's image size
    bool operator<(const FloatAddKey& o) const {
        return std::tie(entry, size_class) < std::tie(o.entry, o.size_class);
    }
};

// Half-octave class of a launch's image size (FloatAddSizeScope): one key per
// resolution, near sizes share one. 30k-step runs on two GPUs saw the ratio
// move with resolution, never with splat count.
inline int float_add_size_class(uint64_t size) {
    return size ? (int)std::lround(2.0 * std::log2((double)size)) : 0;
}

// rasterize_bwd_2d's size: 8x8 micro tiles of the unpadded images. Its grid is
// padded to the binning tile, which would give a tile trial a key of its own.
inline uint64_t float_add_raster_size(uint64_t images, uint64_t width,
                                      uint64_t height) {
    return images * ((width + 7) / 8) * ((height + 7) / 8);
}

using FloatAddBandit = spirula::ContextualBandit<FloatAddKey>;

inline FloatAddBandit make_float_add_bandit(
    spirula::BanditParams p = spirula::BanditParams{}) {
    return FloatAddBandit({false, false}, p);
}

}  // namespace vk
}  // namespace backend
