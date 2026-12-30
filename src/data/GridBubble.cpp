// The grid Bubble (data/GridBubble.h): the start from the photos' view cones,
// and its fit to the sightlines, splats and ground of the trained model.

#include "data/GridBubble.h"

#include "core/DistanceTransform.h"
#include "core/Parallel.h"
#include "data/DatasetParser.h"
#include "data/GroundLevels.h"
#include "data/Json.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <thread>

namespace dsparse {
namespace {

using V3 = std::array<double, 3>;
constexpr double kPi = 3.14159265358979323846;
constexpr float kInf = std::numeric_limits<float>::infinity();

unsigned workers() { return std::max(1u, std::thread::hardware_concurrency()); }

double dot3(const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double norm(const V3& a) { return std::sqrt(dot3(a.data(), a.data())); }
V3 cross(const V3& a, const V3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
V3 unit(const V3& a) {
    const double n = norm(a);
    return n > 1e-300 ? V3{a[0] / n, a[1] / n, a[2] / n} : V3{0, 0, 0};
}

void say(std::vector<std::string>* log, const char* fmt, ...) {
    if (!log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log->push_back(buf);
}

// Where world point x falls in photo c: pixel, and range from its centre.
bool project(const BubbleCamera& c, const V3& x, double& u, double& v, double& range) {
    const V3 d = sub(x, {c.c[0], c.c[1], c.c[2]});
    const double cx = dot3(c.r, d.data()), cy = dot3(c.r + 3, d.data()), cz = dot3(c.r + 6, d.data());
    range = norm(d);
    if (c.model == 3) {  // equirectangular: the whole sphere is in frame
        u = (std::atan2(cx, cz) / (2 * kPi) + 0.5) * c.width;
        v = (std::atan2(cy, std::hypot(cx, cz)) / kPi + 0.5) * c.height;
    } else if (c.model == 1 || c.model == 2) {
        const double rho = std::hypot(cx, cy), th = std::atan2(rho, cz);
        const double r = c.model == 1 ? th : 2.0 * std::sin(0.5 * th);
        const double s = rho > 1e-12 ? r / rho : 0.0;
        u = c.cx + c.fx * cx * s;
        v = c.cy + c.fy * cy * s;
    } else {
        if (cz <= 1e-9) return false;
        u = c.fx * cx / cz + c.cx;
        v = c.fy * cy / cz + c.cy;
    }
    return u >= 0 && u < c.width && v >= 0 && v < c.height;
}

// The unit direction, world frame, of pixel (u, v) of photo c.
bool unproject(const BubbleCamera& c, double u, double v, V3& out) {
    double d[3];
    if (c.model == 3) {
        const double lon = (u / c.width - 0.5) * 2 * kPi, lat = (v / c.height - 0.5) * kPi;
        d[0] = std::cos(lat) * std::sin(lon), d[1] = std::sin(lat), d[2] = std::cos(lat) * std::cos(lon);
    } else {
        const double x = (u - c.cx) / c.fx, y = (v - c.cy) / c.fy;
        if (c.model == 1 || c.model == 2) {
            const double r = std::hypot(x, y);
            const double th = c.model == 1 ? r : 2.0 * std::asin(std::min(0.5 * r, 1.0));
            const double s = r > 1e-12 ? std::sin(th) / r : 1.0;
            d[0] = x * s, d[1] = y * s, d[2] = std::cos(th);
        } else {
            d[0] = x, d[1] = y, d[2] = 1;
        }
    }
    const double n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(n > 0)) return false;
    // Rows of r are the camera's axes, so the world direction is r^T d.
    for (int a = 0; a < 3; a++) out[a] = (c.r[a] * d[0] + c.r[3 + a] * d[1] + c.r[6 + a] * d[2]) / n;
    return true;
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
std::vector<float> sq_dist_to(const Grid& g, const Mask& set) {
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
void clear_border(const Grid& g, Mask& m) {
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++)
                if (i == 0 || j == 0 || k == 0 || i == g.n[0] - 1 || j == g.n[1] - 1 || k == g.n[2] - 1)
                    m[(size_t)g.at(i, j, k)] = 0;
}

// Face-connected pieces: a label a cell (0 outside the mask) and their count.
std::vector<int> label(const Grid& g, const Mask& m, int& count) {
    std::vector<int> lab(m.size(), 0);
    count = 0;
    std::vector<int64_t> stack;
    const int64_t step[3] = {(int64_t)g.n[1] * g.n[2], g.n[2], 1};
    for (int64_t s = 0; s < g.size(); s++) {
        if (!m[(size_t)s] || lab[(size_t)s]) continue;
        lab[(size_t)s] = ++count;
        stack.push_back(s);
        while (!stack.empty()) {
            const int64_t c = stack.back();
            stack.pop_back();
            int ijk[3];
            g.ijk(c, ijk[0], ijk[1], ijk[2]);
            for (int a = 0; a < 3; a++)
                for (int d = -1; d <= 1; d += 2) {
                    if (ijk[a] + d < 0 || ijk[a] + d >= g.n[a]) continue;
                    const int64_t q = c + d * step[a];
                    if (m[(size_t)q] && !lab[(size_t)q]) lab[(size_t)q] = count, stack.push_back(q);
                }
        }
    }
    return lab;
}

// A separable Gaussian, sigma in cells, zero past the grid, cut at 4 sigma.
void gaussian(const Grid& g, std::vector<double>& a, double sigma) {
    if (!(sigma > 0)) return;
    const int rad = (int)(4.0 * sigma + 0.5);
    std::vector<double> w((size_t)(2 * rad + 1));
    double sum = 0;
    for (int t = -rad; t <= rad; t++) sum += w[(size_t)(t + rad)] = std::exp(-0.5 * t * t / (sigma * sigma));
    for (auto& x : w) x /= sum;
    for (int ax = 0; ax < 3; ax++) {
        const int len = g.n[ax];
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
double sample(const Grid& g, const std::vector<double>& f, const V3& x) {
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
int64_t cell_at(const Grid& g, const V3& x) {
    int i[3];
    for (int a = 0; a < 3; a++) i[a] = std::clamp((int)std::floor(x[a]), 0, g.n[a] - 1);
    return g.at(i[0], i[1], i[2]);
}

// Signed distance to the mask's surface, negative inside.
std::vector<float> signed_distance(const Grid& g, const Mask& inside, double cell) {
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
int keep_pieces(const Grid& g, Mask& m, const std::vector<int64_t>& photos, double share) {
    int count, kept = 0;
    const auto lab = label(g, m, count);
    std::vector<int> has((size_t)count + 1, 0);
    for (int64_t c : photos) has[(size_t)lab[(size_t)c]]++;
    for (int k = 1; k <= count; k++) kept += has[(size_t)k] = has[(size_t)k] && has[(size_t)k] >= share * (double)photos.size();
    has[0] = 0;
    for (size_t c = 0; c < m.size(); c++) m[c] = has[(size_t)lab[c]] != 0;
    return kept;
}

// The columns along up holding any of the mask.
std::vector<uint8_t> columns(const Grid& g, const Mask& m) {
    std::vector<uint8_t> out((size_t)g.n[0] * g.n[1], 0);
    for (size_t c = 0; c < m.size(); c++) out[c / (size_t)g.n[2]] |= m[c];
    return out;
}

double cube(double x) { return x * x * x; }

}  // namespace

GridBubble build_grid_bubble(const std::vector<BubbleCamera>& cams, const std::vector<double>& points,
                             const double up_in[3], const GridBubbleParams& p,
                             std::vector<std::string>* log) {
    GridBubble out;
    const size_t nc = cams.size();
    if (nc < 2) return out;
    V3 up = unit({up_in[0], up_in[1], up_in[2]});
    if (norm(up) == 0) up = {0, 0, 1};
    const V3 e1 = unit(cross(up, std::fabs(up[0]) < 0.9 ? V3{1, 0, 0} : V3{0, 1, 0})), e2 = cross(up, e1);
    const V3 E[3] = {e1, e2, up};
    auto turned = [&](const double* x) { return V3{dot3(E[0].data(), x), dot3(E[1].data(), x), dot3(E[2].data(), x)}; };
    std::vector<V3> C(nc);
    V3 mean{0, 0, 0}, lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
    for (size_t i = 0; i < nc; i++) {
        C[i] = turned(cams[i].c);
        for (int a = 0; a < 3; a++)
            mean[a] += C[i][a] / (double)nc, lo[a] = std::min(lo[a], C[i][a]), hi[a] = std::max(hi[a], C[i][a]);
    }
    std::vector<double> v(nc);
    for (size_t i = 0; i < nc; i++) v[i] = norm(sub(C[i], mean));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(nc / 2), v.end());
    const double spread = v[nc / 2];
    if (!(spread > 0)) return out;

    // A coarse grid for the field, smooth enough to be read between its cells.
    for (int a = 0; a < 3; a++) lo[a] -= spread * (a == 2 ? 1.6 : 0.6), hi[a] += spread * (a == 2 ? 1.6 : 0.6);
    const double wide = std::max(hi[0] - lo[0], hi[1] - lo[1]) / 70;
    const double coarse = std::max(wide, std::cbrt((hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]) / 3e6));
    Grid g;
    for (int a = 0; a < 3; a++) g.n[a] = std::max(2, (int)std::ceil((hi[a] - lo[a]) / coarse));
    const size_t N = (size_t)g.size();
    auto in_cells = [&](const V3& x) { return V3{(x[0] - lo[0]) / coarse, (x[1] - lo[1]) / coarse, (x[2] - lo[2]) / coarse}; };

    // Per cell and azimuth sector, the photos whose frames hold the cell on a near
    // level sightline: as if nothing stood in the space, fading with distance.
    constexpr int kSectors = 24;
    const double steep = std::sin(p.level * kPi / 180);
    std::vector<BubbleCamera> K;
    for (size_t i = 0; i < nc; i += std::max<size_t>(1, nc / 900)) {
        BubbleCamera k = cams[i];
        for (int r = 0; r < 3; r++) {
            const V3 q = turned(cams[i].r + 3 * r);
            std::copy(q.begin(), q.end(), k.r + 3 * r);
        }
        // The cone starts a little behind the photo, so it holds the photo itself.
        for (int a = 0; a < 3; a++) k.c[a] = C[i][a] - 0.05 * spread * k.r[6 + a];
        K.push_back(k);
    }
    std::vector<float> seen(N * kSectors, 0.0f);
    spirula::parallel_for((int64_t)N, [&](int64_t a, int64_t b) {
        for (int64_t c = a; c < b; c++) {
            int i, j, l;
            g.ijk(c, i, j, l);
            const V3 x{lo[0] + (i + 0.5) * coarse, lo[1] + (j + 0.5) * coarse, lo[2] + (l + 0.5) * coarse};
            for (const auto& k : K) {
                const V3 d = sub(x, {k.c[0], k.c[1], k.c[2]});
                const double flat = d[0] * d[0] + d[1] * d[1], r2 = flat + d[2] * d[2];
                if (d[2] * d[2] >= steep * steep * r2) continue;
                double pu, pv, r;
                if (!project(k, x, pu, pv, r)) continue;
                const int s = std::clamp((int)((std::atan2(d[1], d[0]) + kPi) / (2 * kPi) * kSectors), 0, kSectors - 1);
                seen[(size_t)c * kSectors + s] += (float)((1 - d[2] * d[2] / (r2 * steep * steep)) / (1 + r / spread));
            }
        }
    }, workers(), 256);
    // Each direction's share saturates; what counts is how many there are and
    // how evenly they close around the cell.
    auto sum_at = [&](size_t c) {
        double s = 0;
        for (int k = 0; k < kSectors; k++) s += seen[c * kSectors + k];
        return s / kSectors;
    };
    for (size_t i = 0; i < nc; i++) v[i] = sum_at((size_t)cell_at(g, in_cells(C[i])));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(nc / 2), v.end());
    const double enough = std::max(p.saturate * v[nc / 2], 1e-12);
    std::vector<double> field(N);
    for (size_t c = 0; c < N; c++) {
        double s = 0, x = 0, y = 0;
        for (int k = 0; k < kSectors; k++) {
            const double d = seen[c * kSectors + k], w = d / (d + enough), a = (k + 0.5) * 2 * kPi / kSectors;
            s += w, x += w * std::cos(a), y += w * std::sin(a);
        }
        field[c] = s > 0 ? (s - std::hypot(x, y)) / kSectors : 0;
    }
    gaussian(g, field, 1.0);
    for (size_t i = 0; i < nc; i++) v[i] = sample(g, field, in_cells(C[i]));
    const auto least = (std::ptrdiff_t)(p.photos * (double)(nc - 1));
    std::nth_element(v.begin(), v.begin() + least, v.end());
    const double cutoff = v[(size_t)least];
    if (!(cutoff > 0)) return out;

    // The part above the cutoff, on finer cells.
    int first[3] = {g.n[0], g.n[1], g.n[2]}, last[3] = {-1, -1, -1};
    for (size_t c = 0; c < N; c++) {
        if (field[c] < cutoff) continue;
        int ijk[3];
        g.ijk((int64_t)c, ijk[0], ijk[1], ijk[2]);
        for (int a = 0; a < 3; a++) first[a] = std::min(first[a], ijk[a]), last[a] = std::max(last[a], ijk[a]);
    }
    if (last[0] < 0) return out;
    int longest = 0;
    for (int a = 0; a < 3; a++) {
        first[a] = std::max(first[a] - 2, 0), last[a] = std::min(last[a] + 3, g.n[a]);
        longest = std::max(longest, last[a] - first[a]);
    }
    const int finer = std::max(1, (int)std::lround(p.cells / (double)longest));
    const double cell = coarse / finer;
    Grid f;
    for (int a = 0; a < 3; a++) f.n[a] = (last[a] - first[a]) * finer, lo[a] += first[a] * coarse;
    Mask inside((size_t)f.size());
    spirula::parallel_for(f.size(), [&](int64_t a, int64_t b) {
        for (int64_t c = a; c < b; c++) {
            int i[3];
            f.ijk(c, i[0], i[1], i[2]);
            V3 x;
            for (int t = 0; t < 3; t++) x[t] = first[t] + (i[t] + 0.5) / finer;
            inside[(size_t)c] = sample(g, field, x) >= cutoff;
        }
    }, workers(), 4096);
    clear_border(f, inside);
    std::vector<int64_t> photos(nc);
    for (size_t i = 0; i < nc; i++) {
        for (int a = 0; a < 3; a++) C[i][a] = (C[i][a] - lo[a]) / cell;
        photos[i] = cell_at(f, C[i]);
    }
    keep_pieces(f, inside, photos, 0);
    // Photos at two heights rate two layers: what lies between them belongs too.
    const int nz = f.n[2];
    for (size_t c = 0; c < inside.size(); c += (size_t)nz) {
        int a = 0, b = nz - 1;
        while (a < nz && !inside[c + a]) a++;
        while (b > a && !inside[c + b]) b--;
        for (int k = a; k < b; k++) inside[c + k] = 1;
    }
    say(log, "%zu photos, spread %.3g; grid %d x %d x %d, cell %.3g", nc, spread, f.n[0], f.n[1], nz, cell);

    // Nothing below the ground, where there is one to be found.
    if (p.ground && points.size() >= 3) {
        std::vector<V3> P(points.size() / 3);
        for (size_t i = 0; i < P.size(); i++) {
            P[i] = turned(&points[3 * i]);
            for (int a = 0; a < 3; a++) P[i][a] = (P[i][a] - lo[a]) / cell;
        }
        const auto ground = find_ground(columns(f, inside), f.n[0], f.n[1], C, P);
        if (ground.empty()) say(log, "no ground found");
        else {
            say(log, "ground %.3g under the photos, %zu levels, %lld of %d tiles measured", ground.eye * cell,
                ground.levels.size(), (long long)std::count(ground.measured.begin(), ground.measured.end(), 1),
                ground.tiles * ground.tiles);
            const auto top = ground_top(ground, f.n[0], f.n[1], false);
            for (size_t c = 0; c < inside.size(); c++)
                if ((double)(c % (size_t)nz) + 0.5 < top[c / (size_t)nz] + 1) inside[c] = 0;
            keep_pieces(f, inside, photos, 0.02);
        }
    }
    int64_t cells = 0, held = 0;
    for (uint8_t c : inside) cells += c;
    for (int64_t c : photos) held += inside[(size_t)c];
    if (!cells) return out;
    say(log, "volume %.4g; photos inside %lld/%zu", (double)cells * cube(cell), (long long)held, nc);
    out.sdf = signed_distance(f, inside, cell);
    for (int a = 0; a < 3; a++) {
        out.n[a] = f.n[a], out.origin[a] = lo[a], out.up[a] = up[a];
        for (int b = 0; b < 3; b++) out.axes[a * 3 + b] = E[a][b];
    }
    out.cell = cell;
    out.ground = p.ground;
    return out;
}

BubbleDepth points_depth(const BubbleCamera& c, const std::vector<double>& pts, int long_side) {
    BubbleDepth d;
    const double k = long_side / (double)std::max({c.width, c.height, 1});
    d.w = std::max(1, (int)std::lround(c.width * k)), d.h = std::max(1, (int)std::lround(c.height * k));
    d.range.assign((size_t)d.w * d.h, INFINITY);
    double u, v, r;
    for (size_t i = 0; i + 2 < pts.size(); i += 3)
        if (project(c, {pts[i], pts[i + 1], pts[i + 2]}, u, v, r)) {
            const int x = std::min((int)(u * k), d.w - 1), y = std::min((int)(v * k), d.h - 1);
            float& s = d.range[(size_t)y * d.w + x];
            s = std::min(s, (float)r);
        }
    return d;
}

double depth_agreement(const std::vector<BubbleDepth>& a, const std::vector<BubbleDepth>& b) {
    int64_t both = 0, alike = 0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); i++) {
        if (a[i].w != b[i].w || a[i].range.size() != b[i].range.size()) continue;
        for (size_t p = 0; p < a[i].range.size(); p++) {
            const float x = a[i].range[p], y = b[i].range[p];
            if (!std::isfinite(x) || !std::isfinite(y) || !(x > 0) || !(y > 0)) continue;
            both++, alike += std::max(x, y) < 1.1f * std::min(x, y);
        }
    }
    return both < 1000 ? -1.0 : (double)alike / (double)both;
}

GridBubble refine_grid_bubble(const GridBubble& pre, const std::vector<BubbleCamera>& cams,
                              const std::vector<BubbleDepth>& depths, const std::vector<double>& points,
                              const std::vector<BubbleSplat>& splats, const GridRefineParams& p,
                              std::vector<std::string>* log) {
    const size_t nc = cams.size();
    if (pre.empty() || nc < 2 || depths.size() != nc) return pre;
    const Grid g{{pre.n[0], pre.n[1], pre.n[2]}};
    const size_t N = (size_t)g.size();
    const double cell = pre.cell;
    auto to_g = [&](const V3& x) {
        V3 r;
        for (int a = 0; a < 3; a++) r[a] = (dot3(pre.axes + 3 * a, x.data()) - pre.origin[a]) / cell;
        return r;
    };
    std::vector<V3> C(nc);
    for (size_t i = 0; i < nc; i++) C[i] = {cams[i].c[0], cams[i].c[1], cams[i].c[2]};
    double spread = 0;
    for (const auto& c : C) spread = std::max(spread, norm(sub(c, C[0])));
    const double same = 1e-6 * std::max(spread, 1e-12);
    std::vector<double> nn(nc, INFINITY);
    spirula::parallel_for((int64_t)nc, [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; i++)
            for (size_t j = 0; j < nc; j++) {
                const double d = norm(sub(C[(size_t)i], C[j]));
                if (d > same) nn[(size_t)i] = std::min(nn[(size_t)i], d);
            }
    }, workers(), 16);
    std::nth_element(nn.begin(), nn.begin() + (std::ptrdiff_t)(nc / 2), nn.end());
    const double spacing = std::isfinite(nn[nc / 2]) ? nn[nc / 2] : cell;

    // A sightline per pixel to the first surface, or out of the grid: cells crossed are
    // free, the last hit. Short ones, the surer, are also counted apart to decide alone.
    const double past = spread + 4 * cell * (g.n[0] + g.n[1] + g.n[2]);
    std::vector<std::atomic<uint32_t>> ends(N), passes(N), close_ends(N), close_passes(N);
    for (size_t c = 0; c < N; c++) ends[c] = 0, passes[c] = 0, close_ends[c] = 0, close_passes[c] = 0;
    const double close_r = p.close * spacing / cell;   // in cells
    std::atomic<int64_t> rays{0};
    spirula::parallel_for((int64_t)nc, [&](int64_t klo, int64_t khi) {
        for (int64_t k = klo; k < khi; k++) {
            const BubbleCamera& cam = cams[(size_t)k];
            const BubbleDepth& dm = depths[(size_t)k];
            if (dm.w <= 0 || dm.range.size() != (size_t)dm.w * dm.h) continue;
            const double sx = cam.width / (double)dm.w, sy = cam.height / (double)dm.h;
            const V3 ag = to_g(C[(size_t)k]);
            int64_t n = 0;
            for (int y = 0; y < dm.h; y++)
                for (int x = 0; x < dm.w; x++) {
                    const float range = dm.range[(size_t)y * dm.w + x];
                    V3 dir;
                    if (!(range > 0) || !unproject(cam, (x + 0.5) * sx, (y + 0.5) * sy, dir)) continue;
                    n++;
                    V3 end;
                    for (int t = 0; t < 3; t++) end[t] = C[(size_t)k][t] + std::min((double)range, past) * dir[t];
                    const V3 bg = to_g(end);
                    bool in = true;
                    for (int t = 0; t < 3; t++) in &= bg[t] >= 0 && bg[t] < g.n[t];
                    const V3 d = sub(bg, ag);
                    const double L = norm(d);
                    if (in) {
                        const size_t e = (size_t)g.at((int)bg[0], (int)bg[1], (int)bg[2]);
                        ends[e].fetch_add(1, std::memory_order_relaxed);
                        if (L <= close_r) close_ends[e].fetch_add(1, std::memory_order_relaxed);
                    }
                    double t0 = 0, t1 = L - 1.5;
                    for (int t = 0; t < 3 && t0 < t1; t++) {
                        if (std::fabs(d[t]) < 1e-12) {
                            if (ag[t] < 0 || ag[t] >= g.n[t]) t1 = -1;
                            continue;
                        }
                        double s0 = (0 - ag[t]) / d[t] * L, s1 = (g.n[t] - ag[t]) / d[t] * L;
                        if (s0 > s1) std::swap(s0, s1);
                        t0 = std::max(t0, s0), t1 = std::min(t1, s1);
                    }
                    int64_t last = -1;
                    for (double s = std::ceil(t0 / 0.5) * 0.5; s < t1; s += 0.5) {
                        int ijk[3];
                        bool ok = true;
                        for (int t = 0; t < 3; t++) {
                            ijk[t] = (int)std::floor(ag[t] + d[t] * s / L);
                            ok &= ijk[t] >= 0 && ijk[t] < g.n[t];
                        }
                        if (!ok) continue;
                        const int64_t c = g.at(ijk[0], ijk[1], ijk[2]);
                        if (c != last) {
                            passes[(size_t)c].fetch_add(1, std::memory_order_relaxed);
                            if (s <= close_r) close_passes[(size_t)c].fetch_add(1, std::memory_order_relaxed);
                        }
                        last = c;
                    }
                }
            rays += n;
        }
    }, workers());
    say(log, "refine: %lld sightlines from %zu photos, spacing %.3g", (long long)rays.load(), nc, spacing);

    Mask dense(N, 0), S(N);
    for (size_t c = 0; c < N; c++) {
        double e = ends[c], s = passes[c];
        if (close_ends[c] + close_passes[c] >= p.close_count) e = close_ends[c], s = close_passes[c];
        dense[c] = e >= p.seen && e > p.solid * (e + s);
        S[c] = pre.sdf[c] < 0;
    }
    // A fountain's jet is dense too, but in faint splats: what is solid trains to
    // opaque ones. The eye may pass through it.
    if (!splats.empty()) {
        std::vector<double> all(N, 0), firm(N, 0);
        for (const auto& s : splats) {
            const V3 x = to_g({s.x[0], s.x[1], s.x[2]});
            bool in = s.size < 8 * cell;
            for (int a = 0; a < 3; a++) in &= x[a] >= 0 && x[a] < g.n[a];
            if (!in) continue;
            const size_t c = (size_t)cell_at(g, x);
            all[c] += s.area / (cell * cell);
            if (s.opacity > 0.5) firm[c] += s.area / (cell * cell);
        }
        gaussian(g, all, 1), gaussian(g, firm, 1);
        int64_t faint = 0;
        for (size_t c = 0; c < N; c++)
            if (dense[c] && all[c] > 0.01 && firm[c] < p.spray * all[c]) dense[c] = 0, faint++;
        say(log, "refine: %lld dense cells of faint splats left open", (long long)faint);
    }
    std::vector<V3> Cg(nc);
    std::vector<int64_t> photos(nc);
    Mask stood(N, 0);
    for (size_t i = 0; i < nc; i++) Cg[i] = to_g(C[i]), photos[i] = cell_at(g, Cg[i]), stood[(size_t)photos[i]] = 1;
    const auto to_photo = sq_dist_to(g, stood);

    // The ground stops the Bubble whether or not it is dense: from above, paving
    // often is not. The start's own floor, from points alone, gives way to it.
    const int nz = g.n[2];
    std::vector<double> top((size_t)g.n[0] * g.n[1], -INFINITY);
    const V3 up = unit({pre.up[0], pre.up[1], pre.up[2]});
    if (p.ground && !points.empty() && !splats.empty() && dot3(pre.axes + 6, up.data()) > 0.999) {
        std::vector<V3> P(points.size() / 3);
        for (size_t i = 0; i < P.size(); i++) P[i] = to_g({points[3 * i], points[3 * i + 1], points[3 * i + 2]});
        std::vector<GroundSplat> M(splats.size());
        for (size_t i = 0; i < M.size(); i++)
            M[i] = {to_g({splats[i].x[0], splats[i].x[1], splats[i].x[2]}), splats[i].area / (cell * cell), splats[i].size / cell};
        const auto ground = find_ground(columns(g, S), g.n[0], g.n[1], Cg, P, &M);
        if (ground.empty()) say(log, "refine: no ground found");
        else {
            say(log, "refine: ground %.3g under the photos, %zu levels, %lld of %d tiles measured", ground.eye * cell,
                ground.levels.size(), (long long)std::count(ground.measured.begin(), ground.measured.end(), 1),
                ground.tiles * ground.tiles);
            top = ground_top(ground, g.n[0], g.n[1], true);
            // The start curves up away from its middle: down again to the ground, measured
            // or carried on, from no higher than the photos are. What is not open and seen
            // on the way stays out below.
            const auto level = ground_top(ground, g.n[0], g.n[1], false);
            for (size_t q = 0; q < top.size(); q++) {
                top[q] += 1;
                int k = 0;
                while (k < nz && !S[q * nz + k]) k++;
                if (k < nz && k - level[q] < std::max(ground.eye, 3.0))
                    while (--k > 0 && k - 0.5 >= level[q]) S[q * nz + k] = 1;
            }
        }
    }

    // Elsewhere it ends where the start did, smoothed, with room about each photo,
    // and only where most of the open space around is seen.
    std::vector<double> open(N), seen(N), limit(N);
    for (size_t c = 0; c < N; c++) {
        open[c] = !dense[c] && (double)(c % (size_t)nz) + 0.5 >= top[c / (size_t)nz];
        seen[c] = open[c] > 0 && passes[c] >= p.seen;
        limit[c] = S[c] || to_photo[c] <= 16;
    }
    Mask inside(N), closed(N);
    {
        std::vector<double> about = open;
        gaussian(g, about, 3), gaussian(g, seen, 3), gaussian(g, limit, 2);
        for (size_t c = 0; c < N; c++) {
            inside[c] = open[c] > 0 && (limit[c] > 0.5 || to_photo[c] <= 9) &&
                        (seen[c] > 0.5 * about[c] || to_photo[c] <= 4);
            closed[c] = !inside[c];
        }
    }
    // Room for the eye: spaces a ball fits in, and of those only the ones the
    // photos were taken in.
    {
        const auto room = sq_dist_to(g, closed);
        Mask core(N), apart(N);
        for (size_t c = 0; c < N; c++) core[c] = room[c] > p.room * p.room;
        int count;
        const auto lab = label(g, core, count);
        std::vector<std::atomic<int>> has((size_t)count + 1);
        for (auto& h : has) h = 0;
        spirula::parallel_for((int64_t)nc, [&](int64_t a, int64_t b) {
            for (int64_t q = a; q < b; q++) {
                int64_t best = std::numeric_limits<int64_t>::max();
                int piece = 0, at[3];
                g.ijk(photos[(size_t)q], at[0], at[1], at[2]);
                for (size_t c = 0; c < N; c++) {
                    if (!lab[c]) continue;
                    int i, j, k;
                    g.ijk((int64_t)c, i, j, k);
                    const int64_t di = i - at[0], dj = j - at[1], dk = k - at[2], d = di * di + dj * dj + dk * dk;
                    if (d < best) best = d, piece = lab[c];
                }
                has[(size_t)piece]++;
            }
        }, workers(), 1);
        int kept = 0;
        for (int k = 1; k <= count; k++) kept += has[(size_t)k] > 0 && has[(size_t)k] >= 0.02 * (double)nc;
        for (size_t c = 0; c < N; c++) apart[c] = lab[c] && has[(size_t)lab[c]] > 0 && has[(size_t)lab[c]] >= 0.02 * (double)nc;
        const auto to_core = sq_dist_to(g, apart);
        const double back = (p.room + 0.5) * (p.room + 0.5);
        for (size_t c = 0; c < N; c++) inside[c] &= to_core[c] <= back;
        say(log, "refine: %d of %d spaces hold photos", kept, count);
    }
    clear_border(g, inside);
    GridBubble out = pre;
    out.step = 0;
    out.sdf = signed_distance(g, inside, cell);
    int64_t vol = 0, was = 0, held = 0;
    for (size_t c = 0; c < N; c++) vol += inside[c], was += pre.sdf[c] < 0;
    if (!vol) return pre;
    for (int64_t c : photos) held += inside[(size_t)c];
    say(log, "refine: dense %.2f%%, volume %.4g, was %.4g; photos inside %lld/%zu",
        100.0 * (double)std::count(dense.begin(), dense.end(), 1) / (double)N, (double)vol * cube(cell),
        (double)was * cube(cell), (long long)held, nc);
    return out;
}

std::vector<BubbleCamera> bubble_cameras(const ::ParsedDataset& ds) {
    std::vector<BubbleCamera> out((size_t)ds.num_cameras);
    for (int64_t i = 0; i < ds.num_cameras; i++) {
        const float* m = &ds.c2w[(size_t)i * 12];
        BubbleCamera& c = out[(size_t)i];
        // c2w columns are right, up, back (OpenGL); the rows wanted are right, down, forward.
        for (int a = 0; a < 3; a++) {
            c.c[a] = m[a * 4 + 3] + ds.center[(size_t)a];
            c.r[a] = m[a * 4 + 0];
            c.r[3 + a] = -m[a * 4 + 1];
            c.r[6 + a] = -m[a * 4 + 2];
        }
        const float* k = &ds.intrins[(size_t)i * 4];
        c.fx = k[0], c.fy = k[1], c.cx = k[2], c.cy = k[3];
        c.width = ds.widths[(size_t)i], c.height = ds.heights[(size_t)i];
        c.model = i < (int64_t)ds.camera_models.size() ? ds.camera_models[(size_t)i] : 0;
    }
    return out;
}

std::vector<double> bubble_points(const ::ParsedDataset& ds) {
    std::vector<double> out(ds.points.xyz.size());
    for (size_t i = 0; i < out.size(); i++) out[i] = ds.points.xyz[i] + ds.center[i % 3];
    return out;
}

std::string grid_bubble_bin(const GridBubble& g) {
    const double step = g.cell / 16;
    std::ostringstream h;
    h.precision(17);
    auto vec = [&](const double* v) { h << "[" << v[0] << ", " << v[1] << ", " << v[2] << "]"; };
    h << "{\"format\": \"spirula-bubble-grid\", \"version\": 1, \"shape\": [" << g.n[0] << ", " << g.n[1]
      << ", " << g.n[2] << "], \"origin\": ";
    vec(g.origin);
    h << ", \"axes\": [";
    for (int a = 0; a < 3; a++) {
        if (a) h << ", ";
        vec(g.axes + 3 * a);
    }
    h << "], \"cell\": " << g.cell << ", \"step\": " << step << ", \"up\": ";
    vec(g.up);
    if (g.ground) h << ", \"ground\": " << (*g.ground ? "true" : "false");
    h << "}\n";
    std::string s = h.str();
    s.reserve(s.size() + g.sdf.size());
    for (float v : g.sdf) s.push_back((char)(int8_t)std::clamp((int)std::lround(v / step), -127, 127));
    return s;
}

bool write_grid_bubble(const std::filesystem::path& path, const GridBubble& g) {
    if (g.empty()) return false;
    const std::string s = grid_bubble_bin(g);
    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f.write(s.data(), (std::streamsize)s.size())) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    return !ec;
}

GridBubble read_grid_bubble(const std::filesystem::path& path) {
    GridBubble g;
    std::ifstream f(path, std::ios::binary);
    std::string line;
    if (!f || !std::getline(f, line)) return g;
    JsonValue h;
    try {
        h = json_parse(line);
    } catch (const std::exception&) {
        return g;
    }
    const JsonValue* fmt = h.find("format");
    if (!fmt || fmt->as_string() != "spirula-bubble-grid") return g;
    auto vec = [](const JsonValue* v, double* out) {
        if (!v || !v->is_array() || v->arr.size() != 3) return false;
        for (int a = 0; a < 3; a++) out[a] = v->arr[(size_t)a].as_double(NAN);
        return std::isfinite(out[0] + out[1] + out[2]);
    };
    double shape[3];
    const JsonValue* axes = h.find("axes");
    if (!vec(h.find("shape"), shape) || !vec(h.find("origin"), g.origin) || !axes ||
        !axes->is_array() || axes->arr.size() != 3)
        return g;
    for (int a = 0; a < 3; a++)
        if (!vec(&axes->arr[(size_t)a], g.axes + 3 * a)) return g;
    if (!vec(h.find("up"), g.up)) g.up[0] = 0, g.up[1] = 0, g.up[2] = 1;
    if (const JsonValue* v = h.find("ground")) g.ground = v->as_bool(true);
    g.cell = h.get_double("cell", 0.0);
    const double step = g.step = h.get_double("step", 0.0);
    size_t n = 1;
    for (int a = 0; a < 3; a++) {
        if (!(shape[a] >= 2 && shape[a] < 1e5)) return g;
        g.n[a] = (int)shape[a];
        n *= (size_t)g.n[a];
    }
    if (!(g.cell > 0) || !(step > 0)) return g;
    std::vector<int8_t> q(n);
    if (!f.read(reinterpret_cast<char*>(q.data()), (std::streamsize)n)) return g;
    g.sdf.resize(n);
    for (size_t c = 0; c < n; c++) g.sdf[c] = (float)(q[c] * step);
    return g;
}

double grid_distance(const GridBubble& g, const double x[3]) {
    double beyond = 0, f[3];
    int i0[3];
    for (int a = 0; a < 3; a++) {
        const double t = (dot3(g.axes + 3 * a, x) - g.origin[a]) / g.cell - 0.5;
        const double c = std::clamp(t, 0.0, (double)(g.n[a] - 1));
        beyond += (t - c) * (t - c);
        i0[a] = std::min((int)std::floor(c), g.n[a] - 2);
        f[a] = c - i0[a];
    }
    double d = 0;
    for (int c = 0; c < 8; c++) {
        const int o[3] = {c >> 2 & 1, c >> 1 & 1, c & 1};
        double w = 1;
        for (int a = 0; a < 3; a++) w *= o[a] ? f[a] : 1 - f[a];
        if (w > 0)
            d += w * g.sdf[((size_t)(i0[0] + o[0]) * g.n[1] + (size_t)(i0[1] + o[1])) * g.n[2] + (size_t)(i0[2] + o[2])];
    }
    return d + std::sqrt(beyond) * g.cell;
}

bool keep_in_grid(const GridBubble& g, double x[3]) {
    if (g.empty()) return false;
    double d = grid_distance(g, x);
    if (d <= 0) return false;
    // Down the gradient (central differences half a cell apart) onto the boundary.
    for (int it = 0; it < 4 && d > 0; it++) {
        const double h = 0.5 * g.cell;
        double grad[3], n = 0;
        for (int a = 0; a < 3; a++) {
            double p[3] = {x[0], x[1], x[2]}, m[3] = {x[0], x[1], x[2]};
            p[a] += h, m[a] -= h;
            grad[a] = (grid_distance(g, p) - grid_distance(g, m)) / (2 * h);
            n += grad[a] * grad[a];
        }
        n = std::sqrt(n);
        if (n < 1e-9) break;
        for (int a = 0; a < 3; a++) x[a] -= grad[a] / n * (d + 1e-3 * g.cell);
        d = grid_distance(g, x);
    }
    if (d <= 0) return true;
    // Where the stored distance has run out and is flat: the nearest inside cell's centre.
    double gi[3], best = INFINITY;
    for (int a = 0; a < 3; a++) gi[a] = (dot3(g.axes + 3 * a, x) - g.origin[a]) / g.cell - 0.5;
    int c[3] = {-1, -1, -1};
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++) {
                if (g.sdf[((size_t)i * g.n[1] + j) * g.n[2] + k] >= 0) continue;
                const double e = (i - gi[0]) * (i - gi[0]) + (j - gi[1]) * (j - gi[1]) + (k - gi[2]) * (k - gi[2]);
                if (e < best) best = e, c[0] = i, c[1] = j, c[2] = k;
            }
    if (c[0] < 0) return true;
    for (int t = 0; t < 3; t++) {
        x[t] = 0;
        for (int a = 0; a < 3; a++) x[t] += g.axes[3 * a + t] * (g.origin[a] + (c[a] + 0.5) * g.cell);
    }
    return true;
}

