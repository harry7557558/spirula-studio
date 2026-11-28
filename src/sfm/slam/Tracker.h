// Camera tracker: every frame of a video in, a trajectory out.
//
// Corners are followed frame to frame (sfm/slam/Klt.h); each frame is posed
// against a sparse map by PnP and the map is kept by a sliding-window bundle
// adjustment over keyframes (sfm/slam/LocalBundle.h). A gyro, once its
// rotation to the rig is calibrated from the first seconds of the track
// itself, predicts where features go and fixes the rotation the pose search
// must agree with. When tracking fails the chunk ends and another begins.
// docs/notes/slam-pass.md.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "sfm/slam/TrackRig.h"
#include "sfm/slam/Trajectory.h"

namespace sfm {
class SensorTimeline;
}

namespace sfm::slam {

struct TrackerOptions {
    int max_features = 350;             // per lens
    int pyramid_levels = 4;
    double max_error_px = 1.5;          // inlier radius, grey pixels
    // Median parallax, rotation taken out, a map is started at and a
    // keyframe is taken at, degrees.
    double init_parallax_deg = 2.5;
    double keyframe_parallax_deg = 1.2;
    double min_triangulation_deg = 1.0;
    int window = 10;                    // keyframes the bundle adjustment holds
    int min_inliers = 20;               // a pose on fewer is not one
    // Seconds a pose may be carried on the gyro alone before the chunk ends.
    double max_bridge = 0.7;
};

struct TrackerStats {
    int64_t frames = 0, tracked = 0, keyframes = 0, chunks = 0, bridged = 0;
    double ms_track = 0, ms_pose = 0, ms_keyframe = 0, ms_bundle = 0;
};

// What a viewer is told, on the thread that pushes frames: a frame was posed
// or lost, a keyframe's bundle moved the map, a chunk closed with its frames
// as they will be written.
enum class TrackEvent { Frame, Keyframe, ChunkEnd };

class Tracker {
public:
    // `imu` may be null; it must outlive the tracker.
    Tracker(TrackRig rig, const TrackerOptions& options, const SensorTimeline* imu = nullptr);
    ~Tracker();
    Tracker(const Tracker&) = delete;
    Tracker& operator=(const Tracker&) = delete;

    // One grey image per lens, each of its camera's width * height bytes.
    // Frames arrive in order; `t` is seconds from the first frame of the video.
    void push(int64_t index, double t, const std::vector<const uint8_t*>& grey);
    // Closes the last chunk. Call once, after the last push().
    void finish();

    const Trajectory& trajectory() const;
    const TrackerStats& stats() const;
    const TrackRig& rig() const;
    // The map points each chunk ended with, for a picture of the run.
    const std::vector<std::vector<Vec3>>& chunkPoints() const;

    // For a picture of the run as it goes; read these from the callback only.
    void watch(std::function<void(TrackEvent)> on_event);
    // The open chunk's map: how many points it holds, point `i` (false once
    // dropped), and those the current frame's features follow.
    size_t mapSize() const;
    bool mapPoint(size_t i, Vec3& X) const;
    void followedPoints(std::vector<size_t>& out) const;
    // The lens is still being worked out from the first frames.
    bool searchingLens() const;
    // Rig <- IMU, the gyro's sense and its clock's offset, once the track has
    // calibrated them; false before.
    bool imuCalibration(Mat3& rig_from_imu, double& sign, double& time_offset) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace sfm::slam
