#include "sfm/lidar/PoseGraph.h"

#include <algorithm>
#include <cmath>

#include "sfm/lidar/Dense.h"

namespace sfm::lidar {

namespace {

// What a turn and a shift do to the turn and to a point `lever` away.
Block6 carry(const Mat3& back, double sign, const Vec3& lever) {
    const double cross[9] = {0, lever.z, -lever.y, -lever.z, 0, lever.x, lever.y, -lever.x, 0};
    Block6 J{};
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            const double b = sign * back[(size_t)(r * 3 + c)];
            J[(size_t)(r * 6 + c)] = J[(size_t)((r + 3) * 6 + c + 3)] = b;
            for (int k = 0; k < 3; k++) J[(size_t)((r + 3) * 6 + k)] += b * cross[c * 3 + k];
        }
    return J;
}

void addTo(Block6& A, const Block6& B, double s = 1.0) {
    for (size_t i = 0; i < 36; i++) A[i] += s * B[i];
}

}  // namespace

Block6 mulBlock(const Block6& A, const Block6& B) {
    Block6 out{};
    for (int r = 0; r < 6; r++)
        for (int k = 0; k < 6; k++)
            for (int c = 0; c < 6; c++) out[(size_t)(r * 6 + c)] += A[(size_t)(r * 6 + k)] * B[(size_t)(k * 6 + c)];
    return out;
}

Block6 transposeBlock(const Block6& A) {
    Block6 out;
    for (int r = 0; r < 6; r++)
        for (int c = 0; c < 6; c++) out[(size_t)(c * 6 + r)] = A[(size_t)(r * 6 + c)];
    return out;
}

double along(const Block6& S, const std::array<double, 6>& v) {
    double out = 0;
    for (size_t r = 0; r < 6; r++)
        for (size_t c = 0; c < 6; c++) out += v[r] * S[r * 6 + c] * v[c];
    return out;
}

PoseGraph::PoseGraph(const Track& track, const std::vector<OdometryMap::Submap>& submaps, const GraphOptions& opt)
    : submaps_(submaps), opt_(opt) {
    const size_t n = submaps.size(), last = track.sweeps.size() - 1;
    for (const OdometryMap::Submap& s : submaps) at_.push_back(track.sweepP(s.first_sweep));
    at_.push_back(track.sweepP(last));
    turn_.assign(n + 1, mat3Identity());
    shift_.assign(n + 1, Vec3{0, 0, 0});
    slip_.assign(n, Block6{});
    hold_.assign(n, Block6{});
    std::vector<float> scales;
    for (const SweepState& s : track.sweeps) scales.push_back(s.scale);
    std::nth_element(scales.begin(), scales.begin() + (std::ptrdiff_t)(scales.size() / 2), scales.end());
    scale_ = std::max(1e-3, (double)scales[scales.size() / 2]);

    // The map under the sensor is renewed with every depth of view travelled or
    // full turn made: each time a fit's worth of error, and it stays in the path.
    for (size_t s = 0; s < n; s++) {
        const size_t k1 = s + 1 < n ? submaps[s + 1].first_sweep : last;
        Block6& C = slip_[s];
        for (size_t k = submaps[s].first_sweep + 1; k <= k1; k++) {
            const SweepState& sw = track.sweeps[k];
            const double turned = so3Log(mul(transpose(track.sweeps[k - 1].R), sw.R)).norm();
            const double renewed = std::max(0.0, sw.views - track.sweeps[k - 1].views) + turned / 6.283185307179586;
            if (renewed <= 0) continue;
            const double D = std::max(1e-3, (double)(sw.scale > 0 ? sw.scale : scale_));
            // Without units: the turn's lever measured in depths of view.
            double M[36], V[36];
            for (int r = 0, i = 0; r < 6; r++)
                for (int c = 0; c <= r; c++, i++)
                    M[r * 6 + c] = M[c * 6 + r] = sw.info[i] / ((r < 3 ? D : 1.0) * (c < 3 ? D : 1.0));
            for (int r = 0; r < 6; r++) M[r * 6 + r] += opt_.least_hold;
            if (!spdInverse(6, M, V)) continue;
            // A sweep in a room is held a third as firmly each way as square on.
            const double var = opt_.slip * opt_.slip * renewed / 3.0;
            Block6 step;
            for (int r = 0; r < 6; r++)
                for (int c = 0; c < 6; c++)
                    step[(size_t)(r * 6 + c)] = var * V[r * 6 + c] * (r < 3 ? 1.0 : D) * (c < 3 ? 1.0 : D);
            const Mat3 R = track.sweepR(k);
            const Block6 J = mulBlock(carry(mat3Identity(), 1.0, at_[s + 1] - track.sweepP(k)), carry(R, 1.0, Vec3{0, 0, 0}));
            addTo(C, mulBlock(mulBlock(J, step), transposeBlock(J)));
        }
        // The least two submaps may differ by where they meet.
        for (int r = 0; r < 6; r++) C[(size_t)(r * 7)] += r < 3 ? 1e-7 : 1e-6 * scale_ * scale_;
        if (!spdInverse(6, C.data(), hold_[s].data())) hold_[s] = Block6{};
    }
}

