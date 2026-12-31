// The grid Bubble (data/GridBubble.h): the start from the photos' view cones,
// and its fit to the sightlines, splats and ground of the trained model.

#include "data/GridBubble.h"

#include "core/Parallel.h"
#include "data/BubbleFit.h"
#include "data/DatasetParser.h"
#include "data/GridCells.h"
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
using namespace cells;
namespace {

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

// The columns along up holding any of the mask.
std::vector<uint8_t> columns(const Grid& g, const Mask& m) {
    std::vector<uint8_t> out((size_t)g.n[0] * g.n[1], 0);
    for (size_t c = 0; c < m.size(); c++) out[c / (size_t)g.n[2]] |= m[c];
    return out;
}

// The photos' box in grid axes, 0.6 of their spread wider at the sides and 1.6 above and
// below; their spread is the median distance from their mean, 0 when they share a place.
double photo_box(const std::vector<V3>& C, V3& lo, V3& hi) {
    V3 mean{0, 0, 0};
    lo = {INFINITY, INFINITY, INFINITY}, hi = {-INFINITY, -INFINITY, -INFINITY};
    for (const V3& c : C)
        for (int a = 0; a < 3; a++)
            mean[a] += c[a] / (double)C.size(), lo[a] = std::min(lo[a], c[a]), hi[a] = std::max(hi[a], c[a]);
    std::vector<double> v;
    for (const V3& c : C) v.push_back(norm(sub(c, mean)));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
    const double spread = v[v.size() / 2];
    for (int a = 0; a < 3; a++) lo[a] -= spread * (a == 2 ? 1.6 : 0.6), hi[a] += spread * (a == 2 ? 1.6 : 0.6);
    return spread;
}

// `pre` on cells as fine as the photos' own box asks for, up to 9 million: a valid
// volume reaching far past the photos has coarse ones. Down to that box's bottom, for
// the ground to be in it.
GridBubble on_fit_cells(const GridBubble& pre, const std::vector<BubbleCamera>& cams) {
    std::vector<V3> C;
    for (const auto& c : cams) C.push_back({dot3(pre.axes, c.c), dot3(pre.axes + 3, c.c), dot3(pre.axes + 6, c.c)});
    V3 lo, hi;
    photo_box(C, lo, hi);
    const double wanted = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}) / GridBubbleParams{}.cells;
    const int below = std::max(0, (int)std::ceil((pre.origin[2] - lo[2]) / pre.cell));
    const double least = pre.cell * std::cbrt((double)pre.n[0] * pre.n[1] * (pre.n[2] + below) / 9e6);
    GridBubble out = pre;
    out.cell = std::max(wanted, least), out.step = 0;
    const bool same = !(out.cell < 0.8 * pre.cell);
    if (same && !below) return pre;
    if (same) out.cell = pre.cell;
    out.origin[2] -= below * pre.cell;
    for (int a = 0; a < 3; a++) out.n[a] = (int)std::ceil((pre.n[a] + (a == 2 ? below : 0)) * pre.cell / out.cell - 1e-6);
    const Grid g{{pre.n[0], pre.n[1], pre.n[2]}}, f{{out.n[0], out.n[1], out.n[2]}};
    const std::vector<double> was(pre.sdf.begin(), pre.sdf.end());
    Mask in((size_t)f.size());
    spirula::parallel_for(f.size(), [&](int64_t a, int64_t b) {
        for (int64_t c = a; c < b; c++) {
            int i[3];
            f.ijk(c, i[0], i[1], i[2]);
            V3 x;
            for (int t = 0; t < 3; t++) x[t] = (i[t] + 0.5) * out.cell / pre.cell;
            x[2] -= below;
            in[(size_t)c] = x[2] > 0 && sample(g, was, x) < 0;
        }
    }, workers(), 4096);
    clear_border(f, in);
    out.sdf = signed_distance(f, in, out.cell);
    return out;
}

