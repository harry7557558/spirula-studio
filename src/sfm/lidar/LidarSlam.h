// A LiDAR recording followed from end to end: the odometry over its sweeps
// (Odometry.h), the loops it walked closed, and the cloud of every return
// placed by the finished track (DenseCloud.h). Host only.
// docs/notes/lidar-slam.md.
#pragma once

#include <atomic>
#include <functional>
#include <memory>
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
    bool level = true;             // submaps the map bent are turned back to the IMU's up
    bool loops = true;
    LoopOptions closing;
    bool dense = true;             // build the cloud (a second read of the sweeps)
    // A transform said how the IMU sits on the LiDAR, and `odometry` holds it:
    // the recording's start then refines that rather than looks for it.
    bool mount_given = false;
};

using SweepSink = std::function<bool(Sweep&)>;
// The recording's sweeps in time order, each time it is called. False with
// `error` set, or with it empty when the sink stopped the read.
using SweepSource = std::function<bool(const SweepSink& sink, std::string& error)>;

struct SlamSinks {
    // (pass 0 following, 1 building the cloud or 2 the start, seconds in, seconds in all)
    std::function<void(int, double, double)> progress;
    const std::atomic<bool>* cancel = nullptr;
    // What rides along (Sight.h): told each sweep's last instant before the
    // sweep is fitted, so that it can be handed what was seen up to then.
    Rider* rider = nullptr;
    std::function<void(double t_end)> before_sweep;
    // The whole run's odometry after each sweep, for a viewer, and once
    // more after the last, before the track is levelled and its loops closed:
    // false there gives the pass up, when what rode along did not hold.
    std::function<void(const Odometry& odo)> after_sweep;
    std::function<bool(const Odometry& odo)> followed;
    // Each sweep of the start, for a viewer: followed from nothing once or twice.
    std::function<void(const Odometry& odo)> start_sweep;
    // The cloud pass, for a viewer: the track as it stays, before the first
    // sweep is laid, then each sweep's points (xyz, intensity) where they went.
    std::function<void(const Track& track)> closed;
    std::function<void(const Track& track, size_t sweep, const float* xyz, const float* intensity, size_t n)> laid;
};

struct SlamStats {
    int sweeps = 0, tracked = 0;
    int submaps = 0, loops = 0, loops_tried = 0;
    // The most a place come back to was out by, and the furthest closing moved a sweep.
    double loop_shift = 0, loop_turn = 0, loop_moved = 0;
    // Places come back to that nothing holds along a corridor, and by how much
    // the worst may still be out, metres.
    int loops_loose = 0;
    double loose_by = 0;
    double levelled = 0;           // radians, the most a submap leaned from the IMU's up; 0 when left
    double path = 0;               // metres
    double duration = 0;           // seconds of recording followed
    double rms = 0;                // metres, median of the sweeps' fits
    double gravity = 0;            // m/s^2 as the filter ended with it; 0 without an IMU
    // The IMU against the LiDAR as the run ended with it: how far turned from
    // the LiDAR's axes, and where it sits.
    double mount_deg = 0;
    Vec3 arm;
    bool mount_found = false;      // its turn was read off the recording's start, not given
    double lag = 0;                // seconds the IMU's clock ended ahead of the LiDAR's
    double drift = 0;              // seconds per second fed forward at the end; 0 under the least
    bool still_start = false;
    int64_t sighted = 0;           // residuals a camera riding along added, over the run
    size_t map_points = 0, cloud_points = 0;
    double mount_seconds = 0, follow_seconds = 0, loop_seconds = 0, cloud_seconds = 0;
};

struct SlamResult {
    Track track;                   // the body's; +Z up where an IMU said which way that is
    std::vector<float> xyz;        // [n, 3], the cloud in the track's world
    std::vector<float> intensity;  // [n]
    SlamStats stats;
};

// The recording's start, followed first: by the LiDAR alone, whose turns say
// how the IMU is turned, then with the IMU, which says where it sits. Cameras
// are placed against the track and the map it leaves (EyeFit.h).
struct Prelude {
    OdometryOptions odometry;      // for the whole run: the mount as found, and how sure
    double lag = 0;                // seconds to take off the IMU's stamps beforehand
    bool mount_found = false;      // the IMU's turn was read off its gyro against the LiDAR
    double seconds = 0;            // of the recording the start covers
    double took = 0;               // seconds it took
    std::vector<ImuSample> imu;    // what `stretch` read; it holds on to them
    std::unique_ptr<Odometry> stretch;   // the start as followed (its track and map)
};

// At least `least_seconds` of the recording, more until it has turned enough
// to tell. `imu` as Odometry takes it. False with `error`; "cancelled".
bool followStart(const SweepSource& source, const std::vector<ImuSample>& imu, const SlamOptions& opt,
                 double least_seconds, const SlamSinks& sinks, Prelude& out, std::string& error);

// `imu` as Odometry takes it; `total_seconds` is the recording's length, for
// progress. `start`, when the caller already followed it, is not followed
// again. False with `error` set; "cancelled" when the sinks stopped it.
bool runLidarSlam(const SweepSource& source, const std::vector<ImuSample>& imu,
                  double total_seconds, const SlamOptions& opt, const SlamSinks& sinks,
                  SlamResult& out, std::string& error, const Prelude* start = nullptr);

// The track turned by `L` about the world origin.
void rotateTrack(Track& track, const Mat3& L);

}  // namespace sfm::lidar
