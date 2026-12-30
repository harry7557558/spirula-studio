// mesh_stages -- the finishing chain's patch-wise culling and slit filling
// (mesh/MeshStages.h) on grids whose answer is known, the point lists
// bisection samples, and the run's progress inside a stage.
//
//   ./build_vulkan/mesh_stages

#include "core/SourcePath.h"
#include "mesh/MeshCheck.h"
#include "mesh/MeshStages.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

int g_fail = 0;

void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("FAIL %s:%d  %s\n", SS_FILE, line, what);
    g_fail++;
}
#define CHECK(cond) check((cond), #cond, __LINE__)

// An n x n vertex grid at x0, two triangles per cell; cells for which
// `hole(i, j)` holds are left out.
template <class Hole>
void add_grid(meshing::MeshData& m, int n, float x0, Hole hole) {
    const int base = (int)m.V.size();
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) m.V.push_back({x0 + (float)i, (float)j, 0.0f});
    for (int j = 0; j + 1 < n; ++j)
        for (int i = 0; i + 1 < n; ++i) {
            if (hole(i, j)) continue;
            const int a = base + j * n + i, b = a + 1, c = a + n, d = c + 1;
            m.F.push_back({a, b, d});
            m.F.push_back({a, d, c});
        }
}

void culling() {
    const int n = 24;
    meshing::MeshData m;
    add_grid(m, n, 0.0f, [](int, int) { return false; });
    add_grid(m, n, 100.0f, [](int, int) { return false; });   // a part nobody sees
    std::vector<unsigned char> vis(m.V.size(), 1);
    for (size_t v = (size_t)n * n; v < vis.size(); ++v) vis[v] = 0;
    auto at = [&](int i, int j) -> unsigned char& { return vis[(size_t)j * n + i]; };
    // a pit: four unseen vertices inside seen surface
    at(5, 5) = at(6, 5) = at(5, 6) = at(6, 6) = 0;
    // an unseen region with a speck of seen vertices in it
    for (int j = 10; j < 22; ++j)
        for (int i = 10; i < 22; ++i) at(i, j) = 0;
    at(15, 15) = at(16, 15) = 1;

    const long kept = meshing::despeckle_visibility(m, vis, 64);
    CHECK(kept == 4);
    CHECK(at(5, 5) == 1 && at(6, 6) == 1);
    CHECK(at(15, 15) == 0 && at(16, 15) == 0);
    CHECK(at(12, 12) == 0);
    CHECK(at(2, 2) == 1);
    bool far_seen = false;
    for (size_t v = (size_t)n * n; v < vis.size(); ++v) far_seen = far_seen || vis[v];
    CHECK(!far_seen);
}

void slit() {
    // A 42-edge slit one cell wide: over the edge limit, closed all the same.
    meshing::MeshData m;
    add_grid(m, 48, 0.0f, [](int i, int j) { return j == 23 && i >= 14 && i < 34; });
    meshing::MeshCheckLimits lim;
    lim.intersections = false;
    CHECK(meshing::check_mesh(m, lim).boundary_loops == 2);
    meshing::fill_holes(m, 0.0f, 4, false);
    const meshing::MeshCheckReport r = meshing::check_mesh(m, lim);
    CHECK(r.boundary_loops == 1);
    CHECK(r.nonmanifold_edges == 0 && r.misoriented_edges == 0 && r.folds == 0);

    // A square hole of the same length is not a slit and stays.
    meshing::MeshData q;
    add_grid(q, 24, 0.0f, [](int i, int j) { return i >= 8 && i < 15 && j >= 8 && j < 15; });
    meshing::fill_holes(q, 0.0f, 4, false);
    CHECK(meshing::check_mesh(q, lim).boundary_loops == 2);
}

// The evaluator samples a step's points in one batch and reads back the one
// each edge turned to: the list must hold the walk's own midpoints, bit for bit.
void bisection() {
    const float lo[3] = {0.1f, -3.7f, 1e-3f}, hi[3] = {0.9f, 2.25f, 7.0f};
    for (int step = 0; step < meshing::kBisectionStepsPerLoop; ++step) {
        float pts[(1 << (meshing::kBisectionStepsPerLoop - 1)) * 3];
        meshing::bisection_points(lo, hi, step, pts);
        for (int turns = 0; turns < (1 << step); ++turns) {
            float a[3] = {lo[0], lo[1], lo[2]}, b[3] = {hi[0], hi[1], hi[2]};
            for (int t = step - 1; t >= 0; --t)
                for (int d = 0; d < 3; ++d) {
                    const float m = 0.5f * (a[d] + b[d]);
                    if ((turns >> t) & 1) a[d] = m; else b[d] = m;
                }
            for (int d = 0; d < 3; ++d) CHECK(pts[3 * turns + d] == 0.5f * (a[d] + b[d]));
        }
    }
}

// A run whose loops over the cameras dwarf the rest, at 5 s a camera, where the
// cost table expects milliseconds: the work done is the share of its ten loops.
void progress() {
    using P = meshing::MeshPhase;
    double work = 0.0;
    const meshing::MeshProgressSink sink = [&](const meshing::MeshProgressReport& r) {
        work = r.work;
    };
    meshing::MeshingConfig cfg;
    meshing::MeshProgress p(cfg, sink, 1e6, true, false);
    double now = 0.0;
    int finished = 0;
    auto query = [&](int loops) {
        double last = 0.0;
        for (int c = 1; c <= 100 * loops; ++c) {
            p.cameras(c / (100.0 * loops), loops, now += 5.0);
            if (c > 10) CHECK(work > last);   // at every camera, once their pace is known
            last = work;
        }
        finished += loops;
        CHECK(std::fabs(work - 0.1 * finished) < 0.05);
    };
    p.enter(P::Occupancy); query(1);
    p.enter(P::Bisection); query(3);
    p.enter(P::Merge);     query(1);
    p.enter(P::Pass1);     query(1); query(1);
    p.enter(P::Pass2);     query(1); query(1);
    p.enter(P::Color);     query(1);
}

}  // namespace

int main() {
    culling();
    slit();
    bisection();
    progress();
    if (g_fail == 0) std::printf("mesh_stages: all passed\n");
    return g_fail == 0 ? 0 : 1;
}
