#include "app/gui/SweepPicture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace gui {

namespace {

namespace rb = spirula::rosbag;

constexpr float kPi = 3.14159265358979f;
constexpr uint8_t kGround[3] = {14, 16, 22}, kRing[3] = {46, 52, 66}, kSensor[3] = {255, 176, 64};

float fraction_at(std::vector<float>& v, double f) {
    if (v.empty()) return 0.0f;
    const size_t k = std::min(v.size() - 1, (size_t)(f * (double)v.size()));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)k, v.end());
    return v[k];
}

// Floors blue, the sensor's own height pale, what is overhead warm.
void by_height(float above, float rgb[3]) {
    const float f = std::min(1.0f, std::max(0.0f, (above + 2.5f) / 7.0f));
    const float lo[3] = {64, 120, 220}, mid[3] = {200, 208, 200}, hi[3] = {250, 178, 96};
    for (int a = 0; a < 3; a++)
        rgb[a] = f < 0.5f ? lo[a] + (mid[a] - lo[a]) * 2.0f * f : mid[a] + (hi[a] - mid[a]) * (2.0f * f - 1.0f);
}

// Close warm, far cool, by the logarithm of the distance out to `reach`.
void by_distance(float range, float reach, float rgb[3]) {
    const float f = std::min(1.0f, std::max(0.0f, std::log(std::max(range, 0.3f) / 0.3f) / std::log(reach / 0.3f)));
    const float stops[4][3] = {{255, 214, 110}, {238, 120, 84}, {150, 84, 168}, {58, 78, 168}};
    const float at = f * 3.0f;
    const int k = std::min(2, (int)at);
    for (int a = 0; a < 3; a++) rgb[a] = stops[k][a] + (stops[k + 1][a] - stops[k][a]) * (at - (float)k);
}

// What a return's strength adds: twice the sweep's mean is full.
float strength_gain(float intensity, float mean) {
    const float v = mean > 0.0f ? std::min(1.0f, intensity / (2.0f * mean)) : 0.5f;
    return 0.55f + 0.45f * std::sqrt(std::max(0.0f, v));
}

float mean_strength(const rb::LidarSweep& s) {
    double sum = 0;
    for (const rb::LidarPoint& p : s.points) sum += p.intensity;
    return s.points.empty() ? 0.0f : (float)(sum / (double)s.points.size());
}

void fill(PreviewPixels& out, int w, int h) {
    out.w = w;
    out.h = h;
    out.rgb.resize((size_t)w * h * 3);
    for (size_t i = 0; i < out.rgb.size(); i += 3) std::copy_n(kGround, 3, &out.rgb[i]);
}

void put(PreviewPixels& out, int x, int y, const uint8_t c[3]) {
    if (x < 0 || y < 0 || x >= out.w || y >= out.h) return;
    std::copy_n(c, 3, &out.rgb[((size_t)y * out.w + x) * 3]);
}

}  // namespace

// The view from above is this tall for its width, with the rule under it.
constexpr double kAboveShape = 0.56;
constexpr int kRule = 3;

int SweepFraming::around_h(int w) const {
    return std::clamp((int)std::lround((double)w * (high - low) / 360.0), 96, w / 2);
}

int SweepFraming::height(int w) const { return (int)std::lround(kAboveShape * w) + kRule + around_h(w); }

SweepFraming frame_sweep(const rb::LidarSweep& s) {
    SweepFraming f;
    std::vector<float> flat, rise;
    for (const rb::LidarPoint& p : s.points) {
        const float d = std::hypot(p.x, p.y);
        flat.push_back(d);
        rise.push_back(std::atan2(p.z, d) * 180.0f / kPi);
    }
    if (flat.empty()) return f;
    f.reach = std::clamp(1.15f * fraction_at(flat, 0.9), 4.0f, 80.0f);
    for (float ring : {1.0f, 2.0f, 5.0f, 10.0f, 20.0f})
        if (f.reach / ring <= 6.0f) {
            f.ring = ring;
            break;
        }
    f.low = std::max(-90.0f, fraction_at(rise, 0.01) - 4.0f);
    f.high = std::min(90.0f, fraction_at(rise, 0.99) + 4.0f);
    // A fan under thirty degrees is still drawn that tall.
    if (f.high - f.low < 30.0f) {
        const float mid = 0.5f * (f.low + f.high);
        f.low = mid - 15.0f;
        f.high = mid + 15.0f;
    }
    return f;
}

