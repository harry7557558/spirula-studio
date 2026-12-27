// Places a track came back to, registered against each other: a stretch's
// keyframes as one small cloud, and where one such cloud lies over another,
// looked for only as far as the track could be out. Distances are the scene's
// own: its depth of view and the clouds' spacing. docs/notes/lidar-slam.md.
#pragma once

#include <atomic>
#include <memory>
#include <vector>

#include "sfm/lidar/Odometry.h"
#include "sfm/lidar/PoseGraph.h"

namespace sfm::lidar {

// A stretch as its keyframes left it, in the world the track has them in.
struct Place {
    std::vector<float> xyz, normal;   // a zero normal where the neighbours make no plane
    KdTree tree;
    Vec3 centre{0, 0, 0};
    double depth = 1;            // metres: how far the sensor saw there
    double radius = 1;           // of the cloud about its centre, nine in ten of its points
    double grain = 0.1;          // a point's tenth nearest neighbour, the median
};

std::shared_ptr<Place> buildPlace(const Track& track, const std::vector<Keyframe>& keys, size_t k0, size_t k1);

// Where the track has `b` over `a`, and how far out that may be.
struct Guess {
    Mat3 R = mat3Identity();
    Vec3 shift{0, 0, 0};         // of b's centre
    Block6 unsure{};             // one sigma's worth, squared
    double sigmas = 4.0;         // no further than this many
    double fit = 0.03;           // metres, the sweeps' own fit to the map
    bool level = false;          // both stand upright, and may be looked for from above
    double core = 1;             // the share of b that is the stretch asked about, the rest its surroundings
};

// `b` turned by `R` about `centre` and then shifted lies on `a`.
struct Registration {
    bool ok = false;
    Mat3 R = mat3Identity();
    Vec3 shift{0, 0, 0}, centre{0, 0, 0};
    Block6 info{};
    double rms = 0, overlap = 0;
    // Walls all one way say nothing of where along them: `info` holds none
    // along `weak`, and what `shift` has along it means nothing.
    bool partial = false;
    Vec3 weak{0, 0, 0};
    const char* why = "few points";   // it is not ok
    Vec3 across(const Vec3& v) const { return partial ? v - weak * v.dot(weak) : v; }
};

Registration registerPlaces(const Place& a, const Place& b, const Guess& guess,
                            const std::atomic<bool>* cancel = nullptr);

}  // namespace sfm::lidar
