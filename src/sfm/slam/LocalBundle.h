// A small host bundle adjustment for the tracker's sliding window: a few
// rig poses, the points they share, robust angular residuals on unit
// bearings, and optional relative-rotation priors from a gyro. Points are
// eliminated per point and the reduced pose system is solved dense. Threaded
// on the bundle adjustment's worker pool; the answer is the same on any width.
#pragma once

#include <cstdint>
#include <vector>

#include "sfm/core/Camera.h"
#include "sfm/geometry/LinAlg.h"

namespace sfm::slam {

struct BundleFrame {
    Mat3 R = mat3Identity();   // world -> rig
    Vec3 c{0, 0, 0};           // the rig's centre in the world
    bool fixed = false;
};

struct BundleObs {
    int frame = 0, point = 0;
    Vec3 b;                 // unit, rig frame
    Vec3 origin{0, 0, 0};   // the lens centre in the rig, map units
    float sigma = 0.005f;   // radians
    // The pixel it was seen at, read only when the focal is refined: the
    // bearing is then LocalBundleOptions::camera's, its focal scaled.
    float px = 0, py = 0;
};

// R_j ~ R_ji R_i between two frames' world -> rig rotations.
struct BundleRotationPrior {
    int i = 0, j = 0;
    Mat3 R_ji = mat3Identity();
    double sigma = 0.002;   // radians
};

// How far three frames' centres are from an even pace, by the accelerometer:
// (c_k - c_j) d1 - (c_j - c_i) d2 ~ want, `d1` and `d2` the seconds between.
struct BundleMotionPrior {
    int i = 0, j = 0, k = 0;
    double d1 = 0, d2 = 0;
    Vec3 want{0, 0, 0};     // map units times seconds, as is sigma
    double sigma = 1;
};

struct LocalBundleOptions {
    int max_iterations = 6;
    double huber = 2.0;          // in sigmas
    // One scale on the focal every observation's bearing was made with. Only
    // for a single lens whose bearings are in its own frame; needs `camera`.
    bool refine_focal = false;
    const Camera* camera = nullptr;
    double focal_prior_sigma = 0.3;   // on log(scale), about the scale passed in
    // Per point, non-zero where it stays where it is: a point of an older
    // part of the map, found again, that the window is to agree with.
    const std::vector<uint8_t>* held = nullptr;
    const std::vector<BundleMotionPrior>* motion = nullptr;
    int threads = 0;   // at most this many; 0 is all the pool has
};

struct LocalBundleResult {
    bool ok = false;
    int iterations = 0;
    double cost_before = 0, cost_after = 0;   // sum of robust costs
    double focal_scale = 1.0;
    std::vector<float> error;    // per observation, in sigmas; 1e6 behind the lens
};

LocalBundleResult solveLocalBundle(std::vector<BundleFrame>& frames, std::vector<Vec3>& points,
                              const std::vector<BundleObs>& obs,
                              const std::vector<BundleRotationPrior>& priors,
                              const LocalBundleOptions& opt);

// One pose against fixed points: the per-frame refinement after PnP. `prior`,
// when its sigma is positive, holds the rotation near R_prior.
void refineFramePose(BundleFrame& frame, const std::vector<Vec3>& points,
                     const std::vector<BundleObs>& obs, const Mat3& R_prior, double prior_sigma,
                     double huber = 2.0, int iterations = 6);

}  // namespace sfm::slam
