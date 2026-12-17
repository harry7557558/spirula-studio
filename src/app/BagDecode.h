#pragma once

// A ROS bag's camera topics as app/FrameDecode.h's tracks: each group of
// cameras triggered together is decoded like one multi-track video, a lone
// topic like a one-track one, so the sharpness pick, the motion and SLAM
// plans and the masker treat a bag as they treat a video. Frames are named by
// their kept index on the group's first camera (data/rosbag/BagScan.h).

#include "app/FrameDecode.h"
#include "app/FrameExtract.h"
#include "data/rosbag/BagScan.h"

#include <memory>
#include <string>
#include <vector>

namespace app {

struct BagTracks {
    std::shared_ptr<spirula::rosbag::Bag> bag;
    std::shared_ptr<const spirula::rosbag::BagScan> scan;
    std::vector<int> topics;                       // per track: an index into scan->topics
    std::vector<std::string> folders;              // per track, under the image directory
    std::vector<std::string> sensors;              // per track: its sensor log; "" none
    std::vector<std::vector<int64_t>> stem_of;     // per track: kept frame -> stem, -1 unused
    std::vector<std::vector<int64_t>> stamps;      // per track: its stamp at each stem, ns
    std::vector<std::pair<int, int>> sizes;        // per track, as published
    int64_t frames = 0;                            // stems
    double fps = 0;
};

// What extraction makes of a bag: the groups, the sensors that go with every
// camera, and what was said about joining them.
struct BagLayout {
    std::vector<BagTracks> groups;
    int imu = -1, gps = -1;
    std::vector<std::string> notes;
};

bool bag_layout(const std::shared_ptr<spirula::rosbag::Bag>& bag,
                const std::shared_ptr<const spirula::rosbag::BagScan>& scan,
                const BagSelect& select, BagLayout& out, std::string& error);

unsigned bag_writer_threads(const BagLayout& layout, const FrameExtractJob& job);

// Where a job's sensor logs and manifest.yaml go.
std::string bag_sensor_dir(const FrameExtractJob& job);

// Writes each track's sensor log (core/SensorLog.h) and fills BagTracks::sensors;
// a calibration goes with it only for pictures written unturned. Only in
// builds with the SfM library; elsewhere a no-op.
bool write_bag_sensors(BagLayout& layout, const FrameExtractJob& job, const std::string& dir,
                       std::string& error);

// manifest.yaml beside the sensor logs, for `spirula sfm --manifest`: the
// captures, each calibrated (or fisheye by name) topic's model, the rigs. `tracks` per
// group: its camera track, "" none.
bool write_bag_manifest(const BagLayout& layout, const FrameExtractJob& job, const std::string& dir,
                        const std::vector<std::string>& tracks, std::string& path, std::string& error);

bool decode_lockstep_bag(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                         const BagTracks& b, const std::vector<int>& tracks, bool convert,
                         const std::vector<int64_t>& plan, FrameExtractStats& t,
                         std::string& error, const InstantSink& on_frame);

bool decode_grey_bag(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                     const BagTracks& b, const std::vector<int>& tracks, const GreyPlan& plan,
                     const GreySink& on_frame, int64_t& last, std::string& error);

// decode_lockstep_bag hands over an empty picture for a track with no frame at
// that stem (a rig member paired by bag_layout only where its offset held).

// One topic's frame at `index` (its kept frames, in record order), as RGB.
bool bag_frame(spirula::rosbag::Bag& bag, const spirula::rosbag::BagScan& scan, int topic,
               int64_t index, nn::Image& out, std::string& error);

}  // namespace app
