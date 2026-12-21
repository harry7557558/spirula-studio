// SceneAlign.cpp -- see SceneAlign.h.

#include "core/SceneAlign.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <random>
#include <unordered_map>
#include <utility>

namespace spirula {
namespace align {

namespace {

// RANSAC scores a hypothesis over at most this many points: the winner is
// then recounted over all of them, so the cap costs accuracy nowhere.
constexpr int64_t kScoreCap = 40000;
constexpr int kIterations = 500;

double dot(const double a[3], const double b[3]) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}
void cross(const double a[3], const double b[3], double o[3]) {
    o[0] = a[1]*b[2] - a[2]*b[1];
    o[1] = a[2]*b[0] - a[0]*b[2];
    o[2] = a[0]*b[1] - a[1]*b[0];
}
bool normalize(double v[3]) {
    const double l = std::sqrt(dot(v, v));
    if (!(l > 1e-300)) return false;
    for (int i = 0; i < 3; i++) v[i] /= l;
    return true;
}

// Smallest-eigenvalue eigenvector of a symmetric 3x3 by cyclic Jacobi.
void smallest_eigenvector(double A[9], double out[3]) {
    double V[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (int sweep = 0; sweep < 32; sweep++) {
        double off = A[1]*A[1] + A[2]*A[2] + A[5]*A[5];
        if (off < 1e-30) break;
        for (int p = 0; p < 2; p++)
            for (int q = p + 1; q < 3; q++) {
                const double apq = A[p*3+q];
                if (std::fabs(apq) < 1e-300) continue;
                const double th = (A[q*3+q] - A[p*3+p]) / (2.0 * apq);
                const double t = (th >= 0 ? 1.0 : -1.0) /
                                 (std::fabs(th) + std::sqrt(th*th + 1.0));
                const double c = 1.0 / std::sqrt(t*t + 1.0), s = t * c;
                for (int k = 0; k < 3; k++) {
                    const double akp = A[k*3+p], akq = A[k*3+q];
                    A[k*3+p] = c*akp - s*akq;
                    A[k*3+q] = s*akp + c*akq;
                }
                for (int k = 0; k < 3; k++) {
                    const double apk = A[p*3+k], aqk = A[q*3+k];
                    A[p*3+k] = c*apk - s*aqk;
                    A[q*3+k] = s*apk + c*aqk;
                }
                for (int k = 0; k < 3; k++) {
                    const double vkp = V[k*3+p], vkq = V[k*3+q];
                    V[k*3+p] = c*vkp - s*vkq;
                    V[k*3+q] = s*vkp + c*vkq;
                }
            }
    }
    int lo = 0;
    if (A[4] < A[lo*4]) lo = 1;
    if (A[8] < A[lo*4]) lo = 2;
    for (int k = 0; k < 3; k++) out[k] = V[k*3+lo];
}

// Least squares over the flagged points. Keeps the normal's side.
bool refit(const double* pts, int64_t n, const std::vector<uint8_t>& in,
           Plane& pl) {
    double c[3] = {0, 0, 0};
    int64_t m = 0;
    for (int64_t i = 0; i < n; i++) {
        if (!in[(size_t)i]) continue;
        for (int k = 0; k < 3; k++) c[k] += pts[i*3+k];
        m++;
    }
    if (m < 3) return false;
    for (int k = 0; k < 3; k++) c[k] /= (double)m;
    double A[9] = {0};
    for (int64_t i = 0; i < n; i++) {
        if (!in[(size_t)i]) continue;
        const double d[3] = {pts[i*3]-c[0], pts[i*3+1]-c[1], pts[i*3+2]-c[2]};
        for (int r = 0; r < 3; r++)
            for (int q = 0; q < 3; q++) A[r*3+q] += d[r] * d[q];
    }
    double nrm[3];
    smallest_eigenvector(A, nrm);
    if (!normalize(nrm)) return false;
    if (dot(nrm, pl.n) < 0)
        for (double& v : nrm) v = -v;
    for (int k = 0; k < 3; k++) pl.n[k] = nrm[k];
    pl.d = -dot(nrm, c);
    return true;
}

int64_t mark_inliers(const double* pts, int64_t n, const Plane& pl, double tol,
                     std::vector<uint8_t>& in) {
    in.assign((size_t)n, 0);
    int64_t m = 0;
    for (int64_t i = 0; i < n; i++)
        if (std::fabs(pl.distance(pts + i*3)) <= tol) {
            in[(size_t)i] = 1;
            m++;
        }
    return m;
}

}  // namespace


bool fit_plane(const double* pts, int64_t n, double tol, uint32_t seed,
               Plane& out, std::vector<uint8_t>* inlier) {
    if (n < 3) return false;
    std::mt19937 rng(seed);
    const int64_t step = std::max<int64_t>(1, n / kScoreCap);
    Plane best;
    int64_t best_count = 0;
    for (int it = 0; it < kIterations; it++) {
        const double* a = pts + 3 * (int64_t)(rng() % (uint64_t)n);
        const double* b = pts + 3 * (int64_t)(rng() % (uint64_t)n);
        const double* c = pts + 3 * (int64_t)(rng() % (uint64_t)n);
        const double e1[3] = {b[0]-a[0], b[1]-a[1], b[2]-a[2]};
        const double e2[3] = {c[0]-a[0], c[1]-a[1], c[2]-a[2]};
        Plane h;
        cross(e1, e2, h.n);
        if (!normalize(h.n)) continue;
        h.d = -dot(h.n, a);
        int64_t count = 0;
        for (int64_t i = 0; i < n; i += step)
            if (std::fabs(h.distance(pts + i*3)) <= tol) count++;
        if (count > best_count) {
            best_count = count;
            best = h;
        }
    }
    if (best_count < 3) return false;
    std::vector<uint8_t> in;
    // Two rounds: the first refit moves the plane, which moves who is on it.
    for (int round = 0; round < 2; round++) {
        if (mark_inliers(pts, n, best, tol, in) < 3) return false;
        if (!refit(pts, n, in, best)) return false;
    }
    best.inliers = mark_inliers(pts, n, best, tol, in);
    out = best;
    if (inlier) inlier->swap(in);
    return best.inliers >= 3;
}

std::vector<Plane> find_planes(const double* pts, int64_t n, double tol, int k,
                               double min_frac) {
    std::vector<Plane> out;
    std::vector<double> rest(pts, pts + n * 3);
    for (int i = 0; i < k; i++) {
        const int64_t m = (int64_t)rest.size() / 3;
        Plane pl;
        std::vector<uint8_t> in;
        if (!fit_plane(rest.data(), m, tol, 977u + (uint32_t)i, pl, &in)) break;
        if ((double)pl.inliers < min_frac * (double)n) break;
        out.push_back(pl);
        std::vector<double> next;
        next.reserve(rest.size());
        for (int64_t j = 0; j < m; j++)
            if (!in[(size_t)j])
                next.insert(next.end(), rest.begin() + j*3, rest.begin() + j*3 + 3);
        rest.swap(next);
    }
    return out;
}

// Least quantile of squares THROUGH the click: smallest 35th-percentile
// residual. No tolerance to choose (a lawn is centimetres thick, a tabletop is
// not), and a wall that outnumbers the floor still misses the click.
static bool fit_plane_lqs(const double* pts, int64_t n, const double at[3],
                          uint32_t seed, Plane& out) {
    if (n < 8) return false;
    std::mt19937 rng(seed);
    const int64_t step = std::max<int64_t>(1, n / 4000);
    std::vector<double> res;
    res.reserve((size_t)(n / step + 1));
    double best = -1.0;
    for (int it = 0; it < kIterations; it++) {
        const double* b = pts + 3 * (int64_t)(rng() % (uint64_t)n);
        const double* c = pts + 3 * (int64_t)(rng() % (uint64_t)n);
        const double e1[3] = {b[0]-at[0], b[1]-at[1], b[2]-at[2]};
        const double e2[3] = {c[0]-at[0], c[1]-at[1], c[2]-at[2]};
        Plane h;
        cross(e1, e2, h.n);
        if (!normalize(h.n)) continue;
        h.d = -dot(h.n, at);
        res.clear();
        for (int64_t i = 0; i < n; i += step) res.push_back(std::fabs(h.distance(pts + i*3)));
        const size_t k = res.size() * 35 / 100;
        std::nth_element(res.begin(), res.begin() + (ptrdiff_t)k, res.end());
        if (best < 0 || res[k] < best) {
            best = res[k];
            out = h;
        }
    }
    return best >= 0;
}

bool fit_plane_at(const double* pts, int64_t n, const double at[3], double r0,
                  Plane& out) {
    auto within = [&](double r, const Plane* slab, double slab_tol) {
        std::vector<double> sub;
        const double r2 = r * r;
        for (int64_t i = 0; i < n; i++) {
            const double d[3] = {pts[i*3]-at[0], pts[i*3+1]-at[1], pts[i*3+2]-at[2]};
            if (dot(d, d) > r2) continue;
            if (slab && std::fabs(slab->distance(pts + i*3)) > slab_tol) continue;
            sub.insert(sub.end(), pts + i*3, pts + i*3 + 3);
        }
        return sub;
    };
    // The first patch has to hold enough of the surface to have a normal.
    std::vector<double> sub;
    double r = r0;
    for (int tries = 0; tries < 6; tries++, r *= 1.6) {
        sub = within(r, nullptr, 0.0);
        if ((int64_t)sub.size() / 3 >= 200) break;
    }
    if ((int64_t)sub.size() / 3 < 8) return false;
    Plane pl;
    if (!fit_plane_lqs(sub.data(), (int64_t)sub.size() / 3, at, 31u, pl)) return false;

    // How thick the surface itself is, from the patch that found it: the slab
    // below is sized by the data's own noise, not by the radius.
    auto thickness = [&](const std::vector<double>& p, const Plane& q) {
        std::vector<double> res;
        res.reserve(p.size() / 3);
        for (size_t i = 0; i + 2 < p.size(); i += 3)
            res.push_back(std::fabs(q.distance(&p[i])));
        if (res.empty()) return 0.0;
        // The 35th percentile of |N(0,1)| is 0.454: the same quantile the fit
        // was scored on, so clutter that outnumbers the surface is not in it.
        const size_t k = res.size() * 35 / 100;
        std::nth_element(res.begin(), res.begin() + (ptrdiff_t)k, res.end());
        return res[k] / 0.454;
    };
    auto tight_refit = [&](const std::vector<double>& p, Plane& q, double tol) {
        const int64_t m = (int64_t)p.size() / 3;
        std::vector<uint8_t> in;
        if (mark_inliers(p.data(), m, q, tol, in) < 8) return false;
        return refit(p.data(), m, in, q);
    };
    double sigma = std::max(thickness(sub, pl), 1e-9 * r);
    tight_refit(sub, pl, 2.5 * sigma);
    tight_refit(sub, pl, 2.5 * sigma);
    {
        std::vector<uint8_t> in;
        mark_inliers(sub.data(), (int64_t)sub.size() / 3, pl, 2.5 * sigma, in);
        std::vector<double> on;
        for (size_t i = 0; i < in.size(); i++)
            if (in[i]) on.insert(on.end(), sub.begin() + i*3, sub.begin() + i*3 + 3);
        sub.swap(on);
        pl.inliers = (int64_t)sub.size() / 3;
    }

    // Wider while it holds. The slab keeps what is off the surface -- the
    // chair standing on the floor -- out of the refit.
    int64_t support = (int64_t)sub.size() / 3;
    for (int grow = 0; grow < 4; grow++) {
        const double r2 = r * 2.0;
        std::vector<double> wide = within(r2, &pl, 4.0 * sigma + 0.01 * r2);
        const int64_t m = (int64_t)wide.size() / 3;
        if (m < support * 2) break;
        Plane next = pl;
        if (!tight_refit(wide, next, 3.0 * sigma)) break;
        if (!tight_refit(wide, next, 3.0 * sigma)) break;
        // A surface that curves away is a different surface.
        if (dot(next.n, pl.n) < 0.985) break;
        std::vector<uint8_t> in;
        next.inliers = mark_inliers(wide.data(), m, next, 3.0 * sigma, in);
        pl = next;
        support = m;
        r = r2;
    }
    out = pl;
    return true;
}

void rotation_between(const double a[3], const double b[3], double R[9]) {
    double axis[3];
    cross(a, b, axis);
    const double c = std::clamp(dot(a, b), -1.0, 1.0);
    if (!normalize(axis)) {
        // Parallel: nothing to do. Opposite: half a turn about anything
        // perpendicular.
        for (int i = 0; i < 9; i++) R[i] = i % 4 == 0 ? 1.0 : 0.0;
        if (c > 0) return;
        double other[3] = {1, 0, 0};
        if (std::fabs(a[0]) > 0.9) { other[0] = 0; other[1] = 1; }
        cross(a, other, axis);
        normalize(axis);
        for (int r = 0; r < 3; r++)
            for (int q = 0; q < 3; q++)
                R[r*3+q] = 2.0 * axis[r] * axis[q] - (r == q ? 1.0 : 0.0);
        return;
    }
    const double pivot[3] = {0, 0, 0};
    const spirula::Sim3 T =
        spirula::Sim3::rotation_about(axis, std::acos(c), pivot);
    for (int i = 0; i < 9; i++) R[i] = T.R[i];
}

int fit_corner(const double* pts, int64_t n, const double at[3], double r0,
               double axes[9], double corner[3]) {
    std::vector<double> sub;
    double r = r0;
    for (int tries = 0; tries < 6; tries++, r *= 1.5) {
        sub.clear();
        const double r2 = r * r;
        for (int64_t i = 0; i < n; i++) {
            const double d[3] = {pts[i*3]-at[0], pts[i*3+1]-at[1], pts[i*3+2]-at[2]};
            if (dot(d, d) <= r2) sub.insert(sub.end(), pts + i*3, pts + i*3 + 3);
        }
        if ((int64_t)sub.size() / 3 >= 300) break;
    }
    const std::vector<Plane> found =
        find_planes(sub.data(), (int64_t)sub.size() / 3, 0.03 * r, 5, 0.06);
    // Greedily: the largest, then the largest roughly square to those kept.
    std::vector<Plane> keep;
    for (const Plane& p : found) {
        bool square = true;
        for (const Plane& k : keep)
            if (std::fabs(dot(p.n, k.n)) > 0.35) square = false;
        if (square) keep.push_back(p);
        if (keep.size() == 3) break;
    }
    const int m = (int)keep.size();
    for (int i = 0; i < 3; i++) corner[i] = at[i];
    for (int i = 0; i < 9; i++) axes[i] = i % 4 == 0 ? 1.0 : 0.0;
    if (m == 0) return 0;

    // Orthonormalize, most trusted first; complete the frame by cross products.
    double e[3][3];
    for (int k = 0; k < 3; k++) e[0][k] = keep[0].n[k];
    if (m >= 2) {
        const double d = dot(keep[1].n, e[0]);
        for (int k = 0; k < 3; k++) e[1][k] = keep[1].n[k] - d * e[0][k];
        normalize(e[1]);
    } else {
        double other[3] = {0, 0, 1};
        if (std::fabs(e[0][2]) > 0.9) { other[2] = 0; other[0] = 1; }
        cross(other, e[0], e[1]);
        normalize(e[1]);
    }
    cross(e[0], e[1], e[2]);
    if (m >= 3 && dot(e[2], keep[2].n) < 0)
        for (double& v : e[2]) v = -v;
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 3; k++) axes[r*3+k] = e[r][k];

