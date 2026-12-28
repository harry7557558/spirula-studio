#pragma once

// One pass over a bag for what a dataset needs of it: each topic's role and
// rate, its timing faults (unset, duplicated, reordered or stray stamps,
// another clock than the cameras'), the cameras' calibration and the tf
// transforms between their frames, and the IMU and GNSS samples, put on a
// camera's clock as sfm::Telemetry. docs/notes/rosbag.md.

#include "data/rosbag/RosBag.h"
#include "data/rosbag/RosMessages.h"
#include "sfm/core/Telemetry.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace spirula::rosbag {

// A CameraInfo as a COLMAP camera for the pictures as published.
struct Calibration {
    bool valid = false;
    std::string ros_model;       // distortion_model as written
    std::string model;           // PINHOLE, OPENCV, FULL_OPENCV, OPENCV_FISHEYE
    std::vector<double> params;  // COLMAP order and pixel convention, of the pictures
    int width = 0, height = 0;
    bool rectified = false;      // from P: the topic carries undistorted pictures
    std::string problem;         // why it is not valid, when a CameraInfo exists
};

// x_parent = R x_child + t, R row-major.
struct Transform {
    double R[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    double t[3] = {0, 0, 0};
};

struct ImuSample {
    int64_t ns = 0;   // on the topic's own clock, corrected
    float gyro[3] = {}, accel[3] = {};
    float q[4] = {0, 0, 0, 1};   // x y z w
};

struct GpsSample {
    int64_t ns = 0;
    double lat = 0, lon = 0, alt = 0;
    int status = -1;
    bool has_alt = false;
};

struct PoseSample {
    int64_t ns = 0;
    double p[3] = {}, q[4] = {0, 0, 0, 1};
};

struct TopicTiming {
    uint64_t kept = 0;
    uint64_t duplicates = 0;    // a stamp seen before on the topic: dropped
    uint64_t unset = 0;         // stamp 0
    uint64_t reordered = 0;     // earlier than the message before it
    uint64_t strays = 0;        // off the topic's clock by over a second: replaced
    bool record_time = false;   // header stamps unusable: the bag's record time used
    int64_t offset_ns = 0;      // median of stamp - record time
    double jitter_s = 0;        // median deviation of stamp - record time from that
    double drift_s = 0;         // change of that offset, first tenth to last
    double rate_hz = 0;
    double max_gap_s = 0;
};

struct TopicScan {
    uint32_t conn = 0;
    std::string topic, type, frame_id;
    Role role = Role::Other;
    uint64_t messages = 0;          // in the bag, read or not
    TopicTiming timing;
    std::vector<int64_t> stamps;    // kept messages in record order, corrected, ns
    // Per message that decodes, in record order: whether it is a kept one.
    std::vector<uint8_t> keep;
    std::vector<MessageRef> refs;   // cameras and LiDAR: each kept message

    // Cameras.
    int width = 0, height = 0;
    std::string encoding;           // raw encoding, or "jpeg", "png", "h264", ...
    std::string unreadable;         // why its pictures cannot be read; "" when they can
    int info = -1;                  // its CameraInfo topic, an index into BagScan::topics
    Calibration calib;
    int sync_group = -1;            // cameras stamped together share one
    bool suggested = true;          // false for what looks drawn on: an overlay, a debug view

    // LiDAR: what its first sweeps hold. `lidar_points` 0 is a topic not read
    // (a 2D LaserScan, a cloud with no x y z).
    uint32_t lidar_points = 0;
    bool lidar_timed = false;       // the points carry their own times
    std::string lidar_fields;

    // Sensors.
    std::vector<ImuSample> imu;
    bool imu_in_g = false;          // accelerometer read in g and scaled to m/s^2
    bool has_gyro = false, has_accel = false, has_orientation = false;
    std::vector<GpsSample> gps;
    std::vector<PoseSample> poses;

