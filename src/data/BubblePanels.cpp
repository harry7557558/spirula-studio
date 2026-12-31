// Panels (data/BubblePanels.h): planes by RANSAC over the cells where sightlines end,
// each cut into separate pieces, then written back into the grid where they close holes.

#include "data/BubblePanels.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>

namespace dsparse {
using namespace cells;
namespace {

constexpr double kOpen = 0.3;   // open where more sightlines than this pass to a surface beyond

int floor_i(double x) { return (int)std::floor(x); }
V3 along(const V3& p, const V3& d, double t) { return {p[0] + d[0] * t, p[1] + d[1] * t, p[2] + d[2] * t}; }
double dot(const V3& a, const V3& b) { return dot3(a.data(), b.data()); }

// Flat images: a Grid one cell deep.
Mask spread(const Grid& g, const Mask& m, int r) {
    Mask out(m.size(), 0);
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            if (m[(size_t)g.at(i, j, 0)])
                for (int a = std::max(i - r, 0); a <= std::min(i + r, g.n[0] - 1); a++)
                    for (int b = std::max(j - r, 0); b <= std::min(j + r, g.n[1] - 1); b++) out[(size_t)g.at(a, b, 0)] = 1;
    return out;
}

// Less everything within r of an unset cell or the image's edge: a square, or a diamond.
Mask shrink(const Grid& g, const Mask& m, int r, bool diamond) {
    Mask out = m;
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            for (int a = -r; a <= r && out[(size_t)g.at(i, j, 0)]; a++)
                for (int b = -r; b <= r; b++) {
                    if (diamond && std::abs(a) + std::abs(b) > r) continue;
                    const int x = i + a, y = j + b;
                    if (x < 0 || y < 0 || x >= g.n[0] || y >= g.n[1] || !m[(size_t)g.at(x, y, 0)]) out[(size_t)g.at(i, j, 0)] = 0;
                }
    return out;
}

void close_gaps(const Grid& g, Mask& m, int r) {
    const Mask c = shrink(g, spread(g, m, r), r, false);
    for (size_t q = 0; q < m.size(); q++) m[q] |= c[q];
}

void fill_holes(const Grid& g, Mask& m) {
    Mask off(m.size());
    for (size_t q = 0; q < m.size(); q++) off[q] = !m[q];
    int count;
    const auto lab = label(g, off, count);
    std::vector<uint8_t> outer((size_t)count + 1, 0);
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++)
            if (i == 0 || j == 0 || i == g.n[0] - 1 || j == g.n[1] - 1) outer[(size_t)lab[(size_t)g.at(i, j, 0)]] = 1;
    for (size_t q = 0; q < m.size(); q++) m[q] |= lab[q] && !outer[(size_t)lab[q]];
}

// An image with a border of (a, b) unset cells added.
Mask padded(const Grid& g, const Mask& m, int a, int b, Grid& out) {
    out = Grid{{g.n[0] + 2 * a, g.n[1] + 2 * b, 1}};
    Mask r((size_t)out.size(), 0);
    for (int i = 0; i < g.n[0]; i++)
        for (int j = 0; j < g.n[1]; j++) r[(size_t)out.at(i + a, j + b, 0)] = m[(size_t)g.at(i, j, 0)];
    return r;
}

// The index of p's image cell, `side` cells to one of the image's; -1 past it.
int64_t image_cell(const Grid& g, const int lo[2], double a, double b, double side) {
    const int i = floor_i(a / side) - lo[0], j = floor_i(b / side) - lo[1];
    return i < 0 || j < 0 || i >= g.n[0] || j >= g.n[1] ? -1 : g.at(i, j, 0);
}

void frame(BubblePanel& q) {
    V3 u = std::fabs(q.n[2]) < 0.9 ? cross({0, 0, 1}, q.n) : V3{1, 0, 0};
    u = unit(along(u, q.n, -dot(u, q.n)));
    q.u = u, q.v = cross(q.n, u);
}

// The tiles a plane really covers: most of their cells hold hits, and at least one
// side is clear, so that it is no slice through a crown or a heap.
bool lay_tiles(const std::vector<V3>& hits, BubblePanel& q) {
    frame(q);
    struct At { int a, b, layer; };
    std::vector<At> at;
    int lo[2] = {1 << 30, 1 << 30}, hi[2] = {-(1 << 30), -(1 << 30)};
    for (const V3& h : hits) {
        const V3 d = sub(h, q.p);
        const double o = dot(d, q.n);
        if (std::fabs(o) >= 4.5) continue;
        const int a = floor_i(dot(d, q.u)), b = floor_i(dot(d, q.v));
        lo[0] = std::min(lo[0], a), lo[1] = std::min(lo[1], b);
        hi[0] = std::max(hi[0], a), hi[1] = std::max(hi[1], b);
        const int layer = o <= -2 ? 0 : std::fabs(o) <= 1.3 ? 1 : o >= 2 ? 2 : -1;
        if (layer >= 0) at.push_back({a, b, layer});
    }
    if (hi[0] < lo[0]) return false;
    for (int t = 0; t < 2; t++) q.lo[t] = floor_i(lo[t] / (double)kPanelTile);
    q.tiles = Grid{{floor_i(hi[0] / (double)kPanelTile) - q.lo[0] + 1, floor_i(hi[1] / (double)kPanelTile) - q.lo[1] + 1, 1}};
    std::vector<uint16_t> held((size_t)q.tiles.size() * 3, 0);
    for (const At& c : at) {
        const int a = c.a - q.lo[0] * kPanelTile, b = c.b - q.lo[1] * kPanelTile;
        held[(size_t)q.tiles.at(a / kPanelTile, b / kPanelTile, 0) * 3 + (size_t)c.layer] |=
            (uint16_t)(1 << (a % kPanelTile * kPanelTile + b % kPanelTile));
    }
    auto bits = [](unsigned x) {
        int n = 0;
        for (; x; x &= x - 1) n++;
        return n;
    };
    q.on.assign((size_t)q.tiles.size(), 0);
    for (size_t c = 0; c < q.on.size(); c++) {
        const int a = bits(held[3 * c]), m = bits(held[3 * c + 1]), b = bits(held[3 * c + 2]);
        q.on[c] = (m >= 4 && std::max(a, b) <= 0.7 * m && std::min(a, b) <= 0.5 * m) || (m >= 6 && std::min(a, b) <= 0.25 * m);
    }
    return true;
}

int tiles_on(const Mask& m) { return (int)std::count(m.begin(), m.end(), 1); }

// The direction a set of points varies least in, by Jacobi turns of its covariance.
V3 least_axis(double m[3][3]) {
    double v[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int it = 0; it < 30; it++)
        for (int p = 0; p < 2; p++)
            for (int q = p + 1; q < 3; q++) {
                if (std::fabs(m[p][q]) < 1e-14) continue;
                const double th = (m[q][q] - m[p][p]) / (2 * m[p][q]);
                const double t = (th >= 0 ? 1 : -1) / (std::fabs(th) + std::sqrt(th * th + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; k++) {
                    const double a = m[k][p], b = m[k][q];
                    m[k][p] = c * a - s * b, m[k][q] = s * a + c * b;
                }
                for (int k = 0; k < 3; k++) {
                    const double a = m[p][k], b = m[q][k];
                    m[p][k] = c * a - s * b, m[q][k] = s * a + c * b;
                }
                for (int k = 0; k < 3; k++) {
                    const double a = v[k][p], b = v[k][q];
                    v[k][p] = c * a - s * b, v[k][q] = s * a + c * b;
                }
            }
    int k = 0;
    for (int a = 1; a < 3; a++)
        if (m[a][a] < m[k][k]) k = a;
    return {v[0][k], v[1][k], v[2][k]};
}

// Upright or level only, made exactly so; false for a slant.
bool straighten(V3& n) {
    if (std::fabs(n[2]) < 0.12) n[2] = 0;
    else if (std::fabs(n[2]) > 0.99) n = {0, 0, 1};
    else return false;
    n = unit(n);
    return true;
}

// Cells where clearly some sightlines end, among the strongest around, over the ground.
std::vector<V3> end_cells(const SightCounts& s) {
    const Grid& g = s.g;
    std::vector<uint32_t> most = s.ends;
    for (int ax = 0; ax < 3; ax++) {
        const int64_t step = ax == 0 ? (int64_t)g.n[1] * g.n[2] : ax == 1 ? g.n[2] : 1;
        const std::vector<uint32_t> from = most;
        spirula::parallel_for(g.size(), [&](int64_t a, int64_t b) {
            for (int64_t c = a; c < b; c++) {
                int at[3];
                g.ijk(c, at[0], at[1], at[2]);
                for (int t = std::max(-3, -at[ax]); t <= std::min(3, g.n[ax] - 1 - at[ax]); t++)
                    most[(size_t)c] = std::max(most[(size_t)c], from[(size_t)(c + t * step)]);
            }
        }, workers(), 4096);
    }
    std::vector<V3> out;
    for (int64_t c = 0; c < g.size(); c++) {
        const double e = s.ends[(size_t)c];
        int i, j, k;
        g.ijk(c, i, j, k);
        if (e >= 3 && e > 0.05 * (e + s.passes[(size_t)c]) && e >= 0.15 * most[(size_t)c] &&
            k + 0.5 >= s.top[(size_t)(c / g.n[2])] + 2)
            out.push_back({i + 0.5, j + 0.5, k + 0.5});
    }
    return out;
}

// The narrower side of the photos' box, 0.6 of their median distance from the middle
// wider all round, in cells.
double scene_width(const SightCounts& s) {
    if (s.photos.empty()) return 0;
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    V3 mean{0, 0, 0};
    for (const V3& p : s.photos) {
        mean = along(mean, p, 1.0 / (double)s.photos.size());
        for (int a = 0; a < 2; a++) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
    }
    std::vector<double> d;
    for (const V3& p : s.photos) d.push_back(norm(sub(p, mean)));
    std::nth_element(d.begin(), d.begin() + (std::ptrdiff_t)(d.size() / 2), d.end());
    const double box = std::min(hi[0] - lo[0], hi[1] - lo[1]) + 1.2 * d[d.size() / 2];
    return std::min<double>(box, std::min(s.g.n[0], s.g.n[1]));
}

}  // namespace

std::vector<BubblePanel> find_panels(const SightCounts& s, unsigned seed) {
    const Grid& g = s.g;
    std::vector<BubblePanel> out;
    std::vector<V3> hits = end_cells(s);
    const double least = std::max(12.0, 0.1 * scene_width(s) * 20 / 9);
    std::mt19937 rng(seed);
    auto pick = [&](size_t n) { return (size_t)(rng() % (uint32_t)n); };
    std::vector<std::array<int, 3>> ball;
    for (int a = -9; a <= 9; a++)
        for (int b = -9; b <= 9; b++)
            for (int c = -9; c <= 9; c++)
                if (a * a + b * b + c * c <= 81) ball.push_back({a, b, c});
    Mask held((size_t)g.size(), 0);
    int missed = 0;
    for (int round = 0; round < 90 && hits.size() >= 200 && missed <= 12; round++) {
        std::fill(held.begin(), held.end(), (uint8_t)0);
        for (const V3& h : hits) held[(size_t)cell_at(g, h)] = 1;
        // Planes through three hits near one another, upright or level.
        std::vector<BubblePanel> tries;
        std::vector<V3> close_by;
        for (int t = 0; t < 500; t++) {
            const V3 x = hits[pick(hits.size())];
            close_by.clear();
            for (const auto& d : ball) {
                const int i = (int)x[0] + d[0], j = (int)x[1] + d[1], k = (int)x[2] + d[2];
                if (i >= 0 && j >= 0 && k >= 0 && i < g.n[0] && j < g.n[1] && k < g.n[2] && held[(size_t)g.at(i, j, k)])
                    close_by.push_back({i + 0.5, j + 0.5, k + 0.5});
            }
            if (close_by.size() < 12) continue;
            const V3 c = cross(sub(close_by[pick(close_by.size())], x), sub(close_by[pick(close_by.size())], x));
            const double len = norm(c);
            if (len < 12) continue;
            BubblePanel q;
            q.p = x, q.n = {c[0] / len, c[1] / len, c[2] / len};
            if (std::fabs(q.n[2]) < 0.12 || std::fabs(q.n[2]) > 0.99) tries.push_back(q);
        }
        if (tries.empty()) break;
        std::vector<V3> some;
        for (size_t i = 0; i < std::min<size_t>(8000, hits.size()); i++) some.push_back(hits.size() > 8000 ? hits[pick(hits.size())] : hits[i]);
        std::vector<std::pair<double, int>> rank(tries.size());
        spirula::parallel_for((int64_t)tries.size(), [&](int64_t a, int64_t b) {
            for (int64_t q = a; q < b; q++) {
                double n = 0;
                const double at = dot(tries[(size_t)q].p, tries[(size_t)q].n);
                for (const V3& x : some) {
                    const double o = std::fabs(dot(x, tries[(size_t)q].n) - at);
                    n += o < 1.3 ? 1 : o > 2 && o < 4.5 ? -0.5 : 0;
                }
                rank[(size_t)q] = {-n, (int)q};
            }
        }, workers(), 4);
        std::sort(rank.begin(), rank.end());
        rank.resize(std::min<size_t>(rank.size(), 40));
        std::vector<int> covers(rank.size(), 0);
        spirula::parallel_for((int64_t)rank.size(), [&](int64_t a, int64_t b) {
            for (int64_t q = a; q < b; q++) {
                BubblePanel& t = tries[(size_t)rank[(size_t)q].second];
                covers[(size_t)q] = lay_tiles(hits, t) ? tiles_on(t.on) : 0;
            }
        }, workers(), 1);
        const auto best = std::max_element(covers.begin(), covers.end()) - covers.begin();
        if (covers[(size_t)best] < least) {
            missed++;
            continue;
        }
        BubblePanel q = tries[(size_t)rank[(size_t)best].second];
        // Least squares over the hits of its tiles, twice.
        for (const double tol : {1.5, 1.3}) {
            if (!lay_tiles(hits, q)) break;
            std::vector<V3> on;
            V3 mean{0, 0, 0};
            for (const V3& h : hits) {
                const V3 d = sub(h, q.p);
                if (std::fabs(dot(d, q.n)) >= tol) continue;
                const int64_t c = image_cell(q.tiles, q.lo, dot(d, q.u), dot(d, q.v), kPanelTile);
                if (c >= 0 && q.on[(size_t)c]) on.push_back(h), mean = along(mean, h, 1);
            }
            if (on.size() < 30) break;
            for (double& x : mean) x /= (double)on.size();
            double cov[3][3] = {};
            for (const V3& h : on) {
                const V3 d = sub(h, mean);
                for (int a = 0; a < 3; a++)
                    for (int b = 0; b < 3; b++) cov[a][b] += d[a] * d[b] / (double)on.size();
            }
            q.p = mean;
            V3 n = least_axis(cov);
            if (!straighten(n)) break;
            q.n = n;
        }
        if (!lay_tiles(hits, q)) break;
        // Its separate pieces, dropping small and scattered ones.
        int count;
        const auto lab = label(q.tiles, spread(q.tiles, q.on, 1), count, 2, 2);
        Mask kept(q.on.size(), 0);
        const size_t before = out.size();
        for (int a = 1; a <= count; a++) {
            BubblePanel piece = q;
            for (size_t c = 0; c < q.on.size(); c++) piece.on[c] = q.on[c] && lab[c] == a;
            const int size = tiles_on(piece.on);
            if (size < 0.6 * least) continue;
            std::vector<double> full(piece.on.begin(), piece.on.end());
            gaussian(q.tiles, full, 1.5);
            double sum = 0;
            for (size_t c = 0; c < full.size(); c++) sum += piece.on[c] ? full[c] : 0;
            if (sum < 0.3 * size) continue;
            for (size_t c = 0; c < kept.size(); c++) kept[c] |= lab[c] == a;
            out.push_back(piece);
        }
        const Mask& used = out.size() > before ? kept : q.on;
        hits.erase(std::remove_if(hits.begin(), hits.end(), [&](const V3& h) {
            const V3 d = sub(h, q.p);
            if (std::fabs(dot(d, q.n)) >= 2.6) return false;
            const int64_t c = image_cell(q.tiles, q.lo, dot(d, q.u), dot(d, q.v), kPanelTile);
            return c >= 0 && used[(size_t)c] != 0;
        }), hits.end());
        missed = out.size() > before ? 0 : missed + 1;
    }
    return out;
}

double walled_share(const std::vector<BubblePanel>& panels, const std::vector<V3>& photos) {
    constexpr int kTurns = 36;
    Mask hit(photos.size() * kTurns, 0);
    for (const BubblePanel& q : panels) {
        if (!q.wall()) continue;
        Grid g;
        Mask on = padded(q.tiles, q.on, 3, 3, g);
        const int lo[2] = {q.lo[0] - 3, q.lo[1] - 3};
        std::vector<double> full(on.begin(), on.end());
        gaussian(g, full, 1.5);
        for (size_t c = 0; c < on.size(); c++) on[c] |= full[c] > 0.3;
        for (size_t i = 0; i < photos.size(); i++)
            for (int a = 0; a < kTurns; a++) {
                const V3 d{std::cos(2 * kPi * a / kTurns), std::sin(2 * kPi * a / kTurns), 0};
                const double toward = dot(d, q.n), t = dot(sub(q.p, photos[i]), q.n) / (std::fabs(toward) < 1e-6 ? 1e-6 : toward);
                if (t <= 0) continue;
                const V3 x = sub(along(photos[i], d, t), q.p);
                const int64_t c = image_cell(g, lo, dot(x, q.u), dot(x, q.v), kPanelTile);
                if (c >= 0 && on[(size_t)c]) hit[i * kTurns + (size_t)a] = 1;
            }
    }
    return hit.empty() ? 0 : tiles_on(hit) / (double)hit.size();
}

PanelCells place_panels(const std::vector<BubblePanel>& panels, const SightCounts& s) {
    const Grid& g = s.g;
    const int nz = g.n[2];
    PanelCells out;
    out.solid.assign((size_t)g.size(), 0), out.roof = out.solid, out.start = s.start;
    const Grid flat{{g.n[0], g.n[1], 1}};
    out.beyond.assign((size_t)flat.size(), 0);
    if (panels.empty() || s.photos.empty()) return out;
    std::vector<double> ceiling((size_t)flat.size(), INFINITY), heights;
    for (const V3& p : s.photos) heights.push_back(p[2]);
    std::sort(heights.begin(), heights.end());
    const double eye = heights[heights.size() / 2], high = heights[(size_t)(0.95 * (double)(heights.size() - 1))];
    const std::vector<V3> hits = end_cells(s);
    std::vector<V3> mapped;
    for (size_t c = 0; c < s.points.size(); c++) {
        int i, j, k;
        g.ijk((int64_t)c, i, j, k);
        if (s.points[c]) mapped.push_back({i + 0.5, j + 0.5, k + 0.5});
    }
    auto beyond_share = [&](size_t c) {
        const double all = (double)s.passes[c] + s.ends[c] + s.behind[c];
        return all > 0 ? s.shut[c] / all : 0.0;
    };
    struct Wall { const BubblePanel* q; std::vector<uint8_t> stands; int lo; };
    std::vector<Wall> walls;
    for (const BubblePanel& q : panels) {
        // Its tiles and the gaps between them that a surface may fill.
        Grid tg, fg;
        const int tall = q.wall() ? 20 : 3, lo[2] = {q.lo[0] - 3, q.lo[1] - tall};
        const Mask own = padded(q.tiles, q.on, 3, tall, tg);
        Mask filled = own;
        close_gaps(tg, filled, 2);
        struct Near { int64_t c; int64_t tile, fine; };
        std::vector<Near> close_by;
        const int flo[2] = {lo[0] * kPanelTile, lo[1] * kPanelTile};
        fg = Grid{{tg.n[0] * kPanelTile, tg.n[1] * kPanelTile, 1}};
        for (int i = 0; i < g.n[0]; i++)
            for (int j = 0; j < g.n[1]; j++) {
                const double o = dot(sub({i + 0.5, j + 0.5, 0.5}, q.p), q.n);
                if (q.wall() && std::fabs(o) > 0.87) continue;
                for (int k = 0; k < nz; k++) {
                    if (std::fabs(o + k * q.n[2]) > 0.87) continue;
                    const V3 d = sub({i + 0.5, j + 0.5, k + 0.5}, q.p);
                    const double a = dot(d, q.u), b = dot(d, q.v);
                    close_by.push_back({g.at(i, j, k), image_cell(tg, lo, a, b, kPanelTile), image_cell(fg, flo, a, b, 1)});
                }
            }
        std::vector<double> sum(filled.size(), 0), num(filled.size(), 0);
        std::vector<double> fsum((size_t)fg.size(), 0), fnum((size_t)fg.size(), 0);
        for (const Near& c : close_by) {
            const double t = beyond_share((size_t)c.c);
            if (c.tile >= 0) sum[(size_t)c.tile] += t, num[(size_t)c.tile] += 1;
            if (c.fine >= 0) fsum[(size_t)c.fine] += t, fnum[(size_t)c.fine] += 1;
        }
        for (size_t c = 0; c < filled.size(); c++)
            if (!own[c] && sum[c] > kOpen * std::max(num[c], 1.0)) filled[c] = 0;
        gaussian(fg, fsum, 1), gaussian(fg, fnum, 1);
        // By cells: as far as its hits reach, less two, as the Bubble rounds corners.
        Mask fine((size_t)fg.size(), 0);
        for (const V3& h : hits) {
            const V3 d = sub(h, q.p);
            if (std::fabs(dot(d, q.n)) >= 1.6) continue;
            const int64_t c = image_cell(fg, flo, dot(d, q.u), dot(d, q.v), 1);
            if (c >= 0) fine[(size_t)c] = 1;
        }
        // Signs of a surface: those hits or the dataset's points, within 3 cells.
        Mask signs = fine;
        for (const V3& x : mapped) {
            const V3 d = sub(x, q.p);
            if (!q.wall() || std::fabs(dot(d, q.n)) >= 1.6) continue;
            const int64_t c = image_cell(fg, flo, dot(d, q.u), dot(d, q.v), 1);
            if (c >= 0) signs[(size_t)c] = 1;
        }
        signs = spread(fg, signs, 3);
        close_gaps(fg, fine, 4);
        for (int i = 0; i < fg.n[0]; i++)
            for (int j = 0; j < fg.n[1]; j++) {
                const size_t t = (size_t)tg.at(i / kPanelTile, j / kPanelTile, 0);
                if (filled[t] && !own[t]) fine[(size_t)fg.at(i, j, 0)] = 1;
            }
        fill_holes(fg, fine);
        fine = shrink(fg, fine, 2, true);
        const Mask whole = fine;
        auto shut_at = [&](size_t c) { return fsum[c] <= kOpen * std::max(fnum[c], 1e-6); };
        for (size_t c = 0; c < fine.size(); c++) fine[c] = fine[c] && shut_at(c);
        // A wall standing at eye height goes on to the floor and the ceiling, where there are
        // signs of it.
        Mask ext(fine.size(), 0);
        if (q.wall()) {
            auto height = [&](int j) { return q.p[2] + (j + flo[1] + 0.5) * q.v[2]; };
            double low = INFINITY, top = -INFINITY;
            for (int i = 0; i < fg.n[0]; i++)
                for (int j = 0; j < fg.n[1]; j++)
                    if (whole[(size_t)fg.at(i, j, 0)]) low = std::min(low, height(j)), top = std::max(top, height(j));
            for (int i = 0; i < fg.n[0] && low <= eye && eye <= top; i++) {
                int at_eye = 0, set = 0;
                for (int j = 0; j < fg.n[1]; j++)
                    if (std::fabs(height(j) - eye) <= 6) at_eye++, set += fine[(size_t)fg.at(i, j, 0)];
                for (int j = 0; j < fg.n[1] && 2 * set >= at_eye; j++) {
                    const size_t c = (size_t)fg.at(i, j, 0);
                    ext[c] = !fine[c] && shut_at(c) && signs[c];
                }
            }
        }
        int lowest = nz, highest = -1;
        for (const Near& c : close_by) {
            if (c.fine < 0 || !((c.tile >= 0 && filled[(size_t)c.tile] && fine[(size_t)c.fine]) || ext[(size_t)c.fine])) continue;
            int i, j, k;
            g.ijk(c.c, i, j, k);
            // Holes only: none where a surface already stands just before or behind it.
            bool stands = false;
            for (double y = -3; y <= 3 && q.wall() && !stands; y += 0.5) {
                const V3 x = along({i + 0.5, j + 0.5, k + 0.5}, q.n, y);
                const int a = floor_i(x[0]), b = floor_i(x[1]), z = floor_i(x[2]);
                if (a < 0 || b < 0 || z < 0 || a >= g.n[0] || b >= g.n[1] || z >= nz) continue;
                stands = s.dense[(size_t)g.at(a, b, z)] && z + 0.5 >= s.top[(size_t)flat.at(a, b, 0)] + 1;
            }
            if (stands) continue;
            const size_t col = (size_t)flat.at(i, j, 0);
            if (!q.wall()) {
                if (q.p[2] <= high) continue;   // floors are the ground's, table tops the dense cells'
                out.roof[(size_t)c.c] = 1, ceiling[col] = std::min(ceiling[col], q.p[2]);
            }
            out.solid[(size_t)c.c] = 1;
            lowest = std::min(lowest, k), highest = std::max(highest, k);
        }
        if (q.wall() && lowest <= eye && eye <= highest) {
            Wall w{&q, std::vector<uint8_t>((size_t)tg.n[0], 0), lo[0]};
            for (int i = 0; i < tg.n[0]; i++)
                for (int j = 0; j < tg.n[1]; j++) w.stands[(size_t)i] |= filled[(size_t)tg.at(i, j, 0)];
            walls.push_back(std::move(w));
        }
    }
    out.walls = (int)walls.size();
    std::vector<float> seen((size_t)flat.size(), 1.0f);
    if (!walls.empty()) {
        // The share of photos with no wall between them and each column.
        const size_t skip = std::max<size_t>(1, s.photos.size() / 250);
        spirula::parallel_for(flat.size(), [&](int64_t lo, int64_t hi) {
            for (int64_t c = lo; c < hi; c++) {
                int i, j, k, clear = 0, all = 0;
                flat.ijk(c, i, j, k);
                for (size_t m = 0; m < s.photos.size(); m += skip, all++) {
                    const V3& v = s.photos[m];
                    const V3 x{i + 0.5, j + 0.5, v[2]};
                    bool blocked = false;
                    for (size_t w = 0; w < walls.size() && !blocked; w++) {
                        const BubblePanel& q = *walls[w].q;
                        const double a = dot(sub(v, q.p), q.n), b = dot(sub(x, q.p), q.n);
                        if ((a > 0) == (b > 0)) continue;
                        const int t = floor_i(dot(sub(along(v, sub(x, v), a / (a - b)), q.p), q.u) / kPanelTile) - walls[w].lo;
                        blocked = t >= 0 && t < (int)walls[w].stands.size() && walls[w].stands[(size_t)t];
                    }
                    clear += !blocked;
                }
                seen[(size_t)c] = (float)clear / (float)all;
            }
        }, workers(), 64);
        std::vector<double> ended(s.shut.begin(), s.shut.end()), all(s.passes.begin(), s.passes.end());
        gaussian(g, ended, 2), gaussian(g, all, 2);
        for (size_t c = 0; c < out.start.size(); c++)   // outside, seen through holes: nothing solid beyond
            if (seen[c / (size_t)nz] < 0.5f && ended[c] < 0.15 * std::max(all[c], 1e-6)) out.start[c] = 0;
        // Columns out of sight, and what they all but surround, off the photos.
        constexpr int kPad = 14;
        const Grid pg{{g.n[0] + 2 * kPad, g.n[1] + 2 * kPad, 1}};
        Mask hidden((size_t)pg.size()), stood((size_t)flat.size(), 0);
        for (int i = 0; i < pg.n[0]; i++)
            for (int j = 0; j < pg.n[1]; j++)
                hidden[(size_t)pg.at(i, j, 0)] =
                    seen[(size_t)flat.at(std::clamp(i - kPad, 0, g.n[0] - 1), std::clamp(j - kPad, 0, g.n[1] - 1), 0)] < 0.03f;
        const auto to_hidden = sq_dist_to(pg, hidden);
        Mask rest(hidden.size());
        for (size_t c = 0; c < rest.size(); c++) rest[c] = to_hidden[c] > 49;
        const auto to_rest = sq_dist_to(pg, rest);
        for (const V3& p : s.photos) stood[(size_t)cell_at(flat, {p[0], p[1], 0.5})] = 1;
        const auto to_photo = sq_dist_to(flat, stood);
        for (int i = 0; i < g.n[0]; i++)
            for (int j = 0; j < g.n[1]; j++) {
                const size_t c = (size_t)flat.at(i, j, 0), q = (size_t)pg.at(i + kPad, j + kPad, 0);
                out.beyond[c] = hidden[q] || (to_rest[q] > 49 && to_photo[c] > 4);
            }
    }
    for (size_t c = 0; c < out.start.size(); c++) {
        const size_t col = c / (size_t)nz;
        if (out.beyond[col] || (double)(c % (size_t)nz) + 0.5 > ceiling[col]) out.start[c] = 0;
    }
    return out;
}

}  // namespace dsparse
