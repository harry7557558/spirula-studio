// How an IMU is turned against the LiDAR it rode with, where no transform
// says: from a stretch followed by the LiDAR alone, the rotation that makes
// the gyro's turns the LiDAR's, and the clocks' offset. A rig that turned
// about one axis only leaves the angle about it open; the accelerometer
// against the LiDAR's own changes of speed closes it.
// docs/notes/lidar-slam.md.
#pragma once

#include <vector>

#include "sfm/core/Preintegration.h"
#include "sfm/lidar/Odometry.h"

namespace sfm::lidar {

struct ImuMount {
    bool ok = false;             // the two's turns agree
    Mat3 R = mat3Identity();     // v_lidar = R v_imu
    double lag = 0;              // seconds the IMU's clock reads ahead of the LiDAR's
    double agree = 0;            // radians: the median turn left unexplained
    int pairs = 0;
    bool by_force = false;       // the angle about the one axis turned on is the accelerometer's
};

// `lidar` is a track followed without the IMU; `imu` is on its clock.
ImuMount fitImuMount(const Track& lidar, const std::vector<ImuSample>& imu);

}  // namespace sfm::lidar
