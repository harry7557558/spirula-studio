// A path of poses pulled onto the ties that close it.
//
// The nodes are consecutive places along a path, each held to the next by
// the step between them as it stands (odometry), and some pairs are tied by
// evidence that they saw the same place. Drift is long-wavelength, which a
// bundle adjustment relaxes one neighbourhood at a time; here it is two
// linear least-squares problems over the chain -- world-frame rotation
// corrections, then centres -- each solved by conjugate gradients
// preconditioned with the chain's own tridiagonal system. Ties are
// reweighted (Huber) between solves, so a tie to a look-alike place that the
// others contradict loses its pull. docs/notes/slam-pass.md.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "sfm/core/Pose.h"

namespace sfm {

struct ChainNode {
    Mat3 Q = mat3Identity();   // world <- body
    Vec3 p{0, 0, 0};           // centre
    double scale = 1.0;        // out: what the relaxation scaled its neighbourhood by
};

// Q_b ~ Q_a Q_ab and p_b ~ p_a + Q_a step.
struct ChainTie {
    uint32_t a = 0, b = 0;
    Mat3 Q_ab = mat3Identity();
    Vec3 step{0, 0, 0};
    double sigma_rot = 0.01;   // radians
    double sigma_pos = 0.02;
};

struct ChainOptions {
    double step_rot_sigma = 0.004;   // radians a step's rotation may be off
    double step_pos_frac = 0.06;     // of its length, a step's displacement may be off
    double step_pos_floor = 0.002;   // ... and at least this, in the nodes' unit
    int reweights = 4;
    double huber = 1.5;              // in sigmas
    // Steps that are not steps: where one path ends and the next was laid
    // beside it. `joint[k]` marks step k -> k + 1; it may be off this much.
    const std::vector<uint8_t>* joint = nullptr;
    double joint_rot = 0.05, joint_pos = 1.5;
    // > 0: the path's unit wanders, as a camera-only track's does. A step's
    // scale may differ from the last one's by this share, and at a joint by
    // `joint_scale`; a tie is in the unit of the node it is stated from.
    double step_scale = 0, joint_scale = 1.0;
};

struct ChainStats {
    int ties = 0, held = 0;          // ties, and those within three sigma afterwards
    double before = 0, after = 0;    // median tie displacement error
};

namespace chain_detail {

// Minimises sum_k w[k] |x[k+1] - x[k] - d[k]|^2 + sum_t wt[t] |x[b] - x[a] - s[t]|^2
// with x[0] pinned. Conjugate gradients on the normal equations, preconditioned
// by the chain alone (a tridiagonal solve): the ties are a low-rank update.
inline std::vector<Vec3> solveChain(const std::vector<Vec3>& x0, const std::vector<double>& w,
                                    const std::vector<Vec3>& d,
                                    const std::vector<ChainTie>& ties,
                                    const std::vector<double>& wt, const std::vector<Vec3>& s) {
    const size_t n = x0.size();
    std::vector<Vec3> x = x0;
    if (n < 2) return x;
    const double pin = 1e6 * (*std::max_element(w.begin(), w.end()) + 1e-300);
    auto apply = [&](const std::vector<Vec3>& v, std::vector<Vec3>& out) {
        out.assign(n, Vec3{0, 0, 0});
        out[0] = v[0] * pin;
        for (size_t k = 0; k + 1 < n; k++) {
            const Vec3 e = (v[k + 1] - v[k]) * w[k];
            out[k + 1] = out[k + 1] + e;
            out[k] = out[k] - e;
        }
        for (size_t t = 0; t < ties.size(); t++) {
            const Vec3 e = (v[ties[t].b] - v[ties[t].a]) * wt[t];
            out[ties[t].b] = out[ties[t].b] + e;
            out[ties[t].a] = out[ties[t].a] - e;
        }
    };
    // Right-hand side: the same sums with the targets in place of differences.
    std::vector<Vec3> rhs(n, Vec3{0, 0, 0});
    rhs[0] = x0[0] * pin;
    for (size_t k = 0; k + 1 < n; k++) {
        rhs[k + 1] = rhs[k + 1] + d[k] * w[k];
        rhs[k] = rhs[k] - d[k] * w[k];
    }
    for (size_t t = 0; t < ties.size(); t++) {
        rhs[ties[t].b] = rhs[ties[t].b] + s[t] * wt[t];
        rhs[ties[t].a] = rhs[ties[t].a] - s[t] * wt[t];
    }
    // The chain's tridiagonal, factored once (Thomas).
    std::vector<double> diag(n, 0.0), cp(n, 0.0);
    diag[0] = pin;
    for (size_t k = 0; k + 1 < n; k++) {
        diag[k] += w[k];
        diag[k + 1] += w[k];
    }
    for (size_t k = 0; k < n; k++) {
        const double m = k ? diag[k] + w[k - 1] * cp[k - 1] : diag[k];
        diag[k] = m;
        cp[k] = k + 1 < n ? -w[k] / m : 0.0;
    }
    auto precondition = [&](const std::vector<Vec3>& r, std::vector<Vec3>& z) {
        z.assign(n, Vec3{0, 0, 0});
        for (size_t k = 0; k < n; k++)
            z[k] = (k ? r[k] + z[k - 1] * w[k - 1] : r[k]) * (1.0 / diag[k]);
        for (size_t k = n - 1; k-- > 0;) z[k] = z[k] - z[k + 1] * cp[k];
    };
    auto dot = [&](const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
        double v = 0;
        for (size_t k = 0; k < n; k++) v += a[k].dot(b[k]);
        return v;
    };
    std::vector<Vec3> r(n), z, q, Ax;
    apply(x, Ax);
    for (size_t k = 0; k < n; k++) r[k] = rhs[k] - Ax[k];
    precondition(r, z);
    std::vector<Vec3> dir = z;
    double rz = dot(r, z);
    const double stop = 1e-18 * std::max(rz, 1e-300);
    for (int it = 0; it < 2000 && rz > stop; it++) {
        apply(dir, q);
        const double dq = dot(dir, q);
        if (!(dq > 0)) break;
        const double alpha = rz / dq;
        for (size_t k = 0; k < n; k++) {
            x[k] = x[k] + dir[k] * alpha;
            r[k] = r[k] - q[k] * alpha;
        }
        precondition(r, z);
        const double rz_new = dot(r, z);
        const double beta = rz_new / rz;
        rz = rz_new;
        for (size_t k = 0; k < n; k++) dir[k] = z[k] + dir[k] * beta;
    }
    return x;
}

inline double medianOf(std::vector<double> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
    return v[v.size() / 2];
}

}  // namespace chain_detail

// One sigma of the drift between nodes from[i] and to[i], by the cheapest way:
// along the chain (a random walk of `step_sigma`) or across `shortcuts`, pairs
// already tied; plus `rate` of the length walked, or of `step_length` if given.
inline std::vector<double> chainDrift(const std::vector<ChainNode>& nodes,
                                      const std::vector<double>& step_sigma,
                                      const std::vector<std::pair<uint32_t, uint32_t>>& shortcuts,
                                      double shortcut_sigma, double rate,
                                      const std::vector<uint32_t>& from,
                                      const std::vector<uint32_t>& to,
                                      const std::vector<double>* step_length = nullptr) {
    const size_t n = nodes.size();
    std::vector<double> out(from.size(), 0.0);
    if (n < 2) return out;
    struct Edge {
        uint32_t to;
        double var, len;
    };
    std::vector<std::vector<Edge>> adj(n);
    for (size_t k = 0; k + 1 < n; k++) {
        const double var = step_sigma[k] * step_sigma[k];
        const double len = step_length ? (*step_length)[k] : (nodes[k + 1].p - nodes[k].p).norm();
        adj[k].push_back({(uint32_t)k + 1, var, len});
        adj[k + 1].push_back({(uint32_t)k, var, len});
    }
    for (const auto& sc : shortcuts) {
        if (sc.first >= n || sc.second >= n) continue;
        adj[sc.first].push_back({sc.second, shortcut_sigma * shortcut_sigma, 0.0});
        adj[sc.second].push_back({sc.first, shortcut_sigma * shortcut_sigma, 0.0});
    }
    std::vector<size_t> order(from.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return from[a] < from[b]; });
    std::vector<double> var(n), len(n);
    std::vector<std::pair<double, uint32_t>> heap;
    for (size_t q = 0; q < order.size();) {
        const uint32_t src = from[order[q]];
        var.assign(n, 1e300);
        len.assign(n, 0.0);
        heap.clear();
        if (src < n) {
            var[src] = 0;
            heap.push_back({0.0, src});
        }
        while (!heap.empty()) {
            std::pop_heap(heap.begin(), heap.end(), std::greater<>());
            const auto top = heap.back();
            heap.pop_back();
            if (top.first > var[top.second]) continue;
            for (const Edge& e : adj[top.second]) {
                const double v = top.first + e.var;
                if (v >= var[e.to]) continue;
                var[e.to] = v;
                len[e.to] = len[top.second] + e.len;
                heap.push_back({v, e.to});
                std::push_heap(heap.begin(), heap.end(), std::greater<>());
            }
        }
        for (; q < order.size() && from[order[q]] == src; q++) {
            const uint32_t dst = to[order[q]];
            out[order[q]] = dst < n && var[dst] < 1e299
                                ? std::sqrt(var[dst] + rate * rate * len[dst] * len[dst])
                                : 1e300;
        }
    }
    return out;
}

