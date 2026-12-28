// The cloud a LiDAR recording comes out as: every return, placed by the final
// track, merged into the nearest kept point within its spacing -- a spacing
// that grows with the range it was seen from -- so a surface is averaged over
// the sweeps that saw it and a return from afar never dilutes one from nearby.
#pragma once

#include <cstdint>
#include <vector>

#include "sfm/lidar/KdForest.h"
#include "sfm/lidar/Thin.h"

namespace sfm::lidar {

class DenseCloud {
public:
    explicit DenseCloud(const Spacing& spacing) : spacing_(spacing) {}

    // One sweep's returns in the world, each with the range it was seen from.
    void add(const float* xyz, const float* range, const float* intensity, uint32_t n,
             uint32_t sweep);

    size_t size() const { return range_.size(); }
    // The points seen in `min_sweeps` sweeps or more: averaged positions and
    // intensities. A passer-by leaves returns one sweep each.
    void finish(int min_sweeps, std::vector<float>& xyz, std::vector<float>& intensity) const;

private:
    Spacing spacing_;
    std::vector<float> xyz_;        // where each point was first seen: what the trees hold
    std::vector<float> sum_;        // [n, 4]: offsets from that and intensity, summed
    std::vector<float> range_;      // the nearest it was seen from
    std::vector<uint32_t> count_;
    std::vector<uint32_t> last_;    // the last sweep that hit it
    std::vector<uint16_t> sweeps_;  // how many did
    KdForest forest_;
    KdTree scratch_;
};

}  // namespace sfm::lidar
