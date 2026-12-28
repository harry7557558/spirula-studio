// LocalBundle.cpp -- see LocalBundle.h.
//
// Residual of one observation: the direction d = R (X - c) - origin, as a
// unit vector, read on the two tangent axes of the observed bearing and
// divided by sigma. A pose steps as R <- Exp(dr) R, c <- c + dc.

#include "sfm/slam/LocalBundle.h"

#include "sfm/ba/CpuParallel.h"
#include "sfm/core/Pose.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace sfm::slam {

namespace {

constexpr float kBehind = 1e6f;

void tangentAxes(const Vec3& b, Vec3& u1, Vec3& u2) {
    const Vec3 a = std::fabs(b.x) < 0.7 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    u1 = b.cross(a).normalized();
    u2 = b.cross(u1);
}

// An observed bearing and the two axes its residual is read on.
struct Sight {
    Vec3 b, u1, u2;
    Sight() = default;
    explicit Sight(const Vec3& bearing) : b(bearing) { tangentAxes(b, u1, u2); }
};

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
    double w = 0;      // robust weight; 0 drops the observation
    double cost = 0;
    bool behind = false;
};

// `jac` false fills only the residual and the cost.
void linearise(const BundleFrame& f, const Vec3& X, const BundleObs& o, const Sight& s,
               double huber, bool jac, Lin& out) {
    const Vec3 d0 = mul(f.R, X - f.c);
    const Vec3 d = d0 - o.origin;
    const double n = d.norm();
    const Vec3 dh = n > 0 ? d * (1.0 / n) : Vec3{0, 0, 1};
    out.behind = !(n > 1e-12) || dh.dot(s.b) <= 0.05;
    if (out.behind) {
        out.w = 0;
        out.cost = huber * huber;
        out.r[0] = out.r[1] = kBehind;
        return;
    }
    const Vec3 &u1 = s.u1, &u2 = s.u2;
    const double is = 1.0 / o.sigma;
    out.r[0] = u1.dot(dh) * is;
    out.r[1] = u2.dot(dh) * is;
    const double e = std::hypot(out.r[0], out.r[1]);
    out.w = e <= huber ? 1.0 : huber / e;
    out.cost = e <= huber ? 0.5 * e * e : huber * (e - 0.5 * huber);
    if (!jac) return;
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

// A motion prior's miss, over its sigma, held to `kMotionHuber`: a knock on the
// camera is an acceleration the poses never show.
constexpr double kMotionHuber = 2.0;
Vec3 motionMiss(const std::vector<BundleFrame>& fr, const BundleMotionPrior& p) {
    const Vec3 &a = fr[(size_t)p.i].c, &b = fr[(size_t)p.j].c, &c = fr[(size_t)p.k].c;
    return ((c - b) * p.d1 - (b - a) * p.d2 - p.want) * (1.0 / p.sigma);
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

// One window's solve, its loops over the observations on the worker pool. Each
// sum is taken in the order one thread would, whatever the number of them, so
// the answer is the same to the bit.
class WindowSolve {
public:
    WindowSolve(std::vector<BundleFrame>& frames, std::vector<Vec3>& points,
                const std::vector<BundleObs>& obs, const std::vector<BundleRotationPrior>& priors,
                const LocalBundleOptions& opt);
    LocalBundleResult run();

private:
    // An observation's block between its camera columns and its point, and that
    // times the point's inverse. Row 6 is the focal's, filled when refined.
    struct Cross {
        double W[21], WH[21];
    };

    template <class F>
    void overPoints(F&& fn) {
        bacpu::Pool::get().run((int)cut_.size() - 1, workers_, [&](int t, int) {
            for (int p = cut_[(size_t)t]; p < cut_[(size_t)t + 1]; p++) fn(p);
        });
    }
    const BundleObs& obsAt(int q) const { return obs_[(size_t)order_[(size_t)q]]; }
    Sight sightOf(int i, double scale) const {
        const BundleObs& o = obs_[(size_t)i];
        return refine_ ? Sight(scaledBearing(*opt_.camera, o, scale)) : sight_[(size_t)i];
    }
    // The camera side of one residual: six pose columns, then the focal's.
    static void camJac(const Lin& l, int a, double* j7) {
        for (int k = 0; k < 3; k++) {
            j7[k] = l.Jr[a][k];
            j7[3 + k] = -l.Jx[a][k];
        }
        j7[6] = l.Js[a];
    }

    void lineariseAt(int i);
    void eliminate(int p, double lambda, bool fresh);
    void assemble();
    void poseRows(int f);
    void focalRow();
    void addPriors();
    Vec3 steppedPoint(int p, const std::vector<double>& dx) const;
    void costsOf(int p, const std::vector<BundleFrame>& fr, const Vec3& X, double scale);
    double totalCost(const std::vector<BundleFrame>& fr, double scale) const;

    std::vector<BundleFrame>& frames_;
    std::vector<Vec3>& points_;
    const std::vector<BundleObs>& obs_;
    const std::vector<BundleRotationPrior>& priors_;
    const LocalBundleOptions& opt_;
    const int nf_, np_, no_;
    const bool refine_;
    int nc_ = 0, scale_col_ = -1, workers_ = 1;
    double scale_ = 1.0;
    std::vector<int> col_, free_;            // per frame its first column or -1; the free frames
    std::vector<int> start_, order_;         // observations by point
    std::vector<std::vector<int>> of_free_;  // per free frame, its places in order_
    std::vector<int> cut_;                   // the points each task takes
    std::vector<Sight> sight_;
    std::vector<Lin> lin_;
    std::vector<double> cost_;               // per observation, of the last costsOf()
    std::unique_ptr<Cross[]> cross_;         // by place in order_
    std::vector<uint8_t> moves_;             // per point: it is eliminated, not held
    std::vector<double> Hinv_, bp_, S_, g_;  // S_ is filled on and below its diagonal
};

WindowSolve::WindowSolve(std::vector<BundleFrame>& frames, std::vector<Vec3>& points,
                         const std::vector<BundleObs>& obs,
                         const std::vector<BundleRotationPrior>& priors, const LocalBundleOptions& opt)
    : frames_(frames), points_(points), obs_(obs), priors_(priors), opt_(opt),
      nf_((int)frames.size()), np_((int)points.size()), no_((int)obs.size()),
      refine_(opt.refine_focal && opt.camera) {
    col_.assign((size_t)nf_, -1);
    for (int f = 0; f < nf_; f++)
        if (!frames_[(size_t)f].fixed) {
            col_[(size_t)f] = nc_;
            free_.push_back(f);
            nc_ += 6;
        }
    if (refine_) scale_col_ = nc_++;
    if (nc_ == 0 || np_ == 0 || no_ == 0) return;

    start_.assign((size_t)np_ + 1, 0);
    order_.resize((size_t)no_);
    for (const BundleObs& o : obs_) start_[(size_t)o.point + 1]++;
    for (int p = 0; p < np_; p++) start_[(size_t)p + 1] += start_[(size_t)p];
    std::vector<int> at(start_.begin(), start_.end() - 1);
    for (int i = 0; i < no_; i++) order_[(size_t)at[(size_t)obs_[(size_t)i].point]++] = i;
    of_free_.resize(free_.size());
    for (int q = 0; q < no_; q++)
        if (const int c = col_[(size_t)obsAt(q).frame]; c >= 0) of_free_[(size_t)c / 6].push_back(q);

    // Points in runs of about equal sightings; a small problem stays on this thread.
    const int width = bacpu::Pool::get().width();
    workers_ = opt_.threads > 0 ? std::min(opt_.threads, width) : width;
    const int tasks = bacpu::taskCount(no_, 128, workers_ > 1 ? 4 * workers_ : 1);
    if (tasks == 1) workers_ = 1;
    cut_.assign((size_t)tasks + 1, np_);
    cut_[0] = 0;
    for (int t = 1, p = 0; t < tasks; t++) {
        while (p < np_ && start_[(size_t)p] < (int)((int64_t)no_ * t / tasks)) p++;
        cut_[(size_t)t] = p;
    }

    lin_.resize((size_t)no_);
    cost_.resize((size_t)no_);
    cross_.reset(new Cross[(size_t)no_]);
    moves_.resize((size_t)np_);
    Hinv_.resize((size_t)np_ * 9);
    bp_.resize((size_t)np_ * 3);
    if (refine_) return;
    sight_.resize((size_t)no_);
    overPoints([&](int p) {
        for (int q = start_[(size_t)p]; q < start_[(size_t)p + 1]; q++)
            sight_[(size_t)order_[(size_t)q]] = Sight(obsAt(q).b);
    });
}

void WindowSolve::lineariseAt(int i) {
    const BundleObs& o = obs_[(size_t)i];
    Lin& l = lin_[(size_t)i];
    const Sight s = sightOf(i, scale_);
    linearise(frames_[(size_t)o.frame], points_[(size_t)o.point], o, s, opt_.huber, true, l);
    if (!refine_ || l.behind) return;
    // On fixed axes the residual is u . (dh - b), so only b moves.
    const double h = 1e-4, is = 1.0 / o.sigma;
    const Vec3 db = (scaledBearing(*opt_.camera, o, scale_ * std::exp(h)) - s.b) * (1.0 / h);
    l.Js[0] = -(s.u1 * is).dot(db);
    l.Js[1] = -(s.u2 * is).dot(db);
}

// The point's own equations inverted, and what its observations then take from
// the poses. `fresh`: the first try at this linearisation, which it also makes.
void WindowSolve::eliminate(int p, double lambda, bool fresh) {
    const int lo = start_[(size_t)p], hi = start_[(size_t)p + 1];
    double H[9] = {0}, b3[3] = {0};
    for (int q = lo; q < hi; q++) {
        const int i = order_[(size_t)q];
        if (fresh) lineariseAt(i);
        const Lin& l = lin_[(size_t)i];
        if (l.w == 0) continue;
        for (int a = 0; a < 2; a++)
            for (int x = 0; x < 3; x++) {
                b3[x] += l.w * l.Jx[a][x] * l.r[a];
                for (int y = 0; y < 3; y++) H[3 * x + y] += l.w * l.Jx[a][x] * l.Jx[a][y];
            }
        if (!fresh || (col_[(size_t)obs_[(size_t)i].frame] < 0 && !refine_)) continue;
        double* W = cross_[(size_t)q].W;
        std::fill_n(W, 21, 0.0);
        for (int a = 0; a < 2; a++) {
            double j7[7];
            camJac(l, a, j7);
            for (int k = 0; k < 7; k++)
                for (int x = 0; x < 3; x++) W[k * 3 + x] += l.w * j7[k] * l.Jx[a][x];
        }
    }
    for (int x = 0; x < 3; x++) H[4 * x] = H[4 * x] * (1 + lambda) + 1e-12;
    bool moves = false;
    const Mat3 Hi = inverse3({H[0], H[1], H[2], H[3], H[4], H[5], H[6], H[7], H[8]}, &moves);
    // A held point gives its poses their equations and takes no step.
    if (opt_.held && (*opt_.held)[(size_t)p]) moves = false;
    moves_[(size_t)p] = moves ? 1 : 0;
    for (int k = 0; k < 9; k++) Hinv_[(size_t)p * 9 + k] = moves ? Hi[(size_t)k] : 0.0;
    for (int k = 0; k < 3; k++) bp_[(size_t)p * 3 + k] = b3[k];
    if (!moves) return;
    for (int q = lo; q < hi; q++) {
        const int i = order_[(size_t)q];
        if (lin_[(size_t)i].w == 0 || (col_[(size_t)obs_[(size_t)i].frame] < 0 && !refine_)) continue;
        const double* W = cross_[(size_t)q].W;
        double* WH = cross_[(size_t)q].WH;
        for (int k = 0; k < 7; k++)
            for (int x = 0; x < 3; x++)
                WH[k * 3 + x] = W[k * 3] * Hi[(size_t)x] + W[k * 3 + 1] * Hi[3 + (size_t)x] +
                                W[k * 3 + 2] * Hi[6 + (size_t)x];
    }
}

// The reduced system, a task a frame's six rows, the longest first. Only up to
// the diagonal: solveSpd() reads no further.
void WindowSolve::assemble() {
    S_.assign((size_t)nc_ * nc_, 0.0);
    g_.assign((size_t)nc_, 0.0);
    const int nfree = (int)free_.size(), focal = refine_ ? 1 : 0;
    bacpu::Pool::get().run(nfree + focal, workers_, [&](int t, int) {
        if (t < focal) focalRow();
        else poseRows(nfree - 1 - (t - focal));
    });
    addPriors();
}

// S -= W_a Hpp^-1 W_b^T, g -= W_a Hpp^-1 b over the rows of free frame `f`,
// after that frame's own normal equations, point by point.
void WindowSolve::poseRows(int f) {
    const std::vector<int>& places = of_free_[(size_t)f];
    const int c = 6 * f;
    double* row[6];
    for (int k = 0; k < 6; k++) row[k] = &S_[(size_t)(c + k) * nc_];
    double g6[6] = {0};
    for (size_t first = 0, last = 0; first < places.size(); first = last) {
        const int p = obsAt(places[first]).point;
        for (; last < places.size() && obsAt(places[last]).point == p; last++) {
            const Lin& l = lin_[(size_t)order_[(size_t)places[last]]];
            if (l.w == 0) continue;
            for (int a = 0; a < 2; a++) {
                double j7[7];
                camJac(l, a, j7);
                for (int k = 0; k < 6; k++) {
                    g6[k] += l.w * j7[k] * l.r[a];
                    for (int m = 0; m < 6; m++) row[k][c + m] += l.w * j7[k] * j7[m];
                }
            }
        }
        if (!moves_[(size_t)p]) continue;
        const double* b3 = &bp_[(size_t)p * 3];
        for (size_t n = first; n < last; n++) {
            if (lin_[(size_t)order_[(size_t)places[n]]].w == 0) continue;
            const double* WH = cross_[(size_t)places[n]].WH;
            for (int k = 0; k < 6; k++)
                g6[k] -= WH[k * 3] * b3[0] + WH[k * 3 + 1] * b3[1] + WH[k * 3 + 2] * b3[2];
            for (int q = start_[(size_t)p]; q < start_[(size_t)p + 1]; q++) {
                const int cb = col_[(size_t)obsAt(q).frame];
                if (cb < 0 || cb > c || lin_[(size_t)order_[(size_t)q]].w == 0) continue;
                const double* Wb = cross_[(size_t)q].W;
                for (int k = 0; k < 6; k++) {
                    const double h0 = WH[k * 3], h1 = WH[k * 3 + 1], h2 = WH[k * 3 + 2];
                    for (int m = 0; m < 6; m++)
                        row[k][cb + m] -= h0 * Wb[m * 3] + h1 * Wb[m * 3 + 1] + h2 * Wb[m * 3 + 2];
                }
            }
        }
    }
    std::copy_n(g6, 6, &g_[(size_t)c]);
}

// The same for the focal, the last row: every frame's observations speak of it.
void WindowSolve::focalRow() {
    double* row = &S_[(size_t)scale_col_ * nc_];
    double g = 0;
    for (int p = 0; p < np_; p++) {
        const int lo = start_[(size_t)p], hi = start_[(size_t)p + 1];
        for (int q = lo; q < hi; q++) {
            const Lin& l = lin_[(size_t)order_[(size_t)q]];
            if (l.w == 0) continue;
            const int c = col_[(size_t)obsAt(q).frame];
            for (int a = 0; a < 2; a++) {
                double j7[7];
                camJac(l, a, j7);
                g += l.w * j7[6] * l.r[a];
                for (int m = 0; m < 6 && c >= 0; m++) row[c + m] += l.w * j7[6] * j7[m];
                row[scale_col_] += l.w * j7[6] * j7[6];
            }
        }
        if (!moves_[(size_t)p]) continue;
        const double* b3 = &bp_[(size_t)p * 3];
        for (int qa = lo; qa < hi; qa++) {
            if (lin_[(size_t)order_[(size_t)qa]].w == 0) continue;
            const double* h = cross_[(size_t)qa].WH + 18;
            g -= h[0] * b3[0] + h[1] * b3[1] + h[2] * b3[2];
            for (int qb = lo; qb < hi; qb++) {
                if (lin_[(size_t)order_[(size_t)qb]].w == 0) continue;
                const int c = col_[(size_t)obsAt(qb).frame];
                const double* Wb = cross_[(size_t)qb].W;
                for (int m = 0; m < 6 && c >= 0; m++)
                    row[c + m] -= h[0] * Wb[m * 3] + h[1] * Wb[m * 3 + 1] + h[2] * Wb[m * 3 + 2];
                row[scale_col_] -= h[0] * Wb[18] + h[1] * Wb[19] + h[2] * Wb[20];
            }
        }
    }
    g_[(size_t)scale_col_] = g;
}

void WindowSolve::addPriors() {
    const int nc = nc_;
    for (const BundleRotationPrior& p : priors_) {
        const PriorLin l = lineariseRotation(frames_[(size_t)p.i], frames_[(size_t)p.j], p);
        const int ci = col_[(size_t)p.i], cj = col_[(size_t)p.j];
        const double rv[3] = {l.r.x, l.r.y, l.r.z};
        for (int a = 0; a < 3; a++) {
            // Row a of [Ji | Jj]: Jj is the identity over sigma.
            for (int k = 0; k < 3; k++) {
                if (ci >= 0) g_[(size_t)ci + k] += l.Ji[(size_t)(3 * a + k)] * rv[a];
                for (int m = 0; m < 3 && ci >= 0; m++)
                    S_[(size_t)(ci + k) * nc + ci + m] +=
                        l.Ji[(size_t)(3 * a + k)] * l.Ji[(size_t)(3 * a + m)];
                if (ci >= 0 && cj >= 0) {
                    S_[(size_t)(ci + k) * nc + cj + a] += l.Ji[(size_t)(3 * a + k)] * l.is;
                    S_[(size_t)(cj + a) * nc + ci + k] += l.Ji[(size_t)(3 * a + k)] * l.is;
                }
            }
            if (cj >= 0) {
                g_[(size_t)cj + a] += l.is * rv[a];
                S_[(size_t)(cj + a) * nc + cj + a] += l.is * l.is;
            }
        }
    }
    if (opt_.motion)
        for (const BundleMotionPrior& p : *opt_.motion) {
            const Vec3 r = motionMiss(frames_, p);
            const double e = r.norm(), w = e <= kMotionHuber ? 1.0 : kMotionHuber / e, is = 1.0 / p.sigma;
            const int col[3] = {col_[(size_t)p.i], col_[(size_t)p.j], col_[(size_t)p.k]};
            const double j[3] = {p.d2 * is, -(p.d1 + p.d2) * is, p.d1 * is}, rv[3] = {r.x, r.y, r.z};
            for (int a = 0; a < 3; a++)
                for (int x = 0; x < 3 && col[a] >= 0; x++) {
                    g_[(size_t)col[a] + 3 + x] += w * j[a] * rv[x];
                    for (int b = 0; b < 3; b++)
                        if (col[b] >= 0) S_[(size_t)(col[a] + 3 + x) * nc + col[b] + 3 + x] += w * j[a] * j[b];
                }
        }
    if (refine_) {
        const double is = 1.0 / opt_.focal_prior_sigma;
        S_[(size_t)scale_col_ * nc + scale_col_] += is * is;
        g_[(size_t)scale_col_] += is * is * std::log(scale_);
    }
}

// Back-substitution: where the point goes when the cameras step by -dx.
Vec3 WindowSolve::steppedPoint(int p, const std::vector<double>& dx) const {
    double rhs[3] = {bp_[(size_t)p * 3], bp_[(size_t)p * 3 + 1], bp_[(size_t)p * 3 + 2]};
    for (int q = start_[(size_t)p]; q < start_[(size_t)p + 1]; q++) {
        const Lin& l = lin_[(size_t)order_[(size_t)q]];
        const int c = col_[(size_t)obsAt(q).frame];
        if (l.w == 0 || (c < 0 && !refine_)) continue;
        for (int a = 0; a < 2; a++) {
            double j7[7];
            camJac(l, a, j7);
            double jd = 0;
            for (int k = 0; k < 6 && c >= 0; k++) jd += j7[k] * dx[(size_t)c + k];
            if (refine_) jd += j7[6] * dx[(size_t)scale_col_];
            for (int x = 0; x < 3; x++) rhs[x] -= l.w * l.Jx[a][x] * jd;
        }
    }
    const double* Hi = &Hinv_[(size_t)p * 9];
    return points_[(size_t)p] - Vec3{Hi[0] * rhs[0] + Hi[1] * rhs[1] + Hi[2] * rhs[2],
                                     Hi[3] * rhs[0] + Hi[4] * rhs[1] + Hi[5] * rhs[2],
                                     Hi[6] * rhs[0] + Hi[7] * rhs[1] + Hi[8] * rhs[2]};
}

void WindowSolve::costsOf(int p, const std::vector<BundleFrame>& fr, const Vec3& X, double scale) {
    Lin l;
    for (int q = start_[(size_t)p]; q < start_[(size_t)p + 1]; q++) {
        const int i = order_[(size_t)q];
        const BundleObs& o = obs_[(size_t)i];
        linearise(fr[(size_t)o.frame], X, o, sightOf(i, scale), opt_.huber, false, l);
        cost_[(size_t)i] = l.cost;
    }
}

double WindowSolve::totalCost(const std::vector<BundleFrame>& fr, double scale) const {
    double c = 0;
    for (double e : cost_) c += e;
    for (const BundleRotationPrior& p : priors_) {
        const Vec3 r = lineariseRotation(fr[(size_t)p.i], fr[(size_t)p.j], p).r;
        c += 0.5 * r.dot(r);
    }
    if (opt_.motion)
        for (const BundleMotionPrior& p : *opt_.motion) {
            const double e = motionMiss(fr, p).norm();
            c += e <= kMotionHuber ? 0.5 * e * e : kMotionHuber * (e - 0.5 * kMotionHuber);
        }
    if (refine_) {
        const double z = std::log(scale) / opt_.focal_prior_sigma;
        c += 0.5 * z * z;
    }
    return c;
}

LocalBundleResult WindowSolve::run() {
    LocalBundleResult res;
    res.error.assign((size_t)no_, kBehind);
    if (nc_ == 0 || np_ == 0 || no_ == 0) return res;
    overPoints([&](int p) { costsOf(p, frames_, points_[(size_t)p], scale_); });
    double cost = totalCost(frames_, scale_);
    res.cost_before = cost;
    double lambda = 1e-4;
    std::vector<Vec3> tp((size_t)np_);
    for (int it = 0; it < opt_.max_iterations; it++) {
        res.iterations = it + 1;
        bool stepped = false;
        for (int attempt = 0; attempt < 6 && !stepped; attempt++) {
            overPoints([&](int p) { eliminate(p, lambda, attempt == 0); });
            assemble();
            std::vector<double> dx = g_;
            for (int k = 0; k < nc_; k++)
                S_[(size_t)k * nc_ + k] = S_[(size_t)k * nc_ + k] * (1 + lambda) + 1e-9;
            if (!solveSpd(S_, dx, nc_)) {
                lambda *= 10;
                continue;
            }
            // Trial: poses step by -dx, points by back-substitution.
            std::vector<BundleFrame> tf = frames_;
            for (int f : free_) {
                const double* d = &dx[(size_t)col_[(size_t)f]];
                const BundleFrame& from = frames_[(size_t)f];
                tf[(size_t)f].R = mul(so3Exp(Vec3{-d[0], -d[1], -d[2]}), from.R);
                tf[(size_t)f].c = from.c + Vec3{-d[3], -d[4], -d[5]};
            }
            const double ts = refine_ ? scale_ * std::exp(-dx[(size_t)scale_col_]) : scale_;
            overPoints([&](int p) {
                tp[(size_t)p] = steppedPoint(p, dx);
                costsOf(p, tf, tp[(size_t)p], ts);
            });
            const double trial = totalCost(tf, ts);
            if (trial < cost) {
                const bool done = cost - trial < 1e-5 * cost;
                frames_.swap(tf);
                points_.swap(tp);
                scale_ = ts;
                cost = trial;
                lambda = std::max(1e-7, lambda * 0.3);
                stepped = true;
                if (done) it = opt_.max_iterations;
            } else {
                lambda *= 10;
            }
        }
        if (!stepped) break;
    }
    res.cost_after = cost;
    res.focal_scale = scale_;
    res.ok = true;
    overPoints([&](int p) {
        Lin l;
        for (int q = start_[(size_t)p]; q < start_[(size_t)p + 1]; q++) {
            const int i = order_[(size_t)q];
            const BundleObs& o = obs_[(size_t)i];
            linearise(frames_[(size_t)o.frame], points_[(size_t)p], o, sightOf(i, scale_), opt_.huber,
                      false, l);
            res.error[(size_t)i] = l.behind ? kBehind : (float)std::hypot(l.r[0], l.r[1]);
        }
    });
    return res;
}

}  // namespace

LocalBundleResult solveLocalBundle(std::vector<BundleFrame>& frames, std::vector<Vec3>& points,
                              const std::vector<BundleObs>& obs,
                              const std::vector<BundleRotationPrior>& priors,
                              const LocalBundleOptions& opt) {
    return WindowSolve(frames, points, obs, priors, opt).run();
}

void refineFramePose(BundleFrame& frame, const std::vector<Vec3>& points,
                     const std::vector<BundleObs>& obs, const Mat3& R_prior, double prior_sigma,
                     double huber, int iterations) {
    std::vector<Sight> sights;
    sights.reserve(obs.size());
    for (const BundleObs& o : obs) sights.emplace_back(o.b);
    // The cost at a pose and the equations of a step from it, in one pass: most
    // trials are taken, and the next step then has its equations already.
    struct Equations {
        double cost = 0, H[36] = {0}, g[6] = {0};   // H on and below the diagonal
    };
    auto equationsAt = [&](const BundleFrame& f) {
        Equations e;
        Lin l;
        for (size_t i = 0; i < obs.size(); i++) {
            linearise(f, points[(size_t)obs[i].point], obs[i], sights[i], huber, true, l);
            e.cost += l.cost;
            if (l.w == 0) continue;
            for (int a = 0; a < 2; a++) {
                const double j[6] = {l.Jr[a][0], l.Jr[a][1], l.Jr[a][2],
                                     -l.Jx[a][0], -l.Jx[a][1], -l.Jx[a][2]};
                for (int k = 0; k < 6; k++) {
                    e.g[k] += l.w * j[k] * l.r[a];
                    for (int m = 0; m <= k; m++) e.H[k * 6 + m] += l.w * j[k] * j[m];
                }
            }
        }
        if (prior_sigma > 0) {
            const double is = 1.0 / prior_sigma;
            const Vec3 r = so3Log(mul(f.R, transpose(R_prior))) * is;
            const double rv[3] = {r.x, r.y, r.z};
            e.cost += 0.5 * r.dot(r);
            for (int k = 0; k < 3; k++) {
                e.g[k] += is * rv[k];
                e.H[k * 6 + k] += is * is;
            }
        }
        return e;
    };
    Equations at = equationsAt(frame);
    double lambda = 1e-4;
    for (int it = 0; it < iterations; it++) {
        bool stepped = false;
        for (int attempt = 0; attempt < 5 && !stepped; attempt++) {
            std::vector<double> A(at.H, at.H + 36), dx(at.g, at.g + 6);
            for (int k = 0; k < 6; k++) A[(size_t)k * 7] = A[(size_t)k * 7] * (1 + lambda) + 1e-12;
            if (!solveSpd(A, dx, 6)) {
                lambda *= 10;
                continue;
            }
            BundleFrame t = frame;
            t.R = mul(so3Exp(Vec3{-dx[0], -dx[1], -dx[2]}), frame.R);
            t.c = frame.c + Vec3{-dx[3], -dx[4], -dx[5]};
            const Equations trial = equationsAt(t);
            if (trial.cost < at.cost) {
                const bool done = at.cost - trial.cost < 1e-6 * at.cost;
                frame = t;
                at = trial;
                lambda = std::max(1e-7, lambda * 0.3);
                stepped = true;
                if (done) it = iterations;
            } else {
                lambda *= 10;
            }
        }
        if (!stepped) break;
    }
}

}  // namespace sfm::slam
