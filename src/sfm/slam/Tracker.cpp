// Tracker.cpp -- see Tracker.h.
//
// A chunk's world is its first keyframe's rig frame. Every bearing is a unit
// vector in the rig frame and the rig is treated as one centre of projection:
// the few centimetres between a 360 camera's lenses are under a pixel past a
// couple of metres.

#include "sfm/slam/Tracker.h"

#include "core/Env.h"
#include "sfm/core/Pose.h"
#include "sfm/core/SensorTimeline.h"
#include "sfm/geometry/AbsolutePose.h"
#include "sfm/geometry/KnownRotation.h"
#include "sfm/geometry/TwoView.h"
#include "sfm/map/ImuExtrinsic.h"
#include "sfm/slam/InertialAlign.h"
#include "sfm/slam/Klt.h"
#include "sfm/slam/LensSearch.h"
#include "sfm/slam/LocalBundle.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

namespace sfm::slam {

namespace {

constexpr double kDeg = M_PI / 180.0;

double angleBetween(const Vec3& a, const Vec3& b) {
    return std::atan2(a.cross(b).norm(), a.dot(b));
}

double medianOf(std::vector<double>& v) {
    if (v.empty()) return 0;
    const size_t h = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)h, v.end());
    return v[h];
}

// The point nearest two world rays, each given by a centre and a unit
// direction; false when they are parallel or meet behind either centre.
bool triangulateRays(const Vec3& c0, const Vec3& d0, const Vec3& c1, const Vec3& d1, Vec3& X) {
    const Vec3 w = c0 - c1;
    const double b = d0.dot(d1), d = d0.dot(w), e = d1.dot(w);
    const double den = 1.0 - b * b;
    if (den < 1e-10) return false;
    const double s = (b * e - d) / den, u = (e - b * d) / den;
    if (s <= 0 || u <= 0) return false;
    X = ((c0 + d0 * s) + (c1 + d1 * u)) * 0.5;
    return true;
}

double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

struct Seen {
    int kf = 0;
    Vec3 b;
};

struct Feature {
    Pt px;
    uint8_t lens = 0;
    Vec3 b;                   // now, rig frame
    Vec3 b_kf;                // at the last keyframe
    int point = -1;
    bool inlier = true;       // of the last pose
    uint8_t strikes = 0;      // poses in a row it disagreed with
    int64_t id = 0;           // names the track while it lives
    std::vector<Seen> seen;   // keyframes that saw it while it had no point
};

struct MapPoint {
    Vec3 X;
    std::vector<Seen> obs;
    bool alive = true;
};

struct Keyframe {
    size_t slot = 0;          // into Trajectory::frames
    double t = 0;
    BundleFrame pose;
};

}  // namespace

struct Tracker::Impl {
    TrackRig rig;
    TrackerOptions opt;
    const SensorTimeline* imu = nullptr;
    Trajectory traj;
    TrackerStats stats;
    std::vector<std::vector<Vec3>> chunk_points;

    std::vector<Pyramid> prev_pyr, cur_pyr;
    double prev_t = 0;

    enum class State { Idle, Init, Tracking } state = State::Idle;
    std::vector<Feature> feats;
    std::vector<MapPoint> points;
    std::vector<Keyframe> kfs;
    BundleFrame pose;                 // the current frame's
    Mat3 last_delta = mat3Identity();
    Mat3 R_init = mat3Identity();     // Init: rig now <- rig at the first keyframe
    size_t chunk_first = 0;
    double bridged = 0;
    size_t settled = 0;   // points before this one no longer enter a bundle
    std::function<void(TrackEvent)> on_event;
    void tell(TrackEvent e) const {
        if (on_event) on_event(e);
    }
    PathMeter path;
    size_t kf_features = 0;           // features alive when the last keyframe was taken
    int kf_inliers = 0;
    int frames_since_kf = 0;
    std::vector<int> spacing;         // per lens
    double sigma = 0.005;             // one grey pixel, radians

    // Gyro: rig <- IMU once calibrated from the track's own rotations.
    bool gyro_ok = false;
    int dbg_trace = spirula::env("SLAM_TRACE") ? std::atoi(spirula::env("SLAM_TRACE")) : 0;
    Mat3 X = mat3Identity();
    double gyro_sign = 1.0, imu_dt = 0, gyro_sigma = 0.3 * kDeg;
    std::vector<RotationPairObs> calib_pairs;
    size_t calib_next = 60;

    // ---- small helpers --------------------------------------------------

    TrackedFrame& frame() { return traj.frames.back(); }
    size_t slot() const { return traj.frames.size() - 1; }
    double focal() const { return 1.0 / sigma; }
    double errRad() const { return opt.max_error_px * sigma; }

    // rig(t1) <- rig(t0), from the gyro.
    bool gyroDelta(double t0, double t1, Mat3& R) const {
        if (!gyro_ok || !imu) return false;
        Mat3 B;
        if (!imu->rotationBetween(t0 + imu_dt, t1 + imu_dt, B, gyro_sign)) return false;
        R = mul(X, mul(transpose(B), transpose(X)));
        return true;
    }

