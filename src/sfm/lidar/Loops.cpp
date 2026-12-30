#include "sfm/lidar/Loops.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <list>

#include "core/Env.h"

#include "sfm/lidar/Dense.h"
#include "sfm/lidar/Places.h"

namespace sfm::lidar {

namespace {

// The last few places built: a stretch of submaps each, the most recent first.
class PlaceShelf {
public:
    PlaceShelf(const Track& track, const std::vector<Keyframe>& keys, const std::vector<size_t>& key0)
        : track_(track), keys_(keys), key0_(key0) {}
    std::shared_ptr<Place> get(int from, int to) {
        for (auto it = held_.begin(); it != held_.end(); ++it)
            if (it->from == from && it->to == to) {
                held_.splice(held_.begin(), held_, it);
                return held_.front().place;
            }
        if (held_.size() >= 64) held_.pop_back();
        held_.push_front({from, to, buildPlace(track_, keys_, key0_[(size_t)from], key0_[(size_t)to + 1])});
        return held_.front().place;
    }

private:
    struct Held {
        int from, to;
        std::shared_ptr<Place> place;
    };
    const Track& track_;
    const std::vector<Keyframe>& keys_;
    const std::vector<size_t>& key0_;
    std::list<Held> held_;
};

}  // namespace

LoopStats closeLoops(Track& track, const std::vector<OdometryMap::Submap>& submaps,
                     const std::vector<Keyframe>& keys, const std::vector<Tilt>& lean, const LoopOptions& opt) {
    LoopStats st;
    const int n = (int)submaps.size();
    if (n < 3 || keys.empty()) return st;
    const std::atomic<bool>* cancel = opt.graph.cancel;
    auto cancelled = [&] { return cancel && cancel->load(); };
    const bool log = spirula::env("LIDAR_LOOP_LOG") != nullptr;

    // Each submap's keyframes, the ball they stood in, and how far it saw.
    std::vector<size_t> key0((size_t)n + 1, keys.size());
    for (size_t k = keys.size(); k-- > 0;) key0[(size_t)track.sweeps[keys[k].sweep].submap] = k;
    for (int s = n - 1; s >= 0; s--) key0[(size_t)s] = std::min(key0[(size_t)s], key0[(size_t)s + 1]);
    struct Ball {
        Vec3 centre{0, 0, 0};
        double radius = 0, depth = 0;
    };
    std::vector<Ball> balls((size_t)n);
    for (int s = 0; s < n; s++) {
        Ball& b = balls[(size_t)s];
        const size_t k0 = key0[(size_t)s], k1 = key0[(size_t)s + 1];
        std::vector<float> depth;
        for (size_t k = k0; k < k1; k++) {
            b.centre = b.centre + track.sweepP(keys[k].sweep) * (1.0 / (double)(k1 - k0));
            depth.push_back(track.sweeps[keys[k].sweep].scale);
        }
        for (size_t k = k0; k < k1; k++) b.radius = std::max(b.radius, (track.sweepP(keys[k].sweep) - b.centre).norm());
        if (depth.empty()) continue;
        std::nth_element(depth.begin(), depth.begin() + (std::ptrdiff_t)(depth.size() / 2), depth.end());
        b.depth = depth[depth.size() / 2];
    }
    std::vector<float> fits;
    for (const SweepState& s : track.sweeps)
        if (s.tracked && s.matched > 0) fits.push_back(s.rms);
    if (!fits.empty()) std::nth_element(fits.begin(), fits.begin() + (std::ptrdiff_t)(fits.size() / 2), fits.end());
    const double fit = fits.empty() ? 0.03 : std::max(0.005, (double)fits[fits.size() / 2]);

    PoseGraph graph(track, submaps, opt.graph);
    if (track.upright) {
        std::vector<Tilt> tilts((size_t)n);
        for (size_t s = 0; s < tilts.size() && s < lean.size(); s++) tilts[s].sigma = std::max(0.002, lean[s].sigma);
        graph.setTilts(std::move(tilts), true);
    }
    if (!graph.refresh()) return st;
    PlaceShelf shelf(track, keys, key0);

    // How unsure the graph is of `a` from the submap `against` was given, with
    // what runs on from one submap to the next counted in.
    auto unsure = [&](int a, const Vec3& centre) {
        Block6 S = graph.unsure(a, centre);
        const double on = 1.0 + opt.run_on * opt.run_on * std::max(0, graph.hops(a) - 1);
        for (double& v : S) v *= on;
        return S;
    };
    // ... and how far out it is looked for.
    auto search = [&](int a, const Vec3& centre) {
        Block6 S = unsure(a, centre);
        const double jump = opt.jump * balls[(size_t)a].depth;
        S[14] += opt.jump_turn * opt.jump_turn * graph.hops(a);
        for (size_t u : {21, 28}) S[u] += jump * jump * graph.hops(a);
        return S;
    };
    auto attempt = [&](int a, int b, int wide, GraphEdge& edge, Registration& reg, double& off, double& turned) {
        const int a0 = std::max(0, a - wide), a1 = std::min(a + wide, std::max(a, b - wide - 2));
        const int b0 = std::max(a1 + 2, b - wide), b1 = std::min(n - 1, b + wide);
        if (b0 > b) return false;
        const std::shared_ptr<Place> pa = shelf.get(a0, a1), pb = shelf.get(b0, b1);
        Guess g;
        g.level = track.upright;
        g.sigmas = opt.sigmas;
        g.fit = fit;
        g.core = 1.0 / (b1 - b0 + 1);
        graph.between(a, b, pb->centre, g.R, g.shift);
        g.unsure = search(a, pb->centre);
        reg = registerPlaces(*pa, *pb, g, cancel);
        off = reg.across(reg.shift - g.shift).norm();
        turned = so3Log(mul(reg.R, transpose(g.R))).norm();
        // SS_LIDAR_LOOP_LOG=1: each registration tried, and why it was not taken.
        if (log)
            std::fprintf(stderr, "loop %d-%d (%d-%d, %d-%d): %.0f m between, unsure of %.2f %.2f %.2f m %.2f deg; shared %.0f%%, rms %.3f m, "
                         "out by %.3f m %.3f deg%s%s%s\n", a, b, a0, a1, b0, b1, submaps[(size_t)b].path - submaps[(size_t)a + 1].path,
                         std::sqrt(g.unsure[21]), std::sqrt(g.unsure[28]), std::sqrt(g.unsure[35]), std::sqrt(g.unsure[14]) * 57.29578,
                         100 * reg.overlap, reg.rms, off, turned * 57.29578, reg.partial ? ", walls one way" : "",
                         reg.ok ? "" : "; not taken: ", reg.why);
        if (!reg.ok) return false;
        edge = GraphEdge();
        edge.a = a;
        edge.b = b;
        edge.R = reg.R;
        edge.centre = reg.centre;
        edge.shift = reg.shift;
        edge.info = reg.info;
        edge.wide = wide;
        if (reg.partial) edge.open = reg.weak;
        // What pins a wider stretch may be a submap off: half the way there and
        // back is the track's own.
        if (wide > 0 && !reg.partial) {
            Block6 C;
            if (!spdInverse(6, edge.info.data(), C.data())) return false;
            for (int s = a0; s < b1; s++)
                if (s < a1 || s >= b0)
                    for (size_t i = 0; i < 36; i++) C[i] += 0.5 * graph.slip(s)[i];
            if (!spdInverse(6, C.data(), edge.info.data())) return false;
        }
        return true;
    };
    // An edge taken, in place of the last one when it is of the same two, unless
    // the others then contradict it, or it them.
    bool stale = false;          // the graph does not know its last edges yet
    bool out = false;            // some place was not where the track had it
    std::vector<GraphEdge> refused;   // the last of each two places that were
    auto take = [&](const GraphEdge& edge, bool instead, double off, double turned) {
        const PoseGraph::State before = graph.state();
        if (instead) graph.edges().pop_back();
        int held = 0, still = 0;
        for (const GraphEdge& e : graph.edges()) held += e.weight >= 0.5 ? 1 : 0;
        graph.edges().push_back(edge);
        // Places that already agree to within the sweeps' own fit can wait for
        // the last solve: they move nothing the next ones are looked for by.
        if (off < std::max(0.05, 1.5 * fit) && turned < 0.006) {
            stale = true;
            return true;
        }
        stale = false;
        if (graph.solve()) {
            for (const GraphEdge& e : graph.edges()) still += e.weight >= 0.5 ? 1 : 0;
            if (still >= held + 1) {
                out = true;
                graph.against(edge.b);
                return true;
            }
            if (log) {
                std::fprintf(stderr, "  %d-%d contradicts %d of %d:", edge.a, edge.b, held + 1 - still, held);
                for (const GraphEdge& e : graph.edges())
                    if (e.weight < 0.5) std::fprintf(stderr, " %d-%d (%.2f)", e.a, e.b, e.weight);
                std::fprintf(stderr, ": undone\n");
            }
        }
        graph.restore(before);
        if (graph.refresh()) graph.against(edge.b);
        refused.erase(std::remove_if(refused.begin(), refused.end(), [&](const GraphEdge& e) { return e.a == edge.a && e.b == edge.b; }),
                      refused.end());
        refused.push_back(edge);
        return false;
    };
    // Where the track slipped, each registration alone contradicts it. Heard
    // together they outweigh it, if two that share no stretch of it agree.
    auto appeal = [&] {
        if (refused.size() < 2) return false;
        const PoseGraph::State before = graph.state();
        std::vector<GraphEdge>& edges = graph.edges();
        auto heard = [&](const GraphEdge& e) {
            return std::any_of(refused.begin(), refused.end(), [&](const GraphEdge& r) { return e.a == r.a && e.b == r.b; });
        };
        edges.erase(std::remove_if(edges.begin(), edges.end(), heard), edges.end());
        edges.insert(edges.end(), refused.begin(), refused.end());
        if (graph.solve()) {
            int won = 0, lost = 0;
            bool twice = false;
            for (const GraphEdge& e : edges) {
                (heard(e) ? won : lost) += heard(e) == (e.weight >= 0.5) ? 1 : 0;
                if (!heard(e) || e.weight < 0.5) continue;
                for (const GraphEdge& r : edges)
                    twice = twice || (heard(r) && r.weight >= 0.5 && std::abs(r.a - e.a) > r.wide + e.wide && std::abs(r.b - e.b) > r.wide + e.wide);
            }
            if (log) {
                std::fprintf(stderr, "appeal: %d of %zu won, %d held before lost:", won, refused.size(), lost);
                for (const GraphEdge& e : edges)
                    if (heard(e) || e.weight < 0.5) std::fprintf(stderr, " %s%d-%d (%.2f)", heard(e) ? "" : "!", e.a, e.b, e.weight);
                std::fprintf(stderr, "\n");
            }
            if (twice && won >= lost + 2) {
                edges.erase(std::remove_if(edges.begin(), edges.end(), [](const GraphEdge& e) { return e.weight < 0.5; }), edges.end());
                refused.clear();
                if (graph.solve()) return true;
            }
        }
        graph.restore(before);
        graph.refresh();
        return false;
    };

    // Earlier submaps that may have seen what `b` did, the nearest first.
    auto candidates = [&](int b) {
        const Ball& bb = balls[(size_t)b];
        const Vec3 cb = graph.moved(b, bb.centre);
        std::vector<std::pair<double, int>> cand;
        for (int a = 0; a + 1 < b; a++) {
            const Ball& ba = balls[(size_t)a];
            if (ba.depth <= 0 || submaps[(size_t)b].views - submaps[(size_t)a + 1].views < opt.least_views) continue;
            const Block6 S = search(a, bb.centre);
            const double sight = opt.sight * std::max(ba.depth, bb.depth) + opt.sigmas * std::sqrt(std::max(S[21], S[28]));
            if ((graph.moved(a, ba.centre) - cb).norm() - ba.radius - bb.radius > sight) continue;
            double nearest = 1e30;
            for (size_t i = key0[(size_t)a]; i < key0[(size_t)a + 1]; i++) {
                const Vec3 p = graph.moved(a, track.sweepP(keys[i].sweep));
                for (size_t j = key0[(size_t)b]; j < key0[(size_t)b + 1]; j++)
                    nearest = std::min(nearest, (p - graph.moved(b, track.sweepP(keys[j].sweep))).norm());
            }
            if (nearest <= sight) cand.push_back({nearest, a});
        }
        std::sort(cand.begin(), cand.end());
        return cand;
    };
    // Along walls that all run one way more of the stretch is taken in, until its
    // ends come into view, while the graph is not sure enough of where it lies.
    auto close = [&](int a, int b) {
        bool has = false;
        st.tried++;
        for (int wide = 0; wide <= opt.widest && !cancelled(); wide++) {
            GraphEdge edge;
            Registration reg;
            double off = 0, turned = 0;
            if (attempt(a, b, wide, edge, reg, off, turned) && take(edge, has, off, turned)) {
                has = true;
                st.worst_shift = std::max(st.worst_shift, off);
                st.worst_turn = std::max(st.worst_turn, turned);
            }
            if (!reg.partial) break;
            const double open = std::sqrt(along(unsure(a, reg.centre), {0, 0, 0, reg.weak.x, reg.weak.y, 0}));
            if (2.0 * open <= opt.loose * balls[(size_t)a].depth) break;
        }
    };

    // Once over for the places it came back to; when that moved the track, once
    // more for every other two that now lie over each other, as they are.
    for (int round = 0; round < 3 && (round == 0 || out); round++) {
        for (int b = 2; b < n; b++) {
            if (cancelled()) return st;
            if (balls[(size_t)b].depth <= 0) continue;
            if (stale && !graph.refresh()) return st;
            stale = false;
            graph.against(b);
            std::vector<int> taken;
            for (const auto& [d, a] : candidates(b)) {
                if ((int)taken.size() >= opt.per_submap * (round ? 2 : 1)) break;
                const int apart = round ? 0 : 1;
                if (std::any_of(taken.begin(), taken.end(), [&, a = a](int o) { return std::abs(o - a) <= apart; })) continue;
                taken.push_back(a);
                const std::vector<GraphEdge>& have = graph.edges();
                if (std::none_of(have.begin(), have.end(), [&, a = a](const GraphEdge& e) { return e.a == a && e.b == b; })) close(a, b);
            }
        }
        const bool bent = appeal();
        if (round && !bent) break;
        out = out || bent;
    }
    if (graph.edges().empty() || !graph.solve()) return st;
    for (const GraphEdge& e : graph.edges()) st.closed += e.weight >= 0.5 ? 1 : 0;

    // What is still open along its walls, with all of them in.
    int last = -1;
    for (const GraphEdge& e : graph.edges()) {
        if (e.open.dot(e.open) < 0.5) continue;
        graph.against(e.b);
        const double by = 2.0 * std::sqrt(along(unsure(e.a, e.centre), {0, 0, 0, e.open.x, e.open.y, 0}));
        if (log) std::fprintf(stderr, "open %d-%d: may be out by %.2f m along its walls\n", e.a, e.b, by);
        if (by <= opt.loose * balls[(size_t)e.a].depth) continue;
        st.loose += e.b != last ? 1 : 0;
        last = e.b;
        st.loose_by = std::max(st.loose_by, by);
    }
    st.moved = graph.apply(track);
    return st;
}

}  // namespace sfm::lidar
