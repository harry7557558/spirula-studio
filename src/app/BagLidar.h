#pragma once

// A bag's LiDAR followed into a track and a cloud (sfm/lidar/LidarSlam.h):
// which topics it reads, their clocks joined, and the files the pass leaves in
// a dataset's lidar/ folder. Only in builds with the SfM library.
// docs/notes/lidar-slam.md.

#include "app/TrackLive.h"
#include "data/rosbag/BagScan.h"
#include "sfm/lidar/LidarSlam.h"
#include "sfm/lidar/RigFit.h"
#include "sfm/slam/Trajectory.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace app {

struct BagLidarOptions {
    std::string lidar_topic;   // "" = the one default_lidar picks
    std::string imu_topic;     // "" = the fastest IMU; "none" follows without one
    bool loops = true;
    bool cloud = true;
    double begin_s = 0, end_s = 0;   // of the LiDAR topic; end 0 = all of it
};

struct BagLidarSinks {
    std::function<void(const std::string&)> log;
    // (pass 0 following, 1 building the cloud or 2 the start, fraction done)
    std::function<void(int, double)> progress;
    const std::atomic<bool>* cancel = nullptr;
    TrackLive* live = nullptr;       // the pass as it goes, for a panel that draws it
};

struct BagLidarPass {
    int lidar = -1, imu = -1;        // indices into the scan's topics
    int64_t t0_ns = 0;               // the LiDAR clock's reading at the track's 0 s
    double imu_shift_s = 0;          // added to the IMU's stamps to read on that clock
    sfm::lidar::SlamOptions options; // as run, with the extrinsic that was used
    sfm::lidar::SlamResult slam;
};

// The topics a pass over `scan` would read; false with `error` when the bag
// holds no LiDAR this reads (or not the one named).
bool bag_lidar_topics(const spirula::rosbag::BagScan& scan, const BagLidarOptions& opt,
                      int& lidar, int& imu, std::string& error);

// A bag's LiDAR ready to be followed: its topics, its IMU's readings on its
// clock, and how its sweeps are read. Holds on to the bag and the scan.
struct BagLidarRun {
    spirula::rosbag::Bag* bag = nullptr;
    const spirula::rosbag::BagScan* scan = nullptr;
    BagLidarPass pass;               // topics, clocks and options; following fills its `slam`
    std::vector<sfm::ImuSample> imu;
    std::vector<uint32_t> order;     // the sweeps' messages in stamp order
    double from = 0, to = 0, period = 0.1;
    sfm::lidar::Prelude start;       // the recording's start, once start_bag_lidar followed it
    bool started = false;

    // The run must stay where it is while the source is read.
    sfm::lidar::SweepSource source() const;
};

bool open_bag_lidar(spirula::rosbag::Bag& bag, const spirula::rosbag::BagScan& scan, const BagLidarOptions& opt,
                    const BagLidarSinks& sinks, BagLidarRun& run, std::string& error);

// The recording's start, `least_seconds` of it or more: how the IMU sits on
// the LiDAR, and a stretch of track and map to place cameras against.
bool start_bag_lidar(BagLidarRun& run, double least_seconds, const BagLidarSinks& sinks, std::string& error);

// What rides the LiDAR through the pass (app/BagRig.h): handed each sweep's
// last instant before the sweep is fitted, and the odometry after.
struct BagRide {
    sfm::lidar::Rider* rider = nullptr;
    std::function<void(double t_end)> before;
    std::function<void(const sfm::lidar::Odometry&)> after;
    // After the last sweep; false gives the pass up (LidarSlam.h).
    std::function<bool(const sfm::lidar::Odometry&)> followed;
    std::function<void(const BagLidarPass&)> done;   // the track as it ended
    // The cloud pass, as SlamSinks has it.
    std::function<void(const sfm::lidar::Track&)> closed;
    std::function<void(const sfm::lidar::Track&, size_t, const float*, const float*, size_t)> laid;
};

bool follow_bag_lidar(BagLidarRun& run, const BagRide* ride, const BagLidarSinks& sinks, BagLidarPass& out,
                      std::string& error);

// The three in one, for a LiDAR followed with nothing riding along.
bool follow_bag_lidar(spirula::rosbag::Bag& bag, const spirula::rosbag::BagScan& scan,
                      const BagLidarOptions& opt, const BagLidarSinks& sinks, BagLidarPass& out,
                      std::string& error);

// The pass for a panel that draws it (app/TrackLive.h): the map the sweeps
// are fitted to, in one chunk in metres, and the path of whoever is followed
// -- the LiDAR sweep by sweep, or a camera frame by frame.
class LidarLive {
public:
    // A world point's colour as a camera saw it; false leaves it to its height.
    using Colour = std::function<bool(const sfm::Vec3& X, uint8_t rgb[3])>;

