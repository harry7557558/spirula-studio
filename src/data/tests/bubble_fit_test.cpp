// The Bubble's fit in cells (data/BubbleFit.h) on small scenes, their sightlines
// followed cell by cell from photos on a grid.

#include "data/BubbleFit.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using dsparse::SceneKind;
using dsparse::cells::Grid;
using dsparse::cells::V3;

void check(bool ok, const char* name) {
    if (!ok) throw std::runtime_error(name);
    std::printf("PASS %s\n", name);
}

constexpr double kFloor = 5, kPi = 3.14159265358979;
const Grid kGrid{{64, 44, 34}};

// Sightlines all round from every photo, each to the first place `solid` says.
dsparse::SightCounts look(const std::vector<V3>& photos, const std::function<bool(const V3&)>& solid) {
    dsparse::SightCounts s;
    s.g = kGrid;
    const size_t N = (size_t)s.g.size();
    for (auto* a : {&s.passes, &s.ends, &s.behind, &s.shut}) a->assign(N, 0);
    s.dense.assign(N, 0), s.start.assign(N, 0);
    s.top.assign((size_t)s.g.n[0] * s.g.n[1], kFloor), s.photos = photos;
    auto cell = [&](const V3& p) {
        for (int a = 0; a < 3; a++)
            if (p[a] < 0 || p[a] >= s.g.n[a]) return (int64_t)-1;
        return s.g.at((int)p[0], (int)p[1], (int)p[2]);
    };
    constexpr int kRays = 1500;
    for (const V3& p : photos)
        for (int r = 0; r < kRays; r++) {
            const double z = 1 - (2 * r + 1.0) / kRays, h = std::sqrt(1 - z * z), a = 2.39996323 * r;
            const V3 d{h * std::cos(a), h * std::sin(a), z};
            auto at = [&](double t) { return V3{p[0] + d[0] * t, p[1] + d[1] * t, p[2] + d[2] * t}; };
            double end = INFINITY;
            for (double t = 0; t < 90 && !std::isfinite(end); t += 0.2)
                if (solid(at(t))) end = t;
            int64_t last = -1;
            for (double t = 0; t < 90; t += 0.5) {
                const int64_t c = cell(at(t));
                if (c >= 0 && c != last && t < end - 1.5) s.passes[(size_t)c]++, s.shut[(size_t)c] += std::isfinite(end);
                if (c >= 0 && c != last && t > end + 1.5) s.behind[(size_t)c]++;
                last = c;
            }
            const int64_t c = std::isfinite(end) ? cell(at(end)) : -1;
            if (c >= 0) s.ends[(size_t)c]++;
        }
    for (size_t c = 0; c < N; c++) s.dense[c] = s.ends[c] >= 2 && s.ends[c] > s.passes[c];
    return s;
}

void fill_start(dsparse::SightCounts& s, const V3& lo, const V3& hi) {
    for (int64_t c = 0; c < s.g.size(); c++) {
        int i, j, k;
        s.g.ijk(c, i, j, k);
        s.start[(size_t)c] = i >= lo[0] && i < hi[0] && j >= lo[1] && j < hi[1] && k >= lo[2] && k < hi[2];
    }
}

std::vector<V3> photo_grid(double x0, double x1, double y0, double y1) {
    std::vector<V3> out;
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < 4; j++)
            for (const double z : {12.0, 17.0}) out.push_back({x0 + (x1 - x0) * i / 5, y0 + (y1 - y0) * j / 3, z});
    return out;
}

float sdf_at(const dsparse::CellFit& f, int i, int j, int k) { return f.sdf[(size_t)kGrid.at(i, j, k)]; }

// A room 8..56 x 8..36 x 5..27, one long wall mostly glass, the start reaching past it.
void holey_room() {
    auto room = [](const V3& p) {
        const bool out = p[0] < 8 || p[0] > 56 || p[1] < 8 || p[2] < kFloor || p[2] > 27;
        if (p[1] <= 36) return out;
        const bool glass = std::fmod(p[0], 8) < 5 && p[2] > 8 && p[2] < 22;
        return p[1] < 37.2 && !glass;
    };
    auto photos = photo_grid(14, 50, 13, 31);
    auto s = look(photos, room);
    fill_start(s, {4, 4, kFloor}, {60, 43, 22});
    const auto f = dsparse::fit_cells(s);
    std::printf("  walled %.2f, %d panels, %d walls\n", f.walled, f.panels, f.walls);
    check(f.indoor, "a room is taken as indoors");
    int past = 0, start_past = 0;
    for (int i = 0; i < kGrid.n[0]; i++)
        for (int j = 38; j < kGrid.n[1]; j++)
            for (int k = 0; k < kGrid.n[2]; k++) past += sdf_at(f, i, j, k) < 0, start_past += f.start[(size_t)kGrid.at(i, j, k)];
    dsparse::cells::Mask saved(f.sdf.size());
    for (size_t c = 0; c < saved.size(); c++) saved[c] = std::lround(f.sdf[c] * 16) < 0;
    int pieces, starts;
    dsparse::cells::label(kGrid, saved, pieces), dsparse::cells::label(kGrid, f.start, starts);
    check(pieces == 1 && starts == 1, "start and fit are one piece each, as saved");
    check(past == 0 && start_past == 0, "a wall full of holes stops the start and the fit");
    check(sdf_at(f, 32, 22, 12) < 0 && sdf_at(f, 32, 22, 5) < 0, "the room and its floor are inside");
    s.valid = s.start;
    for (int64_t c = 0; c < s.g.size(); c++) s.valid[(size_t)c] &= c % s.g.n[2] >= 9;
    const auto held = dsparse::fit_cells(s);
    int added = 0;
    for (size_t c = 0; c < held.sdf.size(); c++) added += held.sdf[c] < 0 && !s.valid[c];
    check(added == 0 && sdf_at(held, 32, 22, 12) < 0, "nothing past the valid volume is added");
    s.valid.clear();
    const auto open = dsparse::fit_cells(s, SceneKind::Outdoor);
    int leaked = 0;
    for (int i = 0; i < kGrid.n[0]; i++) leaked += sdf_at(open, i, 38, 14) < 0;
    check(leaked > 0 && open.panels == 0, "which it does not without panels");
}

