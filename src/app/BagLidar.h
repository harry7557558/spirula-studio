#pragma once

// A bag's LiDAR followed into a track and a cloud (sfm/lidar/LidarSlam.h):
// which topics it reads, their clocks joined, and the files the pass leaves in
// a dataset's lidar/ folder. Only in builds with the SfM library.
// docs/notes/lidar-slam.md.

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
    // (pass 0 following or 1 building the cloud, fraction done)
    std::function<void(int, double)> progress;
    const std::atomic<bool>* cancel = nullptr;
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

bool follow_bag_lidar(spirula::rosbag::Bag& bag, const spirula::rosbag::BagScan& scan,
                      const BagLidarOptions& opt, const BagLidarSinks& sinks, BagLidarPass& out,
                      std::string& error);

// <dir>/<name>.ply (x y z intensity) and <dir>/<name>.poses.txt, the LiDAR's
// pose fifty times a second. `cloud_path` is the PLY's; `source` is kept in it.
bool write_lidar_pass(const BagLidarPass& pass, const std::string& dir, const std::string& name,
                      std::string& cloud_path, std::string& error, const std::string& source = "");

// Where follow_bag_cloud leaves a bag's cloud under `dir`.
std::string bag_cloud_path(const std::string& bag_path, const std::string& dir);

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
sfm::lidar::RigFit fit_camera_rig(const sfm::slam::Trajectory& track, const BagLidarPass& pass,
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