    void detect(size_t lens) {
        const TrackLens& l = rig.lens[lens];
        std::vector<Pt> taken, fresh;
        int have = 0;
        for (const Feature& f : feats)
            if (f.lens == lens) {
                taken.push_back(f.px);
                have++;
            }
        detectCorners(cur_pyr[lens], l.mask.empty() ? nullptr : l.mask.data(), taken, spacing[lens],
                      opt.max_features - have, fresh);
        for (const Pt& p : fresh) {
            Feature f;
            f.px = p;
            f.id = next_track++;
            f.lens = (uint8_t)lens;
            f.b = f.b_kf = l.bearing(p);
            feats.push_back(std::move(f));
        }
    }

    // ---- chunks ---------------------------------------------------------

    void startChunk() {
        feats.clear();
        points.clear();
        kfs.clear();
        pose = BundleFrame();
        R_init = last_delta = mat3Identity();
        bridged = 0;
        settled = 0;
        path = PathMeter();
        chunk_first = slot();
        for (size_t l = 0; l < rig.lens.size(); l++) detect(l);
        for (Feature& f : feats) f.seen.push_back({0, f.b});
        kfs.push_back({slot(), frame().t, pose});
        kf_features = feats.size();
        kf_inliers = 0;
        frames_since_kf = 0;
        TrackedChunk c;
        c.first = c.last = slot();
        traj.chunks.push_back(c);
        frame().chunk = (int)traj.chunks.size() - 1;
        frame().status = FrameStatus::Tracked;
        frame().keyframe = true;
        // The frame may carry the turn of a start that came to nothing.
        frame().R = pose.R;
        frame().c = pose.c;
        state = State::Init;
    }

    // `upto` is the last slot that belongs to the chunk.
    void endChunk(size_t upto) {
        if (state == State::Idle) return;
        const int id = (int)traj.chunks.size() - 1;
        if (state == State::Init) {
            // Never got a map: its frames have no pose to offer.
            for (size_t s = chunk_first; s < traj.frames.size(); s++)
                if (traj.frames[s].chunk == id) {
                    traj.frames[s].chunk = -1;
                    traj.frames[s].status = FrameStatus::Untracked;
                    traj.frames[s].keyframe = false;
                }
            traj.chunks.pop_back();
        } else {
            TrackedChunk& c = traj.chunks.back();
            c.last = upto;
            c.keyframes = (int)kfs.size();
            std::vector<Vec3> cloud;
            for (const MapPoint& p : points)
                if (p.alive) cloud.push_back(p.X);
            chunk_points.resize(traj.chunks.size());
            chunk_points.back() = std::move(cloud);
            stats.chunks++;
            if (gyro_ok && imu) {
                const InertialAlignResult ar = inertialAlign(traj, c.first, c.last, id,
                                                             chunk_points.back(), *imu, X,
                                                             gyro_sign, imu_dt);
                if (dbg_trace)
                    std::fprintf(stderr, "[slam] chunk %d inertial: upright %d metric %d, spread %.1f deg, "
                                 "%d triples, scale %.4f +- %.1f %%, g %.2f at %.1f deg, tilt up to %.2f deg, "
                                 "%d lift ride(s) of %.1f m%s%s\n", id,
                                 (int)ar.upright, (int)ar.metric, ar.up_spread_deg, ar.triples, ar.scale,
                                 100 * ar.scale_sigma, ar.g_norm, ar.g_angle_deg, ar.tilt_max_deg,
                                 ar.lifts, ar.lift_height, ar.flipped ? ", flipped" : "",
                                 ar.gps_span > 0 ? (", GPS over " + std::to_string((int)ar.gps_span) + " m, " +
                                                    std::to_string(ar.gps_rms).substr(0, 4) + " m off" +
                                                    (ar.gps ? ", the scale's" : ""))
                                                       .c_str()
                                                 : "");
                if (dbg_trace >= 2 && !ar.scale_knots.empty()) {
                    std::fprintf(stderr, "[slam] chunk %d scale knots:", id);
                    for (size_t k = 0; k < ar.scale_knots.size(); k += std::max<size_t>(1, ar.scale_knots.size() / 40))
                        std::fprintf(stderr, " %.3f", ar.scale_knots[k]);
                    std::fprintf(stderr, "\n");
                }
                c.upright = ar.upright;
                c.metric = ar.metric;
                c.scale_sigma = ar.scale_sigma;
                c.scale_lo = ar.scale_lo;
                c.scale_hi = ar.scale_hi;
                c.up_spread_deg = ar.up_spread_deg;
                c.gravity = ar.g_norm;
                traj.rig_from_imu = X;
            }
            tell(TrackEvent::ChunkEnd);
        }
        state = State::Idle;
    }

    // ---- frame to frame -------------------------------------------------

