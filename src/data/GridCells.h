#pragma once
// A grid of cells and what the Bubble's stages do on it: distances, pieces, blurs.
// Lengths are in cells; cell (i, j, k) spans i..i+1, j..j+1, k..k+1, k fastest.

#include "core/DistanceTransform.h"
#include "core/Parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

namespace dsparse::cells {

using V3 = std::array<double, 3>;
inline constexpr double kPi = 3.14159265358979323846;
inline constexpr float kInf = std::numeric_limits<float>::infinity();

inline unsigned workers() { return std::max(1u, std::thread::hardware_concurrency()); }

inline double dot3(const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline double norm(const V3& a) { return std::sqrt(dot3(a.data(), a.data())); }
inline V3 cross(const V3& a, const V3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline V3 unit(const V3& a) {
    const double n = norm(a);
    return n > 1e-300 ? V3{a[0] / n, a[1] / n, a[2] / n} : V3{0, 0, 0};
}

// A grid of cells, C order, and the shapes the build works with.
struct Grid {
    int n[3];
    int64_t size() const { return (int64_t)n[0] * n[1] * n[2]; }
    int64_t at(int i, int j, int k) const { return ((int64_t)i * n[1] + j) * n[2] + k; }
    void ijk(int64_t c, int& i, int& j, int& k) const {
        k = (int)(c % n[2]);
        j = (int)((c / n[2]) % n[1]);
        i = (int)(c / ((int64_t)n[1] * n[2]));
    }
};
using Mask = std::vector<uint8_t>;

// Squared distance, in cells, from each cell to the nearest set one.
inline std::vector<float> sq_dist_to(const Grid& g, const Mask& set) {
    std::vector<float> d(set.size());
    for (size_t c = 0; c < set.size(); c++) d[c] = set[c] ? 0.0f : kInf;
    for (int ax = 0; ax < 3; ax++) {
        const int len = g.n[ax];
        const int64_t stride = ax == 0 ? (int64_t)g.n[1] * g.n[2] : ax == 1 ? g.n[2] : 1;
        const int64_t lines = g.size() / len;
        spirula::parallel_for(lines, [&](int64_t lo, int64_t hi) {
            std::vector<float> f((size_t)len), out((size_t)len);
            std::vector<int> v((size_t)len);
            std::vector<double> z((size_t)len + 1);
            for (int64_t l = lo; l < hi; l++) {
                // Line l's first cell: l counted over the other two axes.
                int64_t base;
                if (ax == 0) base = l;
                else if (ax == 1) base = (l / g.n[2]) * (int64_t)g.n[1] * g.n[2] + l % g.n[2];
                else base = l * g.n[2];
                for (int q = 0; q < len; q++) f[(size_t)q] = d[(size_t)(base + q * stride)];
                edt::dt_1d_squared(f.data(), out.data(), len, v.data(), z.data());
                for (int q = 0; q < len; q++) d[(size_t)(base + q * stride)] = out[(size_t)q];
            }
        }, workers(), 64);
    }
    return d;
}

// Outside on the grid's faces, so the surface closes where the grid ends.
inline void clear_border(const Grid& g, Mask& m) {
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++)
                if (i == 0 || j == 0 || k == 0 || i == g.n[0] - 1 || j == g.n[1] - 1 || k == g.n[2] - 1)
                    m[(size_t)g.at(i, j, k)] = 0;
}

// Connected pieces: a label a cell (0 outside the mask) and their count. Neighbours
// share a face, or with `touch` 2 an edge, 3 a corner, and lie in one slice of `slice`.
inline std::vector<int> label(const Grid& g, const Mask& m, int& count, int touch = 1, int slice = -1) {
    std::vector<int> lab(m.size(), 0);
    count = 0;
    std::vector<std::array<int, 3>> close_by;
    for (int c = 0; c < 27; c++) {
        const std::array<int, 3> d{c / 9 - 1, c / 3 % 3 - 1, c % 3 - 1};
        const int moved = (d[0] != 0) + (d[1] != 0) + (d[2] != 0);
        if (moved && moved <= touch && (slice < 0 || !d[(size_t)slice])) close_by.push_back(d);
    }
    std::vector<int64_t> stack;
    for (int64_t s = 0; s < g.size(); s++) {
        if (!m[(size_t)s] || lab[(size_t)s]) continue;
        lab[(size_t)s] = ++count;
        stack.push_back(s);
        while (!stack.empty()) {
            int i, j, k;
            g.ijk(stack.back(), i, j, k);
            stack.pop_back();
            for (const auto& d : close_by) {
                const int a = i + d[0], b = j + d[1], c = k + d[2];
                if (a < 0 || b < 0 || c < 0 || a >= g.n[0] || b >= g.n[1] || c >= g.n[2]) continue;
                const int64_t q = g.at(a, b, c);
                if (m[(size_t)q] && !lab[(size_t)q]) lab[(size_t)q] = count, stack.push_back(q);
            }
        }
    }
    return lab;
}

// A separable Gaussian, sigma in cells, zero past the grid, cut at 4 sigma; none
// along an axis of one cell.
inline void gaussian(const Grid& g, std::vector<double>& a, double sigma) {
    if (!(sigma > 0)) return;
    const int rad = (int)(4.0 * sigma + 0.5);
    std::vector<double> w((size_t)(2 * rad + 1));
    double sum = 0;
    for (int t = -rad; t <= rad; t++) sum += w[(size_t)(t + rad)] = std::exp(-0.5 * t * t / (sigma * sigma));
    for (auto& x : w) x /= sum;
    for (int ax = 0; ax < 3; ax++) {
        const int len = g.n[ax];
        if (len == 1) continue;
        const int64_t stride = ax == 0 ? (int64_t)g.n[1] * g.n[2] : ax == 1 ? g.n[2] : 1;
        const int64_t lines = g.size() / len;
        spirula::parallel_for(lines, [&](int64_t lo, int64_t hi) {
            std::vector<double> f((size_t)len);
            for (int64_t l = lo; l < hi; l++) {
                int64_t base;
                if (ax == 0) base = l;
                else if (ax == 1) base = (l / g.n[2]) * (int64_t)g.n[1] * g.n[2] + l % g.n[2];
                else base = l * g.n[2];
                for (int q = 0; q < len; q++) f[(size_t)q] = a[(size_t)(base + q * stride)];
                for (int q = 0; q < len; q++) {
                    double s = 0;
                    for (int t = std::max(-rad, -q); t <= std::min(rad, len - 1 - q); t++)
                        s += w[(size_t)(t + rad)] * f[(size_t)(q + t)];
                    a[(size_t)(base + q * stride)] = s;
                }
            }
        }, workers(), 64);
    }
}

// The value at x, in cells, trilinear between cell centres, clamped to the grid.
inline double sample(const Grid& g, const std::vector<double>& f, const V3& x) {
    int i[3];
    double w[3];
    for (int a = 0; a < 3; a++) {
        const double q = std::clamp(x[a] - 0.5, 0.0, (double)(g.n[a] - 1));
        i[a] = std::min((int)q, std::max(g.n[a] - 2, 0));
        w[a] = q - i[a];
    }
    double s = 0;
    for (int k = 0; k < 8; k++) {
        int at[3];
        double m = 1;
        for (int a = 0; a < 3; a++) {
            const int d = k >> a & 1;
            at[a] = std::min(i[a] + d, g.n[a] - 1);
            m *= d ? w[a] : 1 - w[a];
        }
        s += m * f[(size_t)g.at(at[0], at[1], at[2])];
    }
    return s;
}

// The cell of a position in cells, clamped to the grid.
inline int64_t cell_at(const Grid& g, const V3& x) {
    int i[3];
    for (int a = 0; a < 3; a++) i[a] = std::clamp((int)std::floor(x[a]), 0, g.n[a] - 1);
    return g.at(i[0], i[1], i[2]);
}

// The mask's cell nearest to (i, j, k); -1 when it is empty.
inline int64_t nearest_cell(const Grid& g, const Mask& m, int i, int j, int k) {
    int64_t best = std::numeric_limits<int64_t>::max(), at = -1;
    const int longest = std::max({g.n[0], g.n[1], g.n[2]});
    for (int r = 0; r < longest && (at < 0 || (int64_t)r * r < best); r++)
        for (int a = std::max(i - r, 0); a <= std::min(i + r, g.n[0] - 1); a++)
            for (int b = std::max(j - r, 0); b <= std::min(j + r, g.n[1] - 1); b++) {
                const bool side = std::abs(a - i) == r || std::abs(b - j) == r;
                for (int c = k - r; c <= k + r; c += side || !r ? 1 : 2 * r) {
                    if (c < 0 || c >= g.n[2] || !m[(size_t)g.at(a, b, c)]) continue;
                    const int64_t x = a - i, y = b - j, z = c - k, d = x * x + y * y + z * z;
                    if (d < best) best = d, at = g.at(a, b, c);
                }
            }
    return at;
}

// Signed distance to the mask's surface, negative inside.
inline std::vector<float> signed_distance(const Grid& g, const Mask& inside, double cell) {
    Mask outside(inside.size());
    for (size_t c = 0; c < inside.size(); c++) outside[c] = !inside[c];
    const auto to_in = sq_dist_to(g, inside), to_out = sq_dist_to(g, outside);
    std::vector<float> d(inside.size());
    for (size_t c = 0; c < d.size(); c++) {
        const float a = std::isfinite(to_in[c]) ? std::sqrt(to_in[c]) : 0.0f;
        const float b = std::isfinite(to_out[c]) ? std::sqrt(to_out[c]) : 0.0f;
        d[c] = (float)((a - b) * cell);
    }
    return d;
}

// Only the pieces that hold at least `share` of the photos, and at least one.
inline int keep_pieces(const Grid& g, Mask& m, const std::vector<int64_t>& photos, double share) {
    int count, kept = 0;
    const auto lab = label(g, m, count);
    std::vector<int> has((size_t)count + 1, 0);
    for (int64_t c : photos) has[(size_t)lab[(size_t)c]]++;
    for (int k = 1; k <= count; k++) kept += has[(size_t)k] = has[(size_t)k] && has[(size_t)k] >= share * (double)photos.size();
    has[0] = 0;
    for (size_t c = 0; c < m.size(); c++) m[c] = has[(size_t)lab[c]] != 0;
    return kept;
}

}  // namespace dsparse::cells
