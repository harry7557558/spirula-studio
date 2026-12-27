// Placing one levelled point set in another by shape alone, for a model and a
// scan that share no picture: bird's-eye occupancy in height slabs, correlated
// over yaw and scale. The set is always drawn the same number of cells wide
// and the cloud binned again to match, so a hypothesis at any scale has as
// many cells to be right about and their scores compare. Yaw comes from the
// walls' directions where those are distinct. The best few are settled on the
// surface, and the placement stands only when one is clearly ahead.
#pragma once

#include <atomic>
#include <functional>
#include <vector>

#include "sfm/core/Pose.h"

namespace sfm::lidar {

// Where the search stands, for whoever draws it.
struct ShapeStep {
    bool settling = false;             // one of the best few on its way to the surface; else the sweep
    Sim3 T;                            // the best placement at one scale, or the one being settled
    int attempt = 0, attempts = 0;     // which of those, from 1
    int iteration = 0;                 // of its settling; 0 where that starts
    double done = 0;                   // of the whole fit, 0 to 1
};

struct ShapeOptions {
    // The set's unit in the cloud's, as a range: equal ends where it is known,
    // zeros where nothing says (the two widths then bound it).
    double scale_lo = 0.0, scale_hi = 0.0;
    int span = 128;      // cells across the set
    int slabs = 24;      // height slabs across as much
    int verify = 6;      // placements settled on the surface
    const std::atomic<bool>* cancel = nullptr;
    std::function<void(const ShapeStep&)> watch;   // on the calling thread
};

struct ShapePlacement {
    Sim3 T;                  // set -> cloud
    double score = 0;        // how far past chance the occupancy agrees
    double on_surface = 0;   // share of the set within the tolerance of the cloud, once settled
    double tight = 0;        // ... and within a quarter of it
    double median = 0;       // metres
};

struct ShapeFit {
    bool ok = false;         // one placement, clearly ahead of every other
    Sim3 T;
    std::vector<ShapePlacement> tried;   // distinct placements, best first
    double tolerance = 0;    // metres, a share of the set's size
    int hypotheses = 0;
    bool by_walls = false;   // yaw from the walls' directions rather than every angle
};

// Both +Z up, to a few degrees. Empty or flat input gives !ok.
ShapeFit fitShape(const std::vector<Vec3>& set, const std::vector<Vec3>& cloud,
                  const ShapeOptions& opt = {});

// A rigid placement of `set` in `cloud` brought onto its surface from `T`:
// pairs within `reach` at first, a quarter of it at the end. Returns the share
// of `set` paired then; under `least`, `T` is left as it was.
double settleRigid(const std::vector<Vec3>& set, const std::vector<Vec3>& cloud, double reach, double least,
                   Sim3& T, const std::function<void(int, const Sim3&)>& watch = nullptr);

}  // namespace sfm::lidar
