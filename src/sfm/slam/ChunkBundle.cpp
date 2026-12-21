// ChunkBundle.cpp -- see ChunkBundle.h.
//
// A pose steps as R <- Exp(dr) R, c <- c + dc; the lens is (focal, k1, k2,
// cx, cy). Unknowns: the free frames in path order, six each, then the lens.

#include "sfm/slam/ChunkBundle.h"

#include "sfm/ba/CpuCamera.h"
#include "sfm/ba/CpuParallel.h"
#include "sfm/core/Pose.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace sfm::slam {

namespace {

constexpr int kLens = 5;

struct Lens {
    bool fisheye = false;
    double th[kLens] = {0, 0, 0, 0, 0};   // focal, k1, k2, cx, cy
    double k3 = 0, k4 = 0;

    template <class T> void project(const T* t, const T p[3], T out[2]) const {
        if (fisheye) {
            const T c[8] = {t[0], t[0], t[1], t[2], T(k3), T(k4), t[3], t[4]};
            bacpu::FisheyeModel::project<T>(c, p, out);
        } else {
            bacpu::PinholeRadialModel::project<T>(t, p, out);
        }
    }
    // Whether the lens sees a direction at all.
    bool sees(const Vec3& d) const {
        const double n = d.norm();
        return n > 1e-12 && d.z > (fisheye ? -0.5 : 0.05) * n;
    }
};

Lens lensOf(const Camera& c) {
    Lens l;
    l.fisheye = c.model == CamModel::OpenCVFisheye;
    l.th[0] = c.focal();
    l.th[1] = c.k1;
    l.th[2] = c.k2;
    l.th[3] = c.cx;
    l.th[4] = c.cy;
    l.k3 = l.fisheye ? c.k3 : 0;
    l.k4 = l.fisheye ? c.k4 : 0;
    return l;
}

void lensInto(const Lens& l, Camera& c) {
    if (!l.fisheye) c.model = CamModel::Radial;
    c.fx = c.fy = l.th[0];
    c.k1 = l.th[1];
    c.k2 = l.th[2];
    c.cx = l.th[3];
    c.cy = l.th[4];
}

// One observation's rows, already weighted: by the rotation step, by the
// point (the centre's is its negative), by the lens, and the residual.
struct Rows {
    double Jr[2][3], Jx[2][3], Jl[2][kLens], r[2];
    double cost = 0;
    bool on = false, inlier = false;
};

// Kept per observation for the points' back-substitution.
struct Kept {
    float Jr[2][3], Jx[2][3];
    bool on = false;
};

double huberCost(double e, double h) { return e <= h ? 0.5 * e * e : h * (e - 0.5 * h); }

// `jac` false fills only the cost.
void linearise(const Lens& lens, const BundleFrame& f, const Vec3& X, const ChunkObs& o, double huber,
               bool jac, Rows& out) {
    const Vec3 d = mul(f.R, X - f.c);
    out.on = out.inlier = false;
    out.cost = huberCost(2 * huber, huber);   // what a point behind the lens costs
    if (!lens.sees(d)) return;
    const double is = 1.0 / o.sigma;
    if (!jac) {
        const double p[3] = {d.x, d.y, d.z};
        double px[2];
        lens.project<double>(lens.th, p, px);
        const double e = std::hypot(px[0] - o.x, px[1] - o.y) * is;
        out.cost = huberCost(e, huber);
        out.inlier = e <= huber;
        out.r[0] = (px[0] - o.x) * is;
        out.r[1] = (px[1] - o.y) * is;
        out.on = true;
        return;
    }
    using J = bacpu::Jet<3 + kLens>;
    const J p[3] = {J::var(d.x, 0), J::var(d.y, 1), J::var(d.z, 2)};
    J t[kLens];
    for (int k = 0; k < kLens; k++) t[k] = J::var(lens.th[k], 3 + k);
    J px[2];
    lens.project<J>(t, p, px);
    const double rx = (px[0].a - o.x) * is, ry = (px[1].a - o.y) * is;
    const double e = std::hypot(rx, ry);
    out.cost = huberCost(e, huber);
    out.inlier = e <= huber;
    out.on = true;
    // Huber as a weight on the rows: sqrt(w) over sigma.
    const double sw = (e <= huber ? 1.0 : std::sqrt(huber / e)) * is;
    out.r[0] = rx * sw / is;
    out.r[1] = ry * sw / is;
    for (int a = 0; a < 2; a++) {
        const Vec3 jd{px[a].d[0] * sw, px[a].d[1] * sw, px[a].d[2] * sw};
        const Vec3 jr = d.cross(jd);                 // jd . (dr x d) = dr . (d x jd)
        const Vec3 jx = mul(transpose(f.R), jd);     // jd . R dX
        out.Jr[a][0] = jr.x, out.Jr[a][1] = jr.y, out.Jr[a][2] = jr.z;
        out.Jx[a][0] = jx.x, out.Jx[a][1] = jx.y, out.Jx[a][2] = jx.z;
        for (int k = 0; k < kLens; k++) out.Jl[a][k] = px[a].d[3 + k] * sw;
    }
}

double dot(const double* a, const double* b, size_t n) {
    double s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        s0 += a[i] * b[i];
        s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2];
        s3 += a[i + 3] * b[i + 3];
    }
    for (; i < n; i++) s0 += a[i] * b[i];
    return (s0 + s1) + (s2 + s3);
}