    double duration_s() const {
        return stamps.size() > 1 ? (double)(stamps.back() - stamps.front()) * 1e-9 : 0.0;
    }
    // Frames over the time they span: what index / rate reads as seconds of the
    // recording. Jitter and drops leave the median's (timing.rate_hz) off it.
    double frame_rate_hz() const {
        const double d = duration_s();
        if (d > 0) return (double)(stamps.size() - 1) / d;
        return timing.rate_hz > 0 ? timing.rate_hz : 30.0;
    }
};

struct TfEdge {
    std::string parent, child;
    Transform transform;            // parent_from_child
    bool fixed = true;              // tf_static, or never changed on /tf
};

struct BagScan {
    BagInfo info;
    std::vector<TopicScan> topics;  // one per connection, in its order
    std::vector<TfEdge> tf;
    std::vector<std::string> notes; // translated, for a person
    std::vector<int> cameras() const;   // readable camera topics
    std::vector<int> imus() const;      // IMU topics with gyro and accelerometer
    std::vector<int> attitudes() const; // odometry and pose topics whose orientation turns
    std::vector<int> lidars() const;    // point cloud topics that read, raw sweeps first
    int topic(const std::string& name) const;   // -1 when absent
};

struct ScanOptions {
    unsigned threads = 0;
    const std::atomic<bool>* cancel = nullptr;
    std::function<void(uint64_t done, uint64_t total)> progress;
};

bool scan_bag(Bag& bag, BagScan& out, std::string& error, const ScanOptions& opt = {});

// The IMU worth using by default: gyro and accelerometer, the highest rate.
// With none, the fastest odometry (then pose) topic, as an attitude.
int default_imu(const BagScan& s);
// Whether topic `i` can take the IMU's place: an IMU, odometry or a pose.
bool imu_role(const BagScan& s, int i);
// The LiDAR worth following: raw sweeps (not a SLAM's registered output, not
// radar), the most points a second; -1 for none.
int default_lidar(const BagScan& s);
int default_lidar_imu(const BagScan& s, int lidar);

// x_a = T x_b for two frames tf joins with fixed edges.
bool tf_between(const BagScan& s, const std::string& a, const std::string& b, Transform& out);

// IMU and GNSS on `camera`'s clock, seconds from its first frame, -1 for none;
// `notes` says how the clocks were joined. `stamps` replace the topic's frame
// times by stem: a rig member is named by its reference camera's frames.
sfm::Telemetry bag_telemetry(const BagScan& s, int camera, int imu, int gps,
                             std::vector<std::string>* notes = nullptr,
                             const std::vector<int64_t>* stamps = nullptr);

// The seconds `imu` is moved by to read on `camera`'s clock: the difference of
// their record-time offsets where the two stamp on different clocks, else 0.
double clock_shift_s(const BagScan& s, int camera, int imu);

// The calibration as Telemetry.h's lens, track -1 (the capture's own folder).
bool bag_lens(const TopicScan& t, sfm::LensCalibration& out);
bool bag_lens(const Calibration& c, sfm::LensCalibration& out);

// A folder name for each topic: the topic path without its image_raw /
// compressed tail, '/' as '_', unique among `topics`.
std::vector<std::string> topic_folders(const BagScan& s, const std::vector<int>& topics);

// For every frame of `ref`, the frame of `other` stamped within `tol_ns` of
// it, -1 where none is.
std::vector<int64_t> match_frames(const TopicScan& ref, const TopicScan& other, int64_t tol_ns);

// match_frames at the pair's steady offset (`offset_ns`, other minus ref):
// a camera that sometimes fires a sensor frame late is not paired then.
std::vector<int64_t> rig_match(const TopicScan& ref, const TopicScan& other, int64_t& offset_ns);

// A rig frame is its reference camera's instant: a member must fire within
// this of it, or the rig moves between them (10 ms walking: 1.5 cm, 0.6 deg).
constexpr int64_t kRigSkewNs = 10000000;

// Whether `other` fires with `ref`: one rate, 3/4 of frames at one offset.
bool triggered_with(const TopicScan& ref, const TopicScan& other);

// `cams` as rigs, each led by its first topic by name (singletons included).
std::vector<std::vector<int>> rig_groups(const BagScan& s, std::vector<int> cams);

// The camera topics a selection writes (`topics` by name, empty: the suggested
// ones), sorted, with their folders and rigs; the IMU and GNSS ("auto", "none"
// or a topic; -1 none). Indices are into `topics` of the scan.
struct Choice {
    std::vector<int> topics;
    std::vector<std::string> folders;   // per topic
    std::vector<std::vector<int>> groups;
    int imu = -1, gps = -1;
};
bool choose(const BagScan& s, const std::vector<std::string>& topics, const std::string& imu,
            const std::string& gps, bool rig, Choice& out, std::string& error);

// A CameraInfo's COLMAP model as --camera-model spells it (opencv-fisheye).
std::string cli_model_name(const std::string& colmap);

// Whether a camera topic's name or frame says fisheye (fisheye, t265), and
// not undistorted or rectified pictures of one.
bool fisheye_by_name(const TopicScan& t);
// Whether a 2:1 camera topic's name says it is a whole panorama (equirect,
// panorama, 360, theta), and not a 360 camera's two lenses side by side.
bool equirect_by_name(const TopicScan& t);
// A camera topic's model, --camera-model's spelling: its CameraInfo's when
// `calibration` and it has one, else opencv-fisheye or equirectangular by its
// name; "" for neither.
std::string topic_lens_model(const TopicScan& t, bool calibration);

// Whether a camera topic's message is one of its frames, as the scan counts them.
bool frame_message(const Connection& c, const uint8_t* data, size_t n);

// Plain text of the scan for `spirula rosbag info`.
std::string scan_report(const BagScan& s);

}  // namespace spirula::rosbag
