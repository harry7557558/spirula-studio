// Chunks in metres parted where the picture showed nothing to follow -- a dark
// stair, a hand over the lens -- joined on what the IMU says of the seconds
// between. Each side's velocity comes from its own poses and the accelerometer,
// the gap is integrated from both, and the two must meet: a constant bias
// throws them opposite ways, so their mean is good for several seconds.
// docs/notes/slam-pass.md, "The IMU across a gap".
#pragma once

#include "sfm/core/SensorTimeline.h"
#include "sfm/slam/ChunkJoin.h"

namespace sfm::slam {

struct ImuBridgeOptions {
    double max_gap = 6.0;       // seconds
    double window = 1.0;        // seconds of poses a side's velocity is read from
    double bias_window = 20.0;  // ... and the accelerometer's bias
    double bias_sigma = 0.1;    // m/s^2, how large it is before anything is read
    // How far the two ends' velocities may be from meeting, m/s: this much,
    // and this much more a second.
    double meet = 0.25, meet_rate = 0.08;
    double tilt_deg = 3.0;
    int verbose = 0;
};

struct ImuBridgeStats {
    int gaps = 0, joined = 0;
    double seconds = 0;         // bridged in all
};

// `X` is rig <- IMU, `sign` the gyro's sense and `time_offset` what is added to
// video time to reach the IMU's clock, as inertialAlign() left them. Frames in
// a gap take the integrated path, FrameStatus::Bridged. Emptied chunks go.
ImuBridgeStats bridgeChunks(Trajectory& tr, ChunkClouds clouds, const SensorTimeline& imu, const Mat3& X,
                            double sign, double time_offset, const ImuBridgeOptions& opt = {});

}  // namespace sfm::slam