// A symmetric matrix's lower triangle, each row kept from its first nonzero
// column: what a path's reduced system is, and what its Cholesky factor
// stays within.
struct Skyline {
    int n = 0;
    std::vector<int> first;       // per row, its first column
    std::vector<size_t> at;       // per row, where it starts in `v`
    std::vector<double> v;

    void shape(const std::vector<int>& block_first) {
        n = (int)block_first.size() * 6;
        first.resize((size_t)n);
        at.resize((size_t)n + 1);
        size_t total = 0;
        for (int r = 0; r < n; r++) {
            first[(size_t)r] = 6 * block_first[(size_t)(r / 6)];
            at[(size_t)r] = total;
            total += (size_t)(r - first[(size_t)r] + 1);
        }
        at[(size_t)n] = total;
        v.assign(total, 0.0);
    }
    double* row(int r) { return v.data() + at[(size_t)r]; }
    const double* row(int r) const { return v.data() + at[(size_t)r]; }
    double& el(int r, int c) { return v[at[(size_t)r] + (size_t)(c - first[(size_t)r])]; }

    // In place; false when not positive definite.
    bool factor() {
        for (int r = 0; r < n; r++) {
            const int er = first[(size_t)r];
            double* Lr = row(r);
            for (int c = er; c < r; c++) {
                const int ec = first[(size_t)c];
                const double* Lc = row(c);
                const int k0 = std::max(er, ec);
                const double s = Lr[c - er] - dot(Lr + (k0 - er), Lc + (k0 - ec), (size_t)(c - k0));
                Lr[c - er] = s / Lc[c - ec];
            }
            const double d = Lr[r - er] - dot(Lr, Lr, (size_t)(r - er));
            if (!(d > 1e-300)) return false;
            Lr[r - er] = std::sqrt(d);
        }
        return true;
    }
    // Of the factor: x <- (L L^T)^-1 x.
    void solve(double* x) const {
        for (int r = 0; r < n; r++) {
            const int er = first[(size_t)r];
            const double* Lr = row(r);
            x[r] = (x[r] - dot(Lr, x + er, (size_t)(r - er))) / Lr[r - er];
        }
        for (int r = n - 1; r >= 0; r--) {
            const int er = first[(size_t)r];
            const double* Lr = row(r);
            x[r] /= Lr[r - er];
            const double xr = x[r];
            for (int c = er; c < r; c++) x[c] -= Lr[c - er] * xr;
        }
    }
};

double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

