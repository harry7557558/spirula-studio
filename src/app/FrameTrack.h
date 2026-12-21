#pragma once

// FrameTrack -- the camera tracker (sfm/slam/Tracker.h) run over a video:
// every lens decoded in step to small grey frames, the file's own lens
// calibration and IMU handed to it where it has them. One pass, nothing
// written; what comes back is a pose per frame, in chunks.
// docs/notes/slam-pass.md.

#include "app/FrameDecode.h"
#include "app/FrameLook.h"
#include "app/FrameMask.h"
#include "app/TrackLive.h"
#include "sfm/slam/Tracker.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace app {

// How a video's tracks were read as lens pictures: each track a lens, one
// track cut into the lenses packed side by side in it, or a 360 packing
// resampled into two fisheyes back to back.
enum class TrackShape { Tracks, Packed, Sphere };

struct TrackScan {
    sfm::slam::Trajectory trajectory;
    std::vector<std::vector<sfm::Vec3>> points;   // per chunk, for a picture
    sfm::slam::TrackerStats stats;
    double fps = 0;
    int64_t frames = 0;        // of the video
    int stride = 1;            // every n-th source frame was tracked
    int lenses = 0;
    TrackShape shape = TrackShape::Tracks;
    bool calibrated = false;   // the lens model came with the file
    bool stated = false;       // ... or a person gave it, `exact` if as measured
    bool exact = false;
    bool imu = false;          // the file's gyro was read
    double fov = 0;            // radians across the frame's long side; 0 for a full sphere
    double seconds = 0;        // the whole pass, decode included
    sfm::slam::TrackRig rig;   // the lenses as the tracker ended with them, in its grey frames
};

// Whichever decoder the caller settled on, as one call.
using GreyDecode = std::function<bool(const std::vector<int>& tracks, const GreyPlan& plan,
                                      const GreySink& on_frame, int64_t& last,
                                      std::string& error)>;

// `track_sizes` is every video track's size, `track` the one asked for (-1 =
// all), `look` what the dataset makes of the frames, `drawn` what is never
// scene; `live` fills as it goes. False with `error` set, or "cancelled".
bool track_camera(const std::string& video, const std::vector<std::pair<int, int>>& track_sizes,
                  int track, const FrameLook& look, const StatedLens& stated,
                  const GreyDecode& decode, TrackScan& out, std::string& error,
                  TrackLive* live = nullptr, const FrameStencil* drawn = nullptr);

// The grey frame the tracker reads of a `w` x `h` track.
void track_frame_size(int src_w, int src_h, int& w, int& h);

}  // namespace app
