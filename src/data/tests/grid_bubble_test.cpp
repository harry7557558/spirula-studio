// The grid Bubble (data/GridBubble.h) on a synthetic room. Given a dataset
// folder and an output path (and optionally an up), it builds that dataset's
// bubble_grid.bin instead.

#include "data/DatasetParser.h"
#include "data/GridBubble.h"
#include "data/GroundLevels.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>

namespace {
void check(bool ok, const char* name) {
    if (!ok) throw std::runtime_error(name);
    std::printf("PASS %s\n", name);
}

double sdf_at(const dsparse::GridBubble& g, double x, double y, double z) {
    const double p[3] = {x, y, z};
    int ijk[3];
    for (int a = 0; a < 3; a++) {
        const double t = g.axes[a * 3] * p[0] + g.axes[a * 3 + 1] * p[1] + g.axes[a * 3 + 2] * p[2];
        ijk[a] = (int)std::floor((t - g.origin[a]) / g.cell);
        if (ijk[a] < 0 || ijk[a] >= g.n[a]) return INFINITY;
    }
    return g.sdf[((size_t)ijk[0] * g.n[1] + ijk[1]) * g.n[2] + ijk[2]];
}

void thin_wall() {
    dsparse::GridBubble g;
    g.n[0] = 20, g.n[1] = 10, g.n[2] = 5, g.cell = 0.1;
    g.sdf.assign(20 * 10 * 5, -0.05f);
    for (int j = 0; j < 10; j++)
        for (int k = 0; k < 5; k++) g.sdf[(size_t)(10 * 10 + j) * 5 + k] = 0.05f;
    double a[3] = {0.75, 0.3, 0.25}, b[3] = {1.35, 0.3, 0.25};
    double jumped[3] = {b[0], b[1], b[2]};
    dsparse::keep_in_grid(g, jumped);
    check(jumped[0] > 1.1, "a point check alone lets a quick move through the wall");
    dsparse::sweep_in_grid(g, a, b);
    check(b[0] < 1.0, "the swept check stops it at the wall");
    double c[3] = {1.35, 0.6, 0.25};
    dsparse::sweep_in_grid(g, a, c);
    check(c[0] < 1.0 && c[1] > 0.45, "and slides it along the wall");
    double e[3] = {1.85, 0.3, 0.25};
    dsparse::sweep_in_grid(g, a, e);
    check(e[0] <= 1.0 + 1e-9, "however long the move");
    // Far beyond a wall whose stored distance has run out, flat.
    dsparse::GridBubble f = g;
    for (int i = 10; i < 20; i++)
        for (int j = 0; j < 10; j++)
            for (int k = 0; k < 5; k++) f.sdf[(size_t)(i * 10 + j) * 5 + k] = 0.05f;
    double flat_out[3] = {1.85, 0.5, 0.25};
    dsparse::keep_in_grid(f, flat_out);
    check(dsparse::grid_distance(f, flat_out) <= 0, "an eye far out where the distance is flat comes back in");
    // At 1 a second, 60 frames a second, toward the wall from 0.25.
    double x[3] = {0.25, 0.5, 0.25}, prev = 1.0 / 60, last = 0;
    bool slowing = true;
    for (int t = 0; t < 120; t++) {
        double y[3] = {x[0] + 1.0 / 60, x[1], x[2]};
        dsparse::brake_in_grid(g, x, y, 1.0 / 60);
        dsparse::sweep_in_grid(g, x, y);
        slowing = slowing && y[0] - x[0] <= prev + 1e-12;
        prev = y[0] - x[0];
        if (t == 60) last = prev;
        std::copy(y, y + 3, x);
    }
    check(slowing && last < 0.5 / 60 && x[0] < 1.0, "braking slows an approach steadily, short of the wall");
    double side[3] = {0.95, 0.5 + 1.0 / 60, 0.25};
    const double at[3] = {0.95, 0.5, 0.25};
    check(!dsparse::brake_in_grid(g, at, side, 1.0 / 60), "and leaves a move along the wall alone");
}

// A tilted ground on two levels, a hedge on it, haze under it.
void two_levels() {
    std::mt19937 rng(5);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    std::vector<std::array<double, 3>> pts, photos;
    std::vector<dsparse::GroundSplat> splats;
    auto ground = [](double x, double y) { return 20 + 0.03 * x + (y > 60 ? 1.2 : 0.0); };
    for (int i = 0; i < 20000; i++) {
        const double x = 100 * u(rng), y = 100 * u(rng), z = ground(x, y) + 0.1 * (u(rng) - 0.5);
        pts.push_back({x, y, x > 70 && y > 70 ? z + 4 * u(rng) : z});
        splats.push_back({{x, y, z - 0.1}, 1.0, 1.0});
        splats.push_back({{x, y, z - 4 * u(rng)}, 0.3, 1.0});
    }
    for (int i = 0; i < 100; i++) photos.push_back({100 * u(rng), 100 * u(rng), 33.0});
    const std::vector<uint8_t> plan(100 * 100, 1);
    for (const bool trained : {false, true}) {
        const auto g = dsparse::find_ground(plan, 100, 100, photos, pts, trained ? &splats : nullptr);
        check(!g.empty() && g.levels.size() == 2, trained ? "two levels from splats" : "two levels from points");
        const auto top = dsparse::ground_top(g, 100, 100, true);
        double worst = 0;
        for (int i = 5; i < 95; i += 10)
            for (int j = 5; j < 95; j += 10)
                if (i < 65 || j < 55) worst = std::max(worst, std::fabs(top[(size_t)i * 100 + j] - ground(i + 0.5, j + 0.5)));
        std::printf("  farthest off %.2f\n", worst);
        check(worst < 0.7, "their heights follow the ground");
    }
    check(dsparse::find_ground(plan, 100, 100, photos, {}).empty(), "no points, no ground");
}

int build_dataset(const char* dir, const char* out, char** up_arg) {
    DatasetParserConfig cfg;
    const auto t0 = std::chrono::steady_clock::now();
    const ParsedDataset ds = parse_colmap_dataset(dir, cfg);
    auto up = dsparse::bubble_up(ds);
    if (up_arg)
        for (size_t a = 0; a < 3; a++) up[a] = std::atof(up_arg[a]);
    std::vector<std::string> log;
    const auto g = dsparse::build_grid_bubble(dsparse::bubble_cameras(ds), up.data(), {}, &log);
    for (const auto& l : log) std::printf("%s\n", l.c_str());
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%.1f s\n", s);
    return dsparse::write_grid_bubble(out, g) ? 0 : 1;
}

// A transforms.json may name its axes in another order than its cameras use.
void raw_up() {
    ParsedDataset ds;
    const double swap[12] = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0};   // file = (x, z, -y)
    std::copy(swap, swap + 12, std::begin(ds.raw_to_file));
    const float level[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    std::copy(level, level + 9, std::begin(ds.normalized_rotation));
    const auto up = dsparse::bubble_up(ds);
    check(up[0] == 0 && up[1] == -1 && up[2] == 0, "up follows the file's axis change into the cameras' frame");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 3 || argc == 6) return build_dataset(argv[1], argv[2], argc == 6 ? argv + 3 : nullptr);
        // A 6 x 4 x 2.5 room, z up, its walls sampled, a box in one corner.
        std::mt19937 rng(3);
        std::uniform_real_distribution<double> u(0.0, 1.0);
        std::vector<double> pts;
        auto face = [&](int axis, double at, int n) {
            const double size[3] = {6, 4, 2.5};
            for (int i = 0; i < n; i++) {
                double p[3] = {u(rng) * size[0], u(rng) * size[1], u(rng) * size[2]};
                p[axis] = at;
                pts.insert(pts.end(), p, p + 3);
            }
        };
        for (int a = 0; a < 3; a++) {
            const double size[3] = {6, 4, 2.5};
            face(a, 0, 4000);
            face(a, size[a], 4000);
        }
        for (int i = 0; i < 3000; i++) {
            const double p[3] = {0.2 + u(rng), 0.2 + u(rng), u(rng) * 0.8};
            pts.insert(pts.end(), p, p + 3);
        }
        std::vector<dsparse::BubbleCamera> cams;
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < 3; j++)
                for (int k = 0; k < 8; k++) {
                    dsparse::BubbleCamera c{};
                    c.c[0] = 1.5 + 0.75 * i, c.c[1] = 1.25 + 0.75 * j, c.c[2] = k % 2 ? 0.6 : 1.5;
                    const double a = k * 3.14159265358979 / 4;
                    const double f[3] = {std::cos(a), std::sin(a), 0}, d[3] = {0, 0, -1};
                    // Rows right, down, forward; right = down x forward.
                    const double r[3] = {d[1] * f[2] - d[2] * f[1], d[2] * f[0] - d[0] * f[2], d[0] * f[1] - d[1] * f[0]};
                    for (int t = 0; t < 3; t++) c.r[t] = r[t], c.r[3 + t] = d[t], c.r[6 + t] = f[t];
                    c.width = 640, c.height = 480, c.fx = c.fy = 320, c.cx = 320, c.cy = 240;
                    cams.push_back(c);
                }
        dsparse::GridBubbleParams p;
        p.cells = 64;
        const double up[3] = {0, 0, 2};
        std::vector<std::string> log;
        const auto g = dsparse::build_grid_bubble(cams, up, p, &log);
        for (const auto& l : log) std::printf("  %s\n", l.c_str());
        check(!g.empty(), "builds a grid");
        check(sdf_at(g, 3, 2, 1.5) < 0, "the room's middle is inside");
        bool all_in = true;
        for (const auto& c : cams) all_in &= sdf_at(g, c.c[0], c.c[1], c.c[2]) < 0;
        check(all_in, "every camera is inside");
        check(*g.ground == false, "and it is not cut at a ground");
        // Photos in a long row, all looking across it: far wider than the row is.
        std::vector<dsparse::BubbleCamera> row;
        for (const auto& c : cams) {
            row.push_back(c);
            row.back().c[0] = (c.c[0] - 3) * 4, row.back().c[1] = (c.c[1] - 2) * 0.1;
        }
        for (const auto* set : {&cams, &row}) {
            const auto v = dsparse::build_grid_bubble(*set, up, p);
            size_t widest = 0, face = 0;
            for (int a = 0; a < 3; a++) {
                std::vector<size_t> held((size_t)v.n[a], 0);
                for (size_t c = 0; c < v.sdf.size(); c++) {
                    const size_t at[3] = {c / v.n[2] / v.n[1], c / v.n[2] % v.n[1], c % v.n[2]};
                    held[at[a]] += v.sdf[c] < 0;
                }
                size_t i = 0, j = held.size() - 1;
                while (!held[i]) i++;
                while (!held[j]) j--;
                for (size_t h : held) widest = std::max(widest, h);
                if (std::max(held[i], held[j]) * 4 > *std::max_element(held.begin(), held.end())) face++;
            }
            check(widest > 0 && face == 0, "the valid volume is round, with no side cut flat");
        }
        const std::string bin = dsparse::grid_bubble_bin(g);
        check(bin.rfind("{\"format\": \"spirula-bubble-grid\"", 0) == 0 &&
              bin.size() == bin.find('\n') + 1 + g.sdf.size(), "writes bubble_grid.bin");
        {
            const auto file = std::filesystem::temp_directory_path() / "grid_bubble_test.bin";
            dsparse::write_grid_bubble(file, g);
            const auto back = dsparse::read_grid_bubble(file);
            std::filesystem::remove(file);
            const double mid[3] = {3, 2, 1.5};
            check(!back.empty() && back.n[0] == g.n[0] && back.n[2] == g.n[2] &&
                      std::fabs(dsparse::grid_distance(back, mid) - std::max(sdf_at(g, 3, 2, 1.5), -127.0 / 16 * g.cell)) < back.cell,
                  "bubble_grid.bin reads back");
            double c[3];
            check(dsparse::grid_center(back, c) && dsparse::grid_distance(back, c) < 0, "its centre is inside");
            double in[3] = {3, 2, 1.5}, out[3] = {3, 2, 3.5}, distant[3] = {30, 2, 1.5};
            check(!dsparse::keep_in_grid(back, in), "an eye inside stays");
            check(dsparse::keep_in_grid(back, out) && dsparse::grid_distance(back, out) <= 1e-6 &&
                      std::fabs(out[0] - 3) < back.cell && out[2] < 3.5,
                  "an eye above comes down onto the boundary");
            check(dsparse::keep_in_grid(back, distant) && dsparse::grid_distance(back, distant) <= back.cell,
                  "and one far past the grid comes back");
            check(dsparse::read_grid_bubble("no such file.bin").empty(), "a missing file reads empty");
        }
        {
            // The room's own points stand in for trained splats.
            log.clear();
            std::vector<dsparse::BubbleDepth> depths;
            for (const auto& cam : cams) depths.push_back(dsparse::points_depth(cam, pts, 64));
            std::vector<dsparse::BubbleSplat> splats;
            for (size_t i = 0; i + 2 < pts.size(); i += 3) splats.push_back({{pts[i], pts[i + 1], pts[i + 2]}, 0.01, 0.05, 0.9});
            const auto r = dsparse::refine_grid_bubble(g, cams, depths, pts, splats, {}, &log);
            for (const auto& l : log) std::printf("  %s\n", l.c_str());
            bool in = true;
            for (const auto& c : cams) in &= sdf_at(r, c.c[0], c.c[1], c.c[2]) < 0;
            check(in && sdf_at(r, 3, 2, 1.5) < 0, "refining keeps the cameras and the middle");
            check(!(sdf_at(r, 6.0, 2, 1.2) < 0) && !(sdf_at(r, 0.7, 0.7, 0.4) < 0), "and stays off the walls and box");
            check(!(sdf_at(r, 3, 2, 0.0) < 0) && sdf_at(r, 3, 2, 0.4) < 0 && *r.ground, "it stops at the floor");
            int added = 0;
            for (size_t c = 0; c < r.sdf.size(); c++) {
                if (!(r.sdf[c] < 0)) continue;
                double x[3] = {0, 0, 0};
                const int at[3] = {(int)(c / r.n[2] / r.n[1]), (int)(c / r.n[2] % r.n[1]), (int)(c % r.n[2])};
                for (int a = 0; a < 3; a++)
                    for (int b = 0; b < 3; b++) x[b] += r.axes[a * 3 + b] * (r.origin[a] + (at[a] + 0.5) * r.cell);
                added += dsparse::grid_distance(g, x) > 0.5 * g.cell;
            }
            check(added == 0, "and adds nothing to the valid volume");
            check(dsparse::refine_grid_bubble(g, cams, {}, pts, splats).sdf == g.sdf, "no depths keep the Bubble");
            // A post in the middle, then the same in faint splats, as a jet of water trains.
            auto posted = [&](double opacity) {
                std::vector<double> with = pts;
                auto s = splats;
                std::mt19937 r2(9);
                for (int i = 0; i < 60000; i++) {
                    const double a = 6.2832 * u(r2), x[3] = {3 + 0.2 * std::cos(a), 1.6 + 0.2 * std::sin(a), 2.5 * u(r2)};
                    with.insert(with.end(), x, x + 3);
                    s.push_back({{x[0], x[1], x[2]}, 0.01, 0.05, opacity});
                }
                std::vector<dsparse::BubbleDepth> d;
                for (const auto& cam : cams) d.push_back(dsparse::points_depth(cam, with, 64));
                const auto f = dsparse::refine_grid_bubble(g, cams, d, pts, s);
                int open = 0;
                for (int i = 0; i < 100; i++)
                    open += sdf_at(f, 3 + 0.2 * std::cos(0.62832 * i), 1.6 + 0.2 * std::sin(0.62832 * i), 0.7 + 0.01 * i) < 0;
                std::printf("  post of opacity %.1f: %d%% of it open\n", opacity, open);
                return open;
            };
            check(posted(0.9) < 30, "a post blocks");
            check(posted(0.2) > 90, "one of faint splats does not");
            // The same room turned a quarter about its middle no longer matches.
            std::vector<double> turned = pts;
            for (size_t i = 0; i + 2 < pts.size(); i += 3)
                turned[i] = 3 - (pts[i + 1] - 2), turned[i + 1] = 2 + (pts[i] - 3);
            std::vector<dsparse::BubbleDepth> moved;
            for (const auto& cam : cams) moved.push_back(dsparse::points_depth(cam, turned, 64));
            const double same = dsparse::depth_agreement(depths, depths), other = dsparse::depth_agreement(depths, moved);
            std::printf("  depth agreement: same %.3f, turned %.3f\n", same, other);
            check(same == 1.0 && other < 0.5, "a turned model's depths disagree");
            check(dsparse::depth_agreement(depths, {}) < 0, "nothing to compare says so");
        }
        check(dsparse::build_grid_bubble({}, up).empty(), "no cameras builds nothing");
        thin_wall();
        two_levels();
        raw_up();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
    return 0;
}