ChunkBundleResult solveChunkBundle(std::vector<BundleFrame>& frames, std::vector<Vec3>& points,
                                   const std::vector<ChunkObs>& obs,
                                   const std::vector<ChunkTie>& ties, Camera& camera,
                                   const ChunkBundleOptions& opt) {
    ChunkBundleResult res;
    const double t_start = nowMs();
    const int nf = (int)frames.size(), np = (int)points.size(), no = (int)obs.size();
    if (nf < 2 || np == 0 || no == 0) return res;
    if (camera.model != CamModel::SimplePinhole && camera.model != CamModel::Radial &&
        camera.model != CamModel::OpenCVFisheye)
        return res;

    std::vector<int> col((size_t)nf, -1);
    int nfree = 0;
    for (int f = 0; f < nf; f++)
        if (!frames[(size_t)f].fixed) col[(size_t)f] = nfree++;
    if (nfree == 0) return res;
    const int nc = 6 * nfree;
    const int q = opt.refine_lens ? (opt.refine_centre ? kLens : 3) : 0;

    // Observations by point.
    std::vector<int> start((size_t)np + 1, 0), order((size_t)no);
    for (const ChunkObs& o : obs) start[(size_t)o.point + 1]++;
    for (int p = 0; p < np; p++) start[(size_t)p + 1] += start[(size_t)p];
    {
        std::vector<int> at(start.begin(), start.end() - 1);
        for (int i = 0; i < no; i++) order[(size_t)at[(size_t)obs[(size_t)i].point]++] = i;
    }

    // Each free frame's row reaches back to the earliest free frame it shares
    // a point, a tie or a step with.
    std::vector<int> block_first((size_t)nfree);
    for (int k = 0; k < nfree; k++) block_first[(size_t)k] = std::max(0, k - 1);
    for (int p = 0; p < np; p++) {
        int lo = nfree;
        for (int j = start[(size_t)p]; j < start[(size_t)p + 1]; j++) {
            const int c = col[(size_t)obs[(size_t)order[(size_t)j]].frame];
            if (c >= 0) lo = std::min(lo, c);
        }
        for (int j = start[(size_t)p]; j < start[(size_t)p + 1]; j++) {
            const int c = col[(size_t)obs[(size_t)order[(size_t)j]].frame];
            if (c >= 0) block_first[(size_t)c] = std::min(block_first[(size_t)c], lo);
        }
    }
    for (const ChunkTie& t : ties) {
        const int a = col[(size_t)t.i], b = col[(size_t)t.j];
        if (a >= 0 && b >= 0) block_first[(size_t)std::max(a, b)] = std::min(block_first[(size_t)std::max(a, b)], std::min(a, b));
    }
    Skyline S, L;
    S.shape(block_first);
    // What one factoring costs beside the sightings: its rows' widths squared,
    // two thousand products to a sighting.
    double factor_work = 0;
    for (int r = 0; r < S.n; r++) factor_work += (double)(r - S.first[(size_t)r] + 1) * (r - S.first[(size_t)r] + 1);
    const double work = (double)no + factor_work / 2000.0;

    Lens lens = lensOf(camera);
    const Lens lens0 = lens;
    const double side = std::max(camera.width, camera.height);
    const double centre[2] = {0.5 * camera.width, 0.5 * camera.height};
    // Lens priors: 1 / sigma per parameter, and what each is held about.
    const double prior_is[kLens] = {1.0 / (opt.focal_sigma * lens0.th[0]), 1.0 / opt.radial_sigma,
                                    1.0 / opt.radial_sigma, 1.0 / (opt.centre_sigma * side),
                                    1.0 / (opt.centre_sigma * side)};
    const double prior_at[kLens] = {lens0.th[0], lens0.th[1], lens0.th[2], centre[0], centre[1]};

    // Step lengths as they came: what holds the scale.
    std::vector<double> step0((size_t)nf, 0.0);
    for (int f = 1; f < nf; f++) step0[(size_t)f] = (frames[(size_t)f].c - frames[(size_t)f - 1].c).norm();

    auto priorCost = [&](const std::vector<BundleFrame>& fr, const Lens& l) {
        double c = 0;
        for (int f = 1; f < nf; f++) {
            if (!(step0[(size_t)f] > 1e-12)) continue;
            const double e = ((fr[(size_t)f].c - fr[(size_t)f - 1].c).norm() - step0[(size_t)f]) /
                             (opt.step_sigma * step0[(size_t)f]);
            c += 0.5 * e * e;
        }
        for (const ChunkTie& t : ties) {
            const BundleFrame& a = fr[(size_t)t.i];
            const BundleFrame& b = fr[(size_t)t.j];
            const Vec3 er = so3Log(mul(mul(b.R, transpose(a.R)), transpose(t.R_ji))) * (1.0 / t.sigma_rot);
            const Vec3 ep = (mul(a.R, b.c - a.c) - t.t) * (1.0 / t.sigma_pos);
            c += 0.5 * (er.dot(er) + ep.dot(ep));
        }
        for (int k = 0; k < q; k++) {
            const double e = (l.th[k] - prior_at[k]) * prior_is[k];
            c += 0.5 * e * e;
            for (int m = 0; opt.lens_info && m < q; m++)
                c += 0.5 * (l.th[k] - lens0.th[k]) * opt.lens_info[k * kLens + m] * (l.th[m] - lens0.th[m]);
        }
        return c;
    };
    // Work is cut into the same shares whatever the machine, and summed in
    // their order: the answer does not depend on which thread ran what.
    const int tasks = std::max(1, std::min(8, np / 256));
    auto totalCost = [&](const std::vector<BundleFrame>& fr, const std::vector<Vec3>& pt, const Lens& l,
                         double* rms) {
        struct Sum {
            double c = 0, sq = 0;
            size_t in = 0;
        };
        std::vector<Sum> part((size_t)tasks);
        bacpu::Pool::get().run(tasks, [&](int t, int) {
            Sum& sum = part[(size_t)t];
            Rows rows;
            for (size_t i = (size_t)no * t / tasks; i < (size_t)no * (t + 1) / tasks; i++) {
                const ChunkObs& o = obs[i];
                linearise(l, fr[(size_t)o.frame], pt[(size_t)o.point], o, opt.huber, false, rows);
                sum.c += rows.cost;
                if (rows.on && rows.inlier) {
                    sum.sq += (rows.r[0] * rows.r[0] + rows.r[1] * rows.r[1]) * o.sigma * o.sigma;
                    sum.in++;
                }
            }
        });
        double c = 0, sq = 0;
        size_t in = 0;
        for (const Sum& sum : part) c += sum.c, sq += sum.sq, in += sum.in;
        if (rms) *rms = in ? std::sqrt(sq / (double)in) : 0;
        return c + priorCost(fr, l);
    };

    double cost = totalCost(frames, points, lens, &res.rms_before);
    res.cost_before = cost;
    res.rms_after = res.rms_before;
    double lambda = 1e-6, point_damping = 1e-4;
    std::vector<Kept> kept((size_t)no);
    std::vector<double> g((size_t)nc), B((size_t)nc * kLens), Hinv((size_t)np * 9), bp((size_t)np * 3),
        Hpl((size_t)np * 3 * kLens);
    double D[kLens * kLens], gl[kLens];
    // One share's sums: the reduced system's, the right side's, the lens's.
    struct Share {
        std::vector<double> S, g, B;
        double D[kLens * kLens], gl[kLens];
    };
    std::vector<Share> share((size_t)tasks);
    // Points by share, each with about as many sightings.
    std::vector<int> cut((size_t)tasks + 1, np);
    cut[0] = 0;
    for (int p = 0, t = 1; p < np && t < tasks; p++)
        if ((size_t)start[(size_t)p] * tasks >= (size_t)no * t) cut[(size_t)t++] = p;
    auto at = [&](std::vector<double>& v, int r, int c) -> double& {
        return v[S.at[(size_t)r] + (size_t)(c - S.first[(size_t)r])];
    };
    int quiet = 0;
    for (int it = 0; it < opt.max_iterations; it++) {
        res.iterations = it + 1;
        if (it >= 3 && opt.max_work > 0 && (double)it * work > opt.max_work) break;
        bacpu::Pool::get().run(tasks, [&](int task, int) {
        Share& sh = share[(size_t)task];
        sh.S.assign(S.v.size(), 0.0);
        sh.g.assign((size_t)nc, 0.0);
        sh.B.assign((size_t)nc * kLens, 0.0);
        std::fill(std::begin(sh.D), std::end(sh.D), 0.0);
        std::fill(std::begin(sh.gl), std::end(sh.gl), 0.0);
        std::vector<double>& g = sh.g;
        std::vector<double>& B = sh.B;
        double* D = sh.D;
        double* gl = sh.gl;
        std::vector<double> W, T;
        std::vector<int> fcol;
        Rows rows;
        for (int p = cut[(size_t)task]; p < cut[(size_t)task + 1]; p++) {
            const int lo = start[(size_t)p], hi = start[(size_t)p + 1], m = hi - lo;
            double H[9] = {0}, b3[3] = {0};
            double* hpl = Hpl.data() + (size_t)p * 3 * kLens;
            std::fill(hpl, hpl + 3 * kLens, 0.0);
            W.assign((size_t)m * 18, 0.0);
            fcol.assign((size_t)m, -1);
            for (int j = 0; j < m; j++) {
                const int i = order[(size_t)(lo + j)];
                const ChunkObs& o = obs[(size_t)i];
                linearise(lens, frames[(size_t)o.frame], points[(size_t)p], o, opt.huber, true, rows);
                Kept& kp = kept[(size_t)i];
                kp.on = rows.on;
                if (!rows.on) continue;
                const int fc = col[(size_t)o.frame];
                fcol[(size_t)j] = fc;
                double* Wj = W.data() + (size_t)j * 18;
                for (int a = 0; a < 2; a++) {
                    // The pose's six columns: rotation, then the centre.
                    double jc[6];
                    for (int k = 0; k < 3; k++) {
                        jc[k] = rows.Jr[a][k];
                        jc[3 + k] = -rows.Jx[a][k];
                        kp.Jr[a][k] = (float)rows.Jr[a][k];
                        kp.Jx[a][k] = (float)rows.Jx[a][k];
                    }
                    for (int x = 0; x < 3; x++) {
                        b3[x] += rows.Jx[a][x] * rows.r[a];
                        for (int y = 0; y < 3; y++) H[3 * x + y] += rows.Jx[a][x] * rows.Jx[a][y];
                        for (int k = 0; k < q; k++) hpl[x * kLens + k] += rows.Jx[a][x] * rows.Jl[a][k];
                    }
                    for (int k = 0; k < q; k++) {
                        gl[k] += rows.Jl[a][k] * rows.r[a];
                        for (int l2 = 0; l2 < q; l2++) D[k * kLens + l2] += rows.Jl[a][k] * rows.Jl[a][l2];
                    }
                    if (fc < 0) continue;
                    for (int k = 0; k < 6; k++) {
                        g[(size_t)(6 * fc + k)] += jc[k] * rows.r[a];
                        for (int l2 = 0; l2 <= k; l2++) at(sh.S, 6 * fc + k, 6 * fc + l2) += jc[k] * jc[l2];
                        for (int x = 0; x < 3; x++) Wj[k * 3 + x] += jc[k] * rows.Jx[a][x];
                        for (int l2 = 0; l2 < q; l2++)
                            B[(size_t)(6 * fc + k) * kLens + l2] += jc[k] * rows.Jl[a][l2];
                    }
                }
            }
            // A point seen under little parallax has no depth to speak of:
            // damped, its step along the ray stays a step.
            for (int x = 0; x < 3; x++) H[4 * x] = H[4 * x] * (1 + point_damping) + 1e-30;
            bool inv_ok = false;
            const Mat3 Hi = inverse3({H[0], H[1], H[2], H[3], H[4], H[5], H[6], H[7], H[8]}, &inv_ok);
            for (int k = 0; k < 9; k++) Hinv[(size_t)p * 9 + k] = inv_ok ? Hi[(size_t)k] : 0.0;
            for (int k = 0; k < 3; k++) bp[(size_t)p * 3 + k] = b3[k];
            if (!inv_ok) continue;
            // S -= W_a Hpp^-1 W_b^T, and the same for the right side and the lens.
            T.resize((size_t)m * 18);
            for (int j = 0; j < m; j++) {
                if (fcol[(size_t)j] < 0) continue;
                const double* Wj = W.data() + (size_t)j * 18;
                double* Tj = T.data() + (size_t)j * 18;
                for (int k = 0; k < 6; k++)
                    for (int x = 0; x < 3; x++)
                        Tj[k * 3 + x] = Wj[k * 3] * Hi[(size_t)x] + Wj[k * 3 + 1] * Hi[3 + (size_t)x] +
                                        Wj[k * 3 + 2] * Hi[6 + (size_t)x];
            }
            for (int ja = 0; ja < m; ja++) {
                const int fa = fcol[(size_t)ja];
                if (fa < 0) continue;
                const double* Ta = T.data() + (size_t)ja * 18;
                for (int k = 0; k < 6; k++) {
                    g[(size_t)(6 * fa + k)] -= Ta[k * 3] * b3[0] + Ta[k * 3 + 1] * b3[1] + Ta[k * 3 + 2] * b3[2];
                    for (int l2 = 0; l2 < q; l2++)
                        B[(size_t)(6 * fa + k) * kLens + l2] -= Ta[k * 3] * hpl[l2] + Ta[k * 3 + 1] * hpl[kLens + l2] +
                                                                 Ta[k * 3 + 2] * hpl[2 * kLens + l2];
                }
                for (int jb = 0; jb < m; jb++) {
                    const int fb = fcol[(size_t)jb];
                    if (fb < 0 || fb > fa) continue;
                    const double* Wb = W.data() + (size_t)jb * 18;
                    for (int k = 0; k < 6; k++) {
                        double* row = &at(sh.S, 6 * fa + k, 6 * fb);
                        const int upto = fb == fa ? k + 1 : 6;
                        for (int l2 = 0; l2 < upto; l2++)
                            row[l2] -= Ta[k * 3] * Wb[l2 * 3] + Ta[k * 3 + 1] * Wb[l2 * 3 + 1] +
                                       Ta[k * 3 + 2] * Wb[l2 * 3 + 2];
                    }
                }
            }
            // The lens's own block, less what the point took.
            for (int k = 0; k < q; k++) {
                double hk[3];
                for (int x = 0; x < 3; x++)
                    hk[x] = hpl[k] * Hi[(size_t)x] + hpl[kLens + k] * Hi[3 + (size_t)x] +
                            hpl[2 * kLens + k] * Hi[6 + (size_t)x];
                gl[k] -= hk[0] * b3[0] + hk[1] * b3[1] + hk[2] * b3[2];
                for (int l2 = 0; l2 < q; l2++)
                    D[k * kLens + l2] -= hk[0] * hpl[l2] + hk[1] * hpl[kLens + l2] + hk[2] * hpl[2 * kLens + l2];
            }
        }
        });
        std::fill(S.v.begin(), S.v.end(), 0.0);
        std::fill(g.begin(), g.end(), 0.0);
        std::fill(B.begin(), B.end(), 0.0);
        std::fill(std::begin(D), std::end(D), 0.0);
        std::fill(std::begin(gl), std::end(gl), 0.0);
        for (const Share& sh : share) {
            for (size_t i = 0; i < S.v.size(); i++) S.v[i] += sh.S[i];
            for (size_t i = 0; i < g.size(); i++) g[i] += sh.g[i];
            for (size_t i = 0; i < B.size(); i++) B[i] += sh.B[i];
            for (int i = 0; i < kLens * kLens; i++) D[i] += sh.D[i];
            for (int i = 0; i < kLens; i++) gl[i] += sh.gl[i];
        }
        // A 3-vector residual's rows over the frames it touches, added in.
        auto addRows = [&](int fa, const double Ja[3][6], int fb, const double Jb[3][6], const double r[3], int rows_n) {
            const int ca = fa >= 0 ? col[(size_t)fa] : -1, cb = fb >= 0 ? col[(size_t)fb] : -1;
            for (int a = 0; a < rows_n; a++) {
                for (int k = 0; k < 6; k++) {
                    if (ca >= 0) {
                        g[(size_t)(6 * ca + k)] += Ja[a][k] * r[a];
                        for (int l2 = 0; l2 <= k; l2++) S.el(6 * ca + k, 6 * ca + l2) += Ja[a][k] * Ja[a][l2];
                    }
                    if (cb >= 0) {
                        g[(size_t)(6 * cb + k)] += Jb[a][k] * r[a];
                        for (int l2 = 0; l2 <= k; l2++) S.el(6 * cb + k, 6 * cb + l2) += Jb[a][k] * Jb[a][l2];
                    }
                    if (ca >= 0 && cb >= 0)
                        for (int l2 = 0; l2 < 6; l2++) {
                            if (ca > cb) S.el(6 * ca + k, 6 * cb + l2) += Ja[a][k] * Jb[a][l2];
                            else S.el(6 * cb + l2, 6 * ca + k) += Ja[a][k] * Jb[a][l2];
                        }
                }
            }
        };
        for (int f = 1; f < nf; f++) {
            if (!(step0[(size_t)f] > 1e-12)) continue;
            const Vec3 d = frames[(size_t)f].c - frames[(size_t)f - 1].c;
            const double n = d.norm();
            if (!(n > 1e-12)) continue;
            const double is = 1.0 / (opt.step_sigma * step0[(size_t)f]);
            const Vec3 u = d * (is / n);
            double Ja[3][6] = {{0}}, Jb[3][6] = {{0}};
            Ja[0][3] = -u.x, Ja[0][4] = -u.y, Ja[0][5] = -u.z;
            Jb[0][3] = u.x, Jb[0][4] = u.y, Jb[0][5] = u.z;
            const double r[3] = {(n - step0[(size_t)f]) * is, 0, 0};
            addRows(f - 1, Ja, f, Jb, r, 1);
        }
        for (const ChunkTie& t : ties) {
            const BundleFrame& a = frames[(size_t)t.i];
            const BundleFrame& b = frames[(size_t)t.j];
            const Mat3 rel = mul(b.R, transpose(a.R));
            const Vec3 er = so3Log(mul(rel, transpose(t.R_ji))) * (1.0 / t.sigma_rot);
            const Vec3 dw = b.c - a.c, dl = mul(a.R, dw);
            const Vec3 ep = (dl - t.t) * (1.0 / t.sigma_pos);
            double Ja[3][6] = {{0}}, Jb[3][6] = {{0}};
            // Rotation: by frame i's step -rel, by frame j's the identity, over sigma.
            for (int x = 0; x < 3; x++) {
                for (int k = 0; k < 3; k++) Ja[x][k] = -rel[(size_t)(3 * x + k)] / t.sigma_rot;
                Jb[x][x] = 1.0 / t.sigma_rot;
            }
            const double rr[3] = {er.x, er.y, er.z};
            addRows(t.i, Ja, t.j, Jb, rr, 3);
            // Place: R_i (c_j - c_i); a turn of frame i by dr moves it by dr x dl.
            double Pa[3][6] = {{0}}, Pb[3][6] = {{0}};
            const double is = 1.0 / t.sigma_pos;
            const double skew[9] = {0, dl.z, -dl.y, -dl.z, 0, dl.x, dl.y, -dl.x, 0};   // -[dl]x
            for (int x = 0; x < 3; x++)
                for (int k = 0; k < 3; k++) {
                    Pa[x][k] = skew[3 * x + k] * is;
                    Pa[x][3 + k] = -a.R[(size_t)(3 * x + k)] * is;
                    Pb[x][3 + k] = a.R[(size_t)(3 * x + k)] * is;
                }
            const double rp[3] = {ep.x, ep.y, ep.z};
            addRows(t.i, Pa, t.j, Pb, rp, 3);
        }
        double Dprior[kLens * kLens] = {0};
        for (int k = 0; k < q; k++) {
            Dprior[k * kLens + k] = prior_is[k] * prior_is[k];
            gl[k] += prior_is[k] * prior_is[k] * (lens.th[k] - prior_at[k]);
            for (int m = 0; opt.lens_info && m < q; m++) {
                Dprior[k * kLens + m] += opt.lens_info[k * kLens + m];
                gl[k] += opt.lens_info[k * kLens + m] * (lens.th[m] - lens0.th[m]);
            }
        }
        for (int k = 0; k < kLens * kLens; k++) D[k] += Dprior[k];

        bool stepped = false;
        for (int attempt = 0; attempt < 8 && !stepped; attempt++) {
            L = S;
            for (int r = 0; r < nc; r++) L.el(r, r) = L.el(r, r) * (1 + lambda) + 1e-12;
            if (!L.factor()) {
                lambda = std::max(lambda * 100, 1e-6);
                continue;
            }
            // [A B; B^T D] [dc; dl] = -[g; gl].
            std::vector<double> dc((size_t)nc);
            for (int r = 0; r < nc; r++) dc[(size_t)r] = -g[(size_t)r];
            L.solve(dc.data());
            double dl[kLens] = {0, 0, 0, 0, 0};
            if (q > 0) {
                std::vector<double> Y((size_t)nc * q);
                for (int k = 0; k < q; k++) {
                    for (int r = 0; r < nc; r++) Y[(size_t)k * nc + r] = B[(size_t)r * kLens + k];
                    L.solve(Y.data() + (size_t)k * nc);
                }
                std::vector<double> M((size_t)q * q), rhs((size_t)q);
                for (int k = 0; k < q; k++) {
                    double s = -gl[k];
                    for (int r = 0; r < nc; r++) s -= B[(size_t)r * kLens + k] * dc[(size_t)r];
                    rhs[(size_t)k] = s;
                    for (int l2 = 0; l2 < q; l2++) {
                        double mkl = D[k * kLens + l2];
                        for (int r = 0; r < nc; r++) mkl -= B[(size_t)r * kLens + k] * Y[(size_t)l2 * nc + r];
                        M[(size_t)k * q + l2] = mkl;
                        res.lens_info[k * kLens + l2] = mkl - Dprior[k * kLens + l2];
                    }
                }
                for (int k = 0; k < q; k++) M[(size_t)k * q + k] = M[(size_t)k * q + k] * (1 + lambda) + 1e-12;
                // Gauss elimination with pivoting: q is five at most.
                bool singular = false;
                for (int k = 0; k < q && !singular; k++) {
                    int piv = k;
                    for (int r = k + 1; r < q; r++)
                        if (std::fabs(M[(size_t)r * q + k]) > std::fabs(M[(size_t)piv * q + k])) piv = r;
                    if (std::fabs(M[(size_t)piv * q + k]) < 1e-300) singular = true;
                    if (singular) break;
                    if (piv != k) {
                        for (int c = 0; c < q; c++) std::swap(M[(size_t)k * q + c], M[(size_t)piv * q + c]);
                        std::swap(rhs[(size_t)k], rhs[(size_t)piv]);
                    }
                    for (int r = k + 1; r < q; r++) {
                        const double f = M[(size_t)r * q + k] / M[(size_t)k * q + k];
                        for (int c = k; c < q; c++) M[(size_t)r * q + c] -= f * M[(size_t)k * q + c];
                        rhs[(size_t)r] -= f * rhs[(size_t)k];
                    }
                }
                if (singular) {
                    lambda = std::max(lambda * 100, 1e-6);
                    continue;
                }
                for (int k = q - 1; k >= 0; k--) {
                    double s = rhs[(size_t)k];
                    for (int c = k + 1; c < q; c++) s -= M[(size_t)k * q + c] * dl[c];
                    dl[k] = s / M[(size_t)k * q + k];
                }
                for (int r = 0; r < nc; r++)
                    for (int k = 0; k < q; k++) dc[(size_t)r] -= Y[(size_t)k * nc + r] * dl[k];
            }
            // The trial: poses and lens step, points follow by back-substitution.
            std::vector<BundleFrame> tf = frames;
            for (int f = 0; f < nf; f++) {
                const int c = col[(size_t)f];
                if (c < 0) continue;
                const double* d = dc.data() + (size_t)6 * c;
                tf[(size_t)f].R = mul(so3Exp(Vec3{d[0], d[1], d[2]}), frames[(size_t)f].R);
                tf[(size_t)f].c = frames[(size_t)f].c + Vec3{d[3], d[4], d[5]};
            }
            Lens tl = lens;
            for (int k = 0; k < q; k++) tl.th[k] += dl[k];
            for (int k = 1; k < q; k++) {
                const double mid = k < 3 ? opt.radial_at[k - 1] : centre[k - 3];
                const double reach = k < 3 ? opt.radial_bound : opt.centre_bound * side;
                tl.th[k] = std::min(mid + reach, std::max(mid - reach, tl.th[k]));
            }
            std::vector<Vec3> tp = points;
            for (int p = 0; p < np; p++) {
                const double* Hi = Hinv.data() + (size_t)p * 9;
                const double* hpl = Hpl.data() + (size_t)p * 3 * kLens;
                double rhs[3] = {-bp[(size_t)p * 3], -bp[(size_t)p * 3 + 1], -bp[(size_t)p * 3 + 2]};
                for (int j = start[(size_t)p]; j < start[(size_t)p + 1]; j++) {
                    const int i = order[(size_t)j];
                    const Kept& kp = kept[(size_t)i];
                    const int c = col[(size_t)obs[(size_t)i].frame];
                    if (!kp.on || c < 0) continue;
                    const double* d = dc.data() + (size_t)6 * c;
                    for (int a = 0; a < 2; a++) {
                        double jd = 0;
                        for (int k = 0; k < 3; k++) jd += kp.Jr[a][k] * d[k] - kp.Jx[a][k] * d[3 + k];
                        for (int x = 0; x < 3; x++) rhs[x] -= kp.Jx[a][x] * jd;
                    }
                }
                for (int x = 0; x < 3; x++)
                    for (int k = 0; k < q; k++) rhs[x] -= hpl[x * kLens + k] * dl[k];
                tp[(size_t)p] = points[(size_t)p] + Vec3{Hi[0] * rhs[0] + Hi[1] * rhs[1] + Hi[2] * rhs[2],
                                                         Hi[3] * rhs[0] + Hi[4] * rhs[1] + Hi[5] * rhs[2],
                                                         Hi[6] * rhs[0] + Hi[7] * rhs[1] + Hi[8] * rhs[2]};
            }
            double rms = 0;
            const double trial = tl.th[0] > 0 ? totalCost(tf, tp, tl, &rms) : 1e300;
            if (trial < cost) {
                const double gain = (cost - trial) / std::max(cost, 1e-300);
                frames.swap(tf);
                points.swap(tp);
                lens = tl;
                cost = trial;
                res.rms_after = rms;
                lambda = std::max(lambda * 0.2, 1e-10);
                stepped = true;
                res.ok = true;
                quiet = gain < 1e-5 ? quiet + 1 : 0;
            } else {
                lambda = std::max(lambda * 10, 1e-6);
            }
        }
        if (!stepped && point_damping < 1.0) {
            // No step lowered the cost: the points' own steps were too bold.
            point_damping *= 100;
            lambda = 1e-4;
            continue;
        }
        if (!stepped || quiet >= 2) break;
    }
    res.cost_after = cost;
    if (res.ok) lensInto(lens, camera);
    res.ms = nowMs() - t_start;
    return res;
}

}  // namespace sfm::slam