    // `delta` is rig now <- rig a frame ago, as well as it is known.
    void trackFeatures(const Mat3& delta) {
        KltOptions ko;
        std::vector<Pt> from, to;
        std::vector<uint8_t> ok;
        std::vector<size_t> idx;
        std::vector<uint8_t> keep(feats.size(), 0);
        for (size_t lens = 0; lens < rig.lens.size(); lens++) {
            const TrackLens& l = rig.lens[lens];
            from.clear();
            to.clear();
            idx.clear();
            for (size_t i = 0; i < feats.size(); i++) {
                if (feats[i].lens != lens) continue;
                idx.push_back(i);
                from.push_back(feats[i].px);
                Pt guess;
                to.push_back(l.project(mul(delta, feats[i].b), guess) ? guess : feats[i].px);
            }
            trackPoints(prev_pyr[lens], cur_pyr[lens], from, to, ok, ko);
            const int w = l.cam.width, h = l.cam.height;
            for (size_t k = 0; k < idx.size(); k++) {
                if (!ok[k]) continue;
                const int x = (int)std::lround(to[k].x), y = (int)std::lround(to[k].y);
                if (x < 0 || y < 0 || x >= w || y >= h) continue;
                if (!l.mask.empty() && !l.mask[(size_t)y * w + x]) continue;
                Feature& f = feats[idx[k]];
                f.px = to[k];
                f.b = l.bearing(to[k]);
                keep[idx[k]] = 1;
            }
        }
        size_t out = 0;
        for (size_t i = 0; i < feats.size(); i++)
            if (keep[i]) {
                if (out != i) feats[out] = std::move(feats[i]);
                out++;
            }
        feats.resize(out);
    }

    // ---- starting a map -------------------------------------------------

    void stepInit(bool have_gyro, const Mat3& delta) {
        TrackedFrame& fr = frame();
        fr.chunk = (int)traj.chunks.size() - 1;
        if (have_gyro) R_init = mul(delta, R_init);
        fr.R = R_init;
        if (feats.size() < std::max<size_t>(40, kf_features * 2 / 5)) {
            // The first keyframe's view is gone before anything was built on it.
            endChunk(slot());
            startChunk();
            return;
        }
        std::vector<Vec3> b0, b1;
        for (const Feature& f : feats) {
            b0.push_back(f.b_kf);
            b1.push_back(f.b);
        }
        // What has not moved in the picture while plenty else has rides with
        // the camera: a vehicle, the operator. It fits any motion that does not
        // turn, and held a motorcycle clip's median under the start test throughout.
        std::vector<char> moving(feats.size(), 1);
        size_t n_moving = 0;
        for (size_t i = 0; i < feats.size(); i++) {
            moving[i] = angleBetween(b1[i], b0[i]) > 2 * errRad();
            n_moving += moving[i] ? 1 : 0;
        }
        if (n_moving < 60) std::fill(moving.begin(), moving.end(), 1);
        auto parallax = [&](const Mat3& R, const std::vector<char>* mask) {
            std::vector<double> a;
            for (size_t i = 0; i < b0.size(); i++)
                if (moving[i] && (!mask || (*mask)[i])) a.push_back(angleBetween(b1[i], mul(R, b0[i])));
            return medianOf(a);
        };
        const double want = opt.init_parallax_deg * kDeg;
        // Without a rotation the raw flow bounds the parallax from above.
        if (parallax(have_gyro ? R_init : mat3Identity(), nullptr) < (have_gyro ? want : 0.7 * want))
            return;
        if (!have_gyro && frames_since_kf % 2) return;

        Pose rel;
        std::vector<char> mask;
        std::vector<Vec3> m0, m1;
        std::vector<size_t> at;
        for (size_t i = 0; i < feats.size(); i++)
            if (moving[i]) {
                m0.push_back(b0[i]);
                m1.push_back(b1[i]);
                at.push_back(i);
            }
        // An inlier mask over the moving features, as one over all of them.
        auto spread = [&](const std::vector<char>& sub) {
            std::vector<char> full(feats.size(), 0);
            for (size_t k = 0; k < at.size() && k < sub.size(); k++) full[at[k]] = sub[k];
            return full;
        };
        if (have_gyro) {
            KnownRotationOptions ko;
            ko.ransac.max_error = errRad();
            ko.ransac.max_num_trials = 400;
            ko.ransac.seed = (unsigned)fr.index;
            ko.rot_sigma = gyro_sigma;
            ko.min_num_inliers = 30;
            const KnownRotationGeometry g = estimateTwoViewKnownRotation(m0, m1, R_init, ko);
            if (!g.ok || g.panoramic) return;
            rel = g.pose;
            mask = spread(g.inlier_mask);
        } else {
            TwoViewOptions to;
            to.ransac.max_error = errRad();
            to.ransac.max_num_trials = 600;
            to.ransac.seed = (unsigned)fr.index;
            to.min_num_inliers = 30;
            to.estimate_homography = false;
            to.recover_pose = true;
            to.calibrated_essential = true;
            const TwoViewGeometry g = estimateTwoViewBearing(m0, m1, to);
            if (!g.has_pose || g.num_inliers < 30) return;
            rel = g.pose;
            mask = spread(g.inlier_mask);
            R_init = rel.R;
        }
        if (parallax(rel.R, &mask) < want) return;

        // The first keyframe is the world; the baseline is the unit of length.
        const Mat3 Rt = transpose(rel.R);
        const Vec3 c1 = mul(Rt, rel.t) * -1.0;
        const double min_tri = opt.min_triangulation_deg * kDeg;
        std::vector<std::pair<size_t, Vec3>> made;
        for (size_t i = 0; i < feats.size(); i++) {
            if (!mask[i]) continue;
            const Vec3 d1 = mul(Rt, b1[i]);
            Vec3 Xw;
            if (angleBetween(b0[i], d1) < min_tri) continue;
            if (!triangulateRays({0, 0, 0}, b0[i], c1, d1, Xw)) continue;
            if (angleBetween(Xw, b0[i]) > 2 * errRad() ||
                angleBetween(mul(rel.R, Xw - c1), b1[i]) > 2 * errRad())
                continue;
            made.push_back({i, Xw});
        }
        if (made.size() < 30) return;

        pose.R = rel.R;
        pose.c = c1;
        const int k = (int)kfs.size();
        kfs.push_back({slot(), fr.t, pose});
        for (const auto& m : made) {
            Feature& f = feats[m.first];
            MapPoint p;
            p.X = m.second;
            p.obs.push_back({0, f.b_kf});
            p.obs.push_back({k, f.b});
            f.point = (int)points.size();
            f.seen.clear();
            points.push_back(std::move(p));
        }
        for (Feature& f : feats) {
            if (f.point < 0) f.seen.push_back({k, f.b});
            f.b_kf = f.b;
            f.inlier = true;
            f.strikes = 0;
        }
        state = State::Tracking;
        fr.keyframe = true;
        for (size_t l = 0; l < rig.lens.size(); l++) detectInto(l, k);
        bundle();
        pose = kfs.back().pose;
        backfill();
        finishKeyframe((int)made.size());
        setFramePose(FrameStatus::Tracked, (int)made.size());
    }

