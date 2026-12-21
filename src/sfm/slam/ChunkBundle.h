// A whole chunk's keyframes bundled at once: every pose, every point, and
// for a lens that was guessed the lens itself -- focal, two radial terms and
// the principal point. Residuals are pixels. The points are eliminated and
// the reduced system over the poses, a band along the path that widens where
// the camera came back to points it had left, is factored as a skyline.
// docs/notes/slam-pass.md, section 5.
#pragma once

#include <vector>

#include "sfm/core/Camera.h"
#include "sfm/slam/LocalBundle.h"

namespace sfm::slam {

struct ChunkObs {
    int frame = 0, point = 0;
    float x = 0, y = 0;   // where it was seen, pixels
    float sigma = 1;      // pixels
};

// Two frames held to a relative pose: R_j ~ R_ji R_i, R_i (c_j - c_i) ~ t.
struct ChunkTie {
    int i = 0, j = 0;
    Mat3 R_ji = mat3Identity();
    Vec3 t{0, 0, 0};
    double sigma_rot = 0.01, sigma_pos = 0.01;
};

struct ChunkBundleOptions {
    int max_iterations = 12;
    // > 0: no new iteration, after the third, once this many sightings have
    // been solved over, a wide system's factoring counted in with them.
    // Counted, not timed: a busy machine tracks the same.
    double max_work = 0;
    double huber = 2.0;           // in sigmas
    bool refine_lens = true;      // focal and the two radial terms
    bool refine_centre = true;    // ... and the principal point
    // Each step along the path is held to its length by this share of it: all
    // that fixes the scale, and far looser than the points where they speak.
    double step_sigma = 0.3;
    double focal_sigma = 0.3;     // on log focal, about where it starts
    double radial_sigma = 0.2;    // on each radial term, about where it starts
    double centre_sigma = 0.03;   // of the long side, about the frame's middle
    // No further than this: a far scene panned fits half the field of view
    // and k1 of a half as well as it fits the lens. The radial terms about
    // `radial_at`, the centre about the middle by this share of the long side.
    double radial_at[2] = {0, 0}, radial_bound = 0.15, centre_bound = 0.06;
    // What earlier solves learnt of the lens, as information (5 x 5, in the
    // order focal, k1, k2, cx, cy) about the lens this one starts from.
    const double* lens_info = nullptr;
};

struct ChunkBundleResult {
    bool ok = false;
    int iterations = 0;
    double cost_before = 0, cost_after = 0;
    double rms_before = 0, rms_after = 0;   // pixels, of what the loss counts as inliers
    double ms = 0;
    // What this solve's sightings say of the lens, poses and points taken
    // out: information in the same order, the priors not in it.
    double lens_info[25] = {0};
};

// Frames are in path order; those marked fixed hold the gauge. `camera` is
// SimplePinhole, Radial or OpenCVFisheye and comes back refined (a pinhole as
// Radial). False when the system could not be solved; nothing is changed then.
ChunkBundleResult solveChunkBundle(std::vector<BundleFrame>& frames, std::vector<Vec3>& points,
                                   const std::vector<ChunkObs>& obs,
                                   const std::vector<ChunkTie>& ties, Camera& camera,
                                   const ChunkBundleOptions& opt);

}  // namespace sfm::slam
