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

#include "sfm/slam/FrameKeys.h"
#include "sfm/slam/TrackLoops.h"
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
    // A lens that was guessed is a pinhole to a few pixels at best, behind a
    // rolling shutter: its inlier radius, and the flow (grey pixels a frame)
    // past which the radius grows with the flow, to three times.
    double guessed_error_px = 2.5;
    double calm_flow_px = 8.0;
    // Without an IMU only the map carries the track across a pan: the two
    // parallaxes above and the inlier count, then. At 0.4 degrees, points made
    // of noise in a slow pan shrank one map a thousandfold in a minute.
    double plain_init_parallax_deg = 1.2;
    double plain_min_triangulation_deg = 0.7;
    int plain_min_inliers = 12;
    // ... and keyframes three times as far apart, where the view is not
    // thinning: each window solve lengthens the newest step a little, and
    // with nothing to say how long a metre is the unit grows by the keyframe.
    double plain_keyframe_parallax_deg = 3.6;
    // Images alone, a map started again stays in the chunk when the camera
    // cannot have moved further unseen than this share of the scene's depth,
    // nor turned further than the degrees; a chunk posing under the seconds
    double bridge_parallax = 0.5;
    double bridge_turn_deg = 60.0;
    double min_chunk_seconds = 3.0;   // ... is no chunk.
    // Given keypoints (setKeys), a place is kept each time the camera has moved
    // this share of the scene's depth or turned so far, for closing loops.
    double place_move = 0.15;
    double place_turn_deg = 15.0;
    int place_keys = 600;             // a lens
    int max_places = 2400;            // past it every other goes, and they come half as often
    // The video's length in seconds, 0 unknown: a sensor log that runs on
    // past it is searched for where the video starts.
    double video_seconds = 0;
};

struct TrackerStats {
    int64_t frames = 0, tracked = 0, keyframes = 0, chunks = 0, bridged = 0;
    double ms_track = 0, ms_pose = 0, ms_keyframe = 0, ms_bundle = 0, ms_keys = 0;
    TrackLoopStats loops;
};

// What a viewer is told, on the thread that pushes frames. ChunkEnd: closed, as
// it will be written; Rewrite: frames or points it has drawn were moved; Loops:
// at the end, every chunk was, and some may have become one.
enum class TrackEvent { Frame, Keyframe, ChunkEnd, Rewrite, Loops };

class Tracker {
public:
    // `imu` may be null; it must outlive the tracker.
    Tracker(TrackRig rig, const TrackerOptions& options, const SensorTimeline* imu = nullptr);
    ~Tracker();
    Tracker(const Tracker&) = delete;
    Tracker& operator=(const Tracker&) = delete;

    // Where keypoints come from; before the first push(). Without them the
    // tracker follows corners alone and closes no loops.
    void setKeys(KeySource keys);

    // One grey image per lens, each of its camera's width * height bytes.
    // Frames arrive in order; `t` is seconds from the first frame of the video.
    void push(int64_t index, double t, const std::vector<const uint8_t*>& grey);
    // Closes the last chunk, then the loops. Call once, after the last push().
    void finish();

    const Trajectory& trajectory() const;
    const TrackerStats& stats() const;
    const TrackRig& rig() const;
    // The map points each chunk ended with, for a picture of the run.
    const std::vector<std::vector<Vec3>>& chunkPoints() const;
    // ... and for each, which point it is: mapBase() plus mapPoint's index.
    const std::vector<std::vector<uint32_t>>& chunkPointIds() const;

    // For a picture of the run as it goes; read these from the callback only.
    void watch(std::function<void(TrackEvent)> on_event);
    // The open chunk's map: how many points it holds, point `i` (false once
    // dropped), and those the current frame's features follow.
    size_t mapSize() const;
    size_t mapBase() const;       // points the chunks before this one made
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