    void detectInto(size_t lens, int kf) {
        const size_t before = feats.size();
        detect(lens);
        for (size_t i = before; i < feats.size(); i++)
            feats[i].seen.push_back({kf, feats[i].b});
    }

    // Frames between the first keyframe and the one the map began at.
    void backfill() {
        const Keyframe& a = kfs[0];
        const Keyframe& b = kfs[1];
        const Vec3 turn = so3Log(b.pose.R);
        for (size_t s = a.slot + 1; s < b.slot; s++) {
            TrackedFrame& fr = traj.frames[s];
            const double u = (fr.t - a.t) / std::max(1e-9, b.t - a.t);
            // With a gyro the rotation was already carried frame by frame.
            if (!gyro_ok) fr.R = so3Exp(turn * u);
            fr.c = b.pose.c * u;
            fr.status = FrameStatus::Interpolated;
        }
    }

    void setFramePose(FrameStatus status, int tracked) {
        TrackedFrame& fr = frame();
        fr.chunk = (int)traj.chunks.size() - 1;
        fr.status = status;
        fr.R = pose.R;
        fr.c = pose.c;
        fr.tracked = tracked;
        std::vector<double> d;
        for (const Feature& f : feats)
            if (f.point >= 0 && f.inlier) d.push_back((points[(size_t)f.point].X - pose.c).norm());
        fr.depth = (float)medianOf(d);
        if (!d.empty()) {
            std::nth_element(d.begin(), d.begin() + (std::ptrdiff_t)(d.size() / 4), d.end());
            fr.near_depth = (float)d[d.size() / 4];
        }
        fr.path = path.at(pose.c, fr.depth);
        if (status == FrameStatus::Tracked) stats.tracked++;
        if (status == FrameStatus::Bridged) stats.bridged++;
    }

    // ---- posing a frame -------------------------------------------------

