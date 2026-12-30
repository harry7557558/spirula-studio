// Places a camera track came back to, found by how they look, and the track
// closed on them. A place is a frame's SIFT keypoints with where its
// neighbours put them in space. What looks like an old place is only believed
// where the whole view fits it, for several places running, no other place
// fits as well, and the track could have drifted by that much: buildings
// repeat themselves, floor over floor and gate after gate.
// docs/notes/slam-pass.md, "Loops".
#pragma once

#include <cstdint>
#include <vector>

#include "sfm/slam/FrameKeys.h"
#include "sfm/slam/Trajectory.h"

namespace sfm::slam {

struct TrackPlace {
    size_t slot = 0;               // into Trajectory::frames
    std::vector<FrameKeys> keys;   // per lens
};

// What the track itself may be out by between two places: a walk of `step` of
// each step's length and `rate` of the path between, in height a walk of
// `up_step` a root metre; the heading by `turn`, more by the root of the time.
struct TrackDrift {
    double step = 0.05, rate = 0.1;
    double up_step = 0, up_rate = 0;    // 0: height is not known apart
    double turn_deg = 20, turn_deg_s = 0.15;
    double give = 0.05;                 // share of its length a step may be moved in closing,
    double step_rot = 0.004;            // ... and radians it may be turned
    double scale_step = 0.02;           // the unit wanders by this share a step; 0 held
};

struct TrackLoopOptions {
    double sigma = 0.005;          // radians a grey pixel
    double apart_views = 4.0;      // depths of view walked before a place can be an old one
    double apart_seconds = 5.0;
    int by_look = 6, by_place = 3; // old places each one is tried against
    int min_hits = 25;
    double min_support = 0.12;     // of the points an old place ought to show
    double min_coverage = 0.5;     // of the parts of the view that must fit it
    int min_run = 3;               // places running that find the same
    double rival = 0.6;            // another place found this well, and neither is believed
    double settled = 0.25;         // depths, and degrees, a place matched again by all it shows
    double settled_deg = 6.0;      // ... may be from where the loops already closed put it
    double sigmas = 3.0;           // how far past its drift a loop may ask the track to move
    TrackDrift firm{0.005, 0.0005, 0.02, 0.02, 5.0, 0.0, 0.02, 0.002, 0.0};
    TrackDrift loose;
    int verbose = 0;
};

struct TrackLoopStats {
    int places = 0, tried = 0, found = 0;   // found: sightings of an old place that fit
    int runs = 0, closed = 0;
    int thin = 0, rivalled = 0, too_far = 0, contradicted = 0;   // runs refused, by why
    int settled = 0;               // sightings the closed track was then held to
    int joined = 0;                // chunks laid on an earlier one
    double moved = 0;              // the furthest a place ended from where it was, in depths of view
    double ms = 0;
};

// Moves tr's frames, and `points` (per chunk, each beside the slot it was
// first seen at), onto the loops found. Chunks joined become one.
TrackLoopStats closeTrackLoops(Trajectory& tr, std::vector<std::vector<Vec3>>& points,
                               std::vector<std::vector<uint32_t>>& point_slots,
                               std::vector<std::vector<uint32_t>>& point_ids, const TrackRig& rig,
                               const std::vector<TrackPlace>& places, const TrackLoopOptions& opt);

}  // namespace sfm::slam
