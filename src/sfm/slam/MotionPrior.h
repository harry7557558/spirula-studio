// What the accelerometer says of three moments of a path while it is being
// followed: how far the middle one is off the line between the others. Metres
// per map unit, up and the biases are read from the last seconds of poses
// first. docs/notes/slam-pass.md, "The IMU in the window".
#pragma once

#include <vector>

#include "sfm/core/SensorTimeline.h"
#include "sfm/map/ImuScale.h"
#include "sfm/slam/LocalBundle.h"

namespace sfm::slam {

struct MotionFit {
    bool ok = false;
    double s = 0, sigma = 0;   // metres per map unit, and its relative error
    Vec3 up{0, 0, 1}, bg{0, 0, 0}, ba{0, 0, 0};
};

// `frames` are a few tenths of a second apart, their times on the IMU's clock
// and `up` filled. Not ok where the motion does not tell metres.
MotionFit fitMotion(const std::vector<SensorFrame>& frames, const SensorTimeline& imu, const Mat3& X, double sign);

// The prior on bundle frames i, j, k at the poses given; false without samples.
bool motionPrior(const MotionFit& fit, const SensorTimeline& imu, const Mat3& X, double sign,
                 const SensorFrame& i, const SensorFrame& j, const SensorFrame& k, BundleMotionPrior& out);

}  // namespace sfm::slam