    void stepTrack(bool have_gyro, const Mat3& delta, double dt) {
        TrackedFrame& fr = frame();
        const double t0 = nowMs();
        std::vector<Vec3> Xs, bs;
        std::vector<size_t> who;
        for (size_t i = 0; i < feats.size(); i++) {
            const Feature& f = feats[i];
            if (f.point < 0 || !points[(size_t)f.point].alive) continue;
            Xs.push_back(points[(size_t)f.point].X);
            bs.push_back(f.b);
            who.push_back(i);
        }
        const Mat3 R_pred = mul(delta, pose.R);
        PnPResult pr;
        if ((int)Xs.size() >= opt.min_inliers) {
            const unsigned seed = (unsigned)fr.index;
            if (have_gyro)
                pr = ransacPnPKnownRotation(Xs, bs, R_pred, focal(), 1.5 * opt.max_error_px, seed, 300);
            if (!pr.success || pr.num_inliers < opt.min_inliers)
                pr = ransacPnP(Xs, bs, focal(), opt.max_error_px, seed, 500);
        }
        if (!pr.success || pr.num_inliers < opt.min_inliers) {
            stats.ms_pose += nowMs() - t0;
            lost(have_gyro, R_pred, dt);
            return;
        }
        BundleFrame bf;
        bf.R = pr.pose.R;
        bf.c = cameraCenter(pr.pose);
        std::vector<BundleObs> obs;
        std::vector<float> err;
        for (int round = 0; round < 2; round++) {
            obs.clear();
            for (size_t j = 0; j < Xs.size(); j++) {
                if (round == 0 ? !pr.inlier_mask[j] : err[j] > 2 * opt.max_error_px) continue;
                BundleObs o;
                o.point = (int)j;
                o.b = bs[j];
                o.sigma = (float)sigma;
                obs.push_back(o);
            }
            refineFramePose(bf, Xs, obs, R_pred, have_gyro ? gyro_sigma : 0.0, 1.5);
            // Every candidate against the refined pose, in pixels.
            err.assign(Xs.size(), 1e6f);
            for (size_t j = 0; j < Xs.size(); j++) {
                const Vec3 d = mul(bf.R, Xs[j] - bf.c);
                if (d.dot(bs[j]) > 0) err[j] = (float)(angleBetween(d, bs[j]) / sigma);
            }
        }
        int inliers = 0;
        for (size_t j = 0; j < Xs.size(); j++) {
            Feature& f = feats[who[j]];
            f.inlier = err[j] <= opt.max_error_px;
            if (f.inlier) {
                inliers++;
                f.strikes = 0;
            } else {
                f.strikes++;
            }
        }
        if (inliers < opt.min_inliers) {
            stats.ms_pose += nowMs() - t0;
            lost(have_gyro, R_pred, dt);
            return;
        }
        // A feature that keeps disagreeing has drifted or sits on something moving.
        feats.erase(std::remove_if(feats.begin(), feats.end(),
                                   [](const Feature& f) { return f.strikes >= 3; }),
                    feats.end());
        last_delta = mul(bf.R, transpose(pose.R));
        pose = bf;
        bridged = 0;
        frames_since_kf++;
        setFramePose(FrameStatus::Tracked, inliers);
        stats.ms_pose += nowMs() - t0;

        // Keyframe: the view moved, or what the last one saw is thinning out.
        const Mat3 R_kf = mul(pose.R, transpose(kfs.back().pose.R));
        std::vector<double> par;
        for (const Feature& f : feats)
            if (f.point >= 0 && f.inlier) par.push_back(angleBetween(f.b, mul(R_kf, f.b_kf)));
        const double moved = medianOf(par);
        const bool thin = inliers * 10 < kf_inliers * 6 ||
                          feats.size() * 10 < kf_features * 6;
        if (moved >= opt.keyframe_parallax_deg * kDeg ||
            (thin && frames_since_kf >= 2 && moved >= 0.2 * opt.keyframe_parallax_deg * kDeg))
            makeKeyframe(inliers);
    }

    void lost(bool have_gyro, const Mat3& R_pred, double dt) {
        if (spirula::env("SLAM_TRACE")) {
            int with = 0;
            for (const Feature& f : feats) with += f.point >= 0 ? 1 : 0;
            std::fprintf(stderr, "[slam] lost at frame %lld: %zu features, %d with points, %zu kfs\n",
                         (long long)frame().index, feats.size(), with, kfs.size());
        }
        if (have_gyro && bridged + dt <= opt.max_bridge) {
            bridged += dt;
            last_delta = mul(R_pred, transpose(pose.R));
            pose.R = R_pred;
            frames_since_kf++;
            for (Feature& f : feats) f.inlier = false;
            setFramePose(FrameStatus::Bridged, 0);
            return;
        }
        endChunk(slot() - 1);
        startChunk();
    }

    // ---- keyframes ------------------------------------------------------

    void makeKeyframe(int inliers) {
        const double t0 = nowMs();
        TrackedFrame& fr = frame();
        const int k = (int)kfs.size();
        kfs.push_back({slot(), fr.t, pose});
        fr.keyframe = true;
        const double min_tri = opt.min_triangulation_deg * kDeg;
        for (Feature& f : feats) {
            if (f.point >= 0) {
                if (f.inlier) points[(size_t)f.point].obs.push_back({k, f.b});
            } else {
                f.seen.push_back({k, f.b});
                // The first sighting anchors the baseline; the middle ones go first.
                if (f.seen.size() > 8) f.seen.erase(f.seen.begin() + 1);
                triangulate(f, min_tri);
            }
            f.b_kf = f.b;
        }
        for (size_t l = 0; l < rig.lens.size(); l++) detectInto(l, k);
        if (dbg_trace >= 2) {
            int with = 0;
            for (const Feature& f : feats) with += f.point >= 0 ? 1 : 0;
            const Mat3 Rk = mul(pose.R, transpose(kfs[(size_t)std::max(0, k - 1)].pose.R));
            std::fprintf(stderr, "[slam] kf %d frame %lld: inliers %d, %zu feats %d pointed; tri low %d, "
                         "degenerate %d, reproj %d, made %d; turned %.2f deg, moved %.3f\n", k,
                         (long long)fr.index, inliers, feats.size(), with, dbg_tri[0], dbg_tri[1],
                         dbg_tri[2], dbg_tri[3], std::acos(std::min(1.0, std::max(-1.0, 0.5 * (Rk[0] + Rk[4] + Rk[8] - 1.0)))) / kDeg,
                         (pose.c - kfs[(size_t)std::max(0, k - 1)].pose.c).norm());
            dbg_tri[0] = dbg_tri[1] = dbg_tri[2] = dbg_tri[3] = 0;
        }
        const double t1 = nowMs();
        bundle();
        pose = kfs.back().pose;
        fr.R = pose.R;
        fr.c = pose.c;
        stats.ms_bundle += nowMs() - t1;
        finishKeyframe(inliers);
        stats.ms_keyframe += nowMs() - t0;
    }