    // Where they meet: the click pushed onto each plane found, in turn. For
    // perpendicular planes one pass lands on all of them.
    for (int pass = 0; pass < 4; pass++)
        for (int i = 0; i < m; i++) {
            const double d = keep[(size_t)i].distance(corner);
            for (int k = 0; k < 3; k++) corner[k] -= d * keep[(size_t)i].n[k];
        }
    return m;
}

double robust_extent(const double* pts, int64_t n) {
    if (n <= 0) return 0.0;
    const int64_t step = std::max<int64_t>(1, n / (1 << 20));
    std::vector<double> tmp;
    double c[3];
    for (int d = 0; d < 3; d++) {
        tmp.clear();
        for (int64_t i = 0; i < n; i += step) tmp.push_back(pts[i*3 + d]);
        std::nth_element(tmp.begin(), tmp.begin() + tmp.size() / 2, tmp.end());
        c[d] = tmp[tmp.size() / 2];
    }
    tmp.clear();
    for (int64_t i = 0; i < n; i += step) {
        const double v[3] = {pts[i*3] - c[0], pts[i*3+1] - c[1], pts[i*3+2] - c[2]};
        tmp.push_back(dot(v, v));
    }
    std::nth_element(tmp.begin(), tmp.begin() + tmp.size() / 2, tmp.end());
    return 2.0 * std::sqrt(tmp[tmp.size() / 2]);
}

AutoAlignResult auto_align(const double* pts, int64_t n, const double* up,
                           const float* normals, const float* weights,
                           const AutoAlignOptions& opt) {
    AutoAlignResult res;
    if (n < 8) return res;
    double prior[3] = {0, 0, 1};
    if (up) {
        for (int k = 0; k < 3; k++) prior[k] = up[k];
        if (!normalize(prior)) { prior[0] = prior[1] = 0; prior[2] = 1; }
    }

    const std::vector<Plane> planes = find_planes(pts, n, opt.tol, 6, 0.03);
    // The ground: well supported, facing up, and with the scene on top of it
    // rather than under it -- which is what tells a floor from a ceiling and,
    // more often, a floor from the largest wall.
    int best = -1;
    double best_score = 0.0;
    std::vector<Plane> oriented = planes;
    // A prior that came from cameras is evidence; +Z is only what the file
    // happens to say, and a model that arrived on its side says it wrongly.
    const bool trusted = up != nullptr;
    for (size_t i = 0; i < oriented.size(); i++) {
        Plane& p = oriented[i];
        int64_t above = 0, below = 0;
        const int64_t step = std::max<int64_t>(1, n / kScoreCap);
        for (int64_t j = 0; j < n; j += step) {
            const double d = p.distance(pts + j*3);
            if (d > 2.0 * opt.tol) above++;
            else if (d < -2.0 * opt.tol) below++;
        }
        // Up is the side the scene is on -- unless cameras said otherwise.
        const bool flip = trusted ? dot(p.n, prior) < 0 : below > above;
        if (flip) {
            for (double& v : p.n) v = -v;
            p.d = -p.d;
            std::swap(above, below);
        }
        const double facing = std::max(0.0, dot(p.n, prior));
        const double on_top = (double)above / (double)(above + below + 1);
        const double score = (double)p.inliers * (0.3 + 0.7 * on_top) *
                             (trusted ? 0.25 + 0.75 * facing : 0.6 + 0.4 * facing);
        if ((trusted ? facing > 0.5 : on_top > 0.6) && score > best_score) {
            best_score = score;
            best = (int)i;
        }
    }

    double R[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    double lift = 0.0;
    const double zaxis[3] = {0, 0, 1};
    if (best >= 0) {
        const Plane& g = oriented[(size_t)best];
        res.plane = g;
        rotation_between(g.n, zaxis, R);
        // After the turn the plane is z = -d.
        lift = g.d;
        res.ground = true;
        res.ground_share = (double)g.inliers / (double)n;
    } else {
        rotation_between(prior, zaxis, R);
    }

    // The walls: whatever stands upright, folded by quarter turns so that the
    // four faces of a room vote for the same heading.
    if (opt.yaw) {
        double sx = 0, sy = 0, total = 0, upright = 0;
        auto vote = [&](const double nrm[3], double w) {
            double v[3];
            for (int r = 0; r < 3; r++)
                v[r] = R[r*3]*nrm[0] + R[r*3+1]*nrm[1] + R[r*3+2]*nrm[2];
            total += w;
            if (std::fabs(v[2]) > 0.25) return;
            const double a = 4.0 * std::atan2(v[1], v[0]);
            sx += w * std::cos(a);
            sy += w * std::sin(a);
            upright += w;
        };
        if (normals && weights) {
            const int64_t step = std::max<int64_t>(1, n / 400000);
            for (int64_t i = 0; i < n; i += step) {
                if (!(weights[i] > 0.0f)) continue;
                const double v[3] = {normals[i*3], normals[i*3+1], normals[i*3+2]};
                vote(v, weights[i]);
            }
        } else {
            for (size_t i = 0; i < oriented.size(); i++)
                if ((int)i != best) vote(oriented[i].n, (double)oriented[i].inliers);
            total = (double)n;
        }
        const double agree = upright > 0 ? std::sqrt(sx*sx + sy*sy) / upright : 0.0;
        if (agree > 0.35 && upright > 0.08 * total) {
            const double heading = std::atan2(sy, sx) / 4.0;   // (-45, 45] deg
            const double c = std::cos(-heading), s = std::sin(-heading);
            const double Z[9] = {c, -s, 0, s, c, 0, 0, 0, 1};
            double RZ[9];
            for (int r = 0; r < 3; r++)
                for (int q = 0; q < 3; q++) {
                    RZ[r*3+q] = 0;
                    for (int k = 0; k < 3; k++) RZ[r*3+q] += Z[r*3+k] * R[k*3+q];
                }
            for (int i = 0; i < 9; i++) R[i] = RZ[i];
            res.walls = true;
        }
    }

    for (int i = 0; i < 9; i++) res.T.R[i] = R[i];
    res.T.t[2] = lift;
    if (opt.centre) {
        // The median of the turned footprint: a floater does not drag it.
        const int64_t step = std::max<int64_t>(1, n / 200000);
        std::vector<double> xs, ys;
        for (int64_t i = 0; i < n; i += step) {
            double q[3];
            res.T.apply(pts + i*3, q);
            xs.push_back(q[0]);
            ys.push_back(q[1]);
        }
        std::nth_element(xs.begin(), xs.begin() + xs.size() / 2, xs.end());
        std::nth_element(ys.begin(), ys.begin() + ys.size() / 2, ys.end());
        res.T.t[0] = -xs[xs.size() / 2];
        res.T.t[1] = -ys[ys.size() / 2];
    }
    return res;
}

// ================
// Cloud Registration
// ================

namespace {

constexpr double kRegPi = 3.14159265358979323846;

void mat3_mul(const double A[9], const double B[9], double C[9]) {
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            C[r*3+c] = A[r*3+0]*B[0*3+c] + A[r*3+1]*B[1*3+c] + A[r*3+2]*B[2*3+c];
}

void mat3_transpose(const double A[9], double T[9]) {
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) T[r*3+c] = A[c*3+r];
}

void mat3_vec(const double A[9], const double v[3], double o[3]) {
    for (int r = 0; r < 3; r++)
        o[r] = A[r*3+0]*v[0] + A[r*3+1]*v[1] + A[r*3+2]*v[2];
}

double mat3_det(const double M[9]) {
    return M[0]*(M[4]*M[8] - M[5]*M[7]) -
           M[1]*(M[3]*M[8] - M[5]*M[6]) +
           M[2]*(M[3]*M[7] - M[4]*M[6]);
}

// Symmetric 3x3 eigendecomposition by cyclic Jacobi; eigenvalues sorted descending.
void sym_eig3(double A[9], double evals[3], double V[9]) {
    for (int i = 0; i < 9; i++) V[i] = (i % 4 == 0) ? 1.0 : 0.0;
    for (int sweep = 0; sweep < 40; sweep++) {
        const double off = A[1]*A[1] + A[2]*A[2] + A[5]*A[5];
        if (off < 1e-30) break;
        for (int p = 0; p < 2; p++) {
            for (int q = p + 1; q < 3; q++) {
                const double apq = A[p*3+q];
                if (std::fabs(apq) < 1e-300) continue;
                const double th = (A[q*3+q] - A[p*3+p]) / (2.0 * apq);
                const double t = (th >= 0.0 ? 1.0 : -1.0) /
                                 (std::fabs(th) + std::sqrt(th*th + 1.0));
                const double c = 1.0 / std::sqrt(t*t + 1.0), s = t * c;
                for (int k = 0; k < 3; k++) {
                    const double akp = A[k*3+p], akq = A[k*3+q];
                    A[k*3+p] = c*akp - s*akq;
                    A[k*3+q] = s*akp + c*akq;
                }
                for (int k = 0; k < 3; k++) {
                    const double apk = A[p*3+k], aqk = A[q*3+k];
                    A[p*3+k] = c*apk - s*aqk;
                    A[q*3+k] = s*apk + c*aqk;
                }
                for (int k = 0; k < 3; k++) {
                    const double vkp = V[k*3+p], vkq = V[k*3+q];
                    V[k*3+p] = c*vkp - s*vkq;
                    V[k*3+q] = s*vkp + c*vkq;
                }
            }
        }
    }
    int ord[3] = {0, 1, 2};
    if (A[ord[1]*4] > A[ord[0]*4]) std::swap(ord[0], ord[1]);
    if (A[ord[2]*4] > A[ord[1]*4]) std::swap(ord[1], ord[2]);
    if (A[ord[1]*4] > A[ord[0]*4]) std::swap(ord[0], ord[1]);
    double Vsorted[9];
    for (int j = 0; j < 3; j++) {
        evals[j] = A[ord[j]*4];
        for (int r = 0; r < 3; r++) Vsorted[r*3+j] = V[r*3+ord[j]];
    }
    for (int i = 0; i < 9; i++) V[i] = Vsorted[i];
}

// 3x3 SVD H = U * diag(sv) * V^T with proper right-handed U and V.
void svd3x3(const double H[9], double U[9], double sv[3], double V[9]) {
    double Ht[9], HtH[9];
    mat3_transpose(H, Ht);
    mat3_mul(Ht, H, HtH);
    double evals[3];
    sym_eig3(HtH, evals, V);
    if (mat3_det(V) < 0.0)
        for (int r = 0; r < 3; r++) V[r*3+2] = -V[r*3+2];

    for (int j = 0; j < 3; j++) sv[j] = std::sqrt(std::max(0.0, evals[j]));

    double HV[9];
    mat3_mul(H, V, HV);
    for (int j = 0; j < 3; j++) {
        if (sv[j] > 1e-12) {
            for (int r = 0; r < 3; r++) U[r*3+j] = HV[r*3+j] / sv[j];
        } else {
            for (int r = 0; r < 3; r++) U[r*3+j] = 0.0;
        }
    }

    auto col_norm = [&](int j) {
        return std::sqrt(U[j]*U[j] + U[3+j]*U[3+j] + U[6+j]*U[6+j]);
    };
    if (col_norm(0) < 1e-9) {
        U[0] = 1.0; U[3] = 0.0; U[6] = 0.0;
    } else {
        const double l = col_norm(0);
        U[0] /= l; U[3] /= l; U[6] /= l;
    }
    double u0[3] = {U[0], U[3], U[6]};
    double u1[3] = {U[1], U[4], U[7]};
    const double d01 = dot(u0, u1);
    for (int r = 0; r < 3; r++) u1[r] -= d01 * u0[r];
    if (!normalize(u1)) {
        const double ax[3] = {std::fabs(u0[0]) < 0.9 ? 1.0 : 0.0,
                              std::fabs(u0[0]) < 0.9 ? 0.0 : 1.0, 0.0};
        cross(u0, ax, u1);
        normalize(u1);
    }
    U[1] = u1[0]; U[4] = u1[1]; U[7] = u1[2];
    double u2[3];
    cross(u0, u1, u2);
    U[2] = u2[0]; U[5] = u2[1]; U[8] = u2[2];
}

// Umeyama closed-form Sim(3) / SE(3) minimising sum |s*R*src_i + t - dst_i|^2.
bool umeyama_sim3(const double* src, const double* dst, int64_t n,
                  bool estimate_scale, Sim3& out) {
    if (n < 3) return false;
    double ms[3] = {0, 0, 0}, md[3] = {0, 0, 0};
    for (int64_t i = 0; i < n; i++) {
        for (int k = 0; k < 3; k++) {
            ms[k] += src[i*3+k];
            md[k] += dst[i*3+k];
        }
    }
    const double inv_n = 1.0 / (double)n;
    for (int k = 0; k < 3; k++) { ms[k] *= inv_n; md[k] *= inv_n; }

    double cov[9] = {0};
    double var_src = 0.0, var_dst = 0.0;
    for (int64_t i = 0; i < n; i++) {
        const double sx = src[i*3] - ms[0], sy = src[i*3+1] - ms[1], sz = src[i*3+2] - ms[2];
        const double dx = dst[i*3] - md[0], dy = dst[i*3+1] - md[1], dz = dst[i*3+2] - md[2];
        var_src += sx*sx + sy*sy + sz*sz;
        var_dst += dx*dx + dy*dy + dz*dz;
        cov[0] += dx*sx; cov[1] += dx*sy; cov[2] += dx*sz;
        cov[3] += dy*sx; cov[4] += dy*sy; cov[5] += dy*sz;
        cov[6] += dz*sx; cov[7] += dz*sy; cov[8] += dz*sz;
    }
    var_src *= inv_n;
    var_dst *= inv_n;
    if (!(var_src > 1e-18) || !(var_dst > 1e-18)) return false;
    for (int i = 0; i < 9; i++) cov[i] *= inv_n;

    double U[9], sv[3], V[9];
    svd3x3(cov, U, sv, V);

    if (mat3_det(cov) < 0.0) {
        for (int r = 0; r < 3; r++) U[r*3+2] = -U[r*3+2];
    }
    double Vt[9];
    mat3_transpose(V, Vt);
    mat3_mul(U, Vt, out.R);
    out.orthonormalize();

    if (estimate_scale) {
        // Symmetric Horn scale avoids noise-induced shrinkage bias on planar clouds.
        const double s = std::sqrt(var_dst / var_src);
        if (!(s > 1e-4 && s < 1e4)) return false;
        out.s = s;
    } else {
        out.s = 1.0;
    }
    double rms[3];
    mat3_vec(out.R, ms, rms);
    for (int k = 0; k < 3; k++) out.t[k] = md[k] - out.s * rms[k];
    return true;
}

// In-place radix-2 Cooley-Tukey 1D FFT (`N` a power of two).
void fft1d(double* re, double* im, int N, bool inverse) {
    for (int i = 1, j = 0; i < N; i++) {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    const double sign = inverse ? 1.0 : -1.0;
    for (int len = 2; len <= N; len <<= 1) {
        const double ang = sign * 2.0 * kRegPi / (double)len;
        const double wlen_r = std::cos(ang), wlen_i = std::sin(ang);
        const int half = len >> 1;
        for (int i = 0; i < N; i += len) {
            double wr = 1.0, wi = 0.0;
            for (int j = 0; j < half; j++) {
                const int u = i + j, v = u + half;
                const double vr = re[v]*wr - im[v]*wi;
                const double vi = re[v]*wi + im[v]*wr;
                re[v] = re[u] - vr; im[v] = im[u] - vi;
                re[u] += vr;        im[u] += vi;
                const double nwr = wr*wlen_r - wi*wlen_i;
                wi = wr*wlen_i + wi*wlen_r;
                wr = nwr;
            }
        }
    }
    if (inverse) {
        const double inv_n = 1.0 / (double)N;
        for (int i = 0; i < N; i++) { re[i] *= inv_n; im[i] *= inv_n; }
    }
}

void fft2d(std::vector<double>& re, std::vector<double>& im, int N, bool inverse) {
    std::vector<double> col_r((size_t)N), col_i((size_t)N);
    for (int r = 0; r < N; r++)
        fft1d(&re[(size_t)r * N], &im[(size_t)r * N], N, inverse);
    for (int c = 0; c < N; c++) {
        for (int r = 0; r < N; r++) {
            col_r[(size_t)r] = re[(size_t)r * N + c];
            col_i[(size_t)r] = im[(size_t)r * N + c];
        }
        fft1d(col_r.data(), col_i.data(), N, inverse);
        for (int r = 0; r < N; r++) {
            re[(size_t)r * N + c] = col_r[(size_t)r];
            im[(size_t)r * N + c] = col_i[(size_t)r];
        }
    }
}

std::vector<double> subsample_and_trim(const double* pts, int64_t n, int max_pts) {
    if (n <= 0) return {};
    const int64_t step = std::max<int64_t>(1, n / std::max(1, max_pts));
    std::vector<double> xs, ys, zs;
    const size_t est = (size_t)(n / step + 1);
    xs.reserve(est); ys.reserve(est); zs.reserve(est);
    for (int64_t i = 0; i < n; i += step) {
        const double x = pts[i*3], y = pts[i*3+1], z = pts[i*3+2];
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) continue;
        xs.push_back(x); ys.push_back(y); zs.push_back(z);
    }
    if (xs.size() < 16) return {};
    auto median_of = [](std::vector<double> v) {
        const size_t k = v.size() / 2;
        std::nth_element(v.begin(), v.begin() + (ptrdiff_t)k, v.end());
        return v[k];
    };
    const double med[3] = {median_of(xs), median_of(ys), median_of(zs)};
    std::vector<double> dists(xs.size());
    for (size_t i = 0; i < xs.size(); i++) {
        const double dx = xs[i] - med[0], dy = ys[i] - med[1], dz = zs[i] - med[2];
        dists[i] = std::sqrt(dx*dx + dy*dy + dz*dz);
    }
    const size_t mid = dists.size() / 2;
    std::nth_element(dists.begin(), dists.begin() + (ptrdiff_t)mid, dists.end());
    const double lim = std::max(dists[mid] * 5.0, 1e-3);
    const double lim2 = lim * lim;

    std::vector<double> out;
    out.reserve(xs.size() * 3);
    for (size_t i = 0; i < xs.size(); i++) {
        const double dx = xs[i] - med[0], dy = ys[i] - med[1], dz = zs[i] - med[2];
        if (dx*dx + dy*dy + dz*dz <= lim2) {
            out.push_back(xs[i]); out.push_back(ys[i]); out.push_back(zs[i]);
        }
    }
    if (out.size() < 48) {
        out.clear();
        for (size_t i = 0; i < xs.size(); i++) {
            out.push_back(xs[i]); out.push_back(ys[i]); out.push_back(zs[i]);
        }
    }
    return out;
}

Plane find_reference_plane(const std::vector<double>& pts, double extent) {
    const int64_t n = (int64_t)pts.size() / 3;
    const double tol = std::max(extent * 0.015, 1e-4);
    Plane pl;
    if (fit_plane(pts.data(), n, tol, 42u, pl) && (double)pl.inliers >= 0.03 * (double)n) {
        int64_t above = 0;
        for (int64_t i = 0; i < n; i++)
            if (pl.distance(&pts[(size_t)i * 3]) >= -tol) above++;
        if (above * 2 < n) {
            for (double& v : pl.n) v = -v;
            pl.d = -pl.d;
        }
        return pl;
    }
    // Fallback for scenes without a dominant ground plane: smallest PCA axis.
    double c[3] = {0, 0, 0};
    for (int64_t i = 0; i < n; i++)
        for (int k = 0; k < 3; k++) c[k] += pts[(size_t)i * 3 + k];
    for (int k = 0; k < 3; k++) c[k] /= (double)n;
    double A[9] = {0};
    for (int64_t i = 0; i < n; i++) {
        const double d[3] = {pts[(size_t)i*3]-c[0], pts[(size_t)i*3+1]-c[1],
                             pts[(size_t)i*3+2]-c[2]};
        for (int r = 0; r < 3; r++)
            for (int q = 0; q < 3; q++) A[r*3+q] += d[r] * d[q];
    }
    smallest_eigenvector(A, pl.n);
    if (!normalize(pl.n)) { pl.n[0] = 0; pl.n[1] = 0; pl.n[2] = 1; }
    pl.d = -dot(pl.n, c);
    return pl;
}

struct XYStats {
    double cx = 0.0, cy = 0.0, span = 1.0;
};

XYStats xy_stats_of(const std::vector<double>& pts_up) {
    const int64_t n = (int64_t)pts_up.size() / 3;
    const int64_t step = std::max<int64_t>(1, n / 20000);
    std::vector<double> xs, ys;
    xs.reserve((size_t)(n / step + 1));
    ys.reserve((size_t)(n / step + 1));
    for (int64_t i = 0; i < n; i += step) {
        xs.push_back(pts_up[(size_t)i * 3]);
        ys.push_back(pts_up[(size_t)i * 3 + 1]);
    }
    std::sort(xs.begin(), xs.end());
    std::sort(ys.begin(), ys.end());
    const size_t p05 = xs.size() * 5 / 100;
    const size_t p95 = std::min(xs.size() - 1, xs.size() * 95 / 100);
    XYStats st;
    st.cx = 0.5 * (xs[p05] + xs[p95]);
    st.cy = 0.5 * (ys[p05] + ys[p95]);
    st.span = std::max({xs[p95] - xs[p05], ys[p95] - ys[p05], 1e-3});
    return st;
}

void normalize_grid(std::vector<double>& g) {
    double mean = 0.0;
    for (double& v : g) { v = std::log1p(v); mean += v; }
    mean /= (double)g.size();
    double norm_sq = 0.0;
    for (double& v : g) { v -= mean; norm_sq += v * v; }
    const double inv = norm_sq > 1e-12 ? 1.0 / std::sqrt(norm_sq) : 1.0;
    for (double& v : g) v *= inv;
}

struct XYPoint {
    double dx, dy;
};

std::vector<XYPoint> extract_bev_points(const std::vector<double>& pts_up,
                                        double cx, double cy, double z_thresh,
                                        int max_pts) {
    const int64_t n = (int64_t)pts_up.size() / 3;
    std::vector<XYPoint> out;
    out.reserve((size_t)std::min<int64_t>(n, max_pts));
    const int64_t step = std::max<int64_t>(1, n / std::max(1, max_pts));
    for (int64_t i = 0; i < n; i += step) {
        const size_t o = (size_t)i * 3;
        if (pts_up[o + 2] < z_thresh) continue;
        out.push_back({pts_up[o] - cx, pts_up[o + 1] - cy});
    }
    return out;
}

std::vector<double> build_bev_grid_xy(const std::vector<XYPoint>& pts,
                                      double scale, double yaw,
                                      double half_ext, int N) {
    std::vector<double> g((size_t)N * N, 0.0);
    const double cs = std::cos(yaw) * scale, sn = std::sin(yaw) * scale;
    const double inv_span = (double)N / (2.0 * half_ext);
    for (const XYPoint& p : pts) {
        const double wx = cs * p.dx - sn * p.dy;
        const double wy = sn * p.dx + cs * p.dy;
        const int ix = (int)std::floor((wx + half_ext) * inv_span);
        const int iy = (int)std::floor((wy + half_ext) * inv_span);
        if (ix >= 0 && ix < N && iy >= 0 && iy < N)
            g[(size_t)iy * N + ix] += 1.0;
    }
    normalize_grid(g);
    return g;
}

struct CorrPeak {
    double score = -1e30;
    int shift_x = 0, shift_y = 0;
};

CorrPeak correlate_peak(const std::vector<double>& dst_re,
                        const std::vector<double>& dst_im,
                        const std::vector<double>& src_grid, int N) {
    std::vector<double> re = src_grid;
    std::vector<double> im((size_t)N * N, 0.0);
    fft2d(re, im, N, false);
    const size_t nn = (size_t)N * N;
    for (size_t i = 0; i < nn; i++) {
        const double ar = dst_re[i], ai = dst_im[i];
        const double br = re[i], bi = -im[i];
        re[i] = ar * br - ai * bi;
        im[i] = ar * bi + ai * br;
    }
    fft2d(re, im, N, true);

    CorrPeak best;
    size_t best_idx = 0;
    for (size_t i = 0; i < nn; i++) {
        if (re[i] > best.score) { best.score = re[i]; best_idx = i; }
    }
    int sx = (int)(best_idx % (size_t)N);
    int sy = (int)(best_idx / (size_t)N);
    if (sx > N / 2) sx -= N;
    if (sy > N / 2) sy -= N;
    best.shift_x = sx;
    best.shift_y = sy;
    return best;
}

struct BevCandidate {
    double score = -1e30;
    Sim3 T;
};

// Hash a 3D integer cell index into 64 bits (21 signed bits per axis).
uint64_t pack_cell(int64_t ix, int64_t iy, int64_t iz) {
    constexpr int64_t kBias = 1 << 20;
    constexpr uint64_t kMask = (1ull << 21) - 1ull;
    const uint64_t a = (uint64_t)(ix + kBias) & kMask;
    const uint64_t b = (uint64_t)(iy + kBias) & kMask;
    const uint64_t c = (uint64_t)(iz + kBias) & kMask;
    return (a << 42) | (b << 21) | c;
}

std::vector<double> voxel_downsample(const std::vector<double>& pts, double voxel) {
    const int64_t n = (int64_t)pts.size() / 3;
    const double inv = 1.0 / voxel;
    struct Acc { double x = 0, y = 0, z = 0; int count = 0; };
    std::unordered_map<uint64_t, Acc> cells;
    cells.reserve((size_t)std::min<int64_t>(n, 60000));
    for (int64_t i = 0; i < n; i++) {
        const double x = pts[(size_t)i*3], y = pts[(size_t)i*3+1], z = pts[(size_t)i*3+2];
        const uint64_t k = pack_cell((int64_t)std::floor(x * inv),
                                     (int64_t)std::floor(y * inv),
                                     (int64_t)std::floor(z * inv));
        Acc& a = cells[k];
        a.x += x; a.y += y; a.z += z; a.count++;
    }
    std::vector<double> out;
    out.reserve(cells.size() * 3);
    for (const auto& kv : cells) {
        const double inv_c = 1.0 / (double)kv.second.count;
        out.push_back(kv.second.x * inv_c);
        out.push_back(kv.second.y * inv_c);
        out.push_back(kv.second.z * inv_c);
    }
    return out;
}

struct SpatialGrid {
    struct Bucket {
        uint64_t key = 0;
        uint32_t begin = 0, end = 0;
    };
    double inv_cell = 1.0;
    std::vector<double> pts;
    std::vector<Bucket> table;
    uint64_t mask = 0;

    static uint64_t mix64(uint64_t k) {
        k ^= k >> 33;
        k *= 0xff51afd7ed558ccdull;
        k ^= k >> 33;
        return k;
    }

    void build(const std::vector<double>& src_pts, double cell) {
        inv_cell = 1.0 / cell;
        const size_t n = src_pts.size() / 3;
        std::vector<std::pair<uint64_t, uint32_t>> entries(n);
        for (size_t i = 0; i < n; i++) {
            const uint64_t k = pack_cell(
                (int64_t)std::floor(src_pts[i*3] * inv_cell),
                (int64_t)std::floor(src_pts[i*3+1] * inv_cell),
                (int64_t)std::floor(src_pts[i*3+2] * inv_cell));
            entries[i] = {k, (uint32_t)i};
        }
        std::sort(entries.begin(), entries.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        pts.resize(n * 3);
        size_t unique = 0;
        for (size_t i = 0; i < n; ) {
            const uint64_t key = entries[i].first;
            while (i < n && entries[i].first == key) {
                const size_t orig = entries[i].second;
                pts[i*3]   = src_pts[orig*3];
                pts[i*3+1] = src_pts[orig*3+1];
                pts[i*3+2] = src_pts[orig*3+2];
                i++;
            }
            unique++;
        }
        size_t cap = 64;
        while (cap < unique * 2 + 8) cap <<= 1;
        table.assign(cap, Bucket{});
        mask = (uint64_t)(cap - 1);
        for (size_t i = 0; i < n; ) {
            const uint64_t key = entries[i].first;
            const uint32_t start = (uint32_t)i;
            while (i < n && entries[i].first == key) i++;
            size_t slot = (size_t)(mix64(key) & mask);
            while (table[slot].end != 0) slot = (slot + 1) & (size_t)mask;
            table[slot] = {key, start, (uint32_t)i};
        }
    }

    int64_t nearest(const double q[3], double max_dist, double& out_d2) const {
        const int64_t gx = (int64_t)std::floor(q[0] * inv_cell);
        const int64_t gy = (int64_t)std::floor(q[1] * inv_cell);
        const int64_t gz = (int64_t)std::floor(q[2] * inv_cell);
        double best_d2 = max_dist * max_dist;
        int64_t best_idx = -1;
        for (int dz = -1; dz <= 1; dz++) {
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    const uint64_t key = pack_cell(gx + dx, gy + dy, gz + dz);
                    size_t slot = (size_t)(mix64(key) & mask);
                    while (table[slot].end != 0) {
                        if (table[slot].key == key) {
                            for (uint32_t idx = table[slot].begin; idx < table[slot].end; idx++) {
                                const double ex = pts[(size_t)idx*3]   - q[0];
                                const double ey = pts[(size_t)idx*3+1] - q[1];
                                const double ez = pts[(size_t)idx*3+2] - q[2];
                                const double d2 = ex*ex + ey*ey + ez*ez;
                                if (d2 < best_d2) { best_d2 = d2; best_idx = (int64_t)idx; }
                            }
                            break;
                        }
                        slot = (slot + 1) & (size_t)mask;
                    }
                }
            }
        }
        out_d2 = best_d2;
        return best_idx;
    }
};

struct IcpStats {
    int64_t inliers = 0;
    double inlier_ratio = 0.0;
    double median_error = 0.0;
};

IcpStats run_icp_stage(const std::vector<double>& src_pts, const SpatialGrid& dst_grid,
                       const std::vector<double>& dst_pts, const SpatialGrid& src_grid,
                       Sim3& T, double max_dist, int iters, bool estimate_scale,
                       std::atomic<bool>* cancel) {
    const int64_t n_src = (int64_t)src_pts.size() / 3;
    const int64_t n_dst = (int64_t)dst_pts.size() / 3;
    struct Pair { int64_t si, di; double d2; };
    std::vector<Pair> fwd, bwd;
    fwd.reserve((size_t)n_src);
    bwd.reserve((size_t)n_dst);
    std::vector<double> m_src, m_dst;
    IcpStats stats;

    for (int it = 0; it < iters; it++) {
        if (cancel && cancel->load()) return stats;
        fwd.clear();
        for (int64_t i = 0; i < n_src; i++) {
            double q[3];
            T.apply(&src_pts[(size_t)i * 3], q);
            double d2 = max_dist * max_dist;
            const int64_t di = dst_grid.nearest(q, max_dist, d2);
            if (di >= 0) fwd.push_back({i, di, d2});
        }
        const int64_t mf = (int64_t)fwd.size();
        if (mf < 24) break;
        const size_t keep_f = std::max<size_t>(24, (size_t)mf * 9 / 10);
        if (keep_f < fwd.size()) {
            std::nth_element(fwd.begin(), fwd.begin() + (ptrdiff_t)keep_f, fwd.end(),
                             [](const Pair& a, const Pair& b) { return a.d2 < b.d2; });
        }
        const size_t med_k = keep_f / 2;
        std::nth_element(fwd.begin(), fwd.begin() + (ptrdiff_t)med_k,
                         fwd.begin() + (ptrdiff_t)keep_f,
                         [](const Pair& a, const Pair& b) { return a.d2 < b.d2; });
        stats.inliers = mf;
        stats.inlier_ratio = (double)mf / (double)n_src;
        stats.median_error = std::sqrt(fwd[med_k].d2);

        // Bidirectional matches prevent free scale from shrinking src inside dst planes.
        bwd.clear();
        const Sim3 Tinv = T.inverse();
        const double max_dist_src = max_dist / std::max(T.s, 1e-4);
        for (int64_t j = 0; j < n_dst; j++) {
            double q[3];
            Tinv.apply(&dst_pts[(size_t)j * 3], q);
            double d2 = max_dist_src * max_dist_src;
            const int64_t si = src_grid.nearest(q, max_dist_src, d2);
            if (si >= 0) bwd.push_back({si, j, d2});
        }
        size_t keep_b = 0;
        if (bwd.size() >= 24) {
            keep_b = std::max<size_t>(24, bwd.size() * 9 / 10);
            if (keep_b < bwd.size()) {
                std::nth_element(bwd.begin(), bwd.begin() + (ptrdiff_t)keep_b, bwd.end(),
                                 [](const Pair& a, const Pair& b) { return a.d2 < b.d2; });
            }
        }

        const size_t total = keep_f + keep_b;
        m_src.resize(total * 3);
        m_dst.resize(total * 3);
        for (size_t k = 0; k < keep_f; k++) {
            const size_t si = (size_t)fwd[k].si * 3;
            const size_t di = (size_t)fwd[k].di * 3;
            m_src[k*3]   = src_pts[si];      m_src[k*3+1] = src_pts[si+1];      m_src[k*3+2] = src_pts[si+2];
            m_dst[k*3]   = dst_grid.pts[di]; m_dst[k*3+1] = dst_grid.pts[di+1]; m_dst[k*3+2] = dst_grid.pts[di+2];
        }
        for (size_t k = 0; k < keep_b; k++) {
            const size_t out_k = keep_f + k;
            const size_t si = (size_t)bwd[k].si * 3;
            const size_t di = (size_t)bwd[k].di * 3;
            m_src[out_k*3]   = src_grid.pts[si]; m_src[out_k*3+1] = src_grid.pts[si+1]; m_src[out_k*3+2] = src_grid.pts[si+2];
            m_dst[out_k*3]   = dst_pts[di];      m_dst[out_k*3+1] = dst_pts[di+1];      m_dst[out_k*3+2] = dst_pts[di+2];
        }
        Sim3 next;
        if (!umeyama_sim3(m_src.data(), m_dst.data(), (int64_t)total, estimate_scale, next))
            break;
        const double dt = std::sqrt((next.t[0]-T.t[0])*(next.t[0]-T.t[0]) +
                                    (next.t[1]-T.t[1])*(next.t[1]-T.t[1]) +
                                    (next.t[2]-T.t[2])*(next.t[2]-T.t[2]));
        const double ds = std::fabs(next.s - T.s);
        T = next;
        if (dt < max_dist * 1e-4 && ds < 1e-5) break;
    }
    return stats;
}

double pick_z_thresh(const std::vector<double>& pts_up, double base_thresh) {
    const int64_t n = (int64_t)pts_up.size() / 3;
    int64_t above = 0;
    for (int64_t i = 0; i < n; i++)
        if (pts_up[(size_t)i * 3 + 2] >= base_thresh) above++;
    return (double)above >= 0.08 * (double)n ? base_thresh : -1e30;
}

}  // namespace

