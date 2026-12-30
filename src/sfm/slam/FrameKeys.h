// SIFT keypoints of a grey frame as the camera tracker uses them: to find the
// map again where following corners from frame to frame lost it, and to know a
// place it has been to before. The tracker takes them from a KeySource, so it
// builds and is tested with no GPU; sfm/slam/SiftKeys.h makes the real one.
// docs/notes/slam-pass.md, "Descriptors".
#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <vector>

#include "sfm/slam/TrackRig.h"

namespace sfm::slam {

constexpr int kKeyDim = 128;

// Squared distance between two descriptors, each of length 512.
int keyDistance2(const uint8_t* a, const uint8_t* b);

struct FrameKeys {
    int width = 0, height = 0;
    std::vector<Pt> at;             // grey pixels, centres at integers
    std::vector<float> scale;
    std::vector<uint8_t> desc;      // kKeyDim a keypoint

    int size() const { return (int)at.size(); }
    const uint8_t* key(int i) const { return desc.data() + (size_t)i * kKeyDim; }
    // Bins the keypoints; call once they are all in.
    void bin();
    // fn(i, squared pixels) for each within `r` of `p`.
    template <class F>
    void around(Pt p, float r, F&& fn) const {
        const int x0 = std::max(0, (int)((p.x - r) / kCell)), x1 = std::min(cols_ - 1, (int)((p.x + r) / kCell));
        const int y0 = std::max(0, (int)((p.y - r) / kCell)), y1 = std::min(rows_ - 1, (int)((p.y + r) / kCell));
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
                for (int i = head_[(size_t)y * cols_ + x]; i >= 0; i = next_[(size_t)i]) {
                    const float dx = at[(size_t)i].x - p.x, dy = at[(size_t)i].y - p.y;
                    if (dx * dx + dy * dy <= r * r) fn(i, dx * dx + dy * dy);
                }
    }
    int nearest(Pt p, float r) const;
    // The keypoint within `r` of `p` most like `d`; -1 where none is alike, or
    // another place in reach is about as much so.
    int best(Pt p, float r, const uint8_t* d, int& dist2) const;
    // Those `spacing` from any of `taken` and each other, the smaller first (they
    // are the better placed), at most `max_count`.
    void spaced(const std::vector<Pt>& taken, int spacing, int max_count, std::vector<Pt>& out) const;
    // At most `count`, spread over the frame, the largest of each part first.
    FrameKeys thinned(int count) const;

private:
    static constexpr int kCell = 16;
    int cols_ = 0, rows_ = 0;
    std::vector<int> head_, next_;
};

// One lens's grey frame in, its keypoints out, those off the mask left out.
using KeySource = std::function<bool(const uint8_t* grey, const TrackLens& lens, FrameKeys& out)>;

// A rig's keypoints with where it stood when they were seen: world -> rig.
struct KeyView {
    const std::vector<FrameKeys>* keys = nullptr;   // per lens
    Mat3 R = mat3Identity();
    Vec3 c{0, 0, 0};
    double depth = 0;                               // how far the scene usually is
};

struct Landmark {
    Vec3 X;                  // world
    int lens = 0, key = 0;   // in the first view
    int lens2 = 0, key2 = 0; // ... and the second
    double parallax = 0;     // radians between the two rays
};

struct KeyMatchOptions {
    double sigma = 0.005;             // radians a grey pixel
    double error_px = 1.5;
    double min_parallax = 0.7 * M_PI / 180.0;
};

// What two posed views both saw, `a`'s keypoints looked for in `b` where the
// poses allow them to be. At most one landmark a keypoint of `a`.
std::vector<Landmark> matchViews(const TrackRig& rig, const KeyView& a, const KeyView& b,
                                 const KeyMatchOptions& opt);

// A point with a descriptor to find it by, and the direction it was seen from.
struct KnownPoint {
    Vec3 X;
    const uint8_t* key = nullptr;
    Vec3 from{0, 0, 1};   // unit, from the point towards where it was seen
    double range = 0;     // ... and how far that was
};

// How far each part of picture `a` moved to be in `b`, by the keypoints both
// have: one shift per keypoint matched, `turn` (b's rig <- a's) saying about where.
struct KeyShift {
    Pt from, by;
};
std::vector<KeyShift> matchFrames(const TrackLens& lens, const FrameKeys& a, const FrameKeys& b,
                                  const Mat3& turn, float reach);
// The shift about `p`: the middle one of the few nearest, `exact` where one of
// them sits on `p` and goes with the others. False with none near.
bool shiftAt(const std::vector<KeyShift>& shifts, Pt p, Pt& by, bool& exact);

struct KeyHit {
    int point = 0, lens = 0, key = 0;
};

// How a frame's keypoints sit on known points at one pose of it.
struct KeyPose {
    bool ok = false;
    Mat3 R = mat3Identity();
    Vec3 c{0, 0, 0};
    std::vector<KeyHit> hits;   // agreeing, one a keypoint
    int offered = 0;            // matches the pose was sought among
    int due = 0;                // known points this pose ought to see
    // Of the parts of the view with points due, the share where they are seen:
    // a whole place fills them all, one look-alike object only its own.
    double coverage = 0;
    double support() const { return due > 0 ? (double)hits.size() / due : 0; }
};

struct KeyPoseOptions {
    double sigma = 0.005;
    double error_px = 2.0;
    int min_hits = 15;
    unsigned seed = 0;
    // The rotation, as well as it is known, and how far a point may be from
    // where that and `c` put it: grey pixels, 0 to look over the whole view.
    bool guided = false;
    Mat3 R = mat3Identity();
    Vec3 c{0, 0, 0};
    float reach = 0;
};

// The pose the known points give, sought again about itself once found.
KeyPose poseOnPoints(const TrackRig& rig, const std::vector<KnownPoint>& points,
                     const std::vector<FrameKeys>& keys, const KeyPoseOptions& opt);
// ... the same from matches already made.
KeyPose poseOnMatches(const TrackRig& rig, const std::vector<KnownPoint>& points,
                      const std::vector<FrameKeys>& keys, const std::vector<KeyHit>& matches,
                      const KeyPoseOptions& opt);

}  // namespace sfm::slam