    void finishKeyframe(int inliers) {
        kf_features = feats.size();
        kf_inliers = 0;
        for (const Feature& f : feats) kf_inliers += f.point >= 0 ? 1 : 0;
        kf_inliers = std::max(kf_inliers, inliers);
        frames_since_kf = 0;
        stats.keyframes++;
        if (!gyro_ok && imu && imu->hasRotation()) collectGyroPairs();
        tell(TrackEvent::Keyframe);
    }

    int dbg_tri[4] = {0, 0, 0, 0};
    void triangulate(Feature& f, double min_tri) {
        if (f.seen.size() < 2) return;
        const Seen& a = f.seen.front();
        const Seen& b = f.seen.back();
        const BundleFrame& pa = kfs[(size_t)a.kf].pose;
        const BundleFrame& pb = kfs[(size_t)b.kf].pose;
        const Vec3 da = mul(transpose(pa.R), a.b), db = mul(transpose(pb.R), b.b);
        if (angleBetween(da, db) < min_tri) { dbg_tri[0]++; return; }
        Vec3 Xw;
        if (!triangulateRays(pa.c, da, pb.c, db, Xw)) { dbg_tri[1]++; return; }
        for (const Seen& s : f.seen) {
            const BundleFrame& p = kfs[(size_t)s.kf].pose;
            const Vec3 d = mul(p.R, Xw - p.c);
            if (d.dot(s.b) <= 0 || angleBetween(d, s.b) > 2 * errRad()) { dbg_tri[2]++; return; }
        }
        dbg_tri[3]++;
        MapPoint p;
        p.X = Xw;
        p.obs = std::move(f.seen);
        f.seen.clear();
        f.point = (int)points.size();
        f.inlier = true;
        points.push_back(std::move(p));
    }

    void bundle() {
        // The last `window` keyframes move; as many before them are held and
        // only observe. Two held frames a step apart pin the scale to a
        // baseline too short to measure, and the map inflated 0.4 % a second.
        const int k1 = (int)kfs.size() - 1, kfree = std::max(1, k1 - opt.window + 1);
        const int k0 = std::max(0, kfree - opt.window);
        std::vector<BundleFrame> frames;
        for (int k = k0; k <= k1; k++) {
            frames.push_back(kfs[(size_t)k].pose);
            frames.back().fixed = k < kfree;
        }

        // Points below `settled` left every view and the window for good: a
        // half-hour clip makes 1.5 million, and each keyframe would walk them.
        const size_t base = settled;
        std::vector<uint8_t> live(points.size() - base, 0);
        for (const Feature& f : feats)
            if (f.point >= (int)base) live[(size_t)f.point - base] = 1;
        std::vector<Vec3> X;
        std::vector<BundleObs> obs;
        std::vector<std::pair<int, int>> src;   // per observation: point, index into its obs
        std::vector<int> global;
        for (size_t p = base; p < points.size(); p++) {
            MapPoint& mp = points[p];
            if (!mp.alive) continue;
            int in_window = 0, moving = 0;
            for (const Seen& s : mp.obs) {
                in_window += s.kf >= k0 ? 1 : 0;
                moving += s.kf >= kfree ? 1 : 0;
            }
            if (in_window < 2 || moving == 0) {
                // Out of every live view and of the window: only its place is kept.
                if (!live[p - base] && in_window == 0 && !mp.obs.empty())
                    std::vector<Seen>().swap(mp.obs);
                continue;
            }
            const int local = (int)X.size();
            X.push_back(mp.X);
            global.push_back((int)p);
            for (size_t j = 0; j < mp.obs.size(); j++) {
                const Seen& s = mp.obs[j];
                if (s.kf < k0) continue;
                BundleObs o;
                o.frame = s.kf - k0;
                o.point = local;
                o.b = s.b;
                o.sigma = (float)sigma;
                obs.push_back(o);
                src.push_back({(int)p, (int)j});
            }
        }
        while (settled < points.size() && !live[settled - base] &&
               (!points[settled].alive || points[settled].obs.empty()))
            settled++;
        if (X.size() < 10) return;
        std::vector<BundleRotationPrior> priors;
        for (int k = k0 + 1; k <= k1; k++) {
            BundleRotationPrior pr;
            if (!gyroDelta(kfs[(size_t)k - 1].t, kfs[(size_t)k].t, pr.R_ji)) continue;
            pr.i = k - 1 - k0;
            pr.j = k - k0;
            pr.sigma = gyro_sigma;
            priors.push_back(pr);
        }
        LocalBundleOptions bo;
        bo.huber = 1.5;
        const LocalBundleResult res = solveLocalBundle(frames, X, obs, priors, bo);
        if (!res.ok) return;
        for (int k = kfree; k <= k1; k++) {
            kfs[(size_t)k].pose.R = frames[(size_t)(k - k0)].R;
            kfs[(size_t)k].pose.c = frames[(size_t)(k - k0)].c;
            TrackedFrame& fr = traj.frames[kfs[(size_t)k].slot];
            fr.R = kfs[(size_t)k].pose.R;
            fr.c = kfs[(size_t)k].pose.c;
        }
        for (size_t i = 0; i < X.size(); i++) points[(size_t)global[i]].X = X[i];
        // Observations the solve could not explain go, last first so indices hold.
        const float cut = (float)(2.0 * opt.max_error_px);
        for (size_t i = obs.size(); i-- > 0;) {
            if (res.error[i] <= cut) continue;
            MapPoint& mp = points[(size_t)src[i].first];
            mp.obs.erase(mp.obs.begin() + src[i].second);
        }
        for (int g : global) {
            MapPoint& mp = points[(size_t)g];
            if (mp.obs.size() < 2) mp.alive = false;
        }
        for (Feature& f : feats)
            if (f.point >= 0 && !points[(size_t)f.point].alive) {
                f.point = -1;
                f.seen.clear();
            }
    }

