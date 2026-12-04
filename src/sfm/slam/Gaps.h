#pragma once

// Gaps -- which of a chunk's maps stay one chunk across the blind gaps
// between them (images alone; sfm/slam/Tracker.h).
//
// Each map was set down where the last one lost the camera, facing as the
// pictures said it had turned, at the size that keeps its pace. How far off
// that is depends on what the camera did unseen: against 80 gaps with a
// reference, 6 degrees and a seventh of the scene's depth where little, 19
// degrees and a third where much. So a gap is bridged only where the camera
// can have moved a small share of the scene's depth, turned a small angle,
// and goes on as fast against as deep a scene; another parts the chunk.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "sfm/geometry/LinAlg.h"

namespace sfm::slam {

// A stretch one map posed without a break.
struct PosedRun {
    double t0 = 0, t1 = 0;        // seconds of its first and last frame
    double seconds = 0;           // it posed frames for
    Mat3 R0 = mat3Identity(), R1 = mat3Identity();   // world -> rig at those two frames
    // The usual speed and the scene's depth over its first seconds and its
    // last, in the map's own unit; 0 where it was too short to say.
    double pace0 = 0, pace1 = 0, depth0 = 0, depth1 = 0;
    bool tied = false;            // to the run after it by measurement: one map, or a scale read across
};

struct GapRule {
    // The most the camera may have moved unseen, as a share of the scene's
    // depth (the seconds at the usual speed), and turned, radians.
    double max_parallax = 0.5;
    double max_turn = 60.0 * M_PI / 180.0;
    // ... and the most its speed over the scene's depth may differ across
    // the gap: beyond it pace and depth disagree on the size (x1.75 off, not x1.15).
    double max_scale_doubt = 2.0;
    double min_seconds = 3.0;     // a group posing under this is no chunk where another stands
};

// What the gap from run `a` to a later run `b` asks to be taken on trust, as
// a share of what the rule allows: 1 or under is bridged.
inline double gapCost(const PosedRun& a, const PosedRun& b, const GapRule& rule) {
    const double seconds = std::max(0.0, b.t0 - a.t1);
    double speed = 0;   // depths a second, the faster side's
    if (a.pace1 > 0 && a.depth1 > 0) speed = std::max(speed, a.pace1 / a.depth1);
    if (b.pace0 > 0 && b.depth0 > 0) speed = std::max(speed, b.pace0 / b.depth0);
    if (!(speed > 0)) return std::numeric_limits<double>::infinity();
    const double turn = so3Log(mul(b.R0, transpose(a.R1))).norm();
    double doubt = 0;
    if (a.pace1 > 0 && a.depth1 > 0 && b.pace0 > 0 && b.depth0 > 0)
        doubt = std::fabs(std::log((b.pace0 / b.depth0) / (a.pace1 / a.depth1))) / std::log(rule.max_scale_doubt);
    return std::max({seconds * speed / rule.max_parallax, turn / rule.max_turn, doubt});
}

// Per run, the group it ends in, numbered from 0 in order; -1 for one given
// up: a group posing under `min_seconds` where another of the chunk stands.
inline std::vector<int> groupAcrossGaps(const std::vector<PosedRun>& runs, const GapRule& rule) {
    struct Group {
        size_t a = 0, b = 0;   // runs, inclusive
        double seconds = 0;
    };
    std::vector<Group> groups;
    for (size_t i = 0; i < runs.size(); i++) {
        if (i > 0 && runs[i - 1].tied) {
            groups.back().b = i;
            groups.back().seconds += runs[i].seconds;
        } else {
            groups.push_back({i, i, runs[i].seconds});
        }
    }
    // A speck at a group's end has no pace of its own: the nearest run of
    // the group that has one speaks for it (a speed over a depth, any unit).
    auto cost = [&](size_t g, size_t h) {
        PosedRun a = runs[groups[g].b], b = runs[groups[h].a];
        for (size_t k = groups[g].b + 1; k-- > groups[g].a && !(a.pace1 > 0 && a.depth1 > 0);)
            a.pace1 = runs[k].pace1, a.depth1 = runs[k].depth1;
        for (size_t k = groups[h].a; k <= groups[h].b && !(b.pace0 > 0 && b.depth0 > 0); k++)
            b.pace0 = runs[k].pace0, b.depth0 = runs[k].depth0;
        return gapCost(a, b, rule);
    };
    auto merge = [&](size_t g, size_t h) {
        for (size_t k = g + 1; k <= h; k++) groups[g].seconds += groups[k].seconds;
        groups[g].b = groups[h].b;
        groups.erase(groups.begin() + (std::ptrdiff_t)g + 1, groups.begin() + (std::ptrdiff_t)h + 1);
    };
    for (bool again = true; again;) {
        again = false;
        // The gap that asks least first: what it joins is then judged whole.
        size_t at = groups.size();
        double least = 1.0;
        for (size_t g = 0; g + 1 < groups.size(); g++) {
            const double c = cost(g, g + 1);
            if (c <= least) least = c, at = g;
        }
        if (at < groups.size()) {
            merge(at, at + 1);
            again = true;
            continue;
        }
        // ... then two that stand, across specks neither would take alone:
        // the seconds and the turn from the one's end to the other's start.
        size_t last = groups.size();
        for (size_t g = 0; g < groups.size() && !again; g++) {
            if (groups[g].seconds < rule.min_seconds) continue;
            if (last < groups.size() && g > last + 1 && cost(last, g) <= 1.0) {
                merge(last, g);
                again = true;
            }
            last = g;
        }
    }
    bool stands = false;
    for (const Group& g : groups) stands = stands || g.seconds >= rule.min_seconds;
    std::vector<int> out(runs.size(), -1);
    int kept = 0;
    for (const Group& g : groups) {
        if (stands && g.seconds < rule.min_seconds) continue;
        for (size_t k = g.a; k <= g.b; k++) out[k] = kept;
        kept++;
    }
    return out;
}

}  // namespace sfm::slam