namespace {

void draw_above(const rb::LidarSweep& s, const SweepFraming& f, int w, int h, PreviewPixels& out) {
    fill(out, w, h);
    const float cx = 0.5f * (float)w, cy = 0.5f * (float)h, scale = cy / f.reach;
    // Rings by their distance, a pixel wide, and the two axes.
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float d = std::hypot((float)x + 0.5f - cx, (float)y + 0.5f - cy) / scale;
            const float off = std::fabs(d - f.ring * std::round(d / f.ring)) * scale;
            const bool axis = x == w / 2 || y == h / 2;
            if ((off < 0.6f && d > 0.5f * f.ring) || axis) put(out, x, y, kRing);
        }
    // How many returns fell in a pixel and their mean height: a wall is many, one over another.
    std::vector<float> hits((size_t)w * h, 0.0f), height((size_t)w * h, 0.0f), strength((size_t)w * h, 0.0f);
    const float mean = mean_strength(s);
    for (const rb::LidarPoint& p : s.points) {
        // Ahead is up, the sensor's left is left.
        const int x = (int)std::floor(cx - p.y * scale), y = (int)std::floor(cy - p.x * scale);
        for (int dy = 0; dy < 2; dy++)
            for (int dx = 0; dx < 2; dx++) {
                const int u = x + dx, v = y + dy;
                if (u < 0 || v < 0 || u >= w || v >= h) continue;
                const size_t i = (size_t)v * w + u;
                hits[i] += 1.0f;
                height[i] += p.z;
                strength[i] += strength_gain(p.intensity, mean);
            }
    }
    for (size_t i = 0; i < hits.size(); i++) {
        if (hits[i] <= 0.0f) continue;
        float c[3];
        by_height(height[i] / hits[i], c);
        const float lit = (0.45f + 0.55f * std::min(1.0f, hits[i] / 4.0f)) * strength[i] / hits[i];
        for (int a = 0; a < 3; a++) out.rgb[i * 3 + a] = (uint8_t)std::min(255.0f, c[a] * lit);
    }
    // The sensor, and which way is ahead.
    const int r = std::max(3, h / 130);
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r) put(out, w / 2 + dx, h / 2 + dy, kSensor);
    for (int k = 0; k < 5 * r; k++)
        for (int dx = -1; dx <= 1; dx++) put(out, w / 2 + dx, h / 2 - k, kSensor);
}

void draw_around(const rb::LidarSweep& s, const SweepFraming& f, int w, PreviewPixels& out) {
    const int h = f.around_h(w);
    fill(out, w, h);
    // The horizon and the four ways: ahead in the middle, behind at both edges.
    const int horizon = (int)std::lround((double)h * f.high / (f.high - f.low));
    for (int x = 0; x < w; x++) put(out, x, horizon, kRing);
    for (int q = 1; q < 4; q++)
        for (int y = 0; y < h; y++) put(out, q * w / 4, y, kRing);
    std::vector<float> depth((size_t)w * h, 1e30f);
    const float mean = mean_strength(s);
    // Few returns are drawn larger: a sweep of ten thousand is else a dusting.
    const int dot = s.points.size() < 30000 ? 3 : s.points.size() < 120000 ? 2 : 1;
    for (const rb::LidarPoint& p : s.points) {
        const float flat = std::hypot(p.x, p.y), range = std::hypot(flat, p.z);
        const float turn = std::atan2(p.y, p.x), rise = std::atan2(p.z, flat) * 180.0f / kPi;
        const int x = (int)std::floor((0.5f - turn / (2.0f * kPi)) * (float)w);
        const int y = (int)std::floor((f.high - rise) / (f.high - f.low) * (float)h);
        float c[3];
        by_distance(range, 2.0f * f.reach, c);
        const float lit = strength_gain(p.intensity, mean);
        const uint8_t rgb[3] = {(uint8_t)(c[0] * lit), (uint8_t)(c[1] * lit), (uint8_t)(c[2] * lit)};
        for (int dy = 0; dy < dot; dy++)
            for (int dx = 0; dx < dot; dx++) {
                const int u = (x + dx) % w, v = y + dy;
                if (u < 0 || v < 0 || v >= h) continue;
                float& d = depth[(size_t)v * w + u];
                if (range >= d) continue;
                d = range;
                put(out, u, v, rgb);
            }
    }
}

}  // namespace

void draw_sweep(const rb::LidarSweep& s, const SweepFraming& f, int w, PreviewPixels& out) {
    PreviewPixels above, around;
    draw_above(s, f, w, (int)std::lround(kAboveShape * w), above);
    draw_around(s, f, w, around);
    out.w = w;
    out.h = above.h + kRule + around.h;
    out.rgb = std::move(above.rgb);
    for (int i = 0; i < kRule * w; i++) out.rgb.insert(out.rgb.end(), kRing, kRing + 3);
    out.rgb.insert(out.rgb.end(), around.rgb.begin(), around.rgb.end());
}

}  // namespace gui