    // ---- a lens nothing is known about (sfm/slam/LensSearch.h) --------------

    std::unique_ptr<LensSearch> lens_search;
    bool lens_guessed = false, lens_settled = true;
    int64_t next_track = 0;

    void initLensSearch() {
        const TrackLens& l = rig.lens[0];
        lens_search = std::make_unique<LensSearch>(l.cam.width, l.cam.height, opt.max_error_px);
        lens_guessed = true;
        lens_settled = false;
    }

    // Tracks only, until the search has seen enough frames to name a lens;
    // the chunk then starts over under it.
    void stepLens() {
        frame().chunk = (int)traj.chunks.size() - 1;
        std::vector<std::pair<int64_t, Pt>> tracks;
        for (const Feature& f : feats) tracks.emplace_back(f.id, f.px);
        if (feats.size() * 10 < kf_features * 7) {
            detect(0);
            kf_features = feats.size();
        }
        if (!lens_search->push(tracks)) return;
        const LensResult r = lens_search->result();
        TrackLens& l = rig.lens[0];
        l.cam = r.camera;
        l.half_fov = r.half_fov;
        buildLensMask(l);
        sigma = rig.pixelAngle();
        lens_settled = true;
        traj.lens_cameras.assign(1, l.cam);
        if (spirula::env("SLAM_TRACE"))
            std::fprintf(stderr,
                         "[slam] lens at frame %lld: %s, focal %.1f px of %d (k1 %.3f), %s, "
                         "median error %.2f px, runner-up %.2fx\n",
                         (long long)frame().index,
                         l.cam.model == CamModel::SimplePinhole ? "rectilinear" : "fisheye",
                         l.cam.focal(), l.cam.width, l.cam.k1,
                         r.rotation ? "from frames that only turned" : "from a reconstruction",
                         r.error_px, r.margin);
        lens_search.reset();
        endChunk(slot());
        startChunk();
    }

    // ---- gyro calibration ----------------------------------------------

    void collectGyroPairs() {
        const size_t n = kfs.size();
        for (size_t back = 1; back <= 2 && back < n; back++) {
            const Keyframe& a = kfs[n - 1 - back];
            const Keyframe& b = kfs[n - 1];
            calib_pairs.push_back({a.t, b.t, mul(a.pose.R, transpose(b.pose.R))});
        }
        if (calib_pairs.size() < calib_next) return;
        calib_next = calib_pairs.size() + 40;
        const TimeOffsetFit to = estimateTimeOffsetFrom(calib_pairs, *imu);
        std::vector<RotationPairObs> shifted = calib_pairs;
        for (RotationPairObs& rp : shifted) {
            rp.t0 += to.offset;
            rp.t1 += to.offset;
        }
        const ExtrinsicFit fit = calibrateImuExtrinsicFrom(shifted, {}, *imu, Vec3{0, 0, 0});
        if (!fit.ok || fit.degenerate || fit.sig_rot_deg > 0.6) return;
        X = fit.R_ci;
        // Rotation pairs leave the sign of X open; a right-handed IMU's is +1.
        if ((det3(X) < 0) != (fit.gyro_sign < 0))
            for (double& v : X) v = -v;
        gyro_sign = fit.gyro_sign;
        imu_dt = to.offset;
        gyro_sigma = std::max(0.15, 1.5 * fit.sig_rot_deg) * kDeg;
        gyro_ok = true;
        traj.imu_calibrated = true;
        traj.rig_from_imu = X;
        traj.imu_time_offset = imu_dt;
    }

