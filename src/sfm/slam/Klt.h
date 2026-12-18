// Grey pyramids, corners and pyramidal Lucas-Kanade: the image side of the
// camera tracker (sfm/slam/Tracker.h). Host only, threaded over points on
// the bundle adjustment's worker pool.
#pragma once

#include <cstdint>
#include <vector>

namespace sfm::slam {

struct Pt {
    float x = 0, y = 0;
};

struct Pyramid {
    std::vector<std::vector<uint8_t>> level;
    std::vector<int> w, h;

    // Halves by 2x2 means until `levels` or a side under 40 px.
    void build(const uint8_t* src, int width, int height, int levels);
    int levels() const { return (int)level.size(); }
    bool empty() const { return level.empty(); }
};

struct KltOptions {
    int radius = 4;              // the window is (2 radius + 1) px a side
    int iterations = 10;
    // Mean absolute difference a tracked window may keep, in grey levels, after
    // both windows' means are taken out (so an exposure step is not a loss).
    float max_residual = 14.0f;
    // Tracked back from where it landed, a point must return within this many
    // pixels of where it started; 0 skips the backward pass.
    float max_round_trip = 0.7f;
};

// Each `from` in `a` to its place in `b`. `to` holds a guess on entry -- the
// rotation's prediction, or `from` -- and `ok[i]` is 0 where the point was lost.
void trackPoints(const Pyramid& a, const Pyramid& b, const std::vector<Pt>& from,
                 std::vector<Pt>& to, std::vector<uint8_t>& ok, const KltOptions& opt);

// One of them, on the calling thread; false, and `to` still the guess, when lost.
bool trackPoint(const Pyramid& a, const Pyramid& b, Pt from, Pt& to, const KltOptions& opt);
// Points a pool task takes: one costs a few microseconds, some several times that.
constexpr int kTrackGrain = 8;

// Where picture `a` sits in `b`, as one shift in level-0 pixels (a point at p
// in `a` is near p + shift in `b`), searched on the coarsest level over 40 %
// of the frame either way and refined to two pixels. False when none matches.
bool coarseShift(const Pyramid& a, const Pyramid& b, Pt& shift);

// The strongest corner of every `spacing`-pixel cell that holds none of
// `taken`, best first, at most `max_count`. `mask` is w*h, nonzero = usable.
void detectCorners(const Pyramid& p, const uint8_t* mask, const std::vector<Pt>& taken,
                   int spacing, int max_count, std::vector<Pt>& out);

}  // namespace sfm::slam