// Leaves out layers at the bottom more than 8 under the lowest cell inside.
void drop_empty_layers(GridBubble& b) {
    const int nz = b.n[2];
    int low = nz;
    for (size_t c = 0; c < b.sdf.size(); c++)
        if (b.sdf[c] < 0) low = std::min(low, (int)(c % (size_t)nz));
    const int cut = low < nz ? std::max(0, low - 8) : 0;
    if (!cut) return;
    std::vector<float> kept;
    for (size_t c = 0; c < b.sdf.size(); c++)
        if ((int)(c % (size_t)nz) >= cut) kept.push_back(b.sdf[c]);
    b.sdf = std::move(kept), b.n[2] -= cut, b.origin[2] += cut * b.cell;
}

// How well the photos see each cell of a box, as if nothing stood in it.
struct Field {
    Grid g;
    double cell = 0, cutoff = 0;   // the least rating that counts
    std::vector<double> rated;
};

Field rate_space(const std::vector<BubbleCamera>& cams, const std::vector<V3>& C, const V3 (&E)[3], double spread,
                 const V3& lo, const V3& hi, const GridBubbleParams& p) {
    // A coarse grid for the field, smooth enough to be read between its cells.
    const double wide = std::max(hi[0] - lo[0], hi[1] - lo[1]) / 70;
    const double coarse = std::max(wide, std::cbrt((hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]) / 3e6));
    Field out;
    Grid& g = out.g;
    for (int a = 0; a < 3; a++) g.n[a] = std::max(2, (int)std::ceil((hi[a] - lo[a]) / coarse));
    const size_t nc = cams.size(), N = (size_t)g.size();
    out.cell = coarse;
    auto turned = [&](const double* x) { return V3{dot3(E[0].data(), x), dot3(E[1].data(), x), dot3(E[2].data(), x)}; };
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
    std::vector<double> v(nc);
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
    std::vector<double>& field = out.rated;
    field.resize(N);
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
    out.cutoff = v[(size_t)least];
    return out;
}

constexpr int kGrow = 8;

// Moves out the sides of the box that cut the part above the cutoff; false when none do.
bool grow_to_hold(const Field& f, double spread, V3& lo, V3& hi) {
    bool low[3] = {}, high[3] = {}, any = false;
    for (int64_t c = 0; c < f.g.size(); c++) {
        if (f.rated[(size_t)c] < f.cutoff) continue;
        int at[3];
        f.g.ijk(c, at[0], at[1], at[2]);
        for (int a = 0; a < 3; a++) low[a] |= at[a] < 2, high[a] |= at[a] >= f.g.n[a] - 2;
    }
    for (int a = 0; a < 3; a++) {
        const double by = std::max(0.5 * spread, 0.15 * (hi[a] - lo[a]));
        if (low[a]) lo[a] -= by, any = true;
        if (high[a]) hi[a] += by, any = true;
    }
    return any;
}

double cube(double x) { return x * x * x; }

}  // namespace

