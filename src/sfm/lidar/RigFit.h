// A camera carried with the LiDAR: where it sits on it and how far its clock
// is off, from the camera's own poses in other frames -- a visual track's
// chunks, a reconstruction's models -- at known times. The turns of the two
// give the rotation (hand-eye) and the lag, their paths the offset and each
// frame's size and place. docs/notes/lidar-slam.md.
#pragma once

#include <functional>
#include <vector>

#include "sfm/geometry/LinAlg.h"

namespace sfm::lidar {

// The LiDAR in its world at a time on its own clock; false outside its track.
using PoseAt = std::function<bool(double t, Mat3& R, Vec3& p)>;

struct RigView {
    double t = 0;                // seconds on the LiDAR's clock
    Mat3 R = mat3Identity();     // the camera in its group's frame (camera-to-world)
    Vec3 c;
    int group = 0;               // views of one group share a frame, up to its size
};

struct RigOptions {
    double max_lag = 0.5;        // seconds searched either side of none
    // A rotation and offset known beforehand (tf): the fit starts there and a
    // path that turns too little to tell keeps them.
    bool given = false;
    Mat3 R = mat3Identity();
    Vec3 t{0, 0, 0};
};

struct RigGroup {
    bool placed = false;
    // The LiDAR's world from the group's frame: x = s R x_group + t.
    Mat3 R = mat3Identity();
    Vec3 t;
    double s = 1;
    int views = 0, inliers = 0;
};

struct RigFit {
    // The two agree on how they turned and where they went, closely enough
    // to say where each picture was taken from.
    bool ok = false;
    // ... or on how they turned alone: one rig, by poses too loose to place by
    // (a visual track whose size and heading wander).
    bool turns_agree = false;
    Mat3 R = mat3Identity();     // the camera on the LiDAR: x_lidar = R x_cam + t
    Vec3 t;
    double lag = 0;              // seconds added to a view's time to read the LiDAR's clock
    // Directions of `t` the rig's turning resolved, of three; the rest are as given, or zero.
    int arm_axes = 0;
    std::vector<RigGroup> groups;
    int views = 0, inliers = 0;
    double turn_err_deg = 0;     // medians over the placed groups' views
    double turn_all_deg = 0;     // ... and over every view whose group's frame was found
    int turned = 0;              // views that turned as the LiDAR did
    int turns = 0, turns_shared = 0;   // turns between nearby views, and those the two made alike
    double place_err_m = 0;
    double extent_m = 0;         // how far apart the views stand
};

RigFit fitRig(const PoseAt& lidar, const std::vector<RigView>& views, const RigOptions& opt = {});

// The camera's pose in the LiDAR's world at view time `t`, by a fit.
bool rigCameraAt(const PoseAt& lidar, const RigFit& fit, double t, Mat3& R, Vec3& c);

}  // namespace sfm::lidar
