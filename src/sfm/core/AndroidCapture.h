#pragma once
// The sensor logs Android capture apps write beside an ordinary phone video:
// OpenCamera Sensors' CSVs (a <stamp> folder beside VID_<stamp>.mp4),
// VideoIMUCapture's protobuf (video_meta.pb3 beside video_recording.mp4) and
// an AI Capture session (camera_0.mp4 with sensors.csv, location.csv and its
// per-frame CSVs). Samples and frames share the phone's boot clock, so every
// frame is timed exactly. Formats: docs/notes/imu-gps-for-sfm.md section 2.8.

#include "sfm/core/Telemetry.h"

#include <functional>
#include <string>
#include <vector>

namespace sfm {

// What the logs are matched to: the video's own frames, from its container.
struct VideoFrames {
    std::vector<double> pts;    // presentation times, seconds from the first, ascending
    int width = 0, height = 0;  // the stored picture
};
using VideoFramesFn = std::function<VideoFrames()>;

// Adds the streams of the logs beside `video` to `out`, which keeps what the
// container said (duration, fps). False with `out` untouched when there are
// none; a log that is there but unreadable says why in `out.notes`.
bool android_capture_read(const std::string& video, const VideoFramesFn& frames, Telemetry& out);

}  // namespace sfm
