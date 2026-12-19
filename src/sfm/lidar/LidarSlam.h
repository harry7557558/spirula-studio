// A LiDAR recording followed from end to end: the odometry over its sweeps
// (Odometry.h), the loops it walked closed, and the cloud of every return
// placed by the finished track (DenseCloud.h). Host only.
// docs/notes/lidar-slam.md.
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "sfm/lidar/Loops.h"
#include "sfm/lidar/Odometry.h"

namespace sfm::lidar {

struct SlamOptions {
    OdometryOptions odometry;
    Spacing cloud{0.005f, 0.02f, 0.5f};   // the written cloud's spacing, by range
    int min_sweeps = 2;            // a point of the cloud is seen in this many sweeps
    // Messages shorter than a twentieth of a second are joined into sweeps of
    // about a tenth: a 100 Hz Livox stream is 2,400 points a message.
    double join_below = 0.05, sweep_seconds = 0.1;
    bool loops = true;
    LoopOptions closing;
    bool dense = true;             // build the cloud (a second read of the sweeps)
    // Nothing says how the IMU is turned against the LiDAR: found from the
    // recording's start, followed by the LiDAR alone (ImuMount.h).
    bool find_mount = false;
};

using SweepSink = std::function<bool(Sweep&)>;
// The recording's sweeps in time order, each time it is called. False with
// `error` set, or with it empty when the sink stopped the read.
using SweepSource = std::function<bool(const SweepSink& sink, std::string& error)>;

struct SlamSinks {
    // (pass 0 following or 1 building the cloud, seconds in, seconds in all)
    std::function<void(int, double, double)> progress;
    const std::atomic<bool>* cancel = nullptr;
};

struct SlamStats {
    int sweeps = 0, tracked = 0;
    int submaps = 0, loops = 0, loops_tried = 0;
    // The most a place come back to was out by, and the furthest closing moved a sweep.
    double loop_shift = 0, loop_turn = 0, loop_moved = 0;
    double path = 0;               // metres
    double duration = 0;           // seconds of recording followed
    double rms = 0;                // metres, median of the sweeps' fits
    double gravity = 0;            // m/s^2 as the filter ended with it; 0 without an IMU
    double mount_deg = 0;          // how far the IMU was found turned from the LiDAR, when it was looked for
    double lag = 0;                // seconds the IMU's clock ended ahead of the LiDAR's
    double drift = 0;              // seconds per second fed forward at the end; 0 under the least
    bool still_start = false;
    size_t map_points = 0, cloud_points = 0;
    double mount_seconds = 0, follow_seconds = 0, loop_seconds = 0, cloud_seconds = 0;
};

struct SlamResult {
    Track track;                   // the body's; +Z up where an IMU said which way that is
    std::vector<float> xyz;        // [n, 3], the cloud in the track's world
    std::vector<float> intensity;  // [n]
    SlamStats stats;
};

// `imu` as Odometry takes it; `total_seconds` is the recording's length, for
// progress. False with `error` set; "cancelled" when the sinks stopped it.
bool runLidarSlam(const SweepSource& source, const std::vector<ImuSample>& imu,
                  double total_seconds, const SlamOptions& opt, const SlamSinks& sinks,
                  SlamResult& out, std::string& error);

// The track turned by `L` about the world origin.
void rotateTrack(Track& track, const Mat3& L);

}  // namespace sfm::lidar