RegisterResult register_clouds(const double* src_in, int64_t n_src,
                               const double* dst_in, int64_t n_dst,
                               const RegisterOptions& opt) {
    RegisterResult result;
    if (!src_in || !dst_in || n_src < 32 || n_dst < 32) return result;

    std::vector<double> src = subsample_and_trim(src_in, n_src, opt.max_sample_points);
    std::vector<double> dst = subsample_and_trim(dst_in, n_dst, opt.max_sample_points);
    if (src.size() < 96 || dst.size() < 96) return result;
    if (opt.cancel && opt.cancel->load()) return result;

    const double ext_src = std::max(robust_extent(src.data(), (int64_t)src.size() / 3), 1e-3);
    const double ext_dst = std::max(robust_extent(dst.data(), (int64_t)dst.size() / 3), 1e-3);

    const Plane pl_src = find_reference_plane(src, ext_src);
    const Plane pl_dst = find_reference_plane(dst, ext_dst);
    const double zaxis[3] = {0, 0, 1};
    double R_up_dst[9], R_up_dst_T[9];
    rotation_between(pl_dst.n, zaxis, R_up_dst);
    mat3_transpose(R_up_dst, R_up_dst_T);

    std::vector<double> dst_up(dst.size());
    for (size_t i = 0; i < dst.size(); i += 3) {
        double p[3];
        mat3_vec(R_up_dst, &dst[i], p);
        dst_up[i] = p[0]; dst_up[i+1] = p[1]; dst_up[i+2] = p[2] + pl_dst.d;
    }
    const XYStats dst_xy = xy_stats_of(dst_up);
    const double half_ext = std::max(dst_xy.span * 1.15, 1e-3);
    const double z_dst = pick_z_thresh(dst_up, half_ext * 0.012);

    constexpr int kCoarseN = 64, kFineN = 128;
    const auto dst_bev_pts = extract_bev_points(dst_up, dst_xy.cx, dst_xy.cy, z_dst, 25000);
    std::vector<double> dst_re1 = build_bev_grid_xy(dst_bev_pts, 1.0, 0.0, half_ext, kCoarseN);
    std::vector<double> dst_im1((size_t)kCoarseN * kCoarseN, 0.0);
    fft2d(dst_re1, dst_im1, kCoarseN, false);

    std::vector<double> dst_re2 = build_bev_grid_xy(dst_bev_pts, 1.0, 0.0, half_ext, kFineN);
    std::vector<double> dst_im2((size_t)kFineN * kFineN, 0.0);
    fft2d(dst_re2, dst_im2, kFineN, false);

    const double cell2 = (2.0 * half_ext) / (double)kFineN;
    std::vector<BevCandidate> candidates;

    for (double sign : {1.0, -1.0}) {
        if (opt.cancel && opt.cancel->load()) return result;
        const double ns[3] = {pl_src.n[0]*sign, pl_src.n[1]*sign, pl_src.n[2]*sign};
        const double ds = pl_src.d * sign;
        double R_up_src[9];
        rotation_between(ns, zaxis, R_up_src);

        std::vector<double> src_up(src.size());
        for (size_t i = 0; i < src.size(); i += 3) {
            double p[3];
            mat3_vec(R_up_src, &src[i], p);
            src_up[i] = p[0]; src_up[i+1] = p[1]; src_up[i+2] = p[2] + ds;
        }
        const XYStats src_xy = xy_stats_of(src_up);
        const double z_src = pick_z_thresh(src_up, src_xy.span * 0.014);
        const auto src_bev_pts = extract_bev_points(src_up, src_xy.cx, src_xy.cy, z_src, 15000);

        std::vector<double> scales;
        if (opt.estimate_scale) {
            const double s0 = dst_xy.span / std::max(src_xy.span, 1e-6);
            for (double m : {0.72, 0.81, 0.90, 1.00, 1.11, 1.23, 1.38})
                scales.push_back(s0 * m);
        } else {
            scales.push_back(1.0);
        }

        struct CoarseHit { double score, yaw, scale; };
        std::vector<CoarseHit> hits;
        hits.reserve(scales.size() * 72);
        for (double sc : scales) {
            if (opt.cancel && opt.cancel->load()) return result;
            for (int yi = 0; yi < 72; yi++) {
                const double yaw = (double)yi * (2.0 * kRegPi / 72.0);
                auto sg = build_bev_grid_xy(src_bev_pts, sc, yaw, half_ext, kCoarseN);
                const CorrPeak pk = correlate_peak(dst_re1, dst_im1, sg, kCoarseN);
                hits.push_back({pk.score, yaw, sc});
            }
        }
        std::sort(hits.begin(), hits.end(),
                  [](const CoarseHit& a, const CoarseHit& b) { return a.score > b.score; });

        std::vector<CoarseHit> seeds;
        for (const auto& h : hits) {
            bool distinct = true;
            for (const auto& prev : seeds) {
                const double dyaw = std::fabs(std::remainder(h.yaw - prev.yaw, 2.0 * kRegPi));
                if (dyaw < 0.25 && std::fabs(h.scale - prev.scale) < 0.15 * prev.scale) {
                    distinct = false;
                    break;
                }
            }
            if (distinct) seeds.push_back(h);
            if (seeds.size() >= 4) break;
        }

        std::vector<double> fine_mults = opt.estimate_scale
            ? std::vector<double>{0.95, 1.0, 1.05}
            : std::vector<double>{1.0};
        for (const auto& sd : seeds) {
            if (opt.cancel && opt.cancel->load()) return result;
            BevCandidate best_seed;
            double best_yaw = sd.yaw, best_sc = sd.scale;
            int best_sx = 0, best_sy = 0;
            for (double fm : fine_mults) {
                const double sc = sd.scale * fm;
                for (int dy = -4; dy <= 4; dy++) {
                    const double yaw = sd.yaw + (double)dy * (1.5 * kRegPi / 180.0);
                    auto sg = build_bev_grid_xy(src_bev_pts, sc, yaw, half_ext, kFineN);
                    const CorrPeak pk = correlate_peak(dst_re2, dst_im2, sg, kFineN);
                    if (pk.score > best_seed.score) {
                        best_seed.score = pk.score;
                        best_yaw = yaw; best_sc = sc;
                        best_sx = pk.shift_x; best_sy = pk.shift_y;
                    }
                }
            }
            if (opt.estimate_scale) {
                const double base_sc = best_sc;
                const double base_yaw = best_yaw;
                for (int ds_i = -4; ds_i <= 4; ds_i++) {
                    if (ds_i == 0) continue;
                    const double sc = base_sc * (1.0 + 0.01 * (double)ds_i);
                    auto sg = build_bev_grid_xy(src_bev_pts, sc, base_yaw, half_ext, kFineN);
                    const CorrPeak pk = correlate_peak(dst_re2, dst_im2, sg, kFineN);
                    if (pk.score > best_seed.score) {
                        best_seed.score = pk.score;
                        best_sc = sc;
                        best_sx = pk.shift_x; best_sy = pk.shift_y;
                    }
                }
            }
            const double cy = std::cos(best_yaw), sy = std::sin(best_yaw);
            const double rcx = best_sc * (cy * src_xy.cx - sy * src_xy.cy);
            const double rcy = best_sc * (sy * src_xy.cx + cy * src_xy.cy);
            const double tx_up = dst_xy.cx + (double)best_sx * cell2 - rcx;
            const double ty_up = dst_xy.cy + (double)best_sy * cell2 - rcy;
            const double tz_up = best_sc * ds - pl_dst.d;

            const double Rz[9] = {cy, -sy, 0, sy, cy, 0, 0, 0, 1};
            double tmp[9];
            mat3_mul(R_up_dst_T, Rz, tmp);
            mat3_mul(tmp, R_up_src, best_seed.T.R);
            best_seed.T.orthonormalize();
            best_seed.T.s = best_sc;
            const double t_up[3] = {tx_up, ty_up, tz_up};
            mat3_vec(R_up_dst_T, t_up, best_seed.T.t);
            candidates.push_back(best_seed);
        }
    }
    if (candidates.empty()) return result;

    std::sort(candidates.begin(), candidates.end(),
              [](const BevCandidate& a, const BevCandidate& b) { return a.score > b.score; });

    const double n_dst_d = (double)(dst.size() / 3);
    const double d_surf = 0.7 * ext_dst / std::sqrt(std::max(n_dst_d, 100.0));
    const double v_fine = std::max({ext_dst * 0.0025, d_surf, 3e-5});
    const double v_coarse = std::max({ext_dst * 0.007, v_fine * 2.5, 1e-4});
    const double s_ratio = std::max(ext_src / ext_dst, 1e-3);
    const std::vector<double> src_v1 = voxel_downsample(src, v_coarse * s_ratio);
    const std::vector<double> dst_v1 = voxel_downsample(dst, v_coarse);
    SpatialGrid dst_grid1_wide, src_grid1_wide, dst_grid1_mid, src_grid1_mid;
    dst_grid1_wide.build(dst_v1, v_coarse * 5.0);
    src_grid1_wide.build(src_v1, v_coarse * s_ratio * 5.0);
    dst_grid1_mid.build(dst_v1, v_coarse * 2.5);
    src_grid1_mid.build(src_v1, v_coarse * s_ratio * 2.5);

    // Run coarse ICP on top BEV hypotheses to disambiguate symmetric layouts.
    const size_t n_try = std::min<size_t>(candidates.size(), 3);
    Sim3 best_T = candidates[0].T;
    double best_score = -1.0;
    for (size_t ci = 0; ci < n_try; ci++) {
        if (opt.cancel && opt.cancel->load()) return result;
        Sim3 T = candidates[ci].T;
        run_icp_stage(src_v1, dst_grid1_wide, dst_v1, src_grid1_wide, T,
                      v_coarse * 5.0, 20, opt.estimate_scale, opt.cancel);
        const IcpStats st = run_icp_stage(src_v1, dst_grid1_mid, dst_v1, src_grid1_mid, T,
                                          v_coarse * 2.5, 20, opt.estimate_scale, opt.cancel);
        const double sc = st.inlier_ratio / (st.median_error + v_fine);
        if (st.inliers >= 24 && sc > best_score) {
            best_score = sc;
            best_T = T;
        }
    }
    if (best_score < 0.0) return result;

    const std::vector<double> src_v2 = voxel_downsample(src, v_fine * s_ratio);
    const std::vector<double> dst_v2 = voxel_downsample(dst, v_fine);
    SpatialGrid dst_grid2_wide, src_grid2_wide, dst_grid2_tight, src_grid2_tight;
    dst_grid2_wide.build(dst_v2, v_fine * 3.5);
    src_grid2_wide.build(src_v2, v_fine * s_ratio * 3.5);
    dst_grid2_tight.build(dst_v2, v_fine * 2.0);
    src_grid2_tight.build(src_v2, v_fine * s_ratio * 2.0);

    run_icp_stage(src_v2, dst_grid2_wide, dst_v2, src_grid2_wide, best_T,
                  v_fine * 3.5, 16, opt.estimate_scale, opt.cancel);
    const IcpStats final_st = run_icp_stage(src_v2, dst_grid2_tight, dst_v2, src_grid2_tight, best_T,
                                            v_fine * 2.0, 18, opt.estimate_scale, opt.cancel);
    if (opt.cancel && opt.cancel->load()) return result;
    if (final_st.inliers < 24 || final_st.inlier_ratio < 0.05) return result;

    result.T = best_T;
    result.ok = true;
    result.median_error = final_st.median_error;
    result.inlier_ratio = final_st.inlier_ratio;
    return result;
}

}  // namespace align
}  // namespace spirula