GridBubble build_grid_bubble(const std::vector<BubbleCamera>& cams, const double up_in[3],
                             const GridBubbleParams& p, std::vector<std::string>* log) {
    GridBubble out;
    const size_t nc = cams.size();
    if (nc < 2) return out;
    V3 up = unit({up_in[0], up_in[1], up_in[2]});
    if (norm(up) == 0) up = {0, 0, 1};
    const V3 e1 = unit(cross(up, std::fabs(up[0]) < 0.9 ? V3{1, 0, 0} : V3{0, 1, 0})), e2 = cross(up, e1);
    const V3 E[3] = {e1, e2, up};
    auto turned = [&](const double* x) { return V3{dot3(E[0].data(), x), dot3(E[1].data(), x), dot3(E[2].data(), x)}; };
    std::vector<V3> C(nc);
    for (size_t i = 0; i < nc; i++) C[i] = turned(cams[i].c);
    V3 lo, hi;
    const double spread = photo_box(C, lo, hi);
    if (!(spread > 0)) return out;

    Field f0;
    for (int round = 0;; round++) {
        f0 = rate_space(cams, C, E, spread, lo, hi, p);
        if (!(f0.cutoff > 0)) return out;
        if (round == kGrow || !grow_to_hold(f0, spread, lo, hi)) break;
    }
    const Grid& g = f0.g;
    const std::vector<double>& field = f0.rated;
    const double cutoff = f0.cutoff, coarse = f0.cell;
    const size_t N = (size_t)g.size();

    // The part above the cutoff, on finer cells.
    int first[3] = {g.n[0], g.n[1], g.n[2]}, last[3] = {-1, -1, -1};
    for (size_t c = 0; c < N; c++) {
        if (field[c] < cutoff) continue;
        int ijk[3];
        g.ijk((int64_t)c, ijk[0], ijk[1], ijk[2]);
        for (int a = 0; a < 3; a++) first[a] = std::min(first[a], ijk[a]), last[a] = std::max(last[a], ijk[a]);
    }
    if (last[0] < 0) return out;
    // The photos the cutoff left out are taken in below.
    for (const V3& x : C)
        for (int a = 0; a < 3; a++) {
            const int at = std::clamp((int)std::floor((x[a] - lo[a]) / coarse), 0, g.n[a] - 1);
            first[a] = std::min(first[a], at), last[a] = std::max(last[a], at);
        }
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
    inside = enclose(f, inside, inside, C);
    keep_pieces(f, inside, photos, 0);
    say(log, "%zu photos, spread %.3g; grid %d x %d x %d, cell %.3g", nc, spread, f.n[0], f.n[1], nz, cell);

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
    out.ground = false;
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

GridBubble refine_grid_bubble(const GridBubble& whole, const std::vector<BubbleCamera>& cams,
                              const std::vector<BubbleDepth>& depths, const std::vector<double>& points,
                              const std::vector<BubbleSplat>& splats, const GridRefineParams& p,
                              std::vector<std::string>* log, GridBubble* start) {
    const size_t nc = cams.size();
    if (whole.empty() || nc < 2 || depths.size() != nc) return whole;
    const GridBubble pre = on_fit_cells(whole, cams);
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
    std::vector<std::atomic<uint32_t>> ends(N), passes(N), close_ends(N), close_passes(N), behind(N), shut(N);
    for (auto* a : {&ends, &passes, &close_ends, &close_passes, &behind, &shut})
        for (auto& c : *a) c = 0;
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
                    // The stretch in the grid, then its cells: open up to the surface, hidden
                    // past it.
                    double t0 = 0, t1 = INFINITY;
                    for (int t = 0; t < 3 && t0 < t1; t++) {
                        if (std::fabs(d[t]) < 1e-12) {
                            if (ag[t] < 0 || ag[t] >= g.n[t]) t1 = -1;
                            continue;
                        }
                        double s0 = (0 - ag[t]) / d[t] * L, s1 = (g.n[t] - ag[t]) / d[t] * L;
                        if (s0 > s1) std::swap(s0, s1);
                        t0 = std::max(t0, s0), t1 = std::min(t1, s1);
                    }
                    const bool ended = std::isfinite(range);
                    auto cross_cells = [&](double from, double to, auto&& f) {
                        int64_t last = -1;
                        for (double s = std::ceil(from / 0.5) * 0.5; s < to; s += 0.5) {
                            int ijk[3];
                            bool ok = true;
                            for (int t = 0; t < 3; t++) {
                                ijk[t] = (int)std::floor(ag[t] + d[t] * s / L);
                                ok &= ijk[t] >= 0 && ijk[t] < g.n[t];
                            }
                            if (!ok) continue;
                            const int64_t c = g.at(ijk[0], ijk[1], ijk[2]);
                            if (c != last) f((size_t)c, s);
                            last = c;
                        }
                    };
                    cross_cells(t0, std::min(t1, L - 1.5), [&](size_t c, double s) {
                        passes[c].fetch_add(1, std::memory_order_relaxed);
                        if (s <= close_r) close_passes[c].fetch_add(1, std::memory_order_relaxed);
                        if (ended) shut[c].fetch_add(1, std::memory_order_relaxed);
                    });
                    if (ended)
                        cross_cells(std::max(t0, L + 1.5), t1,
                                    [&](size_t c, double) { behind[c].fetch_add(1, std::memory_order_relaxed); });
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
    for (size_t i = 0; i < nc; i++) Cg[i] = to_g(C[i]), photos[i] = cell_at(g, Cg[i]);

    // The ground stops the Bubble whether or not it is dense: from above, paving
    // often is not.
    const int nz = g.n[2];
    std::vector<double> top((size_t)g.n[0] * g.n[1], -INFINITY);
    const V3 up = unit({pre.up[0], pre.up[1], pre.up[2]});
    if (p.ground && !points.empty() && dot3(pre.axes + 6, up.data()) > 0.999) {
        std::vector<V3> P(points.size() / 3);
        for (size_t i = 0; i < P.size(); i++) P[i] = to_g({points[3 * i], points[3 * i + 1], points[3 * i + 2]});
        std::vector<GroundSplat> M(splats.size());
        for (size_t i = 0; i < M.size(); i++)
            M[i] = {to_g({splats[i].x[0], splats[i].x[1], splats[i].x[2]}), splats[i].area / (cell * cell), splats[i].size / cell};
        const auto ground = find_ground(columns(g, S), g.n[0], g.n[1], Cg, P, M.empty() ? nullptr : &M);
        if (ground.empty()) say(log, "refine: no ground found");
        else {
            say(log, "refine: ground %.3g under the photos, %zu levels, %lld of %d tiles measured", ground.eye * cell,
                ground.levels.size(), (long long)std::count(ground.measured.begin(), ground.measured.end(), 1),
                ground.tiles * ground.tiles);
            top = ground_top(ground, g.n[0], g.n[1], true);
            // The first one, cut at the ground, or where it curves up carried down to it, measured
            // or carried on, from no higher than the photos are. What is not open and seen
            // on the way stays out below.
            const auto level = ground_top(ground, g.n[0], g.n[1], false);
            for (size_t q = 0; q < top.size(); q++) {
                top[q] += 1;
                for (int k = 0; k < nz && k + 0.5 < level[q] + 1; k++) S[q * nz + k] = 0;
                int k = 0;
                while (k < nz && !S[q * nz + k]) k++;
                if (k < nz && k - level[q] < std::max(ground.eye, 3.0))
                    while (--k > 0 && k - 0.5 >= level[q]) S[q * nz + k] = 1;
            }
        }
    }

    SightCounts counts;
    counts.g = g;
    auto taken = [](const std::vector<std::atomic<uint32_t>>& a) { return std::vector<uint32_t>(a.begin(), a.end()); };
    counts.passes = taken(passes), counts.ends = taken(ends), counts.behind = taken(behind), counts.shut = taken(shut);
    counts.dense = dense, counts.start = S, counts.top = top, counts.photos = Cg;
    counts.points.assign(N, 0);
    for (size_t i = 0; i + 2 < points.size(); i += 3) {
        const V3 x = to_g({points[i], points[i + 1], points[i + 2]});
        bool in = true;
        for (int a = 0; a < 3; a++) in &= x[a] >= 0 && x[a] < g.n[a];
        if (in) counts.points[(size_t)cell_at(g, x)]++;
    }
    const CellFit fit = fit_cells(counts, p.kind);
    say(log, "refine: walls about %.0f%% of the horizon, taken as %s; %d panels, %d walls, %d poles", 100 * fit.walled,
        fit.indoor ? "indoors" : "outdoors", fit.panels, fit.walls, fit.poles);
    GridBubble out = pre;
    out.step = 0, out.ground = p.ground;
    for (size_t c = 0; c < N; c++) out.sdf[c] = (float)(fit.sdf[c] * cell);
    if (start) {
        *start = pre;
        start->step = 0;
        start->sdf = signed_distance(g, fit.start, cell);
    }
    int64_t vol = 0, was = 0, held = 0;
    for (size_t c = 0; c < N; c++) vol += fit.sdf[c] < 0, was += pre.sdf[c] < 0;
    if (!vol) return whole;
    for (int64_t c : photos) held += fit.sdf[(size_t)c] < 0;
    say(log, "refine: dense %.2f%%, volume %.4g, was %.4g; photos inside %lld/%zu",
        100.0 * (double)std::count(dense.begin(), dense.end(), 1) / (double)N, (double)vol * cube(cell),
        (double)was * cube(cell), (long long)held, nc);
    drop_empty_layers(out);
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

std::array<double, 3> bubble_up(const ::ParsedDataset& ds) {
    std::array<double, 3> up{};
    for (size_t k = 0; k < 3; k++)
        for (size_t r = 0; r < 3; r++) up[k] += ds.raw_to_file[r * 4 + k] * ds.normalized_rotation[6 + r];
    return up;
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