    // ---- the frame loop -------------------------------------------------

    void push(int64_t index, double t, const std::vector<const uint8_t*>& grey) {
        const double t0 = nowMs();
        if (cur_pyr.size() != rig.lens.size()) {
            cur_pyr.resize(rig.lens.size());
            prev_pyr.resize(rig.lens.size());
        }
        for (size_t l = 0; l < rig.lens.size(); l++)
            cur_pyr[l].build(grey[l], rig.lens[l].cam.width, rig.lens[l].cam.height,
                             opt.pyramid_levels);
        TrackedFrame fr;
        fr.index = index;
        fr.t = t;
        traj.frames.push_back(fr);
        stats.frames++;
        if (state == State::Idle) {
            startChunk();
        } else {
            Mat3 delta;
            const bool have_gyro = gyroDelta(prev_t, t, delta);
            if (!have_gyro) delta = last_delta;
            trackFeatures(delta);
            stats.ms_track += nowMs() - t0;
            if (!lens_settled) {
                stepLens();
            } else if (state == State::Init) {
                frames_since_kf++;
                stepInit(have_gyro, delta);
            } else {
                stepTrack(have_gyro, delta, t - prev_t);
            }
        }
        prev_pyr.swap(cur_pyr);
        prev_t = t;
        tell(TrackEvent::Frame);
    }
};

Tracker::Tracker(TrackRig rig, const TrackerOptions& options, const SensorTimeline* imu)
    : impl_(new Impl) {
    impl_->rig = std::move(rig);
    impl_->opt = options;
    // For experiments (docs/notes/slam-pass.md, "Looking at a track").
    if (const char* e = spirula::env("SLAM_WINDOW")) impl_->opt.window = std::atoi(e);
    if (const char* e = spirula::env("SLAM_KF_DEG")) impl_->opt.keyframe_parallax_deg = std::atof(e);
    if (const char* e = spirula::env("SLAM_TRI_DEG")) impl_->opt.min_triangulation_deg = std::atof(e);
    impl_->imu = imu;
    impl_->sigma = impl_->rig.pixelAngle();
    impl_->traj.full_sphere = impl_->rig.full_sphere;
    if (impl_->rig.lens.size() == 1 && !impl_->rig.lens[0].calibrated) impl_->initLensSearch();
    for (const TrackLens& l : impl_->rig.lens) impl_->traj.lenses.push_back({l.R, l.t});
    for (const TrackLens& l : impl_->rig.lens) {
        size_t usable = 0;
        for (uint8_t m : l.mask) usable += m ? 1 : 0;
        if (l.mask.empty()) usable = (size_t)l.cam.width * l.cam.height;
        impl_->spacing.push_back(std::max(
            8, (int)(0.8 * std::sqrt((double)usable / std::max(1, options.max_features)))));
    }
}

Tracker::~Tracker() = default;

void Tracker::push(int64_t index, double t, const std::vector<const uint8_t*>& grey) {
    impl_->push(index, t, grey);
}

void Tracker::finish() {
    if (!impl_->traj.frames.empty()) impl_->endChunk(impl_->traj.frames.size() - 1);
    impl_->chunk_points.resize(impl_->traj.chunks.size());
    // A lens the search never settled is nobody's starting point.
    if (!impl_->lens_guessed || !impl_->lens_settled) impl_->traj.lens_cameras.clear();
}

const Trajectory& Tracker::trajectory() const { return impl_->traj; }
const TrackerStats& Tracker::stats() const { return impl_->stats; }
const TrackRig& Tracker::rig() const { return impl_->rig; }
const std::vector<std::vector<Vec3>>& Tracker::chunkPoints() const { return impl_->chunk_points; }

void Tracker::watch(std::function<void(TrackEvent)> on_event) { impl_->on_event = std::move(on_event); }

size_t Tracker::mapSize() const { return impl_->points.size(); }
void Tracker::followedPoints(std::vector<size_t>& out) const {
    out.clear();
    for (const Feature& f : impl_->feats)
        if (f.point >= 0) out.push_back((size_t)f.point);
}
bool Tracker::mapPoint(size_t i, Vec3& X) const {
    if (i >= impl_->points.size() || !impl_->points[i].alive) return false;
    X = impl_->points[i].X;
    return true;
}
bool Tracker::searchingLens() const { return !impl_->lens_settled; }

bool Tracker::imuCalibration(Mat3& rig_from_imu, double& sign, double& time_offset) const {
    if (!impl_->gyro_ok) return false;
    rig_from_imu = impl_->X;
    sign = impl_->gyro_sign;
    time_offset = impl_->imu_dt;
    return true;
}

}  // namespace sfm::slam
