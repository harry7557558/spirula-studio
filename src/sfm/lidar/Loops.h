// Loops of a followed LiDAR track closed: the places it came back to are
// registered against each other (Places.h) as far out as the graph over its
// submaps (PoseGraph.h) says the track may be, and the graph spreads what
// they disagree by along the path between. docs/notes/lidar-slam.md.
#pragma once

#include <atomic>
#include <vector>

#include "sfm/lidar/Odometry.h"
#include "sfm/lidar/PoseGraph.h"

namespace sfm::lidar {

struct LoopOptions {
    // Depths of view walked between two visits of a place: any less and the
    // sweeps were fitted to one and the same stretch of map.
    double least_views = 6.0;
    double sight = 1.8;          // depths of view two paths may pass apart and see the same walls
    int per_submap = 3;          // earlier submaps each one is tried against
    int widest = 2;              // submaps taken in either side where one alone is open along its walls
    // Errors run on from submap to submap rather than starting anew: this much
    // of each is the last one's.
    double run_on = 0.5;
    // Now and then the track slips, turning about in a dead end say, which no
    // sweep's fit tells: looked for as if by this share of the depth of view,
    // and this turn, a submap.
    double jump = 0.1, jump_turn = 0.01;
    double sigmas = 4.0;         // how far out a place is looked for
    // A place come back to is loose when it may be out along its walls by
    // more than this share of the depth of view.
    double loose = 0.1;
    GraphOptions graph;
};

struct LoopStats {
    int tried = 0, closed = 0;
    double worst_shift = 0, worst_turn = 0;   // metres and radians, the most a registration found
    double moved = 0;            // metres, the furthest a sweep ended from where it was
    // Places come back to that nothing holds along their walls, and how far
    // the worst may still be out, metres at two sigma.
    int loose = 0;
    double loose_by = 0;
};

// Fills track.closed_R / closed_p where it found a place come back to; the
// track is otherwise left as it is. `lean`, as leanOver gave it, says how
// surely each submap stands upright; or empty.
LoopStats closeLoops(Track& track, const std::vector<OdometryMap::Submap>& submaps,
                     const std::vector<Keyframe>& keys, const std::vector<Tilt>& lean, const LoopOptions& opt = {});

}  // namespace sfm::lidar
