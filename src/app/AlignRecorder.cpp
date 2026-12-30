#include "app/AlignRecorder.h"

#include <algorithm>
#include <numeric>
#include <utility>

namespace app::lidar {

namespace {

using sfm::Vec3;

// Over every scan and over every model: what a view redraws at each step, and
// what is kept of a step (a byte a point).
constexpr size_t kScanPoints = 300000, kModelPoints = 120000;
constexpr size_t kLeastPoints = 5000, kMostModelPoints = 30000;
// Of a candidate's settling, which moves little from one step to the next.
constexpr int kSettleEvery = 4;

// Whether the i-th of `n` is among the about `want` kept: by a hash, so that
// points in the order of a grid are not kept in stripes.
bool kept(size_t i, size_t n, size_t want) {
    if (n <= want) return true;
    uint64_t x = i + 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return (double)(x ^ (x >> 31)) <= (double)want / (double)n * 18446744073709551615.0;
}

}  // namespace

AlignRecorder::AlignRecorder(AlignLive& live, size_t scans, size_t models)
    : live_(live),
      scan_points_(std::max(kLeastPoints, kScanPoints / std::max<size_t>(1, scans))),
      model_points_(std::clamp(kModelPoints / std::max<size_t>(1, models), kLeastPoints, kMostModelPoints)) {}

int AlignRecorder::add(AlignBody body) {
    Sample s;
    std::copy(body.origin, body.origin + 3, s.origin);
    s.xyz = body.xyz;
    samples_.push_back(std::move(s));
    latest_.emplace_back();
    latest_.back().measured = -1;
    return live_.add(std::move(body));
}

int AlignRecorder::add_scan(const std::string& name, const AlignCloud& cloud) {
    AlignBody b;
    b.scan = true;
    b.name = name;
    b.index = scans_++;
    std::copy(cloud.origin, cloud.origin + 3, b.origin);
    for (size_t i = 0; i < cloud.size(); i++) {
        if (!kept(i, cloud.size(), scan_points_)) continue;
        b.xyz.insert(b.xyz.end(), &cloud.xyz[i * 3], &cloud.xyz[i * 3] + 3);
        b.rgb.insert(b.rgb.end(), &cloud.rgb[i * 3], &cloud.rgb[i * 3] + 3);
    }
    return add(std::move(b));
}

int AlignRecorder::add_scan(const std::string& name, const std::vector<double>& xyz,
                            const std::vector<uint8_t>& rgb) {
    AlignBody b;
    b.scan = true;
    b.name = name;
    b.index = scans_++;
    const size_t n = xyz.size() / 3;
    if (n) std::copy(&xyz[0], &xyz[0] + 3, b.origin);
    for (size_t i = 0; i < n; i++) {
        if (!kept(i, n, scan_points_)) continue;
        for (size_t a = 0; a < 3; a++) b.xyz.push_back((float)(xyz[i * 3 + a] - b.origin[a]));
        b.rgb.insert(b.rgb.end(), &rgb[i * 3], &rgb[i * 3] + 3);
    }
    return add(std::move(b));
}

int AlignRecorder::add_model(int index, const ModelGeometry& g) {
    AlignBody b;
    b.index = index;
    // The points the fits themselves go by.
    std::vector<size_t> firm;
    for (size_t i = 0; i < g.points.size(); i++)
        if (g.track[i] >= 3) firm.push_back(i);
    if (firm.size() < 20) {
        firm.resize(g.points.size());
        std::iota(firm.begin(), firm.end(), (size_t)0);
    }
    if (!firm.empty()) {
        const Vec3& o = g.points[firm[firm.size() / 2]];
        b.origin[0] = o.x;
        b.origin[1] = o.y;
        b.origin[2] = o.z;
    }
    const Vec3 o{b.origin[0], b.origin[1], b.origin[2]};
    for (size_t k = 0; k < firm.size(); k++) {
        if (!kept(k, firm.size(), model_points_)) continue;
        const Vec3 p = g.points[firm[k]] - o;
        b.xyz.insert(b.xyz.end(), {(float)p.x, (float)p.y, (float)p.z});
    }
    for (const ModelGeometry::View& v : g.views) {
        const Vec3 p = v.centre - o;
        b.cameras.insert(b.cameras.end(), {(float)p.x, (float)p.y, (float)p.z});
    }
    return add(std::move(b));
}

void AlignRecorder::step(int body, const AlignMove& move, const AlignCloud& cloud) {
    step(body, move.T, body, move, cloud);
}

void AlignRecorder::step(int moved, const sfm::Sim3& pose, int measured, const AlignMove& move,
                         const AlignCloud& cloud) {
    if (moved < 0 || measured < 0) return;
    AlignStep& latest = latest_[(size_t)moved];
    if (move.stage == AlignStage::Dropped) {
        // Seen where the last try left it; one never tried has nowhere to be seen.
        if (latest.measured < 0) return;
        latest.stage = move.stage;
        live_.add(latest);
        return;
    }
    if (move.stage == AlignStage::Settle && move.iteration % kSettleEvery) return;
    AlignStep s;
    s.stage = move.stage;
    s.moved = moved;
    s.measured = measured;
    s.pose = pose;
    s.attempt = move.attempt;
    s.attempts = move.attempts;
    s.iteration = move.iteration;
    const Sample& of = samples_[(size_t)measured];
    std::vector<double> d = surface_gaps(of.xyz, of.origin, cloud, move.T);
    s.gap.reserve(d.size());
    for (double v : d) s.gap.push_back(align_gap_code(v));
    if (!d.empty()) {
        std::nth_element(d.begin(), d.begin() + (std::ptrdiff_t)(d.size() / 2), d.end());
        s.median = (float)std::min(d[d.size() / 2], kAlignGapHi);
    }
    latest = s;
    live_.add(std::move(s));
}

}  // namespace app::lidar
