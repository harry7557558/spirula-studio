// Where a camera sits on the LiDAR it rides with, how far its clock is off
// and what its lens is, from what it saw of a stretch the LiDAR already
// followed (Sight.h). A corner lies on the mapped surface its ray met in one
// frame, so where it shows in another says where the camera must be: all six
// freedoms of its place, the lag, the focal and two radial terms. Nothing is
// assumed of how it is mounted but that it is near. docs/notes/lidar-slam.md.
#pragma once

#include <cstdint>
#include <vector>

#include "sfm/lidar/RigFit.h"
#include "sfm/lidar/Sight.h"

namespace sfm::lidar {

struct EyeFrame {
    int64_t index = 0;
    double stamp = 0;            // the camera's own clock, seconds from the track's epoch
    std::vector<uint8_t> grey;   // the camera's width * height
    bool cut = false;            // a stretch starts here: it does not follow the frame before
};

struct EyeFitOptions {
    bool lens = true;            // the focal and the first two radial terms are fitted too
    int rounds = 3;              // the frames are looked at again with each round's answer
    int most = 16000;            // sightings a solve reads
    bool twice = true;           // each half of the frames must give the answer too
    // A line the camera's offset is held at none along: one an earlier fit
    // found the frames to leave open. Zero for no such line.
    Vec3 open{0, 0, 0};
};

struct EyeFit {
    bool ok = false;
    Eye eye;
    int sightings = 0, held = 0; // read by the last solve, and of them within two pixels
    double error_px = 0;         // their median, grey pixels
    // How sure the fit is of the weakest direction of each: radians, metres, seconds.
    double turn_sigma = 0, arm_sigma = 0, lag_sigma = 0;
    // How far the two halves' answers are apart: metres, radians, log focal, seconds.
    double halves_arm = 0, halves_turn = 0, halves_focal = 0, halves_lag = 0;
    // The one line of the offset the halves could not agree along, left at
    // none (EyeFitOptions::open); zero when they agreed on all of it.
    Vec3 open{0, 0, 0};
};

// `start` needs the lens roughly and the rotation to a few degrees (RigFit.h).
EyeFit fitEye(const Track& track, const OdometryMap& map, const Spacing& spacing, const Eye& start,
              const std::vector<EyeFrame>& frames, const EyeFitOptions& opt = {});

// One solve over sightings already made, their times read with `start`'s lag.
// What they leave open stays as `held` has it (`start` when null), the
// camera's offset at none: a camera rides close to its LiDAR.
EyeFit solveEye(const PoseAt& lidar, const Eye& start, const std::vector<Sighting>& sightings,
                const std::vector<Placement>& placements, const EyeFitOptions& opt = {},
                const Eye* held = nullptr);

}  // namespace sfm::lidar
