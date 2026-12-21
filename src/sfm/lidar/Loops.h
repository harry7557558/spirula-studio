// Loops of a followed LiDAR track closed: the places it came back to are
// registered against each other, submap to submap, and a pose graph over the
// submaps (a turn and a shift each) spreads what they disagree by along the
// path between. docs/notes/lidar-slam.md.
#pragma once

#include <atomic>
#include <vector>

#include "sfm/lidar/Odometry.h"

namespace sfm::lidar {

struct LoopOptions {
    double min_path = 20.0;      // metres walked between two visits of a place
    double drift = 0.015;        // share of that path the track may be out by
    int per_submap = 3;          // earlier submaps each one is tried against
    // The least a registration is trusted to: metres, and radians.
    double sigma_shift = 0.02, sigma_turn = 0.001;
    const std::atomic<bool>* cancel = nullptr;
};

struct LoopStats {
    int tried = 0, closed = 0;
    double worst_shift = 0, worst_turn = 0;   // metres and radians, the most a registration found
    double moved = 0;            // metres, the furthest a sweep ended from where it was
};

// How far the track's up leans from the accelerometer's, at instants along
// the recording: the true up's x and y in the track's world, in radians.
struct Lean {
    std::vector<double> t, x, y, sigma;
};

// Submaps turned upright by `lean` where it is surer than it is small, and
// chained again: track.closed_R / closed_p. The most taken out, radians.
double levelTrack(Track& track, const std::vector<OdometryMap::Submap>& submaps, const Lean& lean,
                  const std::atomic<bool>* cancel = nullptr);

// Fills track.closed_R / closed_p when a place come back to was out by more
// than the sweeps' own fit; the track is otherwise left as it is.
LoopStats closeLoops(Track& track, const std::vector<OdometryMap::Submap>& submaps,
                     const std::vector<Keyframe>& keys, const LoopOptions& opt = {});

}  // namespace sfm::lidar
