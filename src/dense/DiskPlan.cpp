#include "dense/DiskPlan.h"

#include <algorithm>

namespace spirula::dense {
namespace {

// Record sizes on disk: an observation, a refined surface, the same kept for a restart, one track entry.
constexpr uint64_t kObservationBytes = 104, kSurfaceBytes = 104, kKeptBytes = 128, kTrackBytes = 12;
// Measured on two captures at stride 1 (185 and 1,900 views): 65% of tested cells became
// observations, and 27% and 32% of a reference's cells became points. Both are rounded up.
constexpr double kObservedShare = 0.7, kRefinedShare = 0.4, kSampledShare = 0.6;
constexpr uint64_t kTrackLength = 6;

}  // namespace

DiskPlan plan_disk(const DiskPlanInput& in) {
    DiskPlan plan;
    plan.predictions = in.new_pairs * in.prediction_bytes;
    plan.tiles = (uint64_t)((double)in.open_directions * (double)in.cells * kObservedShare) * kObservationBytes;
    const uint64_t points = in.samples ? (uint64_t)((double)in.references * (double)std::min(in.samples, in.cells) * kSampledShare)
                                       : (uint64_t)((double)in.references * (double)in.cells * kRefinedShare);
    const uint64_t tracks = in.tracks ? points * kTrackLength * kTrackBytes : 0;
    plan.surfaces = points * kSurfaceBytes + tracks;
    plan.kept = points * kKeptBytes + tracks;
    // The sort holds the surfaces once more; the clusters that follow are larger records but fewer.
    plan.fusion = fusion_disk_bytes(points * kSurfaceBytes);
    return plan;
}

uint64_t fusion_disk_bytes(uint64_t surface_bytes) {
    return surface_bytes + surface_bytes / 8 + (64ull << 20);
}

}  // namespace spirula::dense