void PoseGraph::setTilts(std::vector<Tilt> tilts, bool fixed) {
    tilts_ = std::move(tilts);
    fixed_ = fixed;
}

void PoseGraph::between(int a, int b, const Vec3& centre, Mat3& R, Vec3& shift) const {
    const Mat3 back = transpose(turn_[(size_t)a]);
    R = mul(back, turn_[(size_t)b]);
    shift = mul(back, moved(b, centre) - at_[(size_t)a] - shift_[(size_t)a]) + at_[(size_t)a] - centre;
}

bool PoseGraph::assemble(std::vector<double>& g, bool first) {
    const int n = (int)at_.size();
    if (!H_ || shaped_ != edges_.size()) {
        std::vector<std::pair<int, int>> pairs;
        for (int s = 0; s + 1 < n; s++) pairs.push_back({s, s + 1});
        for (const GraphEdge& e : edges_) pairs.push_back({e.a, e.b});
        H_ = std::make_unique<BlockCholesky<6>>(n, pairs);
        shaped_ = edges_.size();
    }
    H_->zero();
    g.assign((size_t)n * 6, 0.0);
    // Held in a's axes as the track had them, so what a corridor leaves open
    // turns with the corridor.
    auto add = [&](const GraphEdge& e, const Block6& W, double* out_weight) {
        const Mat3 back = transpose(turn_[(size_t)e.a]);
        const Vec3 la = mul(turn_[(size_t)e.a], e.centre + e.shift - at_[(size_t)e.a]);
        const Vec3 lb = mul(turn_[(size_t)e.b], e.centre - at_[(size_t)e.b]);
        const Vec3 dr = so3Log(mul(mul(back, turn_[(size_t)e.b]), transpose(e.R)));
        const Vec3 dt = mul(back, moved(e.b, e.centre) - moved(e.a, e.centre + e.shift));
        const std::array<double, 6> r{dr.x, dr.y, dr.z, dt.x, dt.y, dt.z};
        double w = 1.0;
        if (out_weight) {
            // A registration the others contradict counts for little.
            w = 1.0 / (1.0 + along(W, r) / 36.0);
            *out_weight = w;
            if (first) w = 1.0;
        }
        const Block6 Ja = carry(back, -1.0, la), Jb = carry(back, 1.0, lb);
        Block6 Wa = mulBlock(W, Ja), Wb = mulBlock(W, Jb);
        const Block6 Jat = transposeBlock(Ja), Jbt = transposeBlock(Jb);
        const Block6* J[2] = {&Jat, &Jbt};
        const int node[2] = {e.a, e.b};
        for (int k = 0; k < 2; k++)
            for (int u = 0; u < 6; u++)
                for (int v = 0; v < 6; v++) {
                    double s = 0;
                    for (int m = 0; m < 6; m++) s += W[(size_t)(v * 6 + m)] * r[(size_t)m];
                    g[(size_t)(node[k] * 6 + u)] -= w * (*J[k])[(size_t)(u * 6 + v)] * s;
                }
        for (double& v : Wa) v *= w;
        for (double& v : Wb) v *= w;
        H_->add(e.a, e.a, mulBlock(Jat, Wa).data());
        H_->add(e.b, e.b, mulBlock(Jbt, Wb).data());
        H_->add(e.a, e.b, mulBlock(Jat, Wb).data());
    };
    for (int s = 0; s + 1 < n; s++) {
        // Where the next begins, both must put the same.
        GraphEdge link;
        link.a = s;
        link.b = s + 1;
        link.centre = at_[(size_t)s + 1];
        add(link, hold_[(size_t)s], nullptr);
    }
    for (GraphEdge& e : edges_) add(e, e.info, &e.weight);
    // The IMU saw which way is down all along.
    for (size_t s = 0; s < tilts_.size() && s < at_.size(); s++) {
        const Vec3 t = so3Log(turn_[s]);
        const double w = 1.0 / (tilts_[s].sigma * tilts_[s].sigma);
        Block6 D{};
        D[0] = D[7] = w;
        H_->add((int)s, (int)s, D.data());
        g[s * 6] -= w * (t.x - tilts_[s].x);
        g[s * 6 + 1] -= w * (t.y - tilts_[s].y);
    }
    Block6 pin{};
    for (int u = fixed_ || tilts_.empty() ? 0 : 2; u < 6; u++) pin[(size_t)(u * 7)] = u < 3 ? 1e12 : 1e12 / (scale_ * scale_);
    H_->add(0, 0, pin.data());
    return H_->factor(opt_.cancel);
}

