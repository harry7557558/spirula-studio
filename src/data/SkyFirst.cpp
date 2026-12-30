#include "data/SkyFirst.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace skyprior {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kBatch = 24;
constexpr float kWanted = 8;        // photos of sky to find in each direction
constexpr int kHopeless = 100;      // photos without any sky that end the search
constexpr uint32_t kSightings = 2;  // photos that make a direction sky
constexpr int kBearings = 360, kHeights = 180;   // a degree each
constexpr int kGap = 3;             // degrees without sky that end it
constexpr int kTerms = 7;

double distance(const Dir& a, const Dir& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
double dot(const Dir& a, const Dir& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// A smooth sky: a brightness and tint, changing with height and to one side.
std::array<double, kTerms> terms(double x, double y, double z) { return {1, z, x, y, z * z, x * z, y * z}; }

// Solves A x = b in place for three right-hand sides; A is positive definite.
void solve(double (&A)[kTerms][kTerms], double (&b)[kTerms][3]) {
    for (int i = 0; i < kTerms; ++i)
        for (int r = 0; r < kTerms; ++r) {
            if (r == i) continue;
            const double f = A[r][i] / A[i][i];
            for (int c = i; c < kTerms; ++c) A[r][c] -= f * A[i][c];
            for (int k = 0; k < 3; ++k) b[r][k] -= f * b[i][k];
        }
    for (int i = 0; i < kTerms; ++i)
        for (int k = 0; k < 3; ++k) b[i][k] /= A[i][i];
}

}  // namespace

SkyPicker::SkyPicker(std::vector<std::vector<uint16_t>> sees, std::vector<float> area,
                     const std::vector<Dir>& at, int most)
    : _sees(std::move(sees)), _area(std::move(area)), _need(_area.size(), kWanted), _at(at),
      _gap(at.size(), std::numeric_limits<double>::infinity()), _weight(at.size(), 0.0),
      _hits(at.size(), 0.0), _taken(at.size(), 0), _most(most) {
    for (size_t i = 0; i < _sees.size(); ++i) _taken[i] = _sees[i].empty();
    // Camera positions in units of their median distance from the middle.
    if (_at.empty()) return;
    auto median = [](std::vector<double> v) {
        std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
        return v[v.size() / 2];
    };
    Dir mid{};
    std::vector<double> v(_at.size());
    for (size_t k = 0; k < 3; ++k) {
        for (size_t i = 0; i < v.size(); ++i) v[i] = _at[i][k];
        mid[k] = median(v);
    }
    for (size_t i = 0; i < v.size(); ++i) v[i] = distance(_at[i], mid);
    const double unit = std::max(median(v), 1e-9);
    for (Dir& a : _at) for (double& x : a) x /= unit;
}

std::vector<int> SkyPicker::next() {
    std::vector<int> left, out;
    for (size_t i = 0; i < _taken.size(); ++i)
        if (!_taken[i]) left.push_back((int)i);
    if (_found == 0 && _count >= kHopeless) return out;
    const int n = std::min({kBatch, _most - _count, (int)left.size()});
    std::vector<uint16_t> held;   // what this batch is counted on to show
    auto take = [&](int i) {
        _taken[(size_t)i] = 1;
        out.push_back(i);
        for (const uint16_t d : _sees[(size_t)i]) { _need[d] -= 0.25f; held.push_back(d); }
        for (size_t j = 0; j < _at.size(); ++j) _gap[j] = std::min(_gap[j], distance(_at[j], _at[(size_t)i]));
    };
    std::shuffle(left.begin(), left.end(), _rng);
    // Everything fits: no need to choose.
    const int random = (int)left.size() <= _most - _count ? n : n / 2;
    for (int k = 0; k < random; ++k) take(left[(size_t)k]);
    while ((int)out.size() < n) {
        int best = -1;
        double top = 0;
        for (const int i : left) {
            if (_taken[(size_t)i]) continue;
            double gain = 0;
            for (const uint16_t d : _sees[(size_t)i]) gain += _area[d] * std::max(_need[d], 0.0f);
            gain *= (_hits[(size_t)i] + 0.3) / (_weight[(size_t)i] + 1) * (0.1 + std::min(_gap[(size_t)i], 1.0));
            if (gain > top) { top = gain; best = i; }
        }
        if (best < 0) break;
        take(best);
    }
    for (const uint16_t d : held) _need[d] += 0.25f;
    _count += (int)out.size();
    return out;
}

void SkyPicker::searched(int photo, const std::vector<uint16_t>& sky) {
    for (const uint16_t d : sky) _need[d] -= 1;
    _found += !sky.empty();
    for (size_t j = 0; j < _at.size(); ++j) {
        const double r = distance(_at[j], _at[(size_t)photo]) / 0.15;
        const double w = std::exp(-r * r) + 1e-6;
        _weight[j] += w;
        if (!sky.empty()) _hits[j] += w;
    }
}

double sky_first(std::vector<Stat>& rest, const std::vector<Stat>& sky, const std::vector<Dir>& dirs,
                 const std::vector<float>& area, const Dir& up, double lower) {
    Dir X = std::abs(up[0]) < 0.6 ? Dir{1, 0, 0} : Dir{0, 1, 0};
    const double along = dot(X, up);
    for (size_t k = 0; k < 3; ++k) X[k] -= along * up[k];
    const double len = std::sqrt(dot(X, X));
    for (double& x : X) x /= len;
    const Dir Y{up[1] * X[2] - up[2] * X[1], up[2] * X[0] - up[0] * X[2], up[0] * X[1] - up[1] * X[0]};
    auto bearing = [&](const Dir& d) {
        return (int)((std::atan2(dot(d, Y), dot(d, X)) / (2 * kPi) + 0.5) * kBearings) % kBearings;
    };

    // The skyline: from the highest sky seen on each bearing down to the first
    // real gap, so that a patch between branches does not count.
    std::vector<uint8_t> seen_at((size_t)kBearings * kHeights, 0);
    double above = 0, found = 0;
    for (size_t t = 0; t < sky.size(); ++t) {
        const double z = dot(dirs[t], up);
        if (z > 0) above += area[t];
        if (sky[t].views < kSightings) continue;
        if (z > 0) found += area[t];
        const int h = std::clamp((int)(std::asin(std::clamp(z, -1.0, 1.0)) * 180 / kPi + 90), 0, kHeights - 1);
        seen_at[(size_t)bearing(dirs[t]) * kHeights + (size_t)h] = 1;
    }
    if (above <= 0 || found / above < 0.005) return 0;
    // Bearings without sky bridged, then a median that drops a lone branch or chimney.
    auto settle = [](std::vector<double>& v) {
        std::vector<double> full(kBearings);
        for (int b = 0; b < kBearings; ++b) {
            int i = 0, j = 0;
            while (v[(size_t)((b - i + kBearings) % kBearings)] > 90) ++i;
            while (v[(size_t)((b + j) % kBearings)] > 90) ++j;
            const double a = v[(size_t)((b - i + kBearings) % kBearings)], c = v[(size_t)((b + j) % kBearings)];
            full[(size_t)b] = i + j == 0 ? a : (a * j + c * i) / (i + j);
        }
        for (int b = 0; b < kBearings; ++b) {
            std::array<double, 15> w;
            for (int k = 0; k < 15; ++k) w[(size_t)k] = full[(size_t)((b + k - 7 + kBearings) % kBearings)];
            std::nth_element(w.begin(), w.begin() + 7, w.end());
            v[(size_t)b] = w[7];
        }
    };
    std::vector<double> low(kBearings, 200.0), lowest(kBearings, 200.0), line(kBearings);
    for (int b = 0; b < kBearings; ++b)
        for (int h = kHeights - 1, gap = 0; h >= 0; --h) {
            if (!seen_at[(size_t)b * kHeights + (size_t)h]) { gap += lowest[(size_t)b] < 200; continue; }
            lowest[(size_t)b] = h - 90;
            if (gap < kGap) { low[(size_t)b] = h - 90; gap = 0; }
        }
    settle(low);
    settle(lowest);
    for (int b = 0; b < kBearings; ++b) {
        double sum = 0, total = 0;
        for (int k = -24; k <= 24; ++k) {
            const double w = std::exp(-k * k / 128.0);
            sum += w * low[(size_t)((b + k + kBearings) % kBearings)];
            total += w;
        }
        const double h = sum / total;
        // Never above sky that a wide stretch of bearings shows lower down.
        line[(size_t)b] = std::sin(std::min(h > 0 ? h * (1 - lower) : h, lowest[(size_t)b]) * kPi / 180);
    }

    // The fit, pulled a little toward a plain sky and held to colours seen.
    double A[kTerms][kTerms] = {}, B[kTerms][3] = {}, total = 0;
    std::vector<float> seen[3];
    for (size_t t = 0; t < sky.size(); ++t) {
        if (sky[t].views < kSightings) continue;
        const auto q = terms(dot(dirs[t], X), dot(dirs[t], Y), dot(dirs[t], up));
        const double w = area[t] * std::min(sky[t].views, 24u) / 24.0;
        total += w;
        for (int i = 0; i < kTerms; ++i) {
            for (int j = 0; j < kTerms; ++j) A[i][j] += w * q[(size_t)i] * q[(size_t)j];
            for (int k = 0; k < 3; ++k) B[i][k] += w * q[(size_t)i] * sky[t].m[k];
        }
        for (int k = 0; k < 3; ++k) seen[k].push_back(sky[t].m[k]);
    }
    for (int i = 1; i < kTerms; ++i) A[i][i] += 0.003 * total;
    solve(A, B);
    float lo[3], hi[3];
    for (int k = 0; k < 3; ++k) {
        std::sort(seen[k].begin(), seen[k].end());
        lo[k] = seen[k][seen[k].size() / 10];
        hi[k] = seen[k][seen[k].size() - 1 - seen[k].size() / 10];
    }

    for (size_t t = 0; t < sky.size(); ++t) {
        const bool saw = sky[t].views >= kSightings;
        const double z = dot(dirs[t], up);
        if (!saw && z < line[(size_t)bearing(dirs[t])]) continue;
        Stat s = saw ? sky[t] : Stat{};
        if (!saw) {
            const auto q = terms(dot(dirs[t], X), dot(dirs[t], Y), z);
            for (int k = 0; k < 3; ++k) {
                double v = 0;
                for (int i = 0; i < kTerms; ++i) v += q[(size_t)i] * B[i][k];
                s.m[k] = std::clamp((float)v, lo[k], hi[k]);
            }
        }
        s.support = 1;
        s.sky = true;
        if (!saw) { s.views = rest[t].views; s.agree = rest[t].agree; }
        rest[t] = s;
    }
    return found / above;
}

}  // namespace skyprior
