// Laying one metric, upright model beside another.
//
// Two models already in metres with +Z up differ by a heading and a shift,
// and neither is rigid to a pixel over a building. So the placement is voted
// in metres over points both triangulated: two correspondences make a guess,
// a guess is scored by how many agree with it, and the vote reports its best
// rival -- another place the same points could be laid, which is what a
// look-alike floor produces. docs/notes/slam-pass.md.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <utility>
#include <vector>

#include "sfm/core/Pose.h"

namespace sfm {

struct LevelAlign {
    bool ok = false;
    Sim3 T;                       // src's world onto dst's: a turn about Z and a shift
    size_t points = 0, agree = 0;
    size_t rival = 0;             // what the best placement elsewhere holds on its own
    Vec3 rival_off{0, 0, 0};      // ... where it puts the shared points' middle, and turned
    double rival_turn = 0;

    // Twice its best rival, on 300 points or on 60 that are two in five of
    // all there are: 77 of 547 across a field joined nothing.
    bool taken() const {
        return ok && agree >= 2 * rival && (agree >= 300 || (agree >= 60 && 5 * agree >= 2 * points));
    }
};

// `corr` pairs a point of the model stayed put (first) with the same point in
// the model to be laid beside it (second); `tol` is in metres.
inline LevelAlign levelVote(const std::vector<std::pair<Vec3, Vec3>>& corr, double tol) {
    LevelAlign r;
    r.points = corr.size();
    if (corr.size() < 50) return r;
    struct Guess {
        double yaw;
        Vec3 shift;
        size_t n;
    };
    auto placed = [](const Guess& g, const Vec3& s) {
        const double c = std::cos(g.yaw), sn = std::sin(g.yaw);
        return Vec3{c * s.x - sn * s.y, sn * s.x + c * s.y, s.z} + g.shift;
    };
    auto count = [&](Guess& g) {
        g.n = 0;
        for (const auto& c : corr) g.n += (placed(g, c.second) - c.first).norm() < tol ? 1 : 0;
    };
    std::mt19937 rng(20261127);
    std::uniform_int_distribution<size_t> pick(0, corr.size() - 1);
    std::vector<Guess> tried;
    for (int trial = 0; trial < 4000; trial++) {
        const auto& a = corr[pick(rng)];
        const auto& b = corr[pick(rng)];
        const Vec3 ds = b.second - a.second, dd = b.first - a.first;
        const double hs = std::hypot(ds.x, ds.y), hd = std::hypot(dd.x, dd.y);
        if (hs < 2.0 || std::fabs(hd / hs - 1.0) > 0.1 || std::fabs(ds.z - dd.z) > 0.5 * tol) continue;
        Guess g{std::atan2(dd.y, dd.x) - std::atan2(ds.y, ds.x), {0, 0, 0}, 0};
        g.shift = a.first - placed(g, a.second);
        count(g);
        tried.push_back(g);
    }
    if (tried.empty()) return r;
    auto best = std::max_element(tried.begin(), tried.end(),
                                 [](const Guess& x, const Guess& y) { return x.n < y.n; });
    Guess g = *best;
    // Refit on those that agree: a turn about Z by Procrustes, the shift from the means.
    for (int round = 0; round < 3; round++) {
        Vec3 md{0, 0, 0}, ms{0, 0, 0};
        std::vector<std::pair<Vec3, Vec3>> in;
        for (const auto& c : corr)
            if ((placed(g, c.second) - c.first).norm() < tol) in.push_back(c);
        if (in.size() < 20) break;
        for (const auto& c : in) {
            md = md + c.first;
            ms = ms + c.second;
        }
        md = md * (1.0 / in.size());
        ms = ms * (1.0 / in.size());
        double sc = 0, ss = 0;
        for (const auto& c : in) {
            const Vec3 d = c.first - md, q = c.second - ms;
            sc += q.x * d.x + q.y * d.y;
            ss += q.x * d.y - q.y * d.x;
        }
        g.yaw = std::atan2(ss, sc);
        g.shift = {0, 0, 0};
        g.shift = md - placed(g, ms);
        count(g);
    }
    // A rival is another place: a floor away, a corridor over, or turned
    // round. A few metres or degrees off is the same place seen through
    // two models that each drifted that much, and is no rival.
    Vec3 mid{0, 0, 0};
    for (const auto& c : corr) mid = mid + c.second * (1.0 / corr.size());
    std::vector<char> held(corr.size());
    for (size_t i = 0; i < corr.size(); i++)
        held[i] = (placed(g, corr[i].second) - corr[i].first).norm() < tol;
    for (const Guess& t : tried) {
        const double turn = std::remainder(t.yaw - g.yaw, 2 * M_PI);
        const Vec3 off = placed(t, mid) - placed(g, mid);
        if (t.n <= r.rival) continue;
        if (std::fabs(off.z) <= 3.0 && std::hypot(off.x, off.y) <= 10.0 && std::fabs(turn) <= 0.35)
            continue;
        // Only what the placement does not hold already speaks for the rival:
        // points close together agree with both it and a turn of 20 degrees.
        size_t own = 0;
        for (size_t i = 0; i < corr.size(); i++)
            own += !held[i] && (placed(t, corr[i].second) - corr[i].first).norm() < tol ? 1 : 0;
        if (own > r.rival) {
            r.rival = own;
            r.rival_off = off;
            r.rival_turn = turn;
        }
    }
    r.agree = g.n;
    r.T.scale = 1.0;
    r.T.R = {std::cos(g.yaw), -std::sin(g.yaw), 0, std::sin(g.yaw), std::cos(g.yaw), 0, 0, 0, 1};
    r.T.t = g.shift;
    r.ok = true;
    return r;
}

}   // namespace sfm
