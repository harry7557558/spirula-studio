#pragma once

// Slips -- where a map's unit of length changed under it (images alone;
// sfm/slam/Tracker.h).
//
// A map whose points come out nearer by the keyframe (a wall of like bricks,
// a far scene panned) shrinks: the camera's speed and the scene's depth fall
// together, a thousandfold in seconds, and stay there. Eleven such stretches
// of one 36-minute clip were each a change of unit by its reference. A camera
// that pauses slows without the depth following, and is left alone.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace sfm::slam {

struct SlipRule {
    double least = 4.0;      // the factor a step is at least, in speed
    double seconds = 10.0;   // what is compared either side of it
    double depth_share = 0.5;   // of the speed's step (in logs) the depth's is at least
};

inline constexpr double kNoReading = 1e30;

// One map's frames in order: per frame the log of its speed thereabouts and
// of the scene's depth, kNoReading where there is none; `rate` frames a
// second. Per frame, the log of what the unit has become since the first.
inline std::vector<double> unitSteps(const std::vector<double>& speed, const std::vector<double>& depth,
                                     size_t rate, const SlipRule& rule, int* steps = nullptr,
                                     double* largest = nullptr) {
    const size_t m = speed.size();
    std::vector<double> shift(m, 0.0), win;
    if (steps) *steps = 0;
    if (largest) *largest = 0;
    auto middle = [&](const std::vector<double>& v, size_t lo, size_t hi, double& out) {
        win.clear();
        for (size_t i = lo; i < hi; i++)
            if (v[i] < 0.1 * kNoReading) win.push_back(v[i]);
        if (win.size() < rate) return false;
        std::nth_element(win.begin(), win.begin() + (std::ptrdiff_t)(win.size() / 2), win.end());
        out = win[win.size() / 2];
        return true;
    };
    // The largest step first, then either side of it: two seconds at least
    // to a side, so that a start or an end is not taken for one.
    const size_t reach = (size_t)(rule.seconds * (double)rate), least = 2 * rate;
    std::vector<std::pair<size_t, size_t>> todo{{0, m}};
    while (!todo.empty()) {
        const std::pair<size_t, size_t> span = todo.back();
        todo.pop_back();
        if (span.second - span.first < 2 * least) continue;
        size_t best = 0;
        double most = 0, by = 0;
        for (size_t cut = span.first + least; cut + least <= span.second; cut += std::max<size_t>(1, rate / 4)) {
            double before = 0, after = 0;
            if (!middle(speed, std::max(span.first, cut > reach ? cut - reach : 0), cut, before) ||
                !middle(speed, cut, std::min(span.second, cut + reach), after))
                continue;
            if (std::fabs(after - before) > most) most = std::fabs(after - before), by = after - before, best = cut;
        }
        if (most < std::log(rule.least)) continue;
        double before = 0, after = 0;
        if (!middle(depth, std::max(span.first, best > reach ? best - reach : 0), best, before) ||
            !middle(depth, best, std::min(span.second, best + reach), after) ||
            (after - before) * by < rule.depth_share * by * by)
            continue;
        for (size_t i = best; i < m; i++) shift[i] += by;
        if (steps) (*steps)++;
        if (largest) *largest = std::max(*largest, most);
        todo.push_back({span.first, best});
        todo.push_back({best, span.second});
    }
    return shift;
}

}  // namespace sfm::slam