// A pole leaning a cell in eight, and a crown of loose leaves, on open ground.
void open_ground() {
    std::vector<V3> leaves;
    std::mt19937 rng(4);
    std::uniform_real_distribution<double> u(-6.0, 6.0);
    while (leaves.size() < 260) {
        const V3 p{u(rng), u(rng), u(rng)};
        if (p[0] * p[0] + p[1] * p[1] + p[2] * p[2] < 36) leaves.push_back({48 + p[0], 22 + p[1], 18 + p[2]});
    }
    auto pole_x = [](double z) { return 18.5 + (z - kFloor) / 8; };
    auto scene = [&](const V3& p) {
        if (p[2] < kFloor || std::hypot(p[0] - pole_x(p[2]), p[1] - 22.5) < 0.6) return true;
        if (std::hypot(p[0] - 48, p[1] - 22) > 7) return false;
        for (const V3& q : leaves)
            if (std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]) < 0.6) return true;
        return false;
    };
    std::vector<V3> photos;
    for (int a = 0; a < 24; a++)
        for (const double z : {11.0, 17.0})
            photos.push_back({32 + 25 * std::cos(a * kPi / 12), 22 + 16 * std::sin(a * kPi / 12), z});
    auto s = look(photos, scene);
    fill_start(s, {3, 3, kFloor}, {61, 41, 24});
    const auto f = dsparse::fit_cells(s);
    std::printf("  walled %.2f, %d poles\n", f.walled, f.poles);
    check(!f.indoor, "open ground is taken as outdoors");
    const std::vector<double> sdf(f.sdf.begin(), f.sdf.end());
    double least = INFINITY, most = 0;
    for (int k = 7; k < 22; k++)
        for (int a = 0; a < 16; a++) {
            double r = 0;
            for (; r < 8; r += 0.05) {
                const V3 x{pole_x(k + 0.5) + r * std::cos(a * kPi / 8), 22.5 + r * std::sin(a * kPi / 8), k + 0.5};
                if (dsparse::cells::sample(kGrid, sdf, x) < 0) break;
            }
            least = std::min(least, r), most = std::max(most, r);
        }
    std::printf("  kept %.2f to %.2f cells from the pole\n", least, most);
    check(f.poles >= 1 && least > 1.4 && most < 3.2, "a leaning pole is kept off evenly all the way up");
    int in_crown = 0;
    for (int64_t c = 0; c < kGrid.size(); c++) {
        int i, j, k;
        kGrid.ijk(c, i, j, k);
        in_crown += std::hypot(i + 0.5 - 48, j + 0.5 - 22, k + 0.5 - 18) < 4 && f.sdf[(size_t)c] < 0;
    }
    check(in_crown == 0, "a crown is closed between its leaves");

    fill_start(s, {20, 12, kFloor}, {44, 32, 14});
    const auto tight = dsparse::fit_cells(s);
    bool start = true, fit = true;
    for (const V3& p : photos) {
        const size_t c = (size_t)dsparse::cells::cell_at(kGrid, p);
        start = start && tight.start[c], fit = fit && tight.sdf[c] < 0;
    }
    check(start && fit, "photos outside the start are taken in");
}

void floor_level() {
    std::mt19937 rng(8);
    std::uniform_real_distribution<double> u(-0.25, 0.25);
    std::vector<double> top(40 * 30);
    for (int i = 0; i < 40; i++)
        for (int j = 0; j < 30; j++) top[(size_t)i * 30 + j] = (i < 20 ? 5.0 : 7.0) + u(rng);
    for (int i = 6; i < 10; i++)
        for (int j = 8; j < 12; j++) top[(size_t)i * 30 + j] = -INFINITY;
    const auto at = dsparse::walking_level(top, 40, 30);
    double rough = 0, step = INFINITY;
    for (int j = 1; j < 30; j++)
        for (int i = 1; i < 40; i++) {
            const double d = std::fabs(at[(size_t)i * 30 + j] - at[(size_t)(i - 1) * 30 + j]);
            if (i == 20) step = std::min(step, d);
            else rough = std::max(rough, d);
        }
    std::printf("  steps of %.2f on the flat, %.2f at the stair\n", rough, step);
    check(rough < 0.15, "the floor is smoothed, over a gap too");
    check(step > 1.8, "a stair stays");
    const std::vector<double> none(40 * 30, -INFINITY);
    check(!std::isfinite(dsparse::walking_level(none, 40, 30)[0]), "no ground stays none");
}

}  // namespace

int main() {
    try {
        floor_level();
        holey_room();
        open_ground();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
    return 0;
}
