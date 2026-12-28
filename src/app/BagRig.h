#pragma once

// A bag's cameras on its LiDAR (docs/notes/lidar-slam.md). Each is placed
// against the recording's start: followed on its own for its lens and how it
// is turned (app/FrameTrack.h), then fitted to the surfaces the LiDAR mapped
// there (sfm/lidar/EyeFit.h), with nothing taken from the bag's transforms.
// The ones placed ride the whole pass: their frames are decoded beside it and
// handed to the filter in time order (sfm/lidar/Sight.h), so the LiDAR and
// the cameras are one track. Only in builds with the SfM library.

#include "app/BagDecode.h"
#include "app/BagLidar.h"
#include "app/FrameTrack.h"
#include "sfm/lidar/EyeFit.h"

#include <memory>
#include <string>
#include <vector>

namespace app {

struct BagRigCamera {
    int group = 0, track = 0;        // in the bag's layout
    std::string folder;
    std::vector<double> times;       // per stem: seconds from the pass's epoch, on the camera's clock
    int gw = 0, gh = 0;              // the grey frame it is followed in
    sfm::lidar::Eye eye;             // as placed
    sfm::lidar::EyeFit fit;
    sfm::lidar::RigFit rig;          // by its own track over the start; once placed, the same as `eye`
    bool lens_given = false;         // the bag or a person gave the lens, and it was left as given
    bool rides = false;
    double seconds = 0;              // the placing took
};

// `out` comes with its group, track, folder and times; `job` is the camera's
// own. `like`, a camera already placed, lends its lens where this one's own
// search places nothing. False only when cancelled; else see `out.rides`.
bool place_bag_camera(const BagLidarRun& run, const FrameExtractJob& job, const FrameExtractSinks& sinks,
                      const BagTracks& g, const std::string& telemetry, const BagRigCamera* like,
                      BagRigCamera& out, std::string& error);

// A camera the start did not place, against the pass as followed to its end:
// its own track over the whole bag (`scan`, whole when `tracked`; `live`
// draws it) and stretches of what the LiDAR mapped all along.
bool place_bag_camera_late(const BagLidarRun& run, const sfm::lidar::Odometry& pass, const FrameExtractJob& job,
                           const FrameExtractSinks& sinks, const BagTracks& g, const std::string& telemetry,
                           const BagRigCamera* like, TrackLive* live, BagRigCamera& out, TrackScan& scan,
                           bool& tracked, std::string& error);

class BagRigRide {
public:
    // `jobs` is each camera's own. The first camera that rides gives the
    // path and the pictures `live` draws.
    BagRigRide(const BagLidarRun& run, const BagLayout& layout, std::vector<BagRigCamera> cameras,
               std::vector<FrameExtractJob> jobs, const FrameExtractSinks& sinks, TrackLive* live);
    ~BagRigRide();
    BagRigRide(const BagRigRide&) = delete;
    BagRigRide& operator=(const BagRigRide&) = delete;

    bool any() const;
    BagRide ride();
    void stop();                     // the pass is over: the cameras are read no further
    const std::vector<BagRigCamera>& cameras() const;
    // Whether group `group`'s first camera rode: its frames are the track's.
    bool leads(int group) const;
    // Every frame of that camera as the pass posed it, the group's other
    // riding cameras as lenses beside it. `turn` as the dataset turns pictures.
    bool trajectory(int group, const BagLidarPass& pass, int turn, TrackScan& out) const;
    int64_t sightings() const;       // residuals the cameras added to the sweeps' fits
    // False once the whole pass put a camera elsewhere than the start did:
    // the pass is given up, and what it followed is not to be used.
    bool held() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace app
