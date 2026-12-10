// Detections that are part of the scene: a statue, a fresco, a coat on a hook.
// The rule and its numbers are explained at drop_static in sam/Masking.h.

#include "sam/Masking.h"

#include "core/DistanceTransform.h"
#include "nn/core/Parallel.h"

#include <algorithm>
#include <cmath>

namespace sam {

namespace {

constexpr float kEdge = 0.006f;       // of the image width
constexpr int kMinPoints = 20;
constexpr double kMinDensity = 0.1;   // of the points per pixel outside every detection

size_t pixel_of(const Point& p, int width, int height) {
    const int x = std::clamp((int)(p.x * width), 0, width - 1);
    const int y = std::clamp((int)(p.y * height), 0, height - 1);
    return (size_t)y * width + x;
}

}  // namespace

size_t drop_static(Result& found, const std::vector<Point>& fixed, int width, int height) {
    const size_t n = (size_t)width * height;
    auto fits = [&](const Detection& d) { return d.mask.data.size() == n; };
    if (n == 0 || fixed.size() < (size_t)kMinPoints ||
        std::none_of(found.detections.begin(), found.detections.end(), fits))
        return 0;

    std::vector<uint8_t> any(n, 0);
    for (const Detection& d : found.detections)
        if (fits(d)) accumulate_dilated(d.mask, 0, any);
    const size_t free_pixels = (size_t)std::count(any.begin(), any.end(), (uint8_t)0);
    size_t free_points = 0;
    for (const Point& p : fixed) free_points += any[pixel_of(p, width, height)] == 0;
    const double density = free_pixels ? (double)free_points / free_pixels : 0.0;

    const float edge = kEdge * width;
    std::vector<float> d2(n);
    auto is_static = [&](const Detection& d) {
        if (!fits(d)) return false;
        // Squared distance to the nearest pixel outside the mask. The image border
        // is no edge: the object goes on beyond it.
        edt::squared_distance_to(d.mask.data.data(), height, width, 0, d2.data(),
                                 nn::parallel_threads());
        auto deep = [&](size_t i) { return d2[i] >= edge * edge && d.mask.data[i] != 0; };
        int hits = 0;
        for (const Point& p : fixed) hits += deep(pixel_of(p, width, height));
        if (hits < kMinPoints) return false;
        size_t area = 0;
        for (size_t i = 0; i < n; ++i) area += deep(i);
        return hits >= kMinDensity * density * area;
    };
    auto& all = found.detections;
    const size_t before = all.size();
    all.erase(std::remove_if(all.begin(), all.end(), is_static), all.end());
    return before - all.size();
}

}  // namespace sam