bool sweep_in_grid(const GridBubble& g, const double from[3], double x[3]) {
    if (g.empty()) return false;
    double a[3] = {from[0], from[1], from[2]}, b[3] = {x[0], x[1], x[2]};
    auto gap = [](const double* p, const double* q) {
        return std::sqrt((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]));
    };
    if (grid_distance(g, a) > 0) return keep_in_grid(g, x);
    for (int pass = 0; pass < 2; pass++) {
        const int n = std::clamp((int)std::ceil(gap(a, b) / (0.5 * g.cell)), 1, 4000);
        double last[3] = {a[0], a[1], a[2]}, out[3];
        bool hit = false;
        for (int s = 1; s <= n && !hit; s++) {
            double q[3];
            for (int k = 0; k < 3; k++) q[k] = a[k] + (b[k] - a[k]) * s / n;
            if (grid_distance(g, q) > 0) hit = true, std::copy(q, q + 3, out);
            else std::copy(q, q + 3, last);
        }
        if (!hit) {
            std::copy(b, b + 3, x);
            return pass > 0;
        }
        // The rest of the move, less its part into the boundary, from the last point inside.
        const double h = 0.5 * g.cell;
        double nrm[3], len = 0, into = 0;
        for (int k = 0; k < 3; k++) {
            double p[3] = {out[0], out[1], out[2]}, m[3] = {out[0], out[1], out[2]};
            p[k] += h, m[k] -= h;
            nrm[k] = grid_distance(g, p) - grid_distance(g, m);
            len += nrm[k] * nrm[k];
        }
        len = std::sqrt(len);
        double rest[3];
        for (int k = 0; k < 3; k++) rest[k] = b[k] - last[k], into += len > 0 ? rest[k] * nrm[k] / len : 0;
        std::copy(last, last + 3, a);
        for (int k = 0; k < 3; k++) b[k] = last[k] + rest[k] - (len > 0 && into > 0 ? into * nrm[k] / len : rest[k]);
        if (pass == 1) std::copy(last, last + 3, x);
    }
    return true;
}

