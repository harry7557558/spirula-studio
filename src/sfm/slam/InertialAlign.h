// A tracked chunk in metres with +Z up, from the accelerometer.
//
// Up is the consensus of every frame's gravity vote. The scale is the
// velocity-free triple constraint of sfm/map/ImuScale.h, with one difference:
// a camera-only track's unit grows (0.2 % a second, fiftyfold in half an
// hour), so the inverse scale is a piecewise-linear function of time, its
// knots tied as shares of themselves, and the chunk is re-integrated step by
// step at the scale of its moment. Its tilt is re-read the same way, slower,
// so a long path does not climb; and a lift ride the view cannot see is read
// off the accelerometer. docs/notes/slam-pass.md.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "sfm/core/Geodetic.h"
#include "sfm/core/SensorTimeline.h"
#include "sfm/map/ImuScale.h"
#include "sfm/slam/Trajectory.h"

namespace sfm::slam {

struct InertialAlignOptions {
    double frame_spacing = 0.18;   // seconds between the frames a triple spans
    double knot_spacing = 8.0;     // seconds between scale knots
    double tilt_spacing = 20.0;    // seconds between the knots gravity is re-read at
    // A lift ride: the view still this long, and the accelerometer's height
    // over it at least this much. Standing still adds up to centimetres.
    double lift_min_seconds = 3.0, lift_min_height = 1.5;
    double drift_rate = 0.006;     // relative scale change per second the ties are stated in
    // Relative; a fit looser than this is not called metres. What is called
    // metres is held to 0.4 % drift downstream: a 24 Hz accelerometer's 5-7 %
    // fit, which moved by a fifth with the lens model, is not that.
    double max_sigma = 0.03;
    // GPS, where the accelerometer gave no scale: its knots this far apart at
    // least, and the fixes spread over this many metres and sigmas at least.
    double gps_knot_spacing = 8.0;
    double gps_min_span = 30.0, gps_min_span_sigmas = 15.0;
    double gps_max_sigma = 0.03;
};

struct InertialAlignResult {
    bool upright = false, metric = false;
    Vec3 up{0, 0, 1};              // in the chunk's frame before alignment
    double up_spread_deg = 0;
    double scale = 0;              // metres per unit, one number for the chunk
    double scale_sigma = 0;        // relative
    double scale_lo = 0, scale_hi = 0;   // the range the knots took
    double g_norm = 0, g_angle_deg = 0;  // gravity refitted free, as the check
    int triples = 0;
    bool flipped = false;          // the IMU rotation's sign was the other one
    double tilt_max_deg = 0;       // the most the chunk leaned from its own up
    std::vector<double> scale_knots;   // metres per unit along the chunk, when metric
    int lifts = 0;                 // rides the view did not see
    double lift_height = 0;        // metres they added, signed
    bool gps = false;              // the metres are the GPS's: the accelerometer gave none
    double gps_rms = 0;            // metres, level, of the fixes from the fitted path
    double gps_span = 0;           // metres the fixes spread over
};

// Rewrites frames [first, last] of `tr` and `points`. `X` is rig <- IMU and may
// have its sign flipped (rotation pairs alone leave it open). `time_offset` is
// added to video time to reach the IMU clock.
inline InertialAlignResult inertialAlign(Trajectory& tr, size_t first, size_t last, int chunk,
                                         std::vector<Vec3>& points, const SensorTimeline& tl,
                                         Mat3& X, double gyro_sign, double time_offset,
                                         const InertialAlignOptions& opt = {}) {
    InertialAlignResult res;
    if (!tl.hasUp()) return res;
    std::vector<size_t> slots;
    std::vector<SensorFrame> frames;
    for (size_t s = first; s <= last && s < tr.frames.size(); s++) {
        const TrackedFrame& f = tr.frames[s];
        if (f.chunk != chunk || f.status != FrameStatus::Tracked) continue;
        if (!frames.empty() && f.t + time_offset - frames.back().t < opt.frame_spacing) continue;
        SensorFrame sf;
        sf.image_id = (uint32_t)frames.size();
        sf.t = f.t + time_offset;
        sf.R = f.R;
        sf.c = f.c;
        sf.up = tl.upAt(sf.t);
        frames.push_back(sf);
        slots.push_back(s);
    }
    if (frames.size() < 8) return res;

    auto fitUp = [&]() {
        std::vector<Vec3> votes;
        for (const SensorFrame& f : frames)
            if (f.up.ok) votes.push_back(mul(transpose(f.R), mul(X, f.up.up)));
        return consensusUp(votes);
    };
    UpConsensus up = fitUp();
    if (!up.ok || up.spread_deg > 12.0) return res;

    std::vector<ImuPair> pairs;
    if (tl.canPreintegrate())
        for (size_t k = 1; k < frames.size(); k++) {
            if (frames[k].t - frames[k - 1].t > 3.5 * opt.frame_spacing) continue;
            ImuPair pm;
            pm.j = (int)k - 1;
            pm.k = (int)k;
            pm.P = tl.preintegrate(frames[k - 1].t, frames[k].t, {0, 0, 0}, {0, 0, 0}, gyro_sign);
            pm.has_preint = pm.P.ok();
            if (pm.has_preint) pairs.push_back(pm);
        }
    const std::vector<ImuTriple> triples = imuTriples(pairs);
    res.triples = (int)triples.size();
    ImuScaleFit fit;
    auto fitScale = [&]() {
        ImuGroupView gv;
        gv.frames = &frames;
        gv.pairs = &pairs;
        gv.triples = &triples;
        gv.X = X;
        gv.noise = tl.noise.accel;
        fit = solveImuScale({gv}, up.up);
    };
    if (triples.size() >= 20) {
        fitScale();
        // Gravity pointing up means the votes were read through -X.
        if (fit.g_angle_deg > 90.0) {
            for (double& v : X) v = -v;
            res.flipped = true;
            up = fitUp();
            fitScale();
        }
    }
    res.up = up.up;
    res.up_spread_deg = up.spread_deg;
    res.upright = true;
    res.g_norm = fit.g_norm;
    res.g_angle_deg = fit.g_angle_deg;
    res.scale = fit.s;
    res.scale_sigma = fit.s > 0 ? fit.sigma / fit.s : 0;
    const bool scale_ok = triples.size() >= 20 && fit.s > 0 && fit.sigma < opt.max_sigma * fit.s &&
                          fit.g_angle_deg < 20.0 && std::fabs(fit.g_norm - 9.81) < 2.5;

    // ---- the scale and the tilt as functions of time ----------------------
    const double t0 = frames.front().t, t1 = frames.back().t;
    const int knots = std::max(2, (int)std::ceil((t1 - t0) / opt.knot_spacing) + 1);
    const double step = (t1 - t0) / (knots - 1);
    std::vector<double> kv((size_t)knots, 1.0);
    const int tknots = std::max(2, (int)std::ceil((t1 - t0) / opt.tilt_spacing) + 1);
    const double tstep = (t1 - t0) / (tknots - 1);
    // Rotation vectors in the chunk's frame: exp(tilt) turns its up at that
    // moment onto the consensus.
    std::vector<Vec3> tilt((size_t)tknots, Vec3{0, 0, 0});
    auto lerp = [](double t, double from, double spacing, int count, int& a, double& u) {
        u = std::min((double)count - 1.000001, std::max(0.0, (t - from) / spacing));
        a = (int)u;
        u -= a;
    };
    // Both take a time on the IMU's clock.
    auto scaleAt = [&](double t) {
        int a;
        double u;
        lerp(t, t0, step, knots, a, u);
        return 1.0 / (kv[(size_t)a] * (1 - u) + kv[(size_t)a + 1] * u);
    };
    auto tiltAt = [&](double t) {
        int a;
        double u;
        lerp(t, t0, tstep, tknots, a, u);
        return so3Exp(tilt[(size_t)a] * (1 - u) + tilt[(size_t)a + 1] * u);
    };

    // Unknowns: 1/s at each knot, then the accelerometer bias in m/s^2. False
    // when the knots do not come out as a scale that drifts.
    auto solveScale = [&]() {
        const int n = knots + 3;
        std::vector<ImuTripleTerms> terms;
        std::vector<double> at;
        std::vector<Vec3> preds;
        for (const ImuTriple& t : triples) {
            terms.push_back(imuTripleTerms(frames, pairs, t, X, fit.bg, {0, 0, 0}, {0, 0, 0}));
            at.push_back(frames[(size_t)t.k].t);
            preds.push_back(terms.back().Q +
                            mul(transpose(tiltAt(at.back())), up.up) * (terms.back().Gs * -9.81));
        }
        // Where each knot stands on its own triples: a camera-only unit grows
        // 0.2 % a second, fifty-fold over half an hour, so "near the chunk's
        // one scale" means nothing, and every tie below is relative to this.
        std::vector<double> ref((size_t)knots, 0.0);
        for (int a = 0; a < knots; a++) {
            double num = 0, den = 0;
            for (size_t i = 0; i < terms.size(); i++) {
                if (std::fabs(at[i] - (t0 + a * step)) > 1.5 * step) continue;
                num += preds[i].dot(terms[i].L);
                den += preds[i].dot(preds[i]);
            }
            if (den > 0 && num > 0) ref[(size_t)a] = num / den;
        }
        for (int pass = 0; pass < 2; pass++)
            for (int a = pass ? knots - 2 : 1; a >= 0 && a < knots; a += pass ? -1 : 1)
                if (!(ref[(size_t)a] > 0)) ref[(size_t)a] = ref[(size_t)(a + (pass ? 1 : -1))];
        for (double r : ref)
            if (!(r > 0)) return false;
        auto refAt = [&](double t) {
            int a;
            double u;
            lerp(t, t0, step, knots, a, u);
            return ref[(size_t)a] * (1 - u) + ref[(size_t)a + 1] * u;
        };
        std::vector<double> w(triples.size(), 1.0), x;
        const double res_scale = std::max(fit.res_scale, 1e-12);
        for (int round = 0; round < 6; round++) {
            std::vector<double> N((size_t)n * n, 0.0), rhs((size_t)n, 0.0);
            auto addRow = [&](const std::vector<std::pair<int, double>>& row, double b, double wi) {
                for (const auto& a : row) {
                    rhs[(size_t)a.first] += wi * a.second * b;
                    for (const auto& c : row) N[(size_t)a.first * n + c.first] += wi * a.second * c.second;
                }
            };
            for (size_t i = 0; i < terms.size(); i++) {
                const ImuTripleTerms& T = terms[i];
                int a;
                double u;
                lerp(at[i], t0, step, knots, a, u);
                const double k_here = refAt(at[i]);
                for (int r = 0; r < 3; r++) {
                    std::vector<std::pair<int, double>> row{{a, (&preds[i].x)[r] * (1 - u)},
                                                            {a + 1, (&preds[i].x)[r] * u}};
                    for (int c = 0; c < 3; c++)
                        row.push_back({knots + c, T.Ja[(size_t)(3 * r + c)] * k_here});
                    addRow(row, (&T.L.x)[r], w[i]);
                }
            }
            // Ties, as shares of where the knots stand: the drift is steady, so
            // it is its *change* that is held tightly, and the bias near zero
            // (0.2 m/s^2). Held by first differences alone the knots lagged it.
            for (int a = 0; a + 1 < knots; a++) {
                const double here = 0.5 * (ref[(size_t)a] + ref[(size_t)a + 1]);
                const double tie = 4.0 * opt.drift_rate * step * here;
                addRow({{a, 1.0}, {a + 1, -1.0}}, 0.0, res_scale * res_scale / (tie * tie));
                if (a == 0) continue;
                const double bend = opt.drift_rate * step * ref[(size_t)a];
                addRow({{a - 1, 1.0}, {a, -2.0}, {a + 1, 1.0}}, 0.0,
                       res_scale * res_scale / (bend * bend));
            }
            for (int c = 0; c < 3; c++) addRow({{knots + c, 1.0}}, 0.0, res_scale * res_scale / 0.04);
            x = solveNormalPinv(N, rhs, n);
            std::vector<double> rr(terms.size());
            for (size_t i = 0; i < terms.size(); i++) {
                const ImuTripleTerms& T = terms[i];
                int a;
                double u;
                lerp(at[i], t0, step, knots, a, u);
                const double k = x[(size_t)a] * (1 - u) + x[(size_t)a + 1] * u;
                const Vec3 pred = preds[i] * k +
                                  mul(T.Ja, Vec3{x[(size_t)knots], x[(size_t)knots + 1],
                                                 x[(size_t)knots + 2]}) * refAt(at[i]);
                rr[i] = (T.L - pred).norm();
            }
            std::vector<double> sorted = rr;
            const double med = std::max(extrinsic_detail::medianOf(sorted), 1e-12);
            for (size_t i = 0; i < rr.size(); i++) w[i] = rr[i] <= 1.345 * med ? 1.0 : 1.345 * med / rr[i];
            for (int a = 0; a < knots; a++)
                if (x[(size_t)a] > 0) ref[(size_t)a] = x[(size_t)a];
        }
        // Positive, and no knot more than half as large again as its neighbour.
        for (int a = 0; a < knots; a++) {
            if (!(x[(size_t)a] > 0)) return false;
            if (a + 1 < knots && (x[(size_t)a + 1] > 1.5 * x[(size_t)a] || x[(size_t)a] > 1.5 * x[(size_t)a + 1]))
                return false;
        }
        kv.assign(x.begin(), x.begin() + knots);
        return true;
    };

    // Gravity re-read around each tilt knot: the mean specific force there,
    // less what the track itself says the camera accelerated by (in metres).
    auto solveTilt = [&](bool metric) {
        std::vector<char> read((size_t)tknots, 0);
        for (int k = 0; k < tknots; k++) {
            const double tk = t0 + k * tstep;
            Vec3 sum{0, 0, 0};
            int n = 0, first = -1, last = -1;
            for (size_t i = 0; i < frames.size(); i++) {
                if (std::fabs(frames[i].t - tk) > tstep || !frames[i].up.ok) continue;
                sum = sum + mul(transpose(frames[i].R), mul(X, frames[i].up.up));
                n++;
                if (first < 0) first = (int)i;
                last = (int)i;
            }
            if (n < 20) continue;
            Vec3 f = sum * (9.81 / n);
            const int reach = 3;
            if (metric && last - first > 4 * reach) {
                auto velocity = [&](int a, int b) {
                    return (frames[(size_t)b].c - frames[(size_t)a].c) *
                           (scaleAt(0.5 * (frames[(size_t)a].t + frames[(size_t)b].t)) /
                            std::max(1e-6, frames[(size_t)b].t - frames[(size_t)a].t));
                };
                const Vec3 dv = velocity(last - reach, last) - velocity(first, first + reach);
                f = f - dv * (1.0 / std::max(1e-6, frames[(size_t)last].t - frames[(size_t)first].t));
            }
            const Vec3 u = f.normalized(), axis = u.cross(up.up);
            const double sn = axis.norm(), angle = std::atan2(sn, u.dot(up.up));
            // Past ten degrees it is not drift: the knot takes its neighbour's.
            if (angle > 10.0 * M_PI / 180.0) continue;
            tilt[(size_t)k] = sn < 1e-12 ? Vec3{0, 0, 0} : axis * (angle / sn);
            read[(size_t)k] = 1;
        }
        for (int k = 0; k < tknots; k++) {
            if (read[(size_t)k]) continue;
            for (int d = 1; d < tknots && !read[(size_t)k]; d++)
                for (int j : {k - d, k + d})
                    if (j >= 0 && j < tknots && read[(size_t)j] && !read[(size_t)k]) {
                        tilt[(size_t)k] = tilt[(size_t)j];
                        read[(size_t)k] = 2;
                    }
        }
    };
    if (scale_ok && solveScale()) {
        solveTilt(true);
        res.metric = solveScale();
        if (res.metric) solveTilt(true);
    }

    // ---- GPS, where the accelerometer gave no scale --------------------------
    // The level path, its scale drifting by knots, turned onto the fixes:
    // linear in (s cos, s sin) per knot. Level only: altitude is GPS's worst.
    const Vec3 zu = res.up.normalized();
    Vec3 xu = (std::fabs(zu.x) < 0.8 ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
    xu = (xu - zu * xu.dot(zu)).normalized();
    const Vec3 yu = zu.cross(xu);
    const Mat3 A_up = {xu.x, xu.y, xu.z, yu.x, yu.y, yu.z, zu.x, zu.y, zu.z};
    auto solveGps = [&]() -> bool {
        std::vector<Geodetic> geo;
        std::vector<double> gt;
        for (const TelemetryGps& g : tl.gpsFixes()) {
            const double tv = g.t + time_offset;   // onto the clock `frames` is on
            if (tv < t0 - 2.0 || tv > t1 + 2.0) continue;
            geo.push_back({g.lat, g.lon, g.alt});
            gt.push_back(tv);
        }
        if (geo.size() < 20) return false;
        const std::vector<Vec3> enu = enuFromGeodetic(geo, meanGeodetic(geo));
        double span = 0;
        for (size_t i = 0; i < enu.size(); i += std::max<size_t>(1, enu.size() / 200))
            for (size_t j = i + 1; j < enu.size(); j += std::max<size_t>(1, enu.size() / 200))
                span = std::max(span, std::hypot(enu[i].x - enu[j].x, enu[i].y - enu[j].y));
        auto fixAt = [&](double t, double& x, double& y) {
            auto it = std::lower_bound(gt.begin(), gt.end(), t);
            if (it == gt.begin() || it == gt.end()) return false;
            const size_t b = (size_t)(it - gt.begin()), a = b - 1;
            if (gt[b] - gt[a] > 5.0) return false;
            const double u = (t - gt[a]) / (gt[b] - gt[a]);
            x = enu[a].x + (enu[b].x - enu[a].x) * u;
            y = enu[a].y + (enu[b].y - enu[a].y) * u;
            return true;
        };
        // Knots of the scale for this fit, and each frame's place as their sum.
        const int K = std::max(2, (int)std::ceil((t1 - t0) / std::max(opt.gps_knot_spacing,
                                                                     (t1 - t0) / 60.0)) + 1);
        const double gstep = (t1 - t0) / (K - 1);
        std::vector<std::vector<double>> P(frames.size(), std::vector<double>(2 * (size_t)K, 0.0));
        for (size_t i = 1; i < frames.size(); i++) {
            P[i] = P[i - 1];
            const double tm = 0.5 * (frames[i].t + frames[i - 1].t);
            const Vec3 d = mul(mul(A_up, tiltAt(tm)), frames[i].c - frames[i - 1].c);
            int a;
            double u;
            lerp(tm, t0, gstep, K, a, u);
            P[i][2 * (size_t)a] += d.x * (1 - u);
            P[i][2 * (size_t)a + 1] += d.y * (1 - u);
            P[i][2 * (size_t)a + 2] += d.x * u;
            P[i][2 * (size_t)a + 3] += d.y * u;
        }
        // A fix stands for itself once, however many frames fall before the next.
        std::vector<size_t> obs;
        std::vector<double> gx, gy;
        for (size_t i = 0; i < frames.size(); i++) {
            double x, y;
            if (fixAt(frames[i].t, x, y)) {
                obs.push_back(i);
                gx.push_back(x);
                gy.push_back(y);
            }
        }
        if (obs.size() < 20) return false;
        const double per_fix = std::max(1.0, (double)obs.size() / (double)geo.size());
        const double w_obs = 1.0 / per_fix;
        const int n = 2 * K + 2;   // (s cos, s sin) per knot, then the shift
        std::vector<double> x((size_t)n, 0.0), w(obs.size(), 1.0);
        double sigma = 3.0, s_ref = 0.0;
        auto place = [&](size_t k, const std::vector<double>& v, double& px, double& py) {
            px = v[(size_t)n - 2];
            py = v[(size_t)n - 1];
            for (int j = 0; j < K; j++) {
                const double qx = P[obs[k]][2 * (size_t)j], qy = P[obs[k]][2 * (size_t)j + 1];
                px += v[2 * (size_t)j] * qx - v[2 * (size_t)j + 1] * qy;
                py += v[2 * (size_t)j] * qy + v[2 * (size_t)j + 1] * qx;
            }
        };
        std::vector<double> N;
        for (int round = 0; round < 5; round++) {
            N.assign((size_t)n * n, 0.0);
            std::vector<double> rhs((size_t)n, 0.0), row((size_t)n);
            auto add = [&](double b, double wi) {
                for (int a = 0; a < n; a++) {
                    if (row[(size_t)a] == 0.0) continue;
                    rhs[(size_t)a] += wi * row[(size_t)a] * b;
                    for (int c = 0; c < n; c++) N[(size_t)a * n + c] += wi * row[(size_t)a] * row[(size_t)c];
                }
            };
            for (size_t k = 0; k < obs.size(); k++) {
                const double wi = w_obs * w[k] / (sigma * sigma);
                for (int axis = 0; axis < 2; axis++) {
                    std::fill(row.begin(), row.end(), 0.0);
                    for (int j = 0; j < K; j++) {
                        const double qx = P[obs[k]][2 * (size_t)j], qy = P[obs[k]][2 * (size_t)j + 1];
                        row[2 * (size_t)j] = axis ? qy : qx;
                        row[2 * (size_t)j + 1] = axis ? qx : -qy;
                    }
                    row[(size_t)n - 2 + axis] = 1.0;
                    add(axis ? gy[k] : gx[k], wi);
                }
            }
            // The first round fits one scale; then the knots drift, at shares
            // of that scale. Tighter than the accelerometer's: a fix a second
            // says little about any eight of them, and alone left steps 10 % off.
            for (int j = 0; j + 1 < K; j++)
                for (int c = 0; c < 2; c++) {
                    const double tie = round == 0 ? 1e-6 : opt.drift_rate * gstep * s_ref;
                    std::fill(row.begin(), row.end(), 0.0);
                    row[2 * (size_t)j + c] = -1.0;
                    row[2 * (size_t)j + 2 + c] = 1.0;
                    add(0.0, 1.0 / (tie * tie));
                }
            for (int j = 1; round > 0 && j + 1 < K; j++)
                for (int c = 0; c < 2; c++) {
                    const double bend = 0.25 * opt.drift_rate * gstep * s_ref;
                    std::fill(row.begin(), row.end(), 0.0);
                    row[2 * (size_t)j - 2 + c] = 1.0;
                    row[2 * (size_t)j + c] = -2.0;
                    row[2 * (size_t)j + 2 + c] = 1.0;
                    add(0.0, 1.0 / (bend * bend));
                }
            x = solveNormalPinv(N, rhs, n);
            double sum = 0;
            for (int j = 0; j < K; j++) sum += std::hypot(x[2 * (size_t)j], x[2 * (size_t)j + 1]);
            s_ref = sum / K;
            if (!(s_ref > 0)) return false;
            // The fixes' own spread off the path, per axis, and Huber past twice it.
            std::vector<double> r(obs.size());
            for (size_t k = 0; k < obs.size(); k++) {
                double px, py;
                place(k, x, px, py);
                r[k] = std::hypot(px - gx[k], py - gy[k]);
            }
            std::vector<double> sorted = r;
            std::nth_element(sorted.begin(), sorted.begin() + (std::ptrdiff_t)(sorted.size() / 2), sorted.end());
            sigma = std::max(0.5, sorted[sorted.size() / 2] / 1.177);
            for (size_t k = 0; k < obs.size(); k++) w[k] = r[k] <= 2.0 * sigma ? 1.0 : 2.0 * sigma / r[k];
            double sq = 0;
            for (double v : r) sq += v * v;
            res.gps_rms = std::sqrt(sq / (double)r.size());
        }
        res.gps_span = span;
        if (span < std::max(opt.gps_min_span, opt.gps_min_span_sigmas * sigma)) return false;
        // The knots' mean scale and its spread, from the solve's own covariance.
        std::vector<double> g((size_t)n, 0.0), sk((size_t)K), head((size_t)K);
        for (int j = 0; j < K; j++) {
            const double a = x[2 * (size_t)j], b = x[2 * (size_t)j + 1];
            sk[(size_t)j] = std::hypot(a, b);
            head[(size_t)j] = std::atan2(b, a);
            if (!(sk[(size_t)j] > 0)) return false;
            g[2 * (size_t)j] = a / sk[(size_t)j] / K;
            g[2 * (size_t)j + 1] = b / sk[(size_t)j] / K;
            if (j > 0 && (sk[(size_t)j] > 1.5 * sk[(size_t)j - 1] || sk[(size_t)j - 1] > 1.5 * sk[(size_t)j]))
                return false;
            // A gyro-held heading does not swing; a wrong up makes it look so.
            if (j > 0 && std::fabs(std::remainder(head[(size_t)j] - head[0], 2 * M_PI)) > 20.0 * M_PI / 180.0)
                return false;
        }
        const std::vector<double> y = solveNormalPinv(N, g, n);
        double var = 0;
        for (int a = 0; a < n; a++) var += g[(size_t)a] * y[(size_t)a];
        // Fixes a second apart share most of their error: counted once each above,
        // and the spread doubled for what they still share.
        const double rel = 2.0 * std::sqrt(std::max(var, 0.0)) / s_ref;
        res.scale = s_ref;
        res.scale_sigma = rel;
        if (rel > opt.gps_max_sigma) return false;
        // Onto the knots the rewrite reads.
        for (int a = 0; a < knots; a++) {
            int j;
            double u;
            lerp(t0 + a * step, t0, gstep, K, j, u);
            kv[(size_t)a] = 1.0 / (sk[(size_t)j] * (1 - u) + sk[(size_t)j + 1] * u);
        }
        return true;
    };
    if (!res.metric && tl.hasGps()) {
        kv.assign((size_t)knots, 1.0);
        solveTilt(false);
        if (solveGps()) {
            solveTilt(true);
            res.metric = res.gps = solveGps();
            if (res.metric) solveTilt(true);
        }
    }
    if (res.metric) {
        for (double k : kv) res.scale_knots.push_back(1.0 / k);
        res.scale_lo = res.scale_hi = 1.0 / kv[0];
        for (double k : kv) {
            res.scale_lo = std::min(res.scale_lo, 1.0 / k);
            res.scale_hi = std::max(res.scale_hi, 1.0 / k);
        }
    } else {
        // Up only: the chunk keeps its own unit, whatever a solve left behind.
        kv.assign((size_t)knots, 1.0);
        solveTilt(false);
    }
    for (const Vec3& w : tilt) res.tilt_max_deg = std::max(res.tilt_max_deg, w.norm() * 180.0 / M_PI);

    // ---- rewrite the chunk: up to +Z, each step at its moment's scale -----
    const Mat3 A = A_up;   // new world <- old world
    std::vector<size_t> all;
    for (size_t s = first; s <= last && s < tr.frames.size(); s++)
        if (tr.frames[s].chunk == chunk) all.push_back(s);
    std::vector<Vec3> old_c, new_c;
    std::vector<Mat3> turn;   // new world <- old world, at each frame
    Vec3 at_c{0, 0, 0};
    PathMeter path;
    for (size_t i = 0; i < all.size(); i++) {
        TrackedFrame& f = tr.frames[all[i]];
        const double ti = f.t + time_offset;
        old_c.push_back(f.c);
        turn.push_back(mul(A, tiltAt(ti)));
        const double s = scaleAt(ti);
        if (i > 0) {
            const double tp = tr.frames[all[i - 1]].t + time_offset;
            at_c = at_c + mul(mul(A, tiltAt(0.5 * (ti + tp))), f.c - old_c[i - 1]) *
                              (0.5 * (s + scaleAt(tp)));
        }
        new_c.push_back(at_c);
        f.R = mul(f.R, transpose(turn.back()));
        f.c = at_c;
        f.depth = (float)(f.depth * s);
        f.near_depth = (float)(f.near_depth * s);
        f.path = path.at(at_c, f.depth);
    }
    // ---- a lift: the view stands still while the accelerometer rides ------
    // Per pre-integrated pair, the vertical velocity the accelerometer adds up
    // less the track's own. It drifts with the bias, slowly; a ride is a step.
    if (res.metric && !pairs.empty()) {
        struct Leg {
            double t0, t1, excess;   // IMU clock; m/s
            bool still;
            size_t run;              // pairs in a row share one
        };
        std::vector<Leg> legs;
        double v_imu = 0;
        for (size_t q = 0; q < pairs.size(); q++) {
            const ImuPair& pm = pairs[q];
            const TrackedFrame& a = tr.frames[slots[(size_t)pm.j]];
            const TrackedFrame& b = tr.frames[slots[(size_t)pm.k]];
            const double dt = frames[(size_t)pm.k].t - frames[(size_t)pm.j].t;
            const bool joined = q > 0 && pairs[q - 1].k == pm.j;
            if (!joined) v_imu = 0;
            const double dv = mul(transpose(a.R), mul(X, pm.P.dv)).z - 9.81 * dt;
            legs.push_back({frames[(size_t)pm.j].t, frames[(size_t)pm.k].t,
                            v_imu + 0.5 * dv - (b.c.z - a.c.z) / dt, (b.c - a.c).norm() < 0.25 * dt,
                            joined && !legs.empty() ? legs.back().run : q});
            v_imu += dv;
        }
        std::vector<std::pair<double, double>> risen;   // time, height added from then on
        for (size_t a = 0; a < legs.size();) {
            size_t b = a;
            while (b < legs.size() && legs[b].still && legs[b].run == legs[a].run) b++;
            if (b == a || legs[b - 1].t1 - legs[a].t0 < opt.lift_min_seconds) {
                a = std::max(b, a + 1);
                continue;
            }
            // Two seconds either side, walking, give the baseline the drift follows.
            size_t lo = a, hi = b;
            while (lo > 0 && legs[lo - 1].run == legs[a].run && legs[a].t0 - legs[lo - 1].t0 <= 2.0) lo--;
            while (hi < legs.size() && legs[hi].run == legs[a].run && legs[hi].t1 - legs[b - 1].t1 <= 2.0) hi++;
            // The margins' medians, each at its middle: one leg's excess is noisy.
            auto margin = [&](size_t from, size_t to, double& at, double& value) {
                std::vector<double> e;
                for (size_t q = from; q < to; q++) e.push_back(legs[q].excess);
                if (e.empty()) return false;
                std::nth_element(e.begin(), e.begin() + (std::ptrdiff_t)(e.size() / 2), e.end());
                value = e[e.size() / 2];
                at = 0.5 * (legs[from].t0 + legs[to - 1].t1);
                return true;
            };
            double ta = 0, tb = 0, e0 = 0, e1 = 0;
            const bool before = margin(lo, a, ta, e0), after = margin(b, hi, tb, e1);
            if (!before && !after) {
                a = b;
                continue;
            }
            if (!before) ta = legs[a].t0, e0 = e1;
            if (!after) tb = legs[b - 1].t1, e1 = e0;
            const double span = std::max(1e-9, tb - ta);
            double height = 0, travel = 0, peak = 0;
            std::vector<std::pair<double, double>> ride;
            for (size_t q = a; q < b; q++) {
                const double mid = 0.5 * (legs[q].t0 + legs[q].t1);
                const double v = legs[q].excess - (e0 + (e1 - e0) * (mid - ta) / span);
                const double dz = v * (legs[q].t1 - legs[q].t0);
                height += dz;
                travel += std::fabs(dz);
                peak = std::max(peak, std::fabs(v));
                ride.push_back({legs[q].t1, dz});
            }
            if (std::fabs(height) >= opt.lift_min_height && peak >= 0.4 &&
                std::fabs(height) >= 0.7 * travel) {
                risen.insert(risen.end(), ride.begin(), ride.end());
                res.lifts++;
                res.lift_height += height;
            }
            a = b;
        }
        if (!risen.empty()) {
            size_t at = 0;
            double z = 0;
            for (size_t i = 0; i < all.size(); i++) {
                TrackedFrame& f = tr.frames[all[i]];
                while (at < risen.size() && risen[at].first <= f.t + time_offset) z += risen[at++].second;
                f.c.z += z;
                new_c[i].z += z;
            }
        }
    }

    // A point follows the frame it lies nearest: its distance is in that frame's scale.
    const size_t stride = std::max<size_t>(1, old_c.size() / 300);
    for (Vec3& p : points) {
        size_t best = 0;
        double bd = 1e300;
        for (size_t i = 0; i < old_c.size(); i += stride) {
            const double d = (p - old_c[i]).norm();
            if (d < bd) {
                bd = d;
                best = i;
            }
        }
        p = new_c[best] +
            mul(turn[best], p - old_c[best]) * scaleAt(tr.frames[all[best]].t + time_offset);
    }
    return res;
}

}  // namespace sfm::slam