bool PoseGraph::solve() {
    const State before = state();
    std::vector<double> g;
    for (int it = 0; it < 12; it++) {
        if (!assemble(g, it == 0)) {
            restore(before);
            return false;
        }
        H_->solve(g, 1);
        double step = 0;
        for (size_t s = 0; s < at_.size(); s++) {
            const double* d = &g[s * 6];
            turn_[s] = mul(so3Exp(Vec3{d[0], d[1], d[2]}), turn_[s]);
            shift_[s] = shift_[s] + Vec3{d[3], d[4], d[5]};
            for (int u = 0; u < 6; u++) step = std::max(step, std::fabs(d[u]) / (u < 3 ? 1.0 : scale_));
        }
        if (it >= 2 && step < 1e-5) break;
    }
    return refresh();
}

bool PoseGraph::refresh() {
    std::vector<double> g;
    if (!assemble(g, false)) return false;
    diagonal_ = H_->inverseDiagonal();
    return true;
}

void PoseGraph::against(int b) {
    const size_t n = at_.size();
    from_ = b;
    column_.assign(n * 36, 0.0);
    for (size_t u = 0; u < 6; u++) column_[((size_t)b * 6 + u) * 6 + u] = 1.0;
    H_->solve(column_, 6);
    // By the fewest submaps, along the path or across what is tied fast.
    std::vector<std::vector<int>> next(n);
    for (size_t s = 0; s + 1 < n; s++) {
        next[s].push_back((int)s + 1);
        next[s + 1].push_back((int)s);
    }
    for (const GraphEdge& e : edges_) {
        if (e.weight < 0.5 || e.open.dot(e.open) > 0.5) continue;
        next[(size_t)e.a].push_back(e.b);
        next[(size_t)e.b].push_back(e.a);
    }
    hops_.assign(n, (int)n);
    hops_[(size_t)b] = 0;
    std::vector<int> queue{b};
    for (size_t q = 0; q < queue.size(); q++)
        for (int m : next[(size_t)queue[q]])
            if (hops_[(size_t)m] > hops_[(size_t)queue[q]] + 1) {
                hops_[(size_t)m] = hops_[(size_t)queue[q]] + 1;
                queue.push_back(m);
            }
}

Block6 PoseGraph::unsure(int a, const Vec3& centre) const {
    const Mat3 back = transpose(turn_[(size_t)a]);
    const Vec3 world = moved(from_, centre);
    const Block6 Ja = carry(back, -1.0, world - at_[(size_t)a] - shift_[(size_t)a]);
    const Block6 Jb = carry(back, 1.0, world - at_[(size_t)from_] - shift_[(size_t)from_]);
    Block6 Zaa, Zbb, Zab;
    for (size_t i = 0; i < 36; i++) {
        Zaa[i] = diagonal_[(size_t)a * 36 + i];
        Zbb[i] = diagonal_[(size_t)from_ * 36 + i];
        Zab[i] = column_[(size_t)a * 36 + i];
    }
    const Block6 cross = mulBlock(mulBlock(Ja, Zab), transposeBlock(Jb));
    Block6 S = mulBlock(mulBlock(Ja, Zaa), transposeBlock(Ja));
    addTo(S, mulBlock(mulBlock(Jb, Zbb), transposeBlock(Jb)));
    addTo(S, cross);
    addTo(S, transposeBlock(cross));
    return S;
}

// Each sweep goes with its submap at the submap's start and with the next one
// at its end, by the way between, so what the graph left over is spread along.
double PoseGraph::apply(Track& track) const {
    const size_t n = submaps_.size();
    std::vector<Mat3> closed_R(track.sweeps.size());
    std::vector<Vec3> closed_p(track.sweeps.size());
    double most = 0;
    for (size_t k = 0; k < track.sweeps.size(); k++) {
        const SweepState& sw = track.sweeps[k];
        const Vec3 p = track.sweepP(k);
        const int s = std::min((int)n - 1, std::max(0, sw.submap)), e = s + 1;
        const double v0 = track.sweeps[submaps_[(size_t)s].first_sweep].views;
        const double v1 = (size_t)e < n ? track.sweeps[submaps_[(size_t)e].first_sweep].views : track.sweeps.back().views;
        const double w = v1 > v0 ? std::min(1.0, std::max(0.0, (sw.views - v0) / (v1 - v0))) : 0.0;
        const Vec3 pa = moved(s, p), pb = moved(e, p);
        const Mat3& Ta = turn_[(size_t)s];
        closed_p[k] = pa + (pb - pa) * w;
        closed_R[k] = mul(mul(Ta, so3Exp(so3Log(mul(transpose(Ta), turn_[(size_t)e])) * w)), track.sweepR(k));
        most = std::max(most, (closed_p[k] - p).norm());
    }
    track.closed_R = std::move(closed_R);
    track.closed_p = std::move(closed_p);
    return most;
}

}  // namespace sfm::lidar
