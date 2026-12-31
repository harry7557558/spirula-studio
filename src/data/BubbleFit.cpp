// The Bubble's fit in cells (data/BubbleFit.h): what is solid from the sightlines,
// panels, crowns and poles, then the space the photos stand in, clear of all that.

#include "data/BubbleFit.h"

#include "data/BubblePanels.h"

#include <algorithm>
#include <cmath>

namespace dsparse {
using namespace cells;
namespace {

constexpr double kWalled = 0.5;    // indoors when walls hide this much of the horizon
constexpr double kClear = 1.5;     // kept from solid cells
constexpr double kPole = 2.0;      // and from the centre line of a pole a cell thick
constexpr int kDraws = 7;          // of the panel search: its walls shift by a cell
constexpr int kNone = 1 << 20;

Mask inverse(const Mask& m) {
    Mask out(m.size());
    for (size_t c = 0; c < m.size(); c++) out[c] = !m[c];
    return out;
}

// Every photo inside: a ball of 4 cells about each, joined to the start, and the
// bays between them closed; past a wall, which cut `was` there, 2 cells of it.
Mask enclose(const Grid& g, const Mask& start, const Mask& was, const std::vector<V3>& photos) {
    constexpr int kPad = 8;
    Mask line((size_t)g.size(), 0);
    for (const V3& p : photos) {
        int at[3];
        for (int a = 0; a < 3; a++) at[a] = std::clamp((int)std::floor(p[a]), 1, std::max(g.n[a] - 2, 1));
        const size_t c = (size_t)g.at(at[0], at[1], at[2]);
        if (line[c]) continue;
        line[c] = 1;
        if (start[c]) continue;
        const int64_t close_by = nearest_cell(g, start, at[0], at[1], at[2]);
        if (close_by < 0) continue;
        int to[3];
        g.ijk(close_by, to[0], to[1], to[2]);
        const int n = 2 * std::max({std::abs(to[0] - at[0]), std::abs(to[1] - at[1]), std::abs(to[2] - at[2]), 1});
        for (int t = 0; t <= n; t++) {
            int q[3];
            for (int a = 0; a < 3; a++) q[a] = (int)std::lround(at[a] + (to[a] - at[a]) * t / (double)n);
            line[(size_t)g.at(q[0], q[1], q[2])] = 1;
        }
    }
    const auto to_line = sq_dist_to(g, line);
    Mask out = start;
    for (size_t c = 0; c < out.size(); c++) out[c] |= to_line[c] <= 16;
    const Grid big{{g.n[0] + 2 * kPad, g.n[1] + 2 * kPad, g.n[2] + 2 * kPad}};
    Mask wide((size_t)big.size(), 0);
    for (int64_t c = 0; c < g.size(); c++) {
        int i, j, k;
        g.ijk(c, i, j, k);
        wide[(size_t)big.at(i + kPad, j + kPad, k + kPad)] = out[(size_t)c];
    }
    const auto grown = sq_dist_to(big, wide);
    for (size_t c = 0; c < wide.size(); c++) wide[c] = grown[c] > kPad * kPad;
    const auto back = sq_dist_to(big, wide);
    for (int64_t c = 0; c < g.size(); c++) {
        int i, j, k;
        g.ijk(c, i, j, k);
        const size_t q = (size_t)c;
        out[q] |= back[(size_t)big.at(i + kPad, j + kPad, k + kPad)] > kPad * kPad;
        if (was[q] && !start[q] && to_line[q] > 4) out[q] = 0;
    }
    clear_border(g, out);
    return out;
}

// A pole thinner than a cell lets sightlines by: between solid parts up to 10 cells
// apart, its strongest cell in each slice counts as solid.
void join_poles(const SightCounts& s, Mask& solid) {
    const Grid& g = s.g;
    std::vector<float> share((size_t)g.size());
    Mask weak((size_t)g.size());
    for (size_t c = 0; c < share.size(); c++) {
        const double e = s.ends[c];
        share[c] = (float)(e / std::max(e + s.passes[c], 1.0));
        weak[c] = share[c] >= 0.35f && e >= 10 && !solid[c] &&
                  (double)(c % (size_t)g.n[2]) + 0.5 >= s.top[c / (size_t)g.n[2]] + 1;
    }
    Mask add((size_t)g.size(), 0);
    for (int ax = 0; ax < 3; ax++) {
        auto beside = [&](const int* at, int off, auto&& f) {
            for (int a = -1; a <= 1; a++)
                for (int b = -1; b <= 1; b++) {
                    int q[3] = {at[0], at[1], at[2]};
                    q[ax] += off, q[(ax + 1) % 3] += a, q[(ax + 2) % 3] += b;
                    bool in = true;
                    for (int t = 0; t < 3; t++) in &= q[t] >= 0 && q[t] < g.n[t];
                    if (in && f((size_t)g.at(q[0], q[1], q[2]))) return true;
                }
            return false;
        };
        spirula::parallel_for(g.size(), [&](int64_t lo, int64_t hi) {
            for (int64_t c = lo; c < hi; c++) {
                if (!weak[(size_t)c]) continue;
                int at[3];
                g.ijk(c, at[0], at[1], at[2]);
                if (beside(at, 0, [&](size_t q) { return share[q] > share[(size_t)c]; })) continue;
                bool ends[2] = {false, false};
                for (int t = 1; t <= 10; t++)
                    for (int e = 0; e < 2; e++)
                        ends[e] = ends[e] || beside(at, e ? t : -t, [&](size_t q) { return solid[q] != 0; });
                if (ends[0] && ends[1]) add[(size_t)c] = 1;
            }
        }, workers(), 4096);
    }
    for (size_t c = 0; c < add.size(); c++) solid[c] |= add[c];
}

// Gaps inside a tree's crown are crown where many sightlines have already ended.
void fill_crowns(const SightCounts& s, Mask& solid) {
    constexpr int kReach = 3;
    const Grid& g = s.g;
    const Grid big{{g.n[0] + 10, g.n[1] + 10, g.n[2] + 10}};
    Mask m((size_t)big.size(), 0);
    auto above = [&](size_t c) { return (double)(c % (size_t)g.n[2]) + 0.5 >= s.top[c / (size_t)g.n[2]] + 1; };
    auto in_big = [&](int64_t c) {
        int i, j, k;
        g.ijk(c, i, j, k);
        return (size_t)big.at(i + 5, j + 5, k + 5);
    };
    for (int64_t c = 0; c < g.size(); c++) m[in_big(c)] = solid[(size_t)c] && above((size_t)c);
    const auto to = sq_dist_to(big, m);
    for (size_t c = 0; c < m.size(); c++) m[c] = to[c] > kReach * kReach;
    const auto back = sq_dist_to(big, m);
    for (int64_t c = 0; c < g.size(); c++) {
        const size_t q = (size_t)c;
        const double all = (double)s.passes[q] + s.ends[q] + s.behind[q];
        if (above(q) && back[in_big(c)] > kReach * kReach && s.passes[q] < 0.6 * std::max(all, 1.0)) solid[q] = 1;
    }
}

// Poles get a round tube about their centre line, traced finer than the cells, so the
// clearance is even however they lean. `sdf` takes the tubes; `solid` loses the poles.
int clear_poles(const SightCounts& s, const Mask& things, Mask& solid, std::vector<float>& sdf) {
    constexpr int kMost = 3, kRun = 4;   // across, and least length
    const Grid& g = s.g;
    Mask m(things.size());
    for (size_t c = 0; c < m.size(); c++)
        m[c] = things[c] && (double)(c % (size_t)g.n[2]) + 0.5 >= s.top[c / (size_t)g.n[2]] + 1;
    int poles = 0;
    for (int ax = 0; ax < 3; ax++) {
        const int bx = (ax + 1) % 3, cx = (ax + 2) % 3;
        struct Box { int lo[3] = {kNone, kNone, kNone}, hi[3] = {-1, -1, -1}; std::vector<int64_t> cells; };
        auto boxes = [&](const std::vector<int>& lab, int count) {
            std::vector<Box> out((size_t)count + 1);
            for (int64_t c = 0; c < g.size(); c++) {
                if (!lab[(size_t)c]) continue;
                Box& b = out[(size_t)lab[(size_t)c]];
                int at[3];
                g.ijk(c, at[0], at[1], at[2]);
                for (int a = 0; a < 3; a++) b.lo[a] = std::min(b.lo[a], at[a]), b.hi[a] = std::max(b.hi[a], at[a]);
                b.cells.push_back(c);
            }
            return out;
        };
        int count;
        const auto slices = label(g, m, count, 2, ax);
        Mask thin(m.size(), 0);
        for (const Box& b : boxes(slices, count))
            if (b.hi[bx] - b.lo[bx] < kMost && b.hi[cx] - b.lo[cx] < kMost)
                for (int64_t c : b.cells) thin[(size_t)c] = 1;
        const auto runs = label(g, thin, count, 3);
        for (const Box& b : boxes(runs, count)) {
            const int n = b.hi[ax] - b.lo[ax] + 1;
            if (n < kRun || b.hi[bx] - b.lo[bx] + 1 > kMost + n || b.hi[cx] - b.lo[cx] + 1 > kMost + n) continue;
            // Its middle in each slice, by where sightlines end in and next to it.
            std::vector<std::array<int, 4>> span((size_t)n, {kNone, -1, kNone, -1});
            std::vector<double> width((size_t)n, 0);
            for (int64_t c : b.cells) {
                int at[3];
                g.ijk(c, at[0], at[1], at[2]);
                auto& q = span[(size_t)(at[ax] - b.lo[ax])];
                q = {std::min(q[0], at[bx]), std::max(q[1], at[bx]), std::min(q[2], at[cx]), std::max(q[3], at[cx])};
                width[(size_t)(at[ax] - b.lo[ax])] += 1;
            }
            std::vector<V3> mid((size_t)n);
            for (int t = 0; t < n; t++) {
                const auto& q = span[(size_t)t];
                double w = 0, y = 0, z = 0;
                for (int i = std::max(q[0] - 1, 0); i <= std::min(q[1] + 1, g.n[bx] - 1); i++)
                    for (int j = std::max(q[2] - 1, 0); j <= std::min(q[3] + 1, g.n[cx] - 1); j++) {
                        int at[3];
                        at[ax] = b.lo[ax] + t, at[bx] = i, at[cx] = j;
                        const double e = s.ends[(size_t)g.at(at[0], at[1], at[2])];
                        w += e, y += e * (i + 0.5), z += e * (j + 0.5);
                    }
                V3& p = mid[(size_t)t];
                p[ax] = b.lo[ax] + t + 0.5;
                p[bx] = w > 0 ? y / w : 0.5 * (q[0] + q[1] + 1), p[cx] = w > 0 ? z / w : 0.5 * (q[2] + q[3] + 1);
            }
            // A straight line where one fits, else the middles smoothed.
            std::vector<V3> path = mid;
            const double x0 = 0.5 * (n - 1);
            double worst = 0;
            for (const int a : {bx, cx}) {
                double mean = 0, xy = 0, xx = 0;
                for (int t = 0; t < n; t++) mean += mid[(size_t)t][a] / n, xx += (t - x0) * (t - x0);
                for (int t = 0; t < n; t++) xy += (t - x0) * (mid[(size_t)t][a] - mean);
                for (int t = 0; t < n; t++) {
                    path[(size_t)t][a] = mean + xy / xx * (t - x0);
                    worst = std::max(worst, std::fabs(path[(size_t)t][a] - mid[(size_t)t][a]));
                }
            }
            if (worst >= 0.8)
                for (const int a : {bx, cx})
                    for (int t = 0; t < n; t++) {
                        double w = 0, y = 0;
                        for (int k = -8; k <= 8; k++) {
                            const double f = std::exp(-k * k / 8.0);
                            w += f, y += f * mid[(size_t)std::clamp(t + k, 0, n - 1)][a];
                        }
                        path[(size_t)t][a] = y / w;
                    }
            std::nth_element(width.begin(), width.begin() + n / 2, width.end());
            const double radius = std::max(std::sqrt(width[(size_t)(n / 2)] / kPi) + kPole - 0.56, kPole);
            const V3 foot = path[0];
            const Grid flat{{g.n[0], g.n[1], 1}};
            if (ax == 2 && foot[2] - s.top[(size_t)cell_at(flat, {foot[0], foot[1], 0.5})] < 4) {   // into the floor it stands on
                V3 down;
                for (int a = 0; a < 3; a++) down[a] = foot[a] - 4 * (path[1][a] - foot[a]);
                path.insert(path.begin(), down);
            }
            V3 lo = path[0], hi = path[0];
            for (const V3& p : path)
                for (int a = 0; a < 3; a++) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
            int from[3], to[3];
            for (int a = 0; a < 3; a++)
                from[a] = std::max((int)std::floor(lo[a] - radius - 5), 0), to[a] = std::min((int)std::ceil(hi[a] + radius + 5), g.n[a]);
            for (int i = from[0]; i < to[0]; i++)
                for (int j = from[1]; j < to[1]; j++)
                    for (int k = from[2]; k < to[2]; k++) {
                        const V3 x{i + 0.5, j + 0.5, k + 0.5};
                        double best = INFINITY;
                        for (size_t t = 0; t + 1 < path.size(); t++) {
                            const V3 d = sub(path[t + 1], path[t]), e = sub(x, path[t]);
                            const double f = std::clamp(dot3(d.data(), e.data()) / dot3(d.data(), d.data()), 0.0, 1.0);
                            best = std::min(best, norm(sub(e, {d[0] * f, d[1] * f, d[2] * f})));
                        }
                        float& v = sdf[(size_t)g.at(i, j, k)];
                        v = std::max(v, (float)(radius - best));
                    }
            for (int64_t c : b.cells) solid[(size_t)c] = 0;
            poles++;
        }
    }
    return poles;
}

// Cells up to the next set one overhead, kNone without one.
std::vector<int> overhead(const Grid& g, const Mask& m) {
    std::vector<int> up(m.size(), kNone);
    for (size_t q = 0; q < m.size(); q += (size_t)g.n[2])
        for (int k = g.n[2] - 1, run = kNone; k >= 0; k--) up[q + (size_t)k] = run = m[q + (size_t)k] ? 0 : std::min(run + 1, kNone);
    return up;
}

std::vector<int64_t> photo_cells(const SightCounts& s) {
    std::vector<int64_t> out;
    for (const V3& p : s.photos) out.push_back(cell_at(s.g, p));
    return out;
}

// Pieces holding under 2% of the photos go outside, as the file's sixteenths of a cell
// part them.
void drop_crumbs(const SightCounts& s, std::vector<float>& sdf) {
    Mask inside(sdf.size());
    for (size_t c = 0; c < sdf.size(); c++) inside[c] = sdf[c] < -1.0f / 32;
    Mask kept = inside;
    keep_pieces(s.g, kept, photo_cells(s), 0.02);
    for (size_t c = 0; c < kept.size(); c++)
        if (inside[c] && !kept[c]) sdf[c] = 0.5f;
}

CellFit fit_to(const SightCounts& s, const std::vector<BubblePanel>& panels, bool indoor);

}  // namespace

std::vector<double> walking_level(const std::vector<double>& top, int nx, int ny) {
    constexpr int kGap = 8, kReach = 4;
    constexpr double kStep = 0.7;
    std::vector<double> at = top;
    auto from = [&](const std::vector<double>& a, int i, int j) {
        return i < 0 || j < 0 || i >= nx || j >= ny ? -INFINITY : a[(size_t)i * ny + j];
    };
    for (int i = 0; i < nx; i++)
        for (int j = 0; j < ny; j++) {
            if (std::isfinite(from(top, i, j))) continue;
            int best = kGap * kGap + 1;
            for (int a = -kGap; a <= kGap; a++)
                for (int b = -kGap; b <= kGap; b++)
                    if (a * a + b * b < best && std::isfinite(from(top, i + a, j + b)))
                        best = a * a + b * b, at[(size_t)i * ny + j] = from(top, i + a, j + b);
        }
    for (int round = 0; round < 2; round++) {
        const std::vector<double> was = at;
        for (int i = 0; i < nx; i++)
            for (int j = 0; j < ny; j++) {
                const double here = from(was, i, j);
                if (!std::isfinite(here)) continue;
                double sum = 0;
                int n = 0;
                for (int a = -kReach; a <= kReach; a++)
                    for (int b = -kReach; b <= kReach; b++) {
                        const double v = from(was, i + a, j + b);
                        if (a * a + b * b <= kReach * kReach && std::fabs(v - here) < kStep) sum += v, n++;
                    }
                at[(size_t)i * ny + j] = sum / n;
            }
    }
    return at;
}

CellFit fit_cells(const SightCounts& s, SceneKind kind) {
    std::vector<std::vector<BubblePanel>> draws;
    double walled = 0;
    for (int q = 0; q < kDraws && kind != SceneKind::Outdoor; q++) {
        draws.push_back(find_panels(s, (unsigned)q));
        walled += walled_share(draws.back(), s.photos) / kDraws;
    }
    if (kind == SceneKind::Outdoor || (kind == SceneKind::Auto && walled < kWalled)) {
        CellFit out = fit_to(s, {}, false);
        out.walled = walled;
        return out;
    }
    // The middle of the draws' distances, and the start most of them share.
    std::vector<CellFit> fits;
    for (const auto& panels : draws) fits.push_back(fit_to(s, panels, true));
    CellFit out = fits[kDraws / 2];
    out.walled = walled;
    for (size_t c = 0; c < out.sdf.size(); c++) {
        float d[kDraws];
        int in = 0;
        for (size_t q = 0; q < kDraws; q++) d[q] = fits[q].sdf[c], in += fits[q].start[c];
        std::nth_element(d, d + kDraws / 2, d + kDraws);
        out.sdf[c] = d[kDraws / 2], out.start[c] = in > kDraws / 2;
    }
    keep_pieces(s.g, out.start, photo_cells(s), 0);
    drop_crumbs(s, out.sdf);
    return out;
}

namespace {

CellFit fit_to(const SightCounts& s, const std::vector<BubblePanel>& panels, bool indoor) {
    const Grid& g = s.g;
    const size_t N = (size_t)g.size(), nz = (size_t)g.n[2];
    CellFit out;
    out.indoor = indoor;
    const PanelCells placed = place_panels(panels, s);
    out.panels = (int)panels.size(), out.walls = placed.walls;
    out.start = enclose(g, placed.start, s.start, s.photos);
    keep_pieces(g, out.start, photo_cells(s), 0);

    // What stops the Bubble.
    auto height = [&](size_t c) { return (double)(c % nz) + 0.5; };
    Mask things = s.dense;
    join_poles(s, things);
    Mask solid = things;
    for (size_t c = 0; c < N; c++) solid[c] |= placed.solid[c] && height(c) >= s.top[c / nz];
    if (!out.indoor) fill_crowns(s, solid);
    std::vector<float> tubes(N, -INFINITY);
    out.poles = clear_poles(s, things, solid, tubes);
    const std::vector<double> level = walking_level(s.top, g.n[0], g.n[1]);

    // How far it may reach: the start, up to 12 cells more under a ceiling the photos
    // see, and down to the floor.
    std::vector<double> limit(N, 0), about(N, 0), seen(N, 0);
    Mask start = out.start, may;
    std::vector<uint8_t> column((size_t)g.n[0] * g.n[1], 0);
    for (size_t c = 0; c < N; c++) column[c / nz] |= start[c];
    auto through = [&](size_t c) { return s.passes[c] > 0.5 * std::max((double)s.passes[c] + s.ends[c] + s.behind[c], 1.0); };
    {
        const auto close_by = sq_dist_to(g, start);
        const auto roof = overhead(g, placed.roof);
        for (size_t c = 0; c < N; c++)
            if (roof[c] < 99 && close_by[c] <= 144 && column[c / nz] && !placed.beyond[c / nz] && s.passes[c] >= 2 && through(c)) start[c] = 1;
    }
    may = start;
    {
        const auto close_by = sq_dist_to(g, start);
        const auto roof = overhead(g, solid);
        for (size_t c = 0; c < N; c++)
            if (roof[c] < 99 && close_by[c] <= 144 && column[c / nz] && s.passes[c] >= 2 && through(c) && s.shut[c] > 0.9 * s.passes[c]) may[c] = 1;
    }
    // The floor's own cells are open; its height is put in below, finer than the cells.
    auto is_floor = [&](size_t c) { return height(c) < level[c / nz] + 1 && height(c) >= level[c / nz] - 1; };
    Mask blocks(N), stood(N, 0), inside(N);
    const std::vector<int64_t> photos = photo_cells(s);
    for (int64_t c : photos) stood[(size_t)c] = 1;
    for (size_t c = 0; c < N; c++) blocks[c] = solid[c] && height(c) >= level[c / nz] + 1;
    const auto to_solid = sq_dist_to(g, blocks), to_photo = sq_dist_to(g, stood);
    for (size_t c = 0; c < N; c++) {
        const bool air = (!solid[c] && height(c) >= level[c / nz]) || is_floor(c);
        inside[c] = air && (to_solid[c] >= kClear * kClear || to_photo[c] <= 1);
        about[c] = inside[c], seen[c] = inside[c] && s.passes[c] >= 2;
        limit[c] = may[c];
        for (size_t up = 1; up <= 3 && c % nz + up < nz && is_floor(c) && limit[c] == 0; up++) limit[c] = start[c + up];
    }
    gaussian(g, about, 3), gaussian(g, seen, 3), gaussian(g, limit, 2);
    for (size_t c = 0; c < N; c++) inside[c] &= limit[c] > 0.5 && (seen[c] > 0.5 * about[c] || to_photo[c] <= 4);

    // Room for the eye: spaces a ball of the clearance fits in, that photos were taken in.
    {
        const auto room = sq_dist_to(g, inverse(inside));
        Mask core(N);
        for (size_t c = 0; c < N; c++) core[c] = room[c] > kClear * kClear;
        int count;
        const auto lab = label(g, core, count);
        std::vector<int> has((size_t)count + 1, 0);
        std::vector<int> piece(photos.size(), 0);
        spirula::parallel_for((int64_t)photos.size(), [&](int64_t a, int64_t b) {
            for (int64_t q = a; q < b; q++) {
                int i, j, k;
                g.ijk(photos[(size_t)q], i, j, k);
                const int64_t c = nearest_cell(g, core, i, j, k);
                if (c >= 0) piece[(size_t)q] = lab[(size_t)c];
            }
        }, workers(), 1);
        for (int p : piece) has[(size_t)p]++;
        const double least = std::max(1.0, 0.02 * (double)photos.size());
        for (size_t c = 0; c < N; c++) core[c] = lab[c] && has[(size_t)lab[c]] >= least;
        const auto to_core = sq_dist_to(g, core);
        for (size_t c = 0; c < N; c++) inside[c] &= to_core[c] <= (kClear + 0.5) * (kClear + 0.5);
    }
    clear_border(g, inside);

    // The floor and the tubes go into the distances themselves; crumbs they cut off go.
    out.sdf = signed_distance(g, inside, 1.0);
    for (size_t c = 0; c < N; c++) out.sdf[c] = std::max({out.sdf[c], tubes[c], (float)(level[c / nz] - height(c))});
    drop_crumbs(s, out.sdf);
    return out;
}

}  // namespace

}  // namespace dsparse
