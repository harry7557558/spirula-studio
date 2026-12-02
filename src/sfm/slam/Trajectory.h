// What the camera tracker (sfm/slam/Tracker.h) hands on: a pose for every
// frame it followed, in chunks -- each a stretch tracked without a break, in
// a frame of its own -- and where that left the lens calibration.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "sfm/core/Camera.h"
#include "sfm/geometry/LinAlg.h"

namespace sfm::slam {

enum class FrameStatus : uint8_t {
    Untracked,      // no pose
    Tracked,        // posed against the map
    Interpolated,   // between two posed frames, before the map existed
    Bridged,        // held on the gyro alone across a gap
};

// Distance travelled, counted once the camera is a fiftieth of the scene's
// depth from where it was last counted: summed frame to frame, the pose noise
// of a camera standing still is a walk (2.7x the real path on a 16-minute one).
struct PathMeter {
    Vec3 anchor{0, 0, 0};
    double total = 0;
    bool started = false;

    double at(const Vec3& c, double depth) {
        if (!started) {
            anchor = c;
            started = true;
            return total;
        }
        const double d = (c - anchor).norm();
        if (d < 0.02 * depth) return total + d;
        total += d;
        anchor = c;
        return total;
    }
};

struct TrackedFrame {
    int64_t index = 0;          // source frame
    double t = 0;               // seconds from the first frame
    int chunk = -1;
    FrameStatus status = FrameStatus::Untracked;
    bool keyframe = false;
    Mat3 R = mat3Identity();    // chunk world -> rig
    Vec3 c{0, 0, 0};            // the rig's centre in the chunk world
    float depth = 0;            // median distance to the tracked points, chunk units
    float near_depth = 0;       // ... and the lower quartile: what moves first
    int tracked = 0;            // points the pose rests on
    double path = 0;            // distance travelled since the chunk began
};

struct TrackedChunk {
    size_t first = 0, last = 0;   // into Trajectory::frames, inclusive
    bool metric = false;          // one unit is a metre (the accelerometer's)
    bool upright = false;         // +Z is up (the accelerometer's)
    double scale_sigma = 0;       // relative, of the metric scale
    // Metres per tracked unit over the chunk, lowest and highest: how far the
    // camera-only scale had wandered before the accelerometer took it out.
    double scale_lo = 0, scale_hi = 0;
    double up_spread_deg = 0;     // how well the frames' gravity votes agreed
    double gravity = 0;           // m/s^2, refitted free: 9.81 when all is well
    int keyframes = 0;
};

// A lens's place on the tracked rig: x_rig = R x_cam + t, t in metres.
struct TrackedLens {
    Mat3 R = mat3Identity();
    Vec3 t{0, 0, 0};
};

struct Trajectory {
    std::vector<TrackedFrame> frames;   // in source order
    std::vector<TrackedChunk> chunks;
    std::vector<TrackedLens> lenses;    // one per video track followed, in track order
    double fps = 0;                     // of the source: frame i is shown at i / fps
    bool full_sphere = false;           // turning the camera loses no view
    bool lens_from_file = false;        // tracked through the file's own calibration
    // The lens the tracker searched out where the file stated none, in the
    // grey frame's pixels; empty otherwise.
    std::vector<Camera> lens_cameras;
    // Rig <- IMU rotation the gyro was calibrated to, when it was.
    bool imu_calibrated = false;
    Mat3 rig_from_imu = mat3Identity();
    double imu_time_offset = 0;

    const TrackedFrame* at(int64_t index) const {
        size_t lo = 0, hi = frames.size();
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (frames[mid].index < index) lo = mid + 1;
            else hi = mid;
        }
        return lo < frames.size() && frames[lo].index == index ? &frames[lo] : nullptr;
    }
};

// The pose at a source frame the tracker may not have been handed (it reads
// every n-th): its neighbours' in one chunk, interpolated. False unless both
// are posed, in one chunk, and within `max_gap` frames.
bool poseAt(const Trajectory& tr, int64_t index, TrackedFrame& out, int64_t max_gap = 8);

// A text file, one line a frame: what extraction leaves beside the frames it
// kept for the reconstruction to start from (sfm/map/TrackPriors.h).
bool writeTrajectory(const std::string& path, const Trajectory& tr);
bool readTrajectory(const std::string& path, Trajectory& tr, std::string& error);

// Source frames to keep, `min_gap` apart or more: one each time the camera has
// moved (1 - overlap) of the distance to what is near it, or turned that share
// of `fov` radians unless it sees the whole sphere; every `fallback` where untracked.
std::vector<int64_t> planByOverlap(const Trajectory& tr, double overlap, double fov,
                                   int64_t min_gap, int64_t fallback);

// Camera centres (per chunk a colour) and `points` as an ASCII-free binary
// PLY, for looking at a run. False when the file cannot be written.
bool writeTrajectoryPly(const std::string& path, const Trajectory& tr,
                        const std::vector<std::vector<Vec3>>& chunk_points);

}  // namespace sfm::slam