    // `lenses` cameras ride along and theirs is the path; 0 = the sweeps'.
    // `first`: the source frame the count of `frames` begins at, where a part is read.
    LidarLive(TrackLive& live, int64_t frames, double fps, bool imu, int lenses, int64_t first = 0);
    void searching(bool on);
    // What the map gained since the last call, seen from `sensor`.
    void map(const sfm::lidar::OdometryMap& map, const sfm::Vec3& sensor, const Colour& colour = nullptr);
    // The place at source frame `frame`: world <- rig rows, and the centre.
    void pose(int64_t frame, const sfm::Mat3& R, const sfm::Vec3& c);
    using FinalPose = std::function<bool(int64_t frame, sfm::Vec3& c)>;
    // The track levelled and its loops closed: every place again through
    // `final_pose`, and the map moved with its submaps and dimmed, for the
    // cloud's points to be laid over it a sweep at a time.
    void settle(const sfm::lidar::Track& track, const FinalPose& final_pose);
    void lay(const sfm::lidar::Track& track, size_t sweep, const float* xyz, const float* intensity, size_t n);
    // The pass as it ended. What was laid stays where no camera coloured
    // the map; where one did, the map does.
    void finish(const BagLidarPass& pass, const FinalPose& final_pose);

private:
    TrackLive& live_;
    double t_start_ = 0;
    size_t seen_ = 0, stride_ = 1;
    int64_t posed_ = 0, first_ = 0;
    bool settled_ = false, coloured_ = false;
    size_t ghosts_ = 0, per_sweep_ = 0;        // map points under what is laid; points taken a sweep
    double bright_ = 0;                        // the mean intensity so far
    std::vector<uint8_t> tint_;                // the map's colours before it was dimmed
    void move(const sfm::lidar::Track& track, const FinalPose& final_pose, std::vector<TrackLiveChunk>& chunks);
    // Per shown point: where it is in its submap, and which.
    std::vector<float> local_;
    std::vector<uint32_t> submap_, first_sweep_;
};

// <dir>/<name>.ply (x y z intensity) and <dir>/<name>.poses.txt, the LiDAR's
// pose fifty times a second. `cloud_path` is the PLY's; `source` is kept in it.
bool write_lidar_pass(const BagLidarPass& pass, const std::string& dir, const std::string& name,
                      std::string& cloud_path, std::string& error, const std::string& source = "");

// The pass as a panel drew it, beside its cloud: the sweeps' path as a track
// (sfm/slam/Trajectory.h) and the map's points, for app/TrackFile.h to read.
std::string lidar_view_path(const std::string& cloud_path);
bool write_lidar_view(const std::string& cloud_path, const BagLidarPass& pass, const TrackLive& live);

// Where follow_bag_cloud leaves a bag's cloud under `dir`.
std::string bag_cloud_path(const std::string& bag_path, const std::string& dir, bool with_frames = false);

// A whole bag's LiDAR as a cloud: opened, read, followed and written, or the
// file already there when it came from this bag with these choices (`reused`).
bool follow_bag_cloud(const std::string& bag_path, const std::string& dir, const BagLidarOptions& opt,
                      const BagLidarSinks& sinks, bool overwrite, std::string& cloud_path, bool& reused,
                      std::string& error);

// A written track: the LiDAR in its cloud's frame at times counted in seconds
// from `epoch_ns` on its own clock.
struct LidarPoses {
    int64_t epoch_ns = 0;
    bool upright = false;
    std::vector<double> t;           // ascending
    std::vector<sfm::Mat3> R;
    std::vector<sfm::Vec3> p;
    bool at(double time, sfm::Mat3& R_out, sfm::Vec3& p_out) const;
};

// The poses file beside a cloud written by write_lidar_pass.
std::string lidar_poses_path(const std::string& cloud_path);
bool read_lidar_poses(const std::string& path, LidarPoses& out, std::string& error);

// Where a followed camera sits on the LiDAR, by its own track. `frame_s` is
// each source frame's time, seconds from the pass's epoch.
sfm::lidar::RigFit fit_camera_rig(const sfm::slam::Trajectory& track, const sfm::lidar::Track& lidar,
                                  const std::vector<double>& frame_s);

// A camera's track (sfm/slam/Trajectory.h) restated by the LiDAR's where the
// two move as one rig: every frame the LiDAR covers, one chunk, in metres.
struct TrackFusion {
    bool ok = false;                 // the track was restated
    sfm::lidar::RigFit fit;
    int64_t frames = 0, posed = 0;
};
TrackFusion fuse_camera_track(sfm::slam::Trajectory& track, const BagLidarPass& pass,
                              const std::vector<double>& frame_s);

// Another camera of the rig, followed on its own (`other`, fitted as `fit`),
// as one more lens of the restated track `fused`, its pictures in `folder`.
void add_rig_lens(sfm::slam::Trajectory& fused, const sfm::lidar::RigFit& lead, const std::string& lead_folder,
                  const sfm::slam::Trajectory& other, const sfm::lidar::RigFit& fit, const std::string& folder);

void say_rig_fit(const char* what, const sfm::lidar::RigFit& fit, size_t given);

// The pictures a camera of the bag left in the dataset, as anchors of the
// pass's cloud (app/LidarAlign.h): each with the LiDAR's pose at its time, or
// the camera's own where `fit` places it. Replaces the camera's earlier ones.
struct RigPicture {
    std::string name;                // relative to the image folder
    double time = 0;                 // seconds from the pass's epoch
};
bool write_rig_anchors(const std::string& anchors_path, const std::string& cloud_path,
                       const std::string& rig, const std::vector<RigPicture>& pictures,
                       const BagLidarPass& pass, const sfm::lidar::RigFit* fit, std::string& error);

}  // namespace app
