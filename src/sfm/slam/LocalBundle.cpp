// LocalBundle.cpp -- see LocalBundle.h.
//
// Residual of one observation: the direction d = R (X - c) - origin, as a
// unit vector, read on the two tangent axes of the observed bearing and
// divided by sigma. A pose steps as R <- Exp(dr) R, c <- c + dc.

#include "sfm/slam/LocalBundle.h"

#include "sfm/core/Pose.h"

#include <algorithm>
#include <cmath>

namespace sfm::slam {

namespace {

constexpr float kBehind = 1e6f;

void tangentAxes(const Vec3& b, Vec3& u1, Vec3& u2) {
    const Vec3 a = std::fabs(b.x) < 0.7 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    u1 = b.cross(a).normalized();
    u2 = b.cross(u1);
}

Vec3 scaledBearing(const Camera& cam, const BundleObs& o, double scale) {
    Camera c = cam;
    c.fx *= scale;
    c.fy *= scale;
    return c.bearing({(double)o.px, (double)o.py});
}

struct Lin {
    double r[2] = {0, 0};
    double Jx[2][3];   // by the point; the centre's is its negative
    double Jr[2][3];   // by the rotation step
    double Js[2] = {0, 0};   // by log focal scale
    Vec3 u1, u2;       // the tangent axes the residual is read on, over sigma
    double w = 0;      // robust weight; 0 drops the observation
    double cost = 0;
    bool behind = false;
};

// `jac` false fills only the residual and the cost.
void linearise(const BundleFrame& f, const Vec3& X, const BundleObs& o, const Vec3& b,
               double huber, bool jac, Lin& out) {
    const Vec3 d0 = mul(f.R, X - f.c);
    const Vec3 d = d0 - o.origin;
    const double n = d.norm();
    const Vec3 dh = n > 0 ? d * (1.0 / n) : Vec3{0, 0, 1};
    out.behind = !(n > 1e-12) || dh.dot(b) <= 0.05;
    if (out.behind) {
        out.w = 0;
        out.cost = huber * huber;
        out.r[0] = out.r[1] = kBehind;
        return;
    }
    Vec3 u1, u2;
    tangentAxes(b, u1, u2);
    const double is = 1.0 / o.sigma;
    out.r[0] = u1.dot(dh) * is;
    out.r[1] = u2.dot(dh) * is;
    const double e = std::hypot(out.r[0], out.r[1]);
    out.w = e <= huber ? 1.0 : huber / e;
    out.cost = e <= huber ? 0.5 * e * e : huber * (e - 0.5 * huber);
    if (!jac) return;
    out.u1 = u1 * is;
    out.u2 = u2 * is;
    // (I - dh dh^T) / n applied to each tangent axis, then into the world.
    const Vec3 p1 = (u1 - dh * u1.dot(dh)) * (is / n);
    const Vec3 p2 = (u2 - dh * u2.dot(dh)) * (is / n);
    const Mat3 Rt = transpose(f.R);
    const Vec3 x1 = mul(Rt, p1), x2 = mul(Rt, p2);
    const Vec3 r1 = d0.cross(p1), r2 = d0.cross(p2);   // p . (dr x d0) = dr . (d0 x p)
    const double jx[2][3] = {{x1.x, x1.y, x1.z}, {x2.x, x2.y, x2.z}};
    const double jr[2][3] = {{r1.x, r1.y, r1.z}, {r2.x, r2.y, r2.z}};
    for (int a = 0; a < 2; a++)
        for (int k = 0; k < 3; k++) {
            out.Jx[a][k] = jx[a][k];
            out.Jr[a][k] = jr[a][k];
        }
}

// Cholesky solve of a dense symmetric system, in place; false when not
// positive definite.
bool solveSpd(std::vector<double>& A, std::vector<double>& b, int n) {
    for (int j = 0; j < n; j++) {
        double d = A[(size_t)j * n + j];
        for (int k = 0; k < j; k++) d -= A[(size_t)j * n + k] * A[(size_t)j * n + k];
        if (!(d > 1e-18)) return false;
        d = std::sqrt(d);
        A[(size_t)j * n + j] = d;
        for (int i = j + 1; i < n; i++) {
            double s = A[(size_t)i * n + j];
            for (int k = 0; k < j; k++) s -= A[(size_t)i * n + k] * A[(size_t)j * n + k];
            A[(size_t)i * n + j] = s / d;
        }
    }
    for (int i = 0; i < n; i++) {
        double s = b[(size_t)i];
        for (int k = 0; k < i; k++) s -= A[(size_t)i * n + k] * b[(size_t)k];
        b[(size_t)i] = s / A[(size_t)i * n + i];
    }
    for (int i = n - 1; i >= 0; i--) {
        double s = b[(size_t)i];
        for (int k = i + 1; k < n; k++) s -= A[(size_t)k * n + i] * b[(size_t)k];
        b[(size_t)i] = s / A[(size_t)i * n + i];
    }
    return true;
}

struct PriorLin {
    Vec3 r;        // Log(R_j R_i^T R_ji^T) / sigma
    Mat3 Ji;       // by frame i's rotation step, already over sigma
    double is = 0;
};

PriorLin lineariseRotation(const BundleFrame& fi, const BundleFrame& fj,
                           const BundleRotationPrior& p) {
    PriorLin out;
    const Mat3 rel = mul(fj.R, transpose(fi.R));
    out.is = 1.0 / p.sigma;
    out.r = so3Log(mul(rel, transpose(p.R_ji))) * out.is;
    for (int k = 0; k < 9; k++) out.Ji[(size_t)k] = -rel[(size_t)k] * out.is;
    return out;
}

}  // namespace

LocalBundleResult solveLocalBundle(std::vector<BundleFrame>& frames, std::vector<Vec3>& points,
                              const std::vector<BundleObs>& obs,
                              const std::vector<BundleRotationPrior>& priors,
                              const LocalBundleOptions& opt) {
    LocalBundleResult res;
    const int nf = (int)frames.size(), np = (int)points.size(), no = (int)obs.size();
    res.error.assign((size_t)no, kBehind);
    if (nf == 0 || np == 0 || no == 0) return res;

    std::vector<int> col(nf, -1);
    int nc = 0;
    for (int f = 0; f < nf; f++)
        if (!frames[(size_t)f].fixed) {
            col[(size_t)f] = nc;
            nc += 6;
        }
    const bool refine_focal = opt.refine_focal && opt.camera;
    const int scale_col = refine_focal ? nc : -1;
    if (refine_focal) nc += 1;
    if (nc == 0) return res;

    // Observations by point.
    std::vector<int> start((size_t)np + 1, 0), order((size_t)no);
    for (const BundleObs& o : obs) start[(size_t)o.point + 1]++;
    for (int p = 0; p < np; p++) start[(size_t)p + 1] += start[(size_t)p];
    {
        std::vector<int> at(start.begin(), start.end() - 1);
        for (int i = 0; i < no; i++) order[(size_t)at[(size_t)obs[(size_t)i].point]++] = i;
    }

    double scale = 1.0;
    auto bearingOf = [&](const BundleObs& o, double s) {
        return refine_focal ? scaledBearing(*opt.camera, o, s) : o.b;
    };
    auto totalCost = [&](const std::vector<BundleFrame>& fr, const std::vector<Vec3>& pt,
                         double s) {
        double c = 0;
        Lin l;
        for (const BundleObs& o : obs) {
            linearise(fr[(size_t)o.frame], pt[(size_t)o.point], o, bearingOf(o, s), opt.huber,
                      false, l);
            c += l.cost;
        }
        for (const BundleRotationPrior& p : priors) {
            const Vec3 r = lineariseRotation(fr[(size_t)p.i], fr[(size_t)p.j], p).r;
            c += 0.5 * r.dot(r);
        }
        if (refine_focal) {
            const double z = std::log(s) / opt.focal_prior_sigma;
            c += 0.5 * z * z;
        }
        return c;
    };

    double cost = totalCost(frames, points, scale);
    res.cost_before = cost;
    double lambda = 1e-4;
    std::vector<Lin> lin((size_t)no);
    std::vector<double> S, g, Hpp((size_t)np * 9), bp((size_t)np * 3);
    for (int it = 0; it < opt.max_iterations; it++) {
        res.iterations = it + 1;
        for (int i = 0; i < no; i++) {
            const BundleObs& o = obs[(size_t)i];
            Lin& l = lin[(size_t)i];
            const Vec3 b = bearingOf(o, scale);
            linearise(frames[(size_t)o.frame], points[(size_t)o.point], o, b, opt.huber, true, l);
            if (refine_focal && !l.behind) {
                // On fixed axes the residual is u . (dh - b), so only b moves.
                const double h = 1e-4;
                const Vec3 db =
                    (scaledBearing(*opt.camera, o, scale * std::exp(h)) - b) * (1.0 / h);
                l.Js[0] = -l.u1.dot(db);
                l.Js[1] = -l.u2.dot(db);
            }
        }
        bool stepped = false;
        for (int attempt = 0; attempt < 6 && !stepped; attempt++) {
            S.assign((size_t)nc * nc, 0.0);
            g.assign((size_t)nc, 0.0);
            // Camera-side Jacobian of one observation: six pose columns and,
            // when refined, the scale column.
            auto camJac = [&](const Lin& l, int a, double* j7) {
                for (int k = 0; k < 3; k++) {
                    j7[k] = l.Jr[a][k];
                    j7[3 + k] = -l.Jx[a][k];
                }
                j7[6] = l.Js[a];
            };
            std::vector<double> W;   // per observation of a point: 7x3 H_cp
            for (int p = 0; p < np; p++) {
                const int lo = start[(size_t)p], hi = start[(size_t)p + 1];
                double H[9] = {0}, b3[3] = {0};
                W.assign((size_t)(hi - lo) * 21, 0.0);
                for (int q = lo; q < hi; q++) {
                    const int i = order[(size_t)q];
                    const Lin& l = lin[(size_t)i];
                    if (l.w == 0) continue;
                    const int fc = col[(size_t)obs[(size_t)i].frame];
                    double* Wq = W.data() + (size_t)(q - lo) * 21;
                    for (int a = 0; a < 2; a++) {
                        double j7[7];
                        camJac(l, a, j7);
                        for (int x = 0; x < 3; x++) {
                            b3[x] += l.w * l.Jx[a][x] * l.r[a];
                            for (int y = 0; y < 3; y++) H[3 * x + y] += l.w * l.Jx[a][x] * l.Jx[a][y];
                            for (int k = 0; k < 7; k++) Wq[k * 3 + x] += l.w * j7[k] * l.Jx[a][x];
                        }
                        // The pose block's own normal equations.
                        for (int k = 0; k < 7; k++) {
                            const int ck = k < 6 ? (fc < 0 ? -1 : fc + k) : scale_col;
                            if (ck < 0) continue;
                            g[(size_t)ck] += l.w * j7[k] * l.r[a];
                            for (int m = 0; m < 7; m++) {
                                const int cm = m < 6 ? (fc < 0 ? -1 : fc + m) : scale_col;
                                if (cm < 0) continue;
                                S[(size_t)ck * nc + cm] += l.w * j7[k] * j7[m];
                            }
                        }
                    }
                }
                for (int x = 0; x < 3; x++) H[4 * x] = H[4 * x] * (1 + lambda) + 1e-12;
                bool inv_ok = false;
                const Mat3 Hi = inverse3({H[0], H[1], H[2], H[3], H[4], H[5], H[6], H[7], H[8]},
                                         &inv_ok);
                // A held point gives its poses their equations and takes no step.
                if (opt.held && (*opt.held)[(size_t)p]) inv_ok = false;
                for (int k = 0; k < 9; k++) Hpp[(size_t)p * 9 + k] = inv_ok ? Hi[(size_t)k] : 0.0;
                for (int k = 0; k < 3; k++) bp[(size_t)p * 3 + k] = b3[k];
                if (!inv_ok) continue;
                // S -= W_a Hpp^-1 W_b^T, g -= W_a Hpp^-1 b.
                for (int qa = lo; qa < hi; qa++) {
                    const int fa = col[(size_t)obs[(size_t)order[(size_t)qa]].frame];
                    const double* Wa = W.data() + (size_t)(qa - lo) * 21;
                    double WH[21];
                    for (int k = 0; k < 7; k++)
                        for (int x = 0; x < 3; x++)
                            WH[k * 3 + x] = Wa[k * 3] * Hi[(size_t)x] + Wa[k * 3 + 1] * Hi[3 + (size_t)x] +
                                            Wa[k * 3 + 2] * Hi[6 + (size_t)x];
                    for (int k = 0; k < 7; k++) {
                        const int ck = k < 6 ? (fa < 0 ? -1 : fa + k) : scale_col;
                        if (ck < 0) continue;
                        g[(size_t)ck] -= WH[k * 3] * b3[0] + WH[k * 3 + 1] * b3[1] + WH[k * 3 + 2] * b3[2];
                        for (int qb = lo; qb < hi; qb++) {
                            const int fb = col[(size_t)obs[(size_t)order[(size_t)qb]].frame];
                            const double* Wb = W.data() + (size_t)(qb - lo) * 21;
                            for (int m = 0; m < 7; m++) {
                                const int cm = m < 6 ? (fb < 0 ? -1 : fb + m) : scale_col;
                                if (cm < 0) continue;
                                S[(size_t)ck * nc + cm] -= WH[k * 3] * Wb[m * 3] +
                                                           WH[k * 3 + 1] * Wb[m * 3 + 1] +
                                                           WH[k * 3 + 2] * Wb[m * 3 + 2];
                            }
                        }
                    }
                }
            }
            for (const BundleRotationPrior& p : priors) {
                const PriorLin l = lineariseRotation(frames[(size_t)p.i], frames[(size_t)p.j], p);
                const int ci = col[(size_t)p.i], cj = col[(size_t)p.j];
                const double rv[3] = {l.r.x, l.r.y, l.r.z};
                for (int a = 0; a < 3; a++) {
                    // Row a of [Ji | Jj]: Jj is the identity over sigma.
                    for (int k = 0; k < 3; k++) {
                        if (ci >= 0) g[(size_t)ci + k] += l.Ji[(size_t)(3 * a + k)] * rv[a];
                        for (int m = 0; m < 3 && ci >= 0; m++)
                            S[(size_t)(ci + k) * nc + ci + m] +=
                                l.Ji[(size_t)(3 * a + k)] * l.Ji[(size_t)(3 * a + m)];
                        if (ci >= 0 && cj >= 0) {
                            S[(size_t)(ci + k) * nc + cj + a] += l.Ji[(size_t)(3 * a + k)] * l.is;
                            S[(size_t)(cj + a) * nc + ci + k] += l.Ji[(size_t)(3 * a + k)] * l.is;
                        }
                    }
                    if (cj >= 0) {
                        g[(size_t)cj + a] += l.is * rv[a];
                        S[(size_t)(cj + a) * nc + cj + a] += l.is * l.is;
                    }
                }
            }
            if (refine_focal) {
                const double is = 1.0 / opt.focal_prior_sigma;
                S[(size_t)scale_col * nc + scale_col] += is * is;
                g[(size_t)scale_col] += is * is * std::log(scale);
            }
            std::vector<double> A = S, dx = g;
            for (int k = 0; k < nc; k++) A[(size_t)k * nc + k] = A[(size_t)k * nc + k] * (1 + lambda) + 1e-9;
            if (!solveSpd(A, dx, nc)) {
                lambda *= 10;
                continue;
            }
            // Trial: poses step by -dx, points by back-substitution.
            std::vector<BundleFrame> tf = frames;
            for (int f = 0; f < nf; f++) {
                const int c = col[(size_t)f];
                if (c < 0) continue;
                const Vec3 dr{-dx[(size_t)c], -dx[(size_t)c + 1], -dx[(size_t)c + 2]};
                tf[(size_t)f].R = mul(so3Exp(dr), frames[(size_t)f].R);
                tf[(size_t)f].c = frames[(size_t)f].c +
                                  Vec3{-dx[(size_t)c + 3], -dx[(size_t)c + 4], -dx[(size_t)c + 5]};
            }
            const double ts = refine_focal ? scale * std::exp(-dx[(size_t)scale_col]) : scale;
            std::vector<Vec3> tp = points;
            for (int p = 0; p < np; p++) {
                const int lo = start[(size_t)p], hi = start[(size_t)p + 1];
                double rhs[3] = {bp[(size_t)p * 3], bp[(size_t)p * 3 + 1], bp[(size_t)p * 3 + 2]};
                for (int q = lo; q < hi; q++) {
                    const int i = order[(size_t)q];
                    const Lin& l = lin[(size_t)i];
                    if (l.w == 0) continue;
                    const int fc = col[(size_t)obs[(size_t)i].frame];
                    for (int a = 0; a < 2; a++) {
                        double j7[7];
                        camJac(l, a, j7);
                        double jd = 0;
                        for (int k = 0; k < 6 && fc >= 0; k++) jd += j7[k] * dx[(size_t)fc + k];
                        if (scale_col >= 0) jd += j7[6] * dx[(size_t)scale_col];
                        for (int x = 0; x < 3; x++) rhs[x] -= l.w * l.Jx[a][x] * jd;
                    }
                }
                const double* Hi = &Hpp[(size_t)p * 9];
                tp[(size_t)p] = points[(size_t)p] -
                                Vec3{Hi[0] * rhs[0] + Hi[1] * rhs[1] + Hi[2] * rhs[2],
                                     Hi[3] * rhs[0] + Hi[4] * rhs[1] + Hi[5] * rhs[2],
                                     Hi[6] * rhs[0] + Hi[7] * rhs[1] + Hi[8] * rhs[2]};
            }
            const double trial = totalCost(tf, tp, ts);
            if (trial < cost) {
                const bool done = cost - trial < 1e-5 * cost;
                frames.swap(tf);
                points.swap(tp);
                scale = ts;
                cost = trial;
                lambda = std::max(1e-7, lambda * 0.3);
                stepped = true;
                if (done) it = opt.max_iterations;
            } else {
                lambda *= 10;
            }
        }
        if (!stepped) break;
    }
    res.cost_after = cost;
    res.focal_scale = scale;
    res.ok = true;
    Lin l;
    for (int i = 0; i < no; i++) {
        const BundleObs& o = obs[(size_t)i];
        linearise(frames[(size_t)o.frame], points[(size_t)o.point], o, bearingOf(o, scale),
                  opt.huber, false, l);
        res.error[(size_t)i] = l.behind ? kBehind : (float)std::hypot(l.r[0], l.r[1]);
    }
    return res;
}

std::vector<float> refineFramePose(BundleFrame& frame, const std::vector<Vec3>& points,
                                   const std::vector<BundleObs>& obs, const Mat3& R_prior,
                                   double prior_sigma, double huber, int iterations) {
    Lin l;
    auto costOf = [&](const BundleFrame& f) {
        double c = 0;
        for (const BundleObs& o : obs) {
            linearise(f, points[(size_t)o.point], o, o.b, huber, false, l);
            c += l.cost;
        }
        if (prior_sigma > 0) {
            const Vec3 e = so3Log(mul(f.R, transpose(R_prior))) * (1.0 / prior_sigma);
            c += 0.5 * e.dot(e);
        }
        return c;
    };
    double cost = costOf(frame), lambda = 1e-4;
    for (int it = 0; it < iterations; it++) {
        double H[36] = {0}, g[6] = {0};
        for (const BundleObs& o : obs) {
            linearise(frame, points[(size_t)o.point], o, o.b, huber, true, l);
            if (l.w == 0) continue;
            for (int a = 0; a < 2; a++) {
                const double j[6] = {l.Jr[a][0], l.Jr[a][1], l.Jr[a][2],
                                     -l.Jx[a][0], -l.Jx[a][1], -l.Jx[a][2]};
                for (int k = 0; k < 6; k++) {
                    g[k] += l.w * j[k] * l.r[a];
                    for (int m = 0; m < 6; m++) H[k * 6 + m] += l.w * j[k] * j[m];
                }
            }
        }
        if (prior_sigma > 0) {
            const double is = 1.0 / prior_sigma;
            const Vec3 e = so3Log(mul(frame.R, transpose(R_prior))) * is;
            const double ev[3] = {e.x, e.y, e.z};
            for (int k = 0; k < 3; k++) {
                g[k] += is * ev[k];
                H[k * 6 + k] += is * is;
            }
        }
        bool stepped = false;
        for (int attempt = 0; attempt < 5 && !stepped; attempt++) {
            std::vector<double> A(H, H + 36), dx(g, g + 6);
            for (int k = 0; k < 6; k++) A[(size_t)k * 7] = A[(size_t)k * 7] * (1 + lambda) + 1e-12;
            if (!solveSpd(A, dx, 6)) {
                lambda *= 10;
                continue;
            }
            BundleFrame t = frame;
            t.R = mul(so3Exp(Vec3{-dx[0], -dx[1], -dx[2]}), frame.R);
            t.c = frame.c + Vec3{-dx[3], -dx[4], -dx[5]};
            const double trial = costOf(t);
            if (trial < cost) {
                const bool done = cost - trial < 1e-6 * cost;
                frame = t;
                cost = trial;
                lambda = std::max(1e-7, lambda * 0.3);
                stepped = true;
                if (done) it = iterations;
            } else {
                lambda *= 10;
            }
        }
        if (!stepped) break;
    }
    std::vector<float> err(obs.size(), kBehind);
    for (size_t i = 0; i < obs.size(); i++) {
        linearise(frame, points[(size_t)obs[i].point], obs[i], obs[i].b, huber, false, l);
        if (!l.behind) err[i] = (float)std::hypot(l.r[0], l.r[1]);
    }
    return err;
}

}  // namespace sfm::slam