bool brake_in_grid(const GridBubble& g, const double from[3], double x[3], double dt) {
    if (g.empty() || !(dt > 0)) return false;
    const double m[3] = {x[0] - from[0], x[1] - from[1], x[2] - from[2]};
    const double len = std::sqrt(dot3(m, m));
    if (len < 1e-12 || grid_distance(g, from) > 0) return false;
    const double ahead = std::clamp(len / dt * 0.4, 3 * g.cell, 80 * g.cell), h = 0.5 * g.cell;
    double s0 = 0, d0 = grid_distance(g, from), clear = -1, hit[3] = {};
    for (double s = h; s <= ahead + 1e-9 && clear < 0; s += h) {
        double q[3];
        for (int k = 0; k < 3; k++) q[k] = from[k] + m[k] / len * s;
        const double d = grid_distance(g, q);
        if (d > 0) clear = s0 + (s - s0) * -d0 / (d - d0), std::copy(q, q + 3, hit);
        s0 = s, d0 = d;
    }
    if (clear < 0) return false;
    double nrm[3];
    for (int k = 0; k < 3; k++) {
        double p[3] = {hit[0], hit[1], hit[2]}, q[3] = {hit[0], hit[1], hit[2]};
        p[k] += h, q[k] -= h;
        nrm[k] = grid_distance(g, p) - grid_distance(g, q);
    }
    const double n = std::sqrt(dot3(nrm, nrm));
    const double into = n > 0 ? dot3(m, nrm) / n : 0;
    if (into <= 0) return false;
    const double keep = std::max(0.05, clear / ahead);
    for (int k = 0; k < 3; k++) x[k] -= (1 - keep) * into * nrm[k] / n;
    return true;
}

bool grid_center(const GridBubble& g, double c[3]) {
    double s[3] = {0, 0, 0};
    int64_t cnt = 0;
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int k = 0; k < g.n[2]; k++)
                if (g.sdf[((size_t)i * g.n[1] + j) * g.n[2] + k] < 0) s[0] += i, s[1] += j, s[2] += k, cnt++;
    if (!cnt) return false;
    double gc[3];
    for (int a = 0; a < 3; a++) gc[a] = g.origin[a] + (s[a] / (double)cnt + 0.5) * g.cell;
    for (int a = 0; a < 3; a++) c[a] = g.axes[a] * gc[0] + g.axes[3 + a] * gc[1] + g.axes[6 + a] * gc[2];
    return true;
}

}  // namespace dsparse