// Moves `nodes` in place. Node 0 stays where it is.
inline ChainStats relaxChain(std::vector<ChainNode>& nodes, const std::vector<ChainTie>& ties,
                             const ChainOptions& opt = {}) {
    using namespace chain_detail;
    ChainStats st;
    st.ties = (int)ties.size();
    const size_t n = nodes.size();
    if (n < 2 || ties.empty()) return st;
    auto tieError = [&](const ChainTie& t) {
        return (nodes[t.b].p - nodes[t.a].p - mul(nodes[t.a].Q, t.step) * nodes[t.a].scale).norm();
    };
    {
        std::vector<double> e;
        for (const ChainTie& t : ties) e.push_back(tieError(t));
        st.before = medianOf(e);
    }
    const std::vector<ChainNode> start = nodes;
    std::vector<double> robust(ties.size(), 1.0);
    // Each node's scale: what its step, and a tie stated from it, are
    // multiplied by. An error counts as a share of its own stretch.
    std::vector<double> scaled(n, 1.0);
    for (int round = 0; round <= opt.reweights; round++) {
        nodes = start;
        // ---- rotations: a world-frame correction per node ------------------
        {
            std::vector<double> w(n - 1, 1.0 / (opt.step_rot_sigma * opt.step_rot_sigma)), wt;
            for (size_t k = 0; opt.joint && k + 1 < n; k++)
                if ((*opt.joint)[k]) w[k] = 1.0 / (opt.joint_rot * opt.joint_rot);
            std::vector<Vec3> d(n - 1, Vec3{0, 0, 0}), s;
            for (size_t t = 0; t < ties.size(); t++) {
                const ChainTie& tie = ties[t];
                // The rotation that takes b's orientation to where the tie has it.
                s.push_back(so3Log(mul(mul(nodes[tie.a].Q, tie.Q_ab), transpose(nodes[tie.b].Q))));
                wt.push_back(robust[t] / (tie.sigma_rot * tie.sigma_rot));
            }
            const std::vector<Vec3> turn =
                solveChain(std::vector<Vec3>(n, Vec3{0, 0, 0}), w, d, ties, wt, s);
            // Each step turns with the node it leaves from.
            std::vector<Vec3> p(n);
            p[0] = nodes[0].p;
            for (size_t k = 0; k + 1 < n; k++)
                p[k + 1] = p[k] + mul(so3Exp(turn[k]), nodes[k + 1].p - nodes[k].p);
            for (size_t k = 0; k < n; k++) {
                nodes[k].Q = mul(so3Exp(turn[k]), nodes[k].Q);
                nodes[k].p = p[k];
            }
        }
        // ---- centres -------------------------------------------------------
        {
            std::vector<double> w(n - 1), wt;
            std::vector<Vec3> d(n - 1), s, x0(n);
            for (size_t k = 0; k + 1 < n; k++) {
                d[k] = nodes[k + 1].p - nodes[k].p;
                const double sg = opt.joint && (*opt.joint)[k]
                                      ? opt.joint_pos
                                      : std::max(opt.step_pos_frac * d[k].norm(), opt.step_pos_floor);
                w[k] = 1.0 / (sg * sg);
            }
            for (size_t k = 0; k < n; k++) x0[k] = nodes[k].p;
            for (size_t t = 0; t < ties.size(); t++) {
                s.push_back(mul(nodes[ties[t].a].Q, ties[t].step));
                wt.push_back(robust[t] / (ties[t].sigma_pos * ties[t].sigma_pos));
            }
            std::vector<Vec3> p = solveChain(x0, w, d, ties, wt, s);
            // The unit wanders too: centres under the scales, then each node's
            // scale under the centres, in turn. Solved for together in the
            // path's own unit, ties that disagree shrink the path to a point.
            std::fill(scaled.begin(), scaled.end(), 1.0);
            for (int turn = 0; opt.step_scale > 0 && turn < 16; turn++) {
                // Inverse scales u: sum A u^2 - 2 B u a node, and a walk between.
                std::vector<double> A(n, 0.0), B(n, 0.0), lo(n, 0.0), u(n);
                for (size_t k = 0; k + 1 < n; k++) {
                    const Vec3 e = p[k + 1] - p[k];
                    A[k] += w[k] * e.dot(e);
                    B[k] += w[k] * e.dot(d[k]);
                }
                for (size_t t = 0; t < ties.size(); t++) {
                    const Vec3 e = p[ties[t].b] - p[ties[t].a];
                    A[ties[t].a] += wt[t] * e.dot(e);
                    B[ties[t].a] += wt[t] * e.dot(s[t]);
                }
                double big = 0;
                for (double a : A) big = std::max(big, a);
                A[0] += 1e6 * (big + 1e-300);
                B[0] += 1e6 * (big + 1e-300);
                for (size_t k = 0; k + 1 < n; k++) {
                    // A walk of the scale, weighed as a step of that length would be.
                    const double sg = opt.joint && (*opt.joint)[k] ? opt.joint_scale : opt.step_scale;
                    const double v = d[k].dot(d[k]) * w[k] * opt.step_pos_frac * opt.step_pos_frac / (sg * sg) +
                                     1e-9 * big;
                    A[k] += v;
                    A[k + 1] += v;
                    lo[k + 1] = -v;
                }
                // Thomas, on the symmetric tridiagonal (A, lo).
                std::vector<double> cp(n, 0.0);
                for (size_t k = 0; k < n; k++) {
                    const double m = k ? A[k] - lo[k] * cp[k - 1] : A[k];
                    cp[k] = k + 1 < n ? lo[k + 1] / m : 0.0;
                    u[k] = (B[k] - (k ? lo[k] * u[k - 1] : 0.0)) / m;
                }
                for (size_t k = n - 1; k-- > 0;) u[k] -= cp[k] * u[k + 1];
                for (size_t k = 0; k < n; k++) scaled[k] = 1.0 / std::min(20.0, std::max(0.05, u[k]));
                std::vector<double> ws(n - 1), wts(ties.size());
                std::vector<Vec3> ds(n - 1), ss(ties.size());
                for (size_t k = 0; k + 1 < n; k++) {
                    ws[k] = w[k] / (scaled[k] * scaled[k]);
                    ds[k] = d[k] * scaled[k];
                }
                for (size_t t = 0; t < ties.size(); t++) {
                    const double m = scaled[ties[t].a];
                    wts[t] = wt[t] / (m * m);
                    ss[t] = s[t] * m;
                }
                p = solveChain(x0, ws, ds, ties, wts, ss);
            }
            for (size_t k = 0; k < n; k++) {
                nodes[k].p = p[k];
                nodes[k].scale = scaled[k];
            }
        }
        for (size_t t = 0; t < ties.size(); t++) {
            const double r = tieError(ties[t]) / (ties[t].sigma_pos * scaled[ties[t].a]);
            robust[t] = r <= opt.huber ? 1.0 : opt.huber / r;
        }
    }
    std::vector<double> e;
    for (const ChainTie& t : ties) {
        e.push_back(tieError(t));
        st.held += e.back() <= 3.0 * t.sigma_pos * scaled[t.a] ? 1 : 0;
    }
    st.after = medianOf(e);
    return st;
}

}  // namespace sfm
