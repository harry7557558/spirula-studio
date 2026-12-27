#include "sfm/lidar/Level.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Env.h"
#include "sfm/lidar/BlockCholesky.h"
#include "sfm/lidar/Dense.h"

namespace sfm::lidar {

namespace {

// Between three sweeps some way apart the IMU's change of speed is what it
// read, less its bias, plus gravity's pull: one row for every such three.
struct PullRow {
    double t = 0, covered = 0;   // the middle sweep's end, and the seconds weighed
    Vec3 d;                      // the change of speed the readings leave over, world
    double M[9] = {0};           // what a bias in the LiDAR's axes takes off it
};

struct Pull {
    std::vector<PullRow> rows;
    double sigma = 0.01;         // m/s, what the sweeps' own places leave a row out by
};

Pull pullRows(const Track& track, const std::vector<ImuSample>& imu) {
    Pull out;
    const size_t n = track.sweeps.size();
    if (n < 40 || imu.size() < 100) return out;
    const SweepState& last = track.sweeps.back();
    struct Reading {
        double t, dt;
        Vec3 f;
        Mat3 R;
    };
    std::vector<Reading> read;
    read.reserve(imu.size());
    size_t at = 0;
    for (size_t j = 1; j + 1 < imu.size(); j++) {
        // On the LiDAR's clock, by the lag the nearest sweep found.
        while (at + 1 < n && track.sweeps[at + 1].t1 + track.sweeps[at + 1].lag <= imu[j].t) at++;
        Reading r;
        r.t = imu[j].t - track.sweeps[at].lag;
        r.dt = std::min(0.05, 0.5 * (imu[j + 1].t - imu[j - 1].t));
        Vec3 p;
        if (!track.poseAt(r.t, r.R, p)) continue;
        r.f = mul(r.R, mul(last.R_imu, imu[j].a));
        read.push_back(r);
    }
    // Far enough apart that what the sweeps' places are out by, which goes with
    // their fits, reads as the same small lean whatever the LiDAR and the scene.
    std::vector<float> fits;
    for (const SweepState& s : track.sweeps)
        if (s.tracked && s.matched > 0) fits.push_back(s.rms);
    if (fits.empty()) return out;
    std::nth_element(fits.begin(), fits.begin() + (std::ptrdiff_t)(fits.size() / 2), fits.end());
    const double fit = std::max(0.005, (double)fits[fits.size() / 2]);
    const double period = (last.t1 - track.sweeps.front().t1) / (double)(n - 1);
    const double apart = std::max(2.0 * period, std::sqrt(fit / (0.003 * 9.81)));
    out.sigma = 0.35 * fit / apart;
    const size_t stride = (size_t)std::max(2.0, std::round(apart / std::max(1e-3, period)));
    auto imuAt = [&](size_t k) { return track.sweepP(k) + mul(track.sweepR(k), last.p_imu); };
    for (size_t k = stride; k + stride < n; k += std::max<size_t>(1, stride / 2)) {
        const double ta = track.sweeps[k - stride].t1, tb = track.sweeps[k].t1, tc = track.sweeps[k + stride].t1;
        const double h1 = tb - ta, h2 = tc - tb;
        if (std::min(h1, h2) < 0.2 * apart || std::max(h1, h2) > 3.0 * apart) continue;
        PullRow row;
        row.t = tb;
        Vec3 sum{0, 0, 0};
        auto it = std::lower_bound(read.begin(), read.end(), ta, [](const Reading& r, double t) { return r.t < t; });
        for (; it != read.end() && it->t < tc; ++it) {
            const double w = (it->t < tb ? (it->t - ta) / h1 : (tc - it->t) / h2) * it->dt;
            sum = sum + it->f * w;
            for (int i = 0; i < 9; i++) row.M[i] += it->R[(size_t)i] * w;
            row.covered += w;
        }
        if (std::fabs(row.covered - 0.5 * (h1 + h2)) > 0.02 * (h1 + h2)) continue;
        row.d = (imuAt(k + stride) - imuAt(k)) * (1.0 / h2) - (imuAt(k) - imuAt(k - stride)) * (1.0 / h1) - sum;
        out.rows.push_back(row);
    }
    return out;
}

}  // namespace

Vec3 pullOver(const Track& track, const std::vector<ImuSample>& imu, const Vec3& fallback) {
    const Pull pull = pullRows(track, imu);
    if (pull.rows.size() < 8) return fallback;
    // Unknowns: gravity, then the bias in the LiDAR's axes, held near none.
    double N0[36] = {0}, rhs0[6] = {0};
    for (int i = 3; i < 6; i++) N0[i * 6 + i] = 1.0 / (0.3 * 0.3);
    const double weight = 1.0 / (pull.sigma * pull.sigma);
    for (const PullRow& row : pull.rows) {
        const double y[3] = {row.d.x, row.d.y, row.d.z};
        double A[18] = {0};
        for (int r = 0; r < 3; r++) {
            A[r * 6 + r] = row.covered;
            for (int c = 0; c < 3; c++) A[r * 6 + 3 + c] = -row.M[r * 3 + c];
        }
        for (int r = 0; r < 3; r++)
            for (int i = 0; i < 6; i++) {
                rhs0[i] += weight * A[r * 6 + i] * y[r];
                for (int j = 0; j < 6; j++) N0[i * 6 + j] += weight * A[r * 6 + i] * A[r * 6 + j];
            }
    }
    // Its strength is known. Left free, a bias takes its place where the LiDAR
    // rode level on a track that leans: the two then turn alike.
    const Vec3 start = fallback.normalized();
    double u[3] = {start.x, start.y, start.z}, rhs[6];
    for (int it = 0; it < 6; it++) {
        double N[36];
        const double firm = 1e4 * N0[0];
        std::copy(N0, N0 + 36, N);
        std::copy(rhs0, rhs0 + 6, rhs);
        for (int i = 0; i < 3; i++) {
            rhs[i] += firm * 9.80665 * u[i];
            for (int j = 0; j < 3; j++) N[i * 6 + j] += firm * u[i] * u[j];
        }
        if (!cholesky(6, N)) return fallback;
        cholSolve(6, N, rhs);
        const double size = std::sqrt(rhs[0] * rhs[0] + rhs[1] * rhs[1] + rhs[2] * rhs[2]);
        if (!(size > 1.0)) return fallback;
        for (int i = 0; i < 3; i++) u[i] = rhs[i] / size;
    }
    if (Vec3{rhs[3], rhs[4], rhs[5]}.norm() > 1.0) return fallback;
    return Vec3{u[0], u[1], u[2]} * 9.80665;
}

// The rows again, with gravity's direction free where each submap begins and
// one bias throughout: a lean grows as the track may turn over a submap.
std::vector<Tilt> leanOver(const Track& track, const std::vector<OdometryMap::Submap>& submaps,
                           const std::vector<ImuSample>& imu, double pull, const GraphOptions& opt) {
    const Pull read = pullRows(track, imu);
    const std::vector<PullRow>& rows = read.rows;
    if (rows.size() < 40 || submaps.size() < 2) return {};
    const PoseGraph graph(track, submaps, opt);
    // Knots by time, and by path between two of them.
    std::vector<double> knot, walk;
    for (const OdometryMap::Submap& s : submaps) knot.push_back(track.sweeps[s.first_sweep].t1);
    knot.push_back(track.end());
    for (size_t s = 0; s < submaps.size(); s++)
        walk.push_back(std::max(1e-7, 0.5 * (graph.slip((int)s)[0] + graph.slip((int)s)[7])));
    const int K = (int)knot.size();
    const double weight = 1.0 / (read.sigma * read.sigma);
    // Of a row: the knot before it, and how far on to the next one its sweep is.
    std::vector<int> before(rows.size());
    std::vector<double> on(rows.size()), w(rows.size(), 1.0), miss(rows.size());
    for (size_t r = 0; r < rows.size(); r++) {
        const int k = std::min(K - 2, std::max(0, (int)(std::upper_bound(knot.begin(), knot.end(), rows[r].t) - knot.begin()) - 1));
        const double v0 = track.sweeps[(size_t)std::max(0, track.sweepAt(knot[(size_t)k]))].views;
        const double v1 = track.sweeps[(size_t)std::max(0, track.sweepAt(knot[(size_t)k + 1]))].views;
        const double v = track.sweeps[(size_t)std::max(0, track.sweepAt(rows[r].t))].views;
        before[r] = k;
        on[r] = v1 > v0 ? std::min(1.0, std::max(0.0, (v - v0) / (v1 - v0))) : 0.0;
    }
    // Blocks of three: each knot's lean about x and y (the third idle), then the bias.
    std::vector<std::pair<int, int>> pairs;
    for (int k = 0; k < K; k++) {
        if (k + 1 < K) pairs.push_back({k, k + 1});
        pairs.push_back({k, K});
    }
    BlockCholesky<3> N(K + 1, pairs);
    std::vector<double> sol;
    struct Entry {
        double bias[3], lean[2], y;   // of the bias, of this axis's lean at the two knots
    };
    auto entry = [&](size_t r, int a) {
        const PullRow& row = rows[r];
        Entry e{{-row.M[a * 3], -row.M[a * 3 + 1], -row.M[a * 3 + 2]}, {0, 0},
                a == 0 ? row.d.x : a == 1 ? row.d.y : row.d.z + pull * row.covered};
        if (a < 2) {
            e.lean[0] = -pull * row.covered * (1 - on[r]);
            e.lean[1] = -pull * row.covered * on[r];
        }
        return e;
    };
    auto solve = [&] {
        N.zero();
        sol.assign((size_t)(K + 1) * 3, 0.0);
        const double held[9] = {1 / 0.09, 0, 0, 0, 1 / 0.09, 0, 0, 0, 1 / 0.09}, idle[9] = {100, 0, 0, 0, 100, 0, 0, 0, 1};
        N.add(K, K, held);
        for (int k = 0; k < K; k++) N.add(k, k, idle);
        for (int k = 0; k + 1 < K; k++) {
            const double s = 1.0 / walk[(size_t)k];
            const double same[9] = {s, 0, 0, 0, s, 0, 0, 0, 0}, other[9] = {-s, 0, 0, 0, -s, 0, 0, 0, 0};
            N.add(k, k, same);
            N.add(k + 1, k + 1, same);
            N.add(k, k + 1, other);
        }
        for (size_t r = 0; r < rows.size(); r++) {
            double B[9] = {}, L[2][9] = {}, X[9] = {}, Q[2][9] = {};
            const int k = before[r];
            const double wr = weight * w[r];
            for (int a = 0; a < 3; a++) {
                const Entry e = entry(r, a);
                for (int i = 0; i < 3; i++) {
                    sol[(size_t)(K * 3 + i)] += wr * e.bias[i] * e.y;
                    for (int j = 0; j < 3; j++) B[i * 3 + j] += wr * e.bias[i] * e.bias[j];
                }
                if (a == 2) continue;
                for (int c = 0; c < 2; c++) {
                    sol[(size_t)((k + c) * 3 + a)] += wr * e.lean[c] * e.y;
                    Q[c][a * 4] = wr * e.lean[c] * e.lean[c];
                    for (int j = 0; j < 3; j++) L[c][a * 3 + j] = wr * e.lean[c] * e.bias[j];
                }
                X[a * 4] = wr * e.lean[0] * e.lean[1];
            }
            N.add(K, K, B);
            for (int c = 0; c < 2; c++) {
                N.add(k + c, k + c, Q[c]);
                N.add(k + c, K, L[c]);
            }
            N.add(k, k + 1, X);
        }
        if (!N.factor(opt.cancel)) return false;
        N.solve(sol, 1);
        return true;
    };
    // What the rows miss by, squared; and the weighted mean of it per number.
    auto missed = [&] {
        double sse = 0, sum = 0;
        for (size_t r = 0; r < rows.size(); r++) {
            miss[r] = 0;
            for (int a = 0; a < 3; a++) {
                const Entry e = entry(r, a);
                double left = e.y;
                for (int i = 0; i < 3; i++) left -= e.bias[i] * sol[(size_t)(K * 3 + i)];
                for (int c = 0; c < 2 && a < 2; c++) left -= e.lean[c] * sol[(size_t)((before[r] + c) * 3 + a)];
                miss[r] += left * left;
            }
            sse += w[r] * miss[r];
            sum += w[r];
        }
        return sse / std::max(1e-9, 3.0 * sum);
    };
    if (!solve()) return {};
    for (int round = 0; round < 2; round++) {
        // Rows a jolt spoiled count for little the next time round.
        missed();
        std::vector<double> sorted = miss;
        std::nth_element(sorted.begin(), sorted.begin() + (std::ptrdiff_t)(sorted.size() / 2), sorted.end());
        const double c2 = 9.0 * std::max(1e-12, sorted[sorted.size() / 2]);
        for (size_t r = 0; r < rows.size(); r++) w[r] = 1.0 / (1.0 + miss[r] / c2);
        if (!solve()) return {};
    }
    const double left = missed();
    const std::vector<double> C = N.inverseDiagonal();
    // Rows share readings four deep: as sure as a quarter of them would be.
    const double loose = 4.0 * std::max(1.0, left * weight);
    std::vector<Tilt> out;
    for (int k = 0; k < K; k++) {
        const double* c = &C[(size_t)k * 9];
        // The turn that brings an up of (x, y, 1) to +Z.
        out.push_back({sol[(size_t)k * 3 + 1], -sol[(size_t)k * 3], std::sqrt(loose * std::max(c[0], c[4]))});
    }
    // SS_LIDAR_LEVEL_LOG=1: the lean submap by submap, and the bias that went with it.
    if (spirula::env("LIDAR_LEVEL_LOG")) {
        std::fprintf(stderr, "lean: %zu rows, %d knots, left %.4f m/s of %.4f, bias %.3f %.3f %.3f\n", rows.size(), K,
                     std::sqrt(left), read.sigma, sol[(size_t)K * 3], sol[(size_t)K * 3 + 1], sol[(size_t)K * 3 + 2]);
        for (int k = 0; k < K; k++)
            std::fprintf(stderr, "lean %7.1f s: %+.3f %+.3f deg, sure to %.3f, walk %.3f\n", knot[(size_t)k] - track.begin(),
                         -out[(size_t)k].y * 57.29578, out[(size_t)k].x * 57.29578, out[(size_t)k].sigma * 57.29578,
                         k + 1 < K ? std::sqrt(walk[(size_t)k]) * 57.29578 : 0.0);
    }
    return out;
}

double levelTrack(Track& track, const std::vector<OdometryMap::Submap>& submaps, const std::vector<Tilt>& lean,
                  const GraphOptions& opt) {
    if (submaps.size() < 2 || lean.size() != submaps.size() + 1 || !track.upright) return 0.0;
    double worst = 0;
    bool sure = false;
    std::vector<Tilt> tilts = lean;
    for (Tilt& t : tilts) {
        const double off = std::hypot(t.x, t.y);
        worst = std::max(worst, off);
        sure = sure || off > std::max(0.005, 4.0 * t.sigma);
        t.sigma = std::max(0.002, t.sigma);
    }
    if (!sure) return 0.0;
    PoseGraph graph(track, submaps, opt);
    graph.setTilts(std::move(tilts), false);
    if (!graph.solve()) return 0.0;
    graph.apply(track);
    return worst;
}

}  // namespace sfm::lidar
