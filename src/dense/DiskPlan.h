#pragma once

// What a dense run is expected to hold on disk at its worst moment, so that a volume too small
// for it is noticed before hours of matching and not by a failed write after them. An estimate
// from the pair plan and measured shares of the matcher grid, not a bound: docs/dense.md.

#include <cstdint>

namespace spirula::dense {

struct DiskPlanInput {
    // Matcher cells one pair direction tests: (width / stride) * (height / stride).
    uint64_t cells = 0;
    // Views with at least one pair.
    uint64_t references = 0;
    // Pair directions whose observations are on disk together, at the worst point of the job order.
    uint64_t open_directions = 0;
    // Pairs with no cached prediction yet, and the size of one.
    uint64_t new_pairs = 0, prediction_bytes = 0;
    // Source mode's samples per reference; 0 refines a share of the grid.
    uint64_t samples = 0;
    // Each point's observations are kept too (two-image admission, the reprojection check).
    bool tracks = false;
};

struct DiskPlan {
    uint64_t predictions = 0, tiles = 0, surfaces = 0, kept = 0, fusion = 0;
    // Predictions, kept references and surfaces last to the end; tiles are gone before fusion starts.
    uint64_t peak() const { return predictions + kept + surfaces + (tiles > fusion ? tiles : fusion); }
    // What the run cannot do without. Predictions and kept references only serve a restart.
    uint64_t required() const { return surfaces + (tiles > fusion ? tiles : fusion); }
};

DiskPlan plan_disk(const DiskPlanInput& input);

// Free space fusion needs beyond the surfaces file it starts from: its sorted runs, with a margin.
uint64_t fusion_disk_bytes(uint64_t surface_bytes);

}  // namespace spirula::dense
