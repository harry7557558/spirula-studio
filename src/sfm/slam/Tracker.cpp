// Tracker.cpp -- see Tracker.h.
//
// A chunk's world is its first keyframe's rig frame. Every bearing is a unit
// vector in the rig frame and the rig is treated as one centre of projection:
// the few centimetres between a 360 camera's lenses are under a pixel past a
// couple of metres.

#include "sfm/slam/Tracker.h"
#include "sfm/slam/Gaps.h"
#include "sfm/slam/Slips.h"

#include "core/Env.h"
#include "sfm/ba/CpuParallel.h"
#include "sfm/core/Pose.h"
#include "sfm/core/SensorTimeline.h"
#include "sfm/geometry/AbsolutePose.h"
#include "sfm/geometry/KnownRotation.h"
#include "sfm/geometry/TwoView.h"
#include "sfm/map/ImuExtrinsic.h"
#include "sfm/slam/ChunkBundle.h"
#include "sfm/slam/ImuBridge.h"
#include "sfm/slam/InertialAlign.h"
#include "sfm/slam/MotionPrior.h"
#include "sfm/slam/Klt.h"
#include "sfm/slam/LensSearch.h"
#include "sfm/slam/LocalBundle.h"
#include "sfm/slam/RecentViews.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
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
    Pt px;
};

struct Feature {
    Pt px;
    uint8_t lens = 0;
    Vec3 b;                   // now, rig frame
    Vec3 b_kf;                // at the last keyframe
    Pt px_kf;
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
    int piece = 0;            // which of the chunk's maps it is of
    int born = 0;             // the keyframe it was made at
    bool again = false;       // found again after the window had left it: held there
};

// A sighting of a point that left the window: all a whole-chunk solve needs.
struct Past {
    int kf = 0, point = 0;
    Pt px;
};

struct Keyframe {
    size_t slot = 0;          // into Trajectory::frames
    double t = 0;
    BundleFrame pose;
    float slack = 1;          // how far its features may be off, in inlier radii
    bool held = false;        // it only turned from the last: where it stood is assumed
    bool anchor = false;      // ... and a map was then started again from it
    int piece = 0;            // which of the chunk's maps it is of
};

}  // namespace

struct Tracker::Impl {
    TrackRig rig;
    TrackerOptions opt;
    const SensorTimeline* imu = nullptr;
    // Tracked as images alone: no sensor, or only an attitude (odometry) with
    // no accelerometer -- a rotation prior once calibrated, nothing for where.
    bool alone = true;
    Trajectory traj;
    TrackerStats stats;
    std::vector<std::vector<Vec3>> chunk_points;
    std::vector<std::vector<uint32_t>> chunk_point_ids;   // ... which of the map's each was,
    std::vector<std::vector<uint32_t>> chunk_point_slots; // ... and the slot it was made at
    size_t map_base = 0;              // points the chunks before this one made
    KeySource keys;
    std::vector<TrackPlace> places;
    double place_every = 1;           // times the options' spacing
    RecentViews recent;
    std::vector<FrameKeys> before_keys;   // the keypoints of slot `before_at`
    size_t before_at = 0;

    std::vector<Pyramid> prev_pyr, cur_pyr;
    double prev_t = 0;

    // Seeking: the chunk has a map that stopped posing frames, and no IMU to
    // carry it: the turn is followed by the features until the map is found
    // again or started again where the camera has got to.
    enum class State { Idle, Init, Tracking, Seeking } state = State::Idle;
    std::vector<Feature> feats;
    std::vector<MapPoint> points;
    std::vector<Keyframe> kfs;
    std::vector<Past> past;           // kept where the chunk is solved whole at its end
    bool keep_past = false;
    BundleFrame pose;                 // the current frame's
    Mat3 last_delta = mat3Identity();
    Mat3 R_init = mat3Identity();     // Init, Seeking: rig now <- rig at the last keyframe
    // The last frame the map posed on plenty of points, to find the map by,
    // and some four dozen such from before it, one each time the camera had
    // turned 12 degrees or two seconds had gone by: where it may look again.
    struct Snapshot {
        std::vector<Pyramid> pyr;
        std::vector<Feature> feats;
        BundleFrame pose;
        size_t slot = 0;
        double t = 0;
        int piece = 0;
        bool valid = false;
    } good;
    std::deque<Snapshot> views;
    static constexpr size_t kViews = 96;
    static constexpr int kSeekPatience = 30;   // frames no turn could be read from
    int piece = 0, pieces = 0;        // the map the chunk is on, and how many it has had
    // Where each piece began: its first keyframe, and the last frame the
    // piece before it had posed.
    struct PieceStart {
        size_t kf = 0, from = 0;
        bool read = false;            // its scale was read off the map before it
        size_t held = 0;              // the last slot the map before it posed
    };
    std::vector<PieceStart> piece_start;
    // How far and how long each piece has gone, in the chunk's raw units.
    struct PieceRun {
        double seconds = 0, path = 0;
        size_t last = 0;
    };
    std::vector<PieceRun> piece_run;
    size_t last_posed = 0;            // slot of the last frame the map posed
    size_t seed_from = 0;             // slot the poses up to the next seeding are laid from
    double held_depth = 0;            // the scene's depth while the map last posed frames well
    double start_depth = 0;           // > 0: the depth a chunk begun in another's place starts at
    double even_scale = 1;            // what evenPieces() last scaled the open piece by
    static constexpr double kUnitDepth = 20;   // the deepest a chunk's scene is drawn, in its units
    static constexpr double kSlip = 4;         // times the usual speed, and the depth with it: the unit slipped
    static constexpr double kPaceWindow = 120; // seconds the usual pace is taken over, within a piece
    static constexpr double kPaceShort = 30;   // ... and the shorter window, for a pace far off the usual:
    static constexpr double kPaceNear = 1.3;   // within this factor of it a stretch is left as it is,
    static constexpr double kPaceFar = 1.6;    // from this one it is drawn at the usual
    static constexpr double kPaceMost = 8;     // the most a stretch is scaled either way
    static constexpr double kJoinSeconds = 8;  // a map's pace at its start and its end is taken over
    static constexpr double kStepSeconds = 10; // ... and its pace either side of a slip
    std::vector<double> recent_depth;  // ... of the last such frames, a ring
    size_t recent_at = 0;
    int turn_misses = 0;
    size_t seek_began = 0;            // the slot the map was lost at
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
    // The accelerometer's metres, up and biases over the last seconds.
    static constexpr double kMotionSpan = 25.0;
    MotionFit motion_fit;
    int motion_kf = 0, motion_next = 0, motion_piece = -1;
    const bool use_motion = spirula::env("SLAM_MOTION") != nullptr;
    int calib_wide = 0;               // searches of a cut video's whole log so far
    double thin_parallax = 0;         // radians a thinning view must have moved for a keyframe
    bool reuse_points = false;        // old points are looked for at each keyframe (images alone)
    bool follow_keyframes = false;    // frames between keyframes move with them in a window solve
    std::vector<int> again_open;      // points found again whose sightings the window still holds
    size_t again_tried = 0, again_found = 0;
    std::vector<RotationPairObs> calib_pairs;
    size_t calib_next = 60;

    // ---- small helpers --------------------------------------------------

    TrackedFrame& frame() { return traj.frames.back(); }
    size_t slot() const { return traj.frames.size() - 1; }
    double focal() const { return 1.0 / sigma; }
    double errRad() const { return opt.max_error_px * sigma * slack; }
    // A picture that moved fast is smeared, and a rolling shutter skews it:
    // this frame's features may be off by so many inlier radii. 1 where the
    // file calibrates the lens.
    double slack = 1.0;
    double calm_flow = 0;   // 0: the radius does not grow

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
        if (before_at == slot() && !before_keys.empty()) {
            // Too fast for windows: first what can be known by its look.
            before_keys[lens].spaced(taken, spacing[lens], opt.max_features - have, fresh);
            taken.insert(taken.end(), fresh.begin(), fresh.end());
            have += (int)fresh.size();
        }
        std::vector<Pt> corners;
        detectCorners(cur_pyr[lens], l.mask.empty() ? nullptr : l.mask.data(), taken, spacing[lens],
                      opt.max_features - have, corners);
        fresh.insert(fresh.end(), corners.begin(), corners.end());
        for (const Pt& p : fresh) {
            Feature f;
            f.px = p;
            f.id = next_track++;
            f.lens = (uint8_t)lens;
            f.b = f.b_kf = l.bearing(p);
            f.px_kf = p;
            feats.push_back(std::move(f));
        }
    }

    // ---- chunks ---------------------------------------------------------

    void startChunk() {
        feats.clear();
        map_base += points.size();
        points.clear();
        kfs.clear();
        past.clear();
        pose = BundleFrame();
        R_init = last_delta = mat3Identity();
        bridged = 0;
        settled = 0;
        path = PathMeter();
        chunk_first = last_posed = seed_from = slot();
        piece = pieces = 0;
        again_open.clear();
        piece_start.assign(1, PieceStart());
        piece_run.assign(1, PieceRun());
        views.clear();
        recent.clear();
        recent_depth.clear();
        turn_misses = 0;
        good.valid = false;
        lens_fit.next_kf = lens_fit.settled ? 40 : 12;
        for (size_t l = 0; l < rig.lens.size(); l++) detect(l);
        for (Feature& f : feats) f.seen.push_back({0, f.b, f.px});
        kfs.push_back({slot(), frame().t, pose, 1.0f});
        kf_features = feats.size();
        kf_inliers = 0;
        frames_since_kf = 0;
        TrackedChunk c;
        c.first = c.last = slot();
        traj.chunks.push_back(c);
        frame().chunk = (int)traj.chunks.size() - 1;
        frame().piece = 0;
        frame().status = FrameStatus::Tracked;
        frame().keyframe = true;
        // The frame may carry the turn of a start that came to nothing.
        frame().R = pose.R;
        frame().c = pose.c;
        state = State::Init;
    }

    // Keyframes `k0` on solved together (sfm/slam/ChunkBundle.h): their poses,
    // their points and a guessed lens. Frames between keyframes follow theirs,
    // up to slot `upto`. `whole`: the chunk's last solve, from its first.
    bool solveSpan(int k0, size_t upto, bool whole) {
        if (!keep_past || rig.lens.size() != 1 || (int)kfs.size() - k0 < 12) return false;
        const int id = (int)traj.chunks.size() - 1;
        // A keyframe enters with eight sightings of points that stayed.
        std::vector<int> seen(kfs.size(), 0);
        for (const Past& o : past)
            if (o.kf >= k0 && points[(size_t)o.point].alive) seen[(size_t)o.kf]++;
        for (const MapPoint& mp : points)
            if (mp.alive)
                for (const Seen& sn : mp.obs) seen[(size_t)sn.kf] += sn.kf >= k0 ? 1 : 0;
        std::vector<int> local, which, count;
        std::vector<BundleFrame> frames;
        auto take = [&](size_t stride) {
            local.assign(kfs.size(), -1);
            which.clear();
            frames.clear();
            for (size_t k = (size_t)k0; k < kfs.size(); k++) {
                if (seen[k] < 8 || (k - (size_t)k0) % stride) continue;
                local[k] = (int)frames.size();
                which.push_back((int)k);
                frames.push_back(kfs[k].pose);
                frames.back().fixed = frames.size() == 1;
            }
            count.assign(points.size(), 0);
            size_t held = 0, sightings = 0;
            for (const Past& o : past)
                if (points[(size_t)o.point].alive && local[(size_t)o.kf] >= 0) count[(size_t)o.point]++;
            for (size_t p = 0; p < points.size(); p++) {
                if (!points[p].alive) continue;
                for (const Seen& sn : points[p].obs) count[p] += local[(size_t)sn.kf] >= 0 ? 1 : 0;
                if (count[p] >= 2) held++, sightings += (size_t)count[p];
            }
            return held ? (double)sightings / (double)held : 0.0;
        };
        // The whole chunk is solved for its lens alone, on 400 keyframes: all
        // of them moved no path its lens had right. A point seen from sixty
        // keyframes costs the square of that: thinned until it is a dozen.
        size_t stride = whole ? (kfs.size() - (size_t)k0 + 399) / 400 : 1;
        const double seen_from = take(stride);
        if (seen_from > 18 && frames.size() >= 48) take(stride *= std::min<size_t>(8, (size_t)(seen_from / 12)));
        if (frames.size() < 12) return false;
        // A camera that keeps coming back to what it left sees old points at
        // every keyframe, and the reduced system fills: 300 keyframes took
        // 3 s. Loops close at every so many keyframes, as the factoring allows.
        std::vector<int> lo;
        int every = 1;
        auto kept = [&](int kf, size_t p) {
            const int f = local[(size_t)kf];
            return f >= 0 && (lo[p] + kLoopBand >= f || (every > 0 && f % every == 0));
        };
        for (;;) {
            const int nf = (int)frames.size();
            lo.assign(points.size(), nf);
            std::vector<int> near_by(nf), far_off(nf);
            for (int f = 0; f < nf; f++) near_by[(size_t)f] = far_off[(size_t)f] = std::max(0, f - 1);
            auto each = [&](const std::function<void(int, size_t)>& fn) {
                for (const Past& o : past)
                    if (count[(size_t)o.point] >= 2 && local[(size_t)o.kf] >= 0) fn(local[(size_t)o.kf], (size_t)o.point);
                for (size_t p = 0; p < points.size(); p++)
                    if (count[p] >= 2)
                        for (const Seen& sn : points[p].obs)
                            if (local[(size_t)sn.kf] >= 0) fn(local[(size_t)sn.kf], p);
            };
            each([&](int f, size_t p) { lo[p] = std::min(lo[p], f); });
            each([&](int f, size_t p) {
                int& first = lo[p] + kLoopBand < f ? far_off[(size_t)f] : near_by[(size_t)f];
                first = std::min(first, lo[p]);
            });
            // What factoring costs: each of a keyframe's six rows, its width squared.
            auto work = [&](int step) {
                double w = 0;
                for (int f = 0; f < nf; f++) {
                    const int first = step > 0 && f % step == 0 ? std::min(near_by[(size_t)f], far_off[(size_t)f])
                                                              : near_by[(size_t)f];
                    w += 216.0 * (f - first + 1) * (f - first + 1);
                }
                return w;
            };
            for (every = 1; every < nf && work(every) > kSpanWork;) every *= 2;
            if (every >= nf) every = 0;
            if (work(every) <= kSpanWork || frames.size() < 96) break;
            take(stride *= 2);
        }
        // Sightings again, of what stays: a point left with one is no point.
        std::fill(count.begin(), count.end(), 0);
        for (const Past& o : past)
            if (points[(size_t)o.point].alive && kept(o.kf, (size_t)o.point)) count[(size_t)o.point]++;
        for (size_t p = 0; p < points.size(); p++)
            if (points[p].alive)
                for (const Seen& sn : points[p].obs) count[p] += kept(sn.kf, p) ? 1 : 0;
        std::vector<int> plocal(points.size(), -1);
        std::vector<Vec3> X;
        std::vector<size_t> global;
        for (size_t p = 0; p < points.size(); p++)
            if (points[p].alive && count[p] >= 2) {
                plocal[p] = (int)X.size();
                X.push_back(points[p].X);
                global.push_back(p);
            }
        std::vector<ChunkObs> obs;
        auto add = [&](int kf, size_t p, const Pt& px) {
            if (plocal[p] < 0 || !kept(kf, p)) return;
            obs.push_back({local[(size_t)kf], plocal[p], px.x, px.y, kfs[(size_t)kf].slack});
        };
        for (const Past& o : past) add(o.kf, (size_t)o.point, o.px);
        for (size_t p = 0; p < points.size(); p++)
            for (const Seen& sn : points[p].obs) add(sn.kf, p, sn.px);
        // A map started again from a keyframe that had only turned stands
        // where the last one that saw the old map left it: held there.
        std::vector<ChunkTie> ties;
        for (size_t n = 1; n < which.size(); n++) {
            const Keyframe& b = kfs[(size_t)which[n]];
            if (!b.anchor) continue;
            const BundleFrame& a = frames[n - 1];
            ChunkTie t;
            t.i = (int)n - 1;
            t.j = (int)n;
            t.R_ji = mul(b.pose.R, transpose(a.R));
            t.t = mul(a.R, b.pose.c - a.c);
            t.sigma_rot = 0.5 * kDeg;
            t.sigma_pos = 0.05 * std::max(1e-9, (double)traj.frames[b.slot].depth);
            ties.push_back(t);
        }
        const std::vector<BundleFrame> was = frames;
        Camera cam = rig.lens[0].cam;
        ChunkBundleOptions bo;
        bo.huber = 1.5;
        bo.radial_sigma = 0.05;
        // The focal comes in over twenty-odd steps the first times, then few.
        bo.max_iterations = whole ? 6 : lens_fit.calm > 0 ? 8 : 30;
        bo.max_work = 8e5;   // a quarter of a second on eight cores
        bo.refine_lens = bo.refine_centre = lens_fit.active;
        bo.lens_info = lens_fit.calm > 0 ? lens_fit.info : nullptr;
        const Camera nominal = shapedCamera(cam.width, cam.height, cam.focal(), lens_fit.shape);
        bo.radial_at[0] = nominal.k1;
        bo.radial_at[1] = nominal.k2;
        const ChunkBundleResult res = solveChunkBundle(frames, X, obs, ties, cam, bo);
        if (dbg_trace)
            std::fprintf(stderr, "[slam] chunk %d %s at frame %lld: %zu keyframes, %zu points, %zu sightings, %d "
                         "iterations in %.0f ms (loops at every %d), cost %.4g -> %.4g, %.2f -> %.2f px; lens %.1f px, "
                         "k %.4f %.4f, centre %.1f %.1f%s\n", id, whole ? "solved whole" : "solved back",
                         (long long)frame().index, frames.size(), X.size(), obs.size(), res.iterations, res.ms, every,
                         res.cost_before, res.cost_after, res.rms_before, res.rms_after, cam.focal(), cam.k1,
                         cam.k2, cam.cx, cam.cy, res.ok ? "" : " -- not taken");
        if (!res.ok) return false;
        // A focal a quarter off the last, or a lens at the end of what is
        // allowed whose focal moved to get there, is a far scene panned
        // fitting anything: nothing is taken, and the focal is profiled again.
        const bool at_bound = std::fabs(cam.k1 - bo.radial_at[0]) > 0.98 * bo.radial_bound ||
                              std::fabs(cam.k2 - bo.radial_at[1]) > 0.98 * bo.radial_bound;
        const double focal_moved = std::fabs(std::log(cam.focal() / rig.lens[0].cam.focal()));
        if (lens_fit.active && (focal_moved > 0.25 || (at_bound && focal_moved > 0.05))) {
            lens_fit.refused = true;
            return false;
        }
        if (whole) {
            if (lens_fit.active) setLens(cam, lens_fit.shape);
            return true;
        }
        for (size_t i = 0; i < global.size(); i++) points[global[i]].X = X[i];
        // How each solved keyframe moved: a turn, a shift, and the scale of
        // its neighbourhood. A frame takes its two neighbours', blended.
        const size_t n = frames.size();
        std::vector<double> scale(n, 1.0);
        for (size_t i = 0; i < n; i++) {
            const size_t a = i > 0 ? i - 1 : i, b = i + 1 < n ? i + 1 : i;
            const double d0 = (was[b].c - was[a].c).norm(), d1 = (frames[b].c - frames[a].c).norm();
            if (d0 > 1e-12 && d1 > 1e-12) scale[i] = d1 / d0;
        }
        auto moved = [&](size_t i, const TrackedFrame& fr, Mat3& R, Vec3& c) {
            const Mat3 turn = mul(transpose(frames[i].R), was[i].R);
            c = frames[i].c + mul(turn, fr.c - was[i].c) * scale[i];
            R = mul(fr.R, transpose(turn));
        };
        size_t at = 0;
        const size_t s0 = kfs[(size_t)which[0]].slot;
        PathMeter meter;
        meter.total = traj.frames[s0].path;
        for (size_t s = s0; s <= upto && s < traj.frames.size(); s++) {
            TrackedFrame& fr = traj.frames[s];
            if (fr.chunk != id) continue;
            while (at + 1 < n && kfs[(size_t)which[at + 1]].slot <= s) at++;
            const size_t nx = at + 1 < n && kfs[(size_t)which[at]].slot <= s ? at + 1 : at;
            Mat3 Ra, Rb;
            Vec3 ca, cb;
            moved(at, fr, Ra, ca);
            moved(nx, fr, Rb, cb);
            const double ta = kfs[(size_t)which[at]].t, tb = kfs[(size_t)which[nx]].t;
            const double u = nx == at ? 0.0 : std::min(1.0, std::max(0.0, (fr.t - ta) / std::max(1e-9, tb - ta)));
            fr.R = mul(so3Exp(so3Log(mul(Rb, transpose(Ra))) * u), Ra);
            fr.c = ca * (1 - u) + cb * u;
            const double sc = scale[at] * (1 - u) + scale[nx] * u;
            fr.depth = (float)(fr.depth * sc);
            fr.near_depth = (float)(fr.near_depth * sc);
            fr.path = meter.at(fr.c, fr.depth);
        }
        path = meter;
        for (size_t i = 0; i < n; i++) {
            kfs[(size_t)which[i]].pose.R = frames[i].R;
            kfs[(size_t)which[i]].pose.c = frames[i].c;
        }
        for (size_t k = (size_t)k0; k < kfs.size(); k++)
            if (local[k] < 0) {
                kfs[k].pose.R = traj.frames[kfs[k].slot].R;
                kfs[k].pose.c = traj.frames[kfs[k].slot].c;
            }
        pose.R = traj.frames[std::min(upto, traj.frames.size() - 1)].R;
        pose.c = traj.frames[std::min(upto, traj.frames.size() - 1)].c;
        if (lens_fit.active) {
            setLens(cam, lens_fit.shape);
            // What the lens is known by: half each solve's share (half its
            // keyframes were in the last), fading. fitLens keeps it only while
            // solves agree: on a far scene panned they were surely 2x out.
            for (int k = 0; k < 25; k++) lens_fit.info[k] = 0.9 * lens_fit.info[k] + 0.5 * res.lens_info[k];
            lens_fit.solves++;
        }
        tell(TrackEvent::Rewrite);
        return true;
    }

    // The chunk's maps as stretches of posed frames, and the group each ends
    // in (sfm/slam/Gaps.h): judged before anything is scaled, each map in
    // its own unit, since a speed over a depth is the same in any.
    struct MapRun {
        int piece = 0;
        size_t first = 0, last = 0;   // slots
        int group = -1;
        double pace0 = 0, pace1 = 0;  // its pace at its start and its end, slips taken out
    };
    std::vector<MapRun> map_runs;
    std::vector<PosedRun> posed_runs;
    // Per slot from chunk_first, what its step is scaled by to undo a slip of
    // the map's unit, in the unit the map began with (findSlips).
    std::vector<float> slip;
    std::vector<int> piece_slips;     // per map, the steps its unit took
    size_t slips_found = 0;           // ... and the chunk's in all
    double slip_most = 1;             // ... and the largest, as a factor over 1

    // A map's unit slips: its points come out nearer by the keyframe (a wall
    // of like bricks), and speed and depth fall together -- 11 stretches of
    // one clip, each a slip by its reference. A pause leaves the depth alone.
    void findSlips(size_t upto) {
        const int id = (int)traj.chunks.size() - 1;
        slip.assign(upto + 1 > chunk_first ? upto + 1 - chunk_first : 0, 1.0f);
        slips_found = 0;
        slip_most = 1;
        const size_t np = (size_t)pieces + 1;
        piece_slips.assign(np, 0);
        std::vector<std::vector<size_t>> at(np);
        for (size_t s = chunk_first; s <= upto && s < traj.frames.size(); s++) {
            const TrackedFrame& f = traj.frames[s];
            if (f.chunk == id && f.status == FrameStatus::Tracked && f.piece >= 0 && (size_t)f.piece < np)
                at[(size_t)f.piece].push_back(s);
        }
        std::vector<double> speed, local, deep, win, all;
        for (size_t p = 0; p < np; p++) {
            const std::vector<size_t>& a = at[p];
            const size_t m = a.size();
            if (m < 60) continue;
            const size_t sec = std::max<size_t>(
                8, (size_t)std::lround((double)(m - 1) / std::max(1e-6, traj.frames[a[m - 1]].t - traj.frames[a[0]].t)));
            speed.assign(m, -1.0);
            for (size_t i = 1; i < m; i++) {
                const TrackedFrame& f0 = traj.frames[a[i - 1]];
                const TrackedFrame& f1 = traj.frames[a[i]];
                if (a[i] == a[i - 1] + 1 && f1.t > f0.t) speed[i] = (f1.c - f0.c).norm() / (f1.t - f0.t);
            }
            // Per frame, the log of the median speed over a second either
            // side and of the depth: what sfm/slam/Slips.h looks for steps in.
            local.assign(m, kNoReading);
            deep.assign(m, kNoReading);
            for (size_t i = 0; i < m; i++) {
                win.clear();
                for (size_t j = i > sec ? i - sec : 1; j < m && j <= i + sec; j++)
                    if (speed[j] >= 0) win.push_back(speed[j]);
                const double v = win.size() >= 2 * sec / 3 ? medianOf(win) : 0.0;
                if (v > 0) local[i] = std::log(v);
                if (traj.frames[a[i]].depth > 0) deep[i] = std::log((double)traj.frames[a[i]].depth);
            }
            SlipRule rule;
            rule.least = kSlip;
            rule.seconds = kStepSeconds;
            int steps = 0;
            double largest = 0;
            const std::vector<double> shift = unitSteps(local, deep, sec, rule, &steps, &largest);
            piece_slips[p] += steps;
            slips_found += (size_t)steps;
            slip_most = std::max(slip_most, std::exp(largest));
            // ... and a burst over kSlip times the map's usual speed, however
            // short: a second of it is a dash across the room.
            all.clear();
            for (size_t i = 1; i < m; i++)
                if (speed[i] >= 0) all.push_back(speed[i] * std::exp(-shift[i]));
            double usual = 0;
            if (all.size() >= 60) {
                std::nth_element(all.begin(), all.begin() + (std::ptrdiff_t)(all.size() * 3 / 4), all.end());
                usual = all[all.size() * 3 / 4];
            }
            for (size_t i = 0; i < m; i++) {
                double f = std::exp(-shift[i]);
                if (usual > 0 && local[i] < 0.1 * kNoReading && std::exp(local[i]) * f > kSlip * usual)
                    f = usual / std::exp(local[i]);
                slip[a[i] - chunk_first] = (float)f;
            }
        }
        // A frame no map posed takes the factor of the posed one before it.
        const size_t n = slip.size();
        float last = 1.0f;
        for (size_t s = 0; s < n; s++) {
            const TrackedFrame& f = traj.frames[chunk_first + s];
            if (f.chunk == id && f.status == FrameStatus::Tracked) last = slip[s];
            else slip[s] = last;
        }
        if (dbg_trace && slips_found)
            std::fprintf(stderr, "[slam] chunk %d: %zu slip(s) of a map's unit taken out, the largest x%.3g\n", id,
                         slips_found, slip_most);
    }

    // The usual speed (upper quartile over half-second steps) and the scene's
    // depth of run `r` between two times; over the whole run where that is
    // too short to say, and 0 where the run is.
    void paceOf(const MapRun& r, double ta, double tb, bool calmed, double& pace, double& depth) const {
        const size_t k = 15;
        std::vector<double> speed, deep;
        for (int pass = 0; pass < 2 && speed.size() < (pass ? 8u : 20u); pass++) {
            speed.clear();
            deep.clear();
            for (size_t s = r.first; s <= r.last; s++) {
                const TrackedFrame& a = traj.frames[s];
                if (a.status != FrameStatus::Tracked || a.piece != r.piece) continue;
                if (pass == 0 && (a.t < ta || a.t > tb)) continue;
                if (a.depth > 0) deep.push_back(a.depth);
                if (s + k > r.last) continue;
                const TrackedFrame& b = traj.frames[s + k];
                if (b.status != FrameStatus::Tracked || b.piece != r.piece || !(b.t > a.t) || (!pass && b.t > tb))
                    continue;
                double share = 1;
                if (calmed) {
                    share = 0;
                    for (size_t j = s + 1; j <= s + k; j++) share += slip[j - chunk_first];
                    share /= (double)k;
                }
                speed.push_back((b.c - a.c).norm() / (b.t - a.t) * share);
            }
        }
        pace = depth = 0;
        if (speed.size() < 8) return;
        std::nth_element(speed.begin(), speed.begin() + (std::ptrdiff_t)(speed.size() * 3 / 4), speed.end());
        pace = speed[speed.size() * 3 / 4];
        depth = medianOf(deep);
    }

    void groupMaps(size_t upto) {
        map_runs.clear();
        posed_runs.clear();
        if (!alone) return;
        const int id = (int)traj.chunks.size() - 1;
        const TrackedFrame* prev = nullptr;
        for (size_t s = chunk_first; s <= upto && s < traj.frames.size(); s++) {
            const TrackedFrame& f = traj.frames[s];
            if (f.chunk != id || f.status != FrameStatus::Tracked) continue;
            if (map_runs.empty() || map_runs.back().piece != f.piece) {
                map_runs.push_back({f.piece, s, s, -1, 0.0, 0.0});
                posed_runs.emplace_back();
                posed_runs.back().t0 = f.t;
                posed_runs.back().R0 = f.R;
                prev = nullptr;
            }
            PosedRun& r = posed_runs.back();
            if (prev && f.t > prev->t) r.seconds += std::min(f.t - prev->t, 0.5);
            map_runs.back().last = s;
            r.t1 = f.t;
            r.R1 = f.R;
            prev = &f;
        }
        // The last half second before a map is lost is the map bending.
        findSlips(upto);
        for (size_t i = 0; i < map_runs.size(); i++) {
            PosedRun& r = posed_runs[i];
            double depth = 0;
            paceOf(map_runs[i], r.t0, r.t0 + kJoinSeconds, false, r.pace0, r.depth0);
            paceOf(map_runs[i], r.t1 - 0.5 - kJoinSeconds, r.t1 - 0.5, false, r.pace1, r.depth1);
            paceOf(map_runs[i], r.t0, r.t0 + kJoinSeconds, true, map_runs[i].pace0, depth);
            paceOf(map_runs[i], r.t1 - 0.5 - kJoinSeconds, r.t1 - 0.5, true, map_runs[i].pace1, depth);
        }
        // Two runs of one map are tied by it, with what lies between; so are
        // the two sides of a scale that was read.
        for (size_t i = 0; i < map_runs.size(); i++) {
            for (size_t j = map_runs.size(); j-- > i + 1;)
                if (map_runs[j].piece == map_runs[i].piece) {
                    for (size_t k = i; k < j; k++) posed_runs[k].tied = true;
                    break;
                }
            const size_t p = (size_t)map_runs[i].piece;
            if (i > 0 && p < piece_start.size() && piece_start[p].read &&
                map_runs[i].first == kfs[piece_start[p].kf].slot)
                posed_runs[i - 1].tied = true;
        }
        GapRule rule;
        rule.max_parallax = opt.bridge_parallax;
        rule.max_turn = opt.bridge_turn_deg * kDeg;
        rule.min_seconds = opt.min_chunk_seconds;
        const std::vector<int> group = groupAcrossGaps(posed_runs, rule);
        for (size_t i = 0; i < map_runs.size(); i++) map_runs[i].group = group[i];
        if (dbg_trace >= 2)
            for (size_t i = 1; i < map_runs.size(); i++)
                std::fprintf(stderr, "[slam] chunk %d gap before frame %lld: %.2f s, %.0f deg, asks x%.2f of what is "
                             "bridged%s\n", id, (long long)traj.frames[map_runs[i].first].index,
                             posed_runs[i].t0 - posed_runs[i - 1].t1,
                             so3Log(mul(posed_runs[i].R0, transpose(posed_runs[i - 1].R1))).norm() / kDeg,
                             gapCost(posed_runs[i - 1], posed_runs[i], rule), posed_runs[i - 1].tied ? " (tied)" : "");
    }

    // Guessed scales compound (nineteen maps of a hall: 139,000-fold). A map
    // started again is scaled to go on at the pace the one before it had:
    // off by x1.14 over 51 restarts with a reference, the depth's guess x1.6.
    void evenPieces(size_t upto) {
        even_scale = 1;
        if (!alone || map_runs.empty()) return;
        const int id = (int)traj.chunks.size() - 1;
        const size_t np = (size_t)pieces + 1;
        // The usual speed of each whole map, for one too short to say at its ends.
        std::vector<std::vector<double>> speed(np);
        std::vector<size_t> posed(np, 0);
        const size_t k = 15;
        for (size_t s = chunk_first; s <= upto && s < traj.frames.size(); s++) {
            const TrackedFrame& a = traj.frames[s];
            if (a.chunk != id || a.status != FrameStatus::Tracked) continue;
            posed[(size_t)a.piece]++;
            if (s + k > upto) continue;
            const TrackedFrame& b = traj.frames[s + k];
            if (b.chunk == id && b.status == FrameStatus::Tracked && b.piece == a.piece && b.t > a.t)
                speed[(size_t)a.piece].push_back((b.c - a.c).norm() / (b.t - a.t) * slip[s + k - chunk_first]);
        }
        std::vector<double> usual(np, 0.0);
        for (size_t p = 0; p < np; p++)
            if (speed[p].size() >= 30) {
                std::nth_element(speed[p].begin(), speed[p].begin() + (std::ptrdiff_t)(speed[p].size() * 3 / 4),
                                 speed[p].end());
                usual[p] = speed[p][speed[p].size() * 3 / 4];
            }
        std::vector<double> scale(np, 1.0);
        std::vector<char> seen(np, 0);
        seen[(size_t)map_runs[0].piece] = 1;
        for (size_t r = 1; r < map_runs.size(); r++) {
            const size_t p = (size_t)map_runs[r].piece, q = (size_t)map_runs[r - 1].piece;
            if (seen[p]) continue;
            seen[p] = 1;
            const bool read = p < piece_start.size() && piece_start[p].read;
            const double whole = usual[q] > 0 && usual[p] > 0 ? usual[q] / usual[p] : 0.0;
            const bool said = read || (map_runs[r - 1].pace1 > 0 && map_runs[r].pace0 > 0);
            double ratio = read || !said ? 1.0 : map_runs[r - 1].pace1 / map_runs[r].pace0;
            // A map that shrank before it was lost (x3300 once), or after it
            // began, says nothing at that end: far off the whole maps' paces,
            // those stand. So do they where the ends were too short to say.
            if (whole > 0 && (!said || ratio > kSlip * whole || ratio * kSlip < whole)) ratio = whole;
            scale[p] = scale[q] * ratio;
        }
        // ... and each group to one unit a second of its own usual speed, so
        // that chunks with no scale between them are drawn alike; a camera
        // turning on the spot has none, and its scene is drawn kUnitDepth deep.
        int groups = 0;
        for (const MapRun& r : map_runs) groups = std::max(groups, r.group + 1);
        std::vector<std::vector<double>> gs((size_t)groups), gd((size_t)groups);
        for (const MapRun& r : map_runs) {
            if (r.group < 0) continue;
            for (size_t s = r.first; s <= r.last; s++) {
                const TrackedFrame& a = traj.frames[s];
                if (a.status != FrameStatus::Tracked || a.piece != r.piece) continue;
                const double to = scale[(size_t)r.piece] * slip[s - chunk_first];
                if (a.depth > 0) gd[(size_t)r.group].push_back(a.depth * to);
                if (s + k > r.last) continue;
                const TrackedFrame& b = traj.frames[s + k];
                if (b.status == FrameStatus::Tracked && b.piece == r.piece && b.t > a.t)
                    gs[(size_t)r.group].push_back((b.c - a.c).norm() / (b.t - a.t) * to);
            }
        }
        std::vector<double> unit((size_t)groups, 1.0);
        for (size_t g = 0; g < (size_t)groups; g++) {
            if (gs[g].size() < 30) continue;
            std::nth_element(gs[g].begin(), gs[g].begin() + (std::ptrdiff_t)(gs[g].size() * 3 / 4), gs[g].end());
            const double pace = gs[g][gs[g].size() * 3 / 4], deep = medianOf(gd[g]);
            if (pace > 0) unit[g] = deep > 0 ? std::min(1.0 / pace, kUnitDepth / deep) : 1.0 / pace;
        }
        // A map of no group (given up) is drawn at the scale it was set down at.
        double last_unit = groups > 0 ? unit[0] : 1.0;
        std::fill(seen.begin(), seen.end(), 0);
        for (const MapRun& r : map_runs) {
            if (r.group >= 0) last_unit = unit[(size_t)r.group];
            if (seen[(size_t)r.piece]) continue;
            scale[(size_t)r.piece] *= last_unit;
            seen[(size_t)r.piece] = 1;
        }
        struct Move {
            double scale = 1;
            Vec3 from{0, 0, 0}, to{0, 0, 0};   // x -> to + scale (x - from)
        };
        std::vector<Move> move(np);
        auto moved = [&](size_t p, const Vec3& x) { return move[p].to + (x - move[p].from) * move[p].scale; };
        for (size_t p = 0; p < np; p++) {
            const PieceStart& ps = piece_start[p];
            const size_t parent = p == 0 ? 0 : (size_t)traj.frames[ps.held].piece;
            // One that posed no frame takes the scale of the map it began in.
            move[p].scale = posed[p] > 0 || p == 0 ? scale[p] : move[std::min(parent, p - 1)].scale;
            move[p].from = p == 0 ? traj.frames[chunk_first].c : kfs[ps.kf].pose.c;
            // Its first keyframe goes where the map before it last had the
            // camera: a solve may since have shifted that keyframe, in its own
            // unit. Pieces come in the order they began: the parent is settled.
            move[p].to = p == 0 || parent >= p ? move[p].from : moved(parent, traj.frames[ps.held].c);
        }
        if (dbg_trace) {
            std::fprintf(stderr, "[slam] chunk %d maps scaled to go on at one pace:", id);
            for (size_t p = 0; p < np; p++)
                if (posed[p]) std::fprintf(stderr, " %zu:x%.3g", p, move[p].scale);
            std::fprintf(stderr, "\n");
        }
        for (Keyframe& kf : kfs) kf.pose.c = moved((size_t)kf.piece, kf.pose.c);
        for (MapPoint& mp : points) mp.X = moved((size_t)mp.piece, mp.X);
        PathMeter meter;
        for (size_t s = chunk_first; s <= upto && s < traj.frames.size(); s++) {
            TrackedFrame& fr = traj.frames[s];
            if (fr.chunk != id) continue;
            const size_t p = (size_t)fr.piece;
            fr.c = moved(p, fr.c);
            fr.depth = (float)(fr.depth * move[p].scale);
            fr.near_depth = (float)(fr.near_depth * move[p].scale);
            fr.path = meter.at(fr.c, fr.depth);
        }
        pose.c = moved((size_t)piece, pose.c);
        even_scale = move[(size_t)piece].scale;
        tell(TrackEvent::Rewrite);
    }

    // The unit also wanders, fourfold over minutes of far walls and fast pans.
    // Within a piece each stretch is drawn at the chunk's usual pace, taken
    // over kPaceWindow seconds; over kPaceShort, only where far off it.
    void evenPace(const std::vector<size_t>& at, std::vector<double>& factor) {
        const double before = *std::min_element(factor.begin(), factor.end());
        double lo = 1, hi = 1;
        pacePass(at, factor, kPaceWindow, 1.0, 1.0, lo, hi);
        pacePass(at, factor, kPaceShort, kPaceNear, kPaceFar, lo, hi);
        if (dbg_trace && hi > lo)
            std::fprintf(stderr, "[slam] chunk %d: paced over %.0f and %.0f s windows, steps scaled x%.2f to x%.2f%s\n",
                         (int)traj.chunks.size() - 1, kPaceWindow, kPaceShort, lo, hi,
                         before < 1 ? " past the slips" : "");
    }

    // One window length: the upper quartile of half-second speeds in it is
    // the pace; a pace within `near` of the usual is left, from `far` it is met.
    void pacePass(const std::vector<size_t>& at, std::vector<double>& factor, double window, double near_by,
                  double far_off, double& lo, double& hi) {
        const size_t n = at.size(), k = 15;
        auto fr = [&](size_t i) -> const TrackedFrame& { return traj.frames[at[i]]; };
        std::vector<double> reach(n + 1, 0.0);
        for (size_t i = 1; i < n; i++)
            reach[i] = reach[i - 1] + (fr(i).c - fr(i - 1).c).norm() * factor[i];
        std::vector<double> speed(n, -1.0), all;
        for (size_t i = 0; i + k < n; i++) {
            const TrackedFrame& a = fr(i);
            const TrackedFrame& b = fr(i + k);
            if (a.status != FrameStatus::Tracked || b.status != FrameStatus::Tracked || a.piece != b.piece ||
                !(b.t > a.t) || at[i + k] - at[i] != k)
                continue;
            speed[i] = (reach[i + k] - reach[i]) / (b.t - a.t);
            all.push_back(speed[i]);
        }
        if (all.size() < 240) return;
        std::nth_element(all.begin(), all.begin() + (std::ptrdiff_t)(all.size() * 3 / 4), all.end());
        const double usual = all[all.size() * 3 / 4];
        if (!(usual > 0)) return;
        const double band = std::log(far_off) - std::log(near_by);
        // A piece at a time: knots five seconds apart, each the pace of the
        // window about it, slid back inside the piece at its ends.
        std::vector<double> win, knot_t, knot_f;
        for (size_t i0 = 0; i0 < n;) {
            size_t i1 = i0;
            while (i1 + 1 < n && fr(i1 + 1).piece == fr(i0).piece) i1++;
            const double t0 = fr(i0).t, t1 = fr(i1).t;
            knot_t.clear();
            knot_f.clear();
            for (double t = t0; t1 - t0 > window && t <= t1 + 5; t += 5) {
                const double a = std::clamp(t - 0.5 * window, t0, t1 - window), b = a + window;
                win.clear();
                for (size_t i = i0; i <= i1; i++)
                    if (speed[i] >= 0 && fr(i).t >= a && fr(i).t <= b) win.push_back(speed[i]);
                double f = 1;
                if ((double)win.size() >= 8 * window) {
                    std::nth_element(win.begin(), win.begin() + (std::ptrdiff_t)(win.size() * 3 / 4), win.end());
                    const double pace = win[win.size() * 3 / 4];
                    const double off = pace > 0 ? std::log(usual / pace) : 0.0;
                    const double share = band > 0 ? std::clamp((std::fabs(off) - std::log(near_by)) / band, 0.0, 1.0) : 1.0;
                    f = std::clamp(std::exp(share * off), 1.0 / kPaceMost, kPaceMost);
                }
                knot_t.push_back(t);
                knot_f.push_back(f);
            }
            for (size_t i = i0, j = 0; i <= i1 && knot_t.size() >= 2; i++) {
                while (j + 2 < knot_t.size() && knot_t[j + 1] < fr(i).t) j++;
                const double u = std::clamp((fr(i).t - knot_t[j]) / (knot_t[j + 1] - knot_t[j]), 0.0, 1.0);
                const double f = knot_f[j] + (knot_f[j + 1] - knot_f[j]) * u;
                factor[i] *= f;
                lo = std::min(lo, f);
                hi = std::max(hi, f);
            }
            i0 = i1 + 1;
        }
    }

    // The chunk's path laid again from its steps, each scaled by what the
    // slips and the pace say, and every point with the keyframe that made it.
    void layEvened(size_t upto) {
        if (!alone) return;
        const int id = (int)traj.chunks.size() - 1;
        std::vector<size_t> at;
        for (size_t s = chunk_first; s <= upto && s < traj.frames.size(); s++)
            if (traj.frames[s].chunk == id) at.push_back(s);
        if (at.size() < 60) return;
        const size_t n = at.size();
        std::vector<double> factor(n, 1.0);
        for (size_t i = 0; i < n; i++) factor[i] = slip[at[i] - chunk_first];
        evenPace(at, factor);
        // A step no map posed both ends of (a start's baseline, a gap found
        // across) is in the unit of the piece's steps that follow it.
        for (size_t i = n - 1; i-- > 1;) {
            const TrackedFrame& a = traj.frames[at[i - 1]];
            const TrackedFrame& b = traj.frames[at[i]];
            const bool measured = a.status == FrameStatus::Tracked && b.status == FrameStatus::Tracked && a.piece == b.piece;
            if (!measured && traj.frames[at[i + 1]].piece == b.piece) factor[i] = factor[i + 1];
        }
        bool any = false;
        for (double f : factor) any = any || f != 1.0;
        if (!any) return;
        auto fr = [&](size_t i) -> TrackedFrame& { return traj.frames[at[i]]; };
        // Slot -> where it was and is, for the keyframes and their points.
        std::vector<Vec3> was(n), now(n);
        PathMeter meter;
        Vec3 prev_raw = fr(0).c, prev = fr(0).c;
        was[0] = now[0] = prev;
        fr(0).path = meter.at(prev, fr(0).depth);
        for (size_t i = 1; i < n; i++) {
            TrackedFrame& f = fr(i);
            const Vec3 raw = f.c;
            was[i] = raw;
            f.c = prev + (raw - prev_raw) * factor[i];
            now[i] = f.c;
            f.depth = (float)(f.depth * factor[i]);
            f.near_depth = (float)(f.near_depth * factor[i]);
            f.path = meter.at(f.c, f.depth);
            prev_raw = raw;
            prev = f.c;
        }
        std::vector<size_t> kf_at(kfs.size(), n);
        for (size_t k = 0; k < kfs.size(); k++) {
            const auto it = std::lower_bound(at.begin(), at.end(), kfs[k].slot);
            if (it != at.end() && *it == kfs[k].slot) kf_at[k] = (size_t)(it - at.begin());
        }
        for (MapPoint& mp : points) {
            const size_t i = (size_t)mp.born < kf_at.size() ? kf_at[(size_t)mp.born] : n;
            if (i < n) mp.X = now[i] + (mp.X - was[i]) * factor[i];
        }
        for (size_t k = 0; k < kfs.size(); k++)
            if (kf_at[k] < n) kfs[k].pose.c = now[kf_at[k]];
        pose.c = pose.c + (prev - prev_raw);
        tell(TrackEvent::Rewrite);
    }

    // Images alone, a chunk that posed frames for a few seconds between two
    // blind stretches is given up where another held for longer: its frames
    // are the reconstruction's to place, as the blind ones are.
    void dropShortChunks() {
        if (!alone || traj.chunks.size() < 2 || traj.frames.size() < 2) return;
        const double dt = (traj.frames.back().t - traj.frames.front().t) / (double)(traj.frames.size() - 1);
        std::vector<size_t> posed(traj.chunks.size(), 0);
        for (const TrackedFrame& fr : traj.frames)
            if (fr.chunk >= 0 && fr.status == FrameStatus::Tracked) posed[(size_t)fr.chunk]++;
        std::vector<int> to(traj.chunks.size(), -1);
        int kept = 0;
        for (size_t c = 0; c < posed.size(); c++)
            if ((double)posed[c] * dt >= opt.min_chunk_seconds) to[c] = kept++;
        if (kept == 0 || kept == (int)posed.size()) return;
        if (dbg_trace)
            std::fprintf(stderr, "[slam] %zu chunk(s) that posed under %.0f s given up, %d kept\n",
                         posed.size() - (size_t)kept, opt.min_chunk_seconds, kept);
        for (TrackedFrame& fr : traj.frames) {
            if (fr.chunk < 0) continue;
            fr.chunk = to[(size_t)fr.chunk];
            if (fr.chunk >= 0) continue;
            if (fr.status == FrameStatus::Tracked) stats.tracked--;
            fr.status = FrameStatus::Untracked;
            fr.keyframe = false;
        }
        chunk_points.resize(posed.size());
        chunk_point_ids.resize(posed.size());
        chunk_point_slots.resize(posed.size());
        for (size_t c = 0; c < posed.size(); c++)
            if (to[c] >= 0 && (size_t)to[c] != c) {
                traj.chunks[(size_t)to[c]] = traj.chunks[c];
                chunk_points[(size_t)to[c]] = std::move(chunk_points[c]);
                chunk_point_ids[(size_t)to[c]] = std::move(chunk_point_ids[c]);
                chunk_point_slots[(size_t)to[c]] = std::move(chunk_point_slots[c]);
            }
        traj.chunks.resize((size_t)kept);
        chunk_points.resize((size_t)kept);
        chunk_point_ids.resize((size_t)kept);
        chunk_point_slots.resize((size_t)kept);
        stats.chunks = kept;
        tell(TrackEvent::Rewrite);
    }

    // How often the size of runs `a`..`b` rests on the pace alone (TrackedChunk).
    void trustOf(size_t a, size_t b, TrackedChunk& c) const {
        c.joins = c.slips = 0;
        std::vector<char> seen((size_t)pieces + 1, 0);
        for (size_t r = a; r <= b && r < map_runs.size(); r++) {
            const size_t p = (size_t)map_runs[r].piece;
            if (seen[p]) continue;
            seen[p] = 1;
            c.slips += p < piece_slips.size() ? piece_slips[p] : 0;
            if (r > a && !(p < piece_start.size() && piece_start[p].read)) c.joins++;
        }
    }

    // Images alone, the chunk's maps were each set down where the last was
    // lost. Those groupMaps() left in one group are written as one chunk,
    // their maps numbered from 0; a group of its own is a chunk of its own.
    void splitAtGaps(size_t upto) {
        if (alone && !map_runs.empty()) trustOf(0, map_runs.size() - 1, traj.chunks.back());
        if (!alone || pieces == 0 || map_runs.size() < 2) return;
        const int id = (int)traj.chunks.size() - 1;
        const std::vector<MapRun>& runs = map_runs;
        const std::vector<PosedRun>& posed = posed_runs;
        std::vector<int> group(runs.size());
        for (size_t k = 0; k < runs.size(); k++) group[k] = runs[k].group;
        struct Kept {
            size_t a = 0, b = 0;   // runs, inclusive
            double seconds = 0;
        };
        std::vector<Kept> kept;
        std::vector<int> to_chunk(runs.size(), -1);
        for (size_t k = 0; k < runs.size(); k++) {
            if (group[k] < 0) continue;
            if ((size_t)group[k] >= kept.size()) kept.push_back({k, k, 0.0});
            kept[(size_t)group[k]].b = k;
            kept[(size_t)group[k]].seconds += posed[k].seconds;
            to_chunk[k] = id + group[k];
        }
        if (kept.size() == 1 && kept[0].a == 0 && kept[0].b + 1 == runs.size()) return;
        if (dbg_trace) {
            std::fprintf(stderr, "[slam] chunk %d: %zu maps in %zu stretches, parted into %zu chunk(s) at its gaps:",
                         id, (size_t)pieces + 1, runs.size(), kept.size());
            for (const Kept& g : kept)
                std::fprintf(stderr, " [%lld..%lld %.0f s]", (long long)traj.frames[runs[g.a].first].index,
                             (long long)traj.frames[runs[g.b].last].index, g.seconds);
            std::fprintf(stderr, "\n");
        }
        // Frames: those of a kept group and between its runs take its chunk,
        // with its maps numbered from 0; the rest have no pose to offer.
        const TrackedChunk whole = traj.chunks.back();
        const std::vector<Vec3> cloud = std::move(chunk_points.back());
        const std::vector<uint32_t> ids = std::move(chunk_point_ids.back());
        const std::vector<uint32_t> made = std::move(chunk_point_slots.back());
        traj.chunks.pop_back();
        chunk_points.pop_back();
        chunk_point_ids.pop_back();
        chunk_point_slots.pop_back();
        std::vector<int> piece_chunk((size_t)pieces + 1, -1), piece_as((size_t)pieces + 1, -1);
        size_t s = chunk_first;
        for (const Kept& g : kept) {
            const int c = (int)traj.chunks.size();
            TrackedChunk tc = whole;
            tc.first = runs[g.a].first;
            tc.last = runs[g.b].last;
            tc.keyframes = 0;
            trustOf(g.a, g.b, tc);
            for (; s < tc.first; s++) dropFrame(id, s);
            int numbered = 0;
            for (; s <= tc.last; s++) {
                TrackedFrame& f = traj.frames[s];
                if (f.chunk != id) continue;
                f.chunk = c;
                tc.keyframes += f.keyframe ? 1 : 0;
                if (f.piece < 0 || f.piece > pieces) continue;
                if (piece_as[(size_t)f.piece] < 0 || piece_chunk[(size_t)f.piece] != c) {
                    // A blind frame before the group's first map counts as that map's.
                    piece_chunk[(size_t)f.piece] = c;
                    piece_as[(size_t)f.piece] = numbered++;
                }
                f.piece = piece_as[(size_t)f.piece];
            }
            traj.chunks.push_back(tc);
            chunk_points.emplace_back();
            chunk_point_ids.emplace_back();
            chunk_point_slots.emplace_back();
        }
        for (; s <= upto && s < traj.frames.size(); s++) dropFrame(id, s);
        for (size_t k = 0; k < runs.size(); k++)
            if (to_chunk[k] >= 0) piece_chunk[(size_t)runs[k].piece] = to_chunk[k];
            else if (piece_chunk[(size_t)runs[k].piece] < id) piece_chunk[(size_t)runs[k].piece] = -1;
        for (size_t i = 0; i < cloud.size(); i++) {
            const MapPoint& mp = points[ids[i] - map_base];
            const int c = mp.piece >= 0 && mp.piece <= pieces ? piece_chunk[(size_t)mp.piece] : -1;
            if (c < id) continue;
            chunk_points[(size_t)c].push_back(cloud[i]);
            chunk_point_ids[(size_t)c].push_back(ids[i]);
            chunk_point_slots[(size_t)c].push_back(made[i]);
        }
        stats.chunks += (int64_t)kept.size() - 1;
        tell(TrackEvent::Rewrite);
    }

    // A frame of chunk `id` that ends up in none.
    void dropFrame(int id, size_t s) {
        TrackedFrame& f = traj.frames[s];
        if (f.chunk != id) return;
        if (f.status == FrameStatus::Tracked) stats.tracked--;
        f.chunk = -1;
        f.status = FrameStatus::Untracked;
        f.keyframe = false;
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
            groupMaps(upto);
            evenPieces(upto);
            if (lens_fit.active) solveSpan(0, upto, true);
            layEvened(upto);
            if (dbg_trace && reuse_points)
                std::fprintf(stderr, "[slam] chunk %d: older points looked for at %zu keyframes, %zu found again\n", id,
                             again_tried, again_found);
            again_tried = again_found = 0;
            std::vector<Vec3> cloud;
            std::vector<uint32_t> ids, made;
            for (size_t i = 0; i < points.size(); i++)
                if (points[i].alive) {
                    cloud.push_back(points[i].X);
                    ids.push_back((uint32_t)(map_base + i));
                    made.push_back((uint32_t)kfs[(size_t)points[i].born].slot);
                }
            chunk_points.resize(traj.chunks.size());
            chunk_points.back() = std::move(cloud);
            chunk_point_ids.resize(traj.chunks.size());
            chunk_point_ids.back() = std::move(ids);
            chunk_point_slots.resize(traj.chunks.size());
            chunk_point_slots.back() = std::move(made);
            stats.chunks++;
            if (gyro_ok && imu && !spirula::env("SLAM_NO_ACCEL")) {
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
            splitAtGaps(upto);
            tell(TrackEvent::ChunkEnd);
        }
        state = State::Idle;
    }

    // ---- frame to frame -------------------------------------------------

    // `delta` is rig now <- rig a frame ago, as well as it is known.
    void trackFeatures(const Mat3& delta) {
        const KltOptions ko;
        std::vector<uint8_t> keep(feats.size(), 0);
        std::vector<double> moved(feats.size());
        // Guess, follow and unproject a feature in one go, every lens's together.
        const int tasks = ((int)feats.size() + kTrackGrain - 1) / kTrackGrain;
        bacpu::Pool::get().run(tasks, [&](int task, int) {
            const size_t lo = (size_t)task * kTrackGrain, hi = std::min(feats.size(), lo + kTrackGrain);
            for (size_t i = lo; i < hi; i++) {
                Feature& f = feats[i];
                const TrackLens& l = rig.lens[f.lens];
                Pt to;
                if (!l.project(mul(delta, f.b), to)) to = f.px;
                if (!trackPoint(prev_pyr[f.lens], cur_pyr[f.lens], f.px, to, ko)) continue;
                const int x = (int)std::lround(to.x), y = (int)std::lround(to.y);
                if (x < 0 || y < 0 || x >= l.cam.width || y >= l.cam.height) continue;
                if (!l.mask.empty() && !l.mask[(size_t)y * l.cam.width + x]) continue;
                moved[i] = std::hypot(to.x - f.px.x, to.y - f.px.y);
                f.px = to;
                f.b = l.bearing(to);
                keep[i] = 1;
            }
        });
        std::vector<double> flow;
        for (size_t i = 0; i < feats.size(); i++)
            if (keep[i]) flow.push_back(moved[i]);
        if (flow.size() >= 8) frame().flow = (float)medianOf(flow);
        if (keys && feats.size() >= 40 && flow.size() * 2 < feats.size()) followByKeys(delta, keep);
        size_t out = 0;
        for (size_t i = 0; i < feats.size(); i++)
            if (keep[i]) {
                if (out != i) feats[out] = std::move(feats[i]);
                out++;
            }
        feats.resize(out);
    }

    // The picture moved further than windows can be followed: those lost are
    // followed again, each from where the keypoints around it went.
    void followByKeys(const Mat3& delta, std::vector<uint8_t>& keep) {
        std::vector<FrameKeys> now;
        if (before_at + 1 != slot() || before_keys.empty()) {
            prev_pyr.swap(cur_pyr);
            const bool ok = readKeys(before_keys);
            prev_pyr.swap(cur_pyr);
            if (!ok) return;
        }
        if (!readKeys(now)) return;
        std::vector<std::vector<KeyShift>> shifts(rig.lens.size());
        size_t matched = 0;
        for (size_t l = 0; l < rig.lens.size(); l++) {
            shifts[l] = matchFrames(rig.lens[l], before_keys[l], now[l], delta, 160);
            matched += shifts[l].size();
        }
        const KltOptions ko;
        std::vector<uint8_t> again(feats.size(), 0);
        bacpu::Pool::get().run(((int)feats.size() + kTrackGrain - 1) / kTrackGrain, [&](int task, int) {
            const size_t lo = (size_t)task * kTrackGrain, hi = std::min(feats.size(), lo + kTrackGrain);
            for (size_t i = lo; i < hi; i++) {
                Feature& f = feats[i];
                const TrackLens& l = rig.lens[f.lens];
                Pt by;
                bool exact = false;
                if (keep[i] || !shiftAt(shifts[f.lens], f.px, by, exact)) continue;
                Pt to{f.px.x + by.x, f.px.y + by.y};
                if (!trackPoint(prev_pyr[f.lens], cur_pyr[f.lens], f.px, to, ko) && !exact) continue;
                const int x = (int)std::lround(to.x), y = (int)std::lround(to.y);
                if (x < 0 || y < 0 || x >= l.cam.width || y >= l.cam.height) continue;
                if (!l.mask.empty() && !l.mask[(size_t)y * l.cam.width + x]) continue;
                f.px = to;
                f.b = l.bearing(to);
                keep[i] = again[i] = 1;
            }
        });
        before_keys = std::move(now);
        before_at = slot();
        if (dbg_trace) {
            size_t left = 0, more = 0;
            for (size_t i = 0; i < keep.size(); i++) left += keep[i], more += again[i];
            std::fprintf(stderr, "[slam] frame %lld: %zu of %zu features followed, %zu more by %zu keypoints\n",
                         (long long)frame().index, left - more, keep.size(), more, matched);
        }
    }

    // ---- starting a map, and starting it again ------------------------------

    // Rig now <- rig at the last keyframe, by what the features agree on.
    bool turnSinceKeyframe(Mat3& R) const {
        std::vector<Vec3> a, b;
        a.reserve(feats.size());
        b.reserve(feats.size());
        for (const Feature& f : feats) {
            a.push_back(f.b_kf);
            b.push_back(f.b);
        }
        std::vector<char> mask;
        const int in = fitRotation(a, b, 3 * errRad(), (unsigned)traj.frames.back().index, R, mask);
        return in >= 20 && in * 5 >= (int)a.size() * 2;
    }

    // Rig now <- rig a frame ago where no features say: the turn that slides
    // the whole of the last picture onto this one. Good to a third of a degree.
    bool turnByPicture(Mat3& R) const {
        if (rig.lens.size() != 1 || prev_pyr.empty() || prev_pyr[0].empty()) return false;
        Pt shift;
        if (!coarseShift(prev_pyr[0], cur_pyr[0], shift)) return false;
        const TrackLens& l = rig.lens[0];
        const Pt mid{0.5f * (float)l.cam.width, 0.5f * (float)l.cam.height};
        const Vec3 a = l.bearing(mid), b = l.bearing({mid.x + shift.x, mid.y + shift.y});
        const Vec3 axis = a.cross(b);
        const double sine = axis.norm();
        R = sine > 1e-12 ? so3Exp(axis * (std::atan2(sine, a.dot(b)) / sine)) : mat3Identity();
        return true;
    }

    // A keyframe that only turned from the last one: somewhere to detect from
    // when that one's view has gone before anything could be built on it.
    void turnKeyframe() {
        TrackedFrame& fr = frame();
        const int k = (int)kfs.size();
        kfs.push_back({slot(), fr.t, pose, (float)slack, true});
        kfs.back().piece = piece;
        fr.keyframe = true;
        for (Feature& f : feats) {
            if (f.point < 0) {
                f.seen.push_back({k, f.b, f.px});
                if (f.seen.size() > 8) f.seen.erase(f.seen.begin() + 1);
            }
            f.b_kf = f.b;
            f.px_kf = f.px;
        }
        for (size_t l = 0; l < rig.lens.size(); l++) detectInto(l, k);
        kf_features = feats.size();
        frames_since_kf = 0;
        R_init = mat3Identity();
        seed_from = slot();
    }

    // The scale a map started again takes, `made` its points at baseline 1:
    // that at which they fall where the old keyframes saw the same features,
    // else the old map's for the points it still held: `read`. Else a guess.
    double carriedScale(const std::vector<std::pair<size_t, Vec3>>& made, const BundleFrame& A,
                        const char*& how, bool& read) const {
        read = false;
        struct Sight {
            Vec3 dir;                  // the point's direction from the last keyframe, world
            double depth;              // ... and its distance there, baseline 1
            const BundleFrame* from;
            Vec3 b;
        };
        std::vector<Sight> sights;
        std::vector<double> depth, ratio;
        const Mat3 At = transpose(A.R);
        for (const auto& m : made) {
            const Feature& f = feats[m.first];
            const double d = m.second.norm();
            if (!(d > 0)) continue;
            depth.push_back(d);
            const bool held = f.point >= 0 && points[(size_t)f.point].alive;
            if (held) ratio.push_back((points[(size_t)f.point].X - A.c).norm() / d);
            for (const Seen& sn : held ? points[(size_t)f.point].obs : f.seen) {
                const BundleFrame& K = kfs[(size_t)sn.kf].pose;
                // A sighting from where the last keyframe stood says nothing of depth.
                if ((K.c - A.c).norm() < 1e-9) continue;
                sights.push_back({mul(At, m.second) * (1.0 / d), d, &K, sn.b});
            }
        }
        const double d_med = medianOf(depth);
        double guess = held_depth > 0 && d_med > 0 ? held_depth / d_med : 1.0;
        how = "the scene's last depth";
        if (ratio.size() >= 8) {
            // The points the old map still held, where they agree: they are
            // also the ones its last pose could not be had from.
            std::sort(ratio.begin(), ratio.end());
            if (ratio[ratio.size() * 3 / 4] < 1.6 * ratio[ratio.size() / 4]) {
                guess = ratio[ratio.size() / 2];
                how = "the points it still held";
                read = true;
            }
        }
        if (sights.size() < 30) return guess;
        const double cap = 3 * errRad();
        auto cost = [&](double scale) {
            double c = 0;
            for (const Sight& st : sights) {
                const Vec3 d = mul(st.from->R, A.c + st.dir * (st.depth * scale) - st.from->c);
                const double e = d.dot(st.b) > 0 ? std::min(cap, angleBetween(d, st.b)) : cap;
                c += e * e;
            }
            return c / ((double)sights.size() * cap * cap);
        };
        // Over a thousandfold either way of the guess, then closer about the best.
        double best = guess, best_cost = cost(guess);
        for (int pass = 0; pass < 2; pass++) {
            const double mid = best, step = pass == 0 ? 0.115 : 0.0115;
            for (int k = -60; k <= 60; k++) {
                const double sc = mid * std::exp(step * k * (pass == 0 ? 1.0 : 0.2));
                const double c = cost(sc);
                if (c < best_cost) best_cost = c, best = sc;
            }
        }
        // A scale is read only if half as large and twice as large both fit plainly worse.
        if (best_cost < 0.5 && cost(best * 0.5) > best_cost + 0.08 && cost(best * 2) > best_cost + 0.08) {
            how = "the old keyframes' sightings";
            read = true;
            return best;
        }
        return guess;
    }

    // Gives the chunk up at the last frame its map posed; this frame starts
    // another, set down where the camera was held and facing as it turned,
    // at the size the scene last had: for the picture's sake.
    void abandon() {
        const int id = (int)traj.chunks.size() - 1;
        for (size_t s = last_posed + 1; s < traj.frames.size(); s++)
            if (traj.frames[s].chunk == id) {
                traj.frames[s].chunk = -1;
                traj.frames[s].status = FrameStatus::Untracked;
                traj.frames[s].keyframe = false;
            }
        if (dbg_trace)
            std::fprintf(stderr, "[slam] frame %lld: the map was not found again, the chunk ends at %lld\n",
                         (long long)frame().index, (long long)traj.frames[last_posed].index);
        endChunk(last_posed);
        // Where the chunk's evening left the held pose.
        const BundleFrame at = pose;
        const double depth = held_depth * even_scale;
        startChunk();
        pose = kfs.back().pose = at;
        frame().R = at.R;
        frame().c = at.c;
        start_depth = depth;
    }

    // Init and Seeking: a map from the last keyframe and this frame, once the
    // camera has moved between them.
    void stepSeed(bool have_gyro, const Mat3& delta) {
        TrackedFrame& fr = frame();
        fr.chunk = (int)traj.chunks.size() - 1;
        fr.piece = piece;
        const bool seeking = state == State::Seeking;
        if (seeking && slot() != seek_began && regain()) return;
        const BundleFrame A = kfs.back().pose;
        if (have_gyro) {
            R_init = mul(delta, R_init);
        } else if (alone) {
            Mat3 R;
            if (feats.size() >= 20 && turnSinceKeyframe(R)) {
                last_delta = mul(R, transpose(R_init));
                R_init = R;
                turn_misses = 0;
            } else if (turnByPicture(R)) {
                last_delta = R;
                R_init = mul(R, R_init);
                turn_misses = 0;
            } else {
                turn_misses++;
            }
        }
        pose.R = mul(R_init, A.R);
        fr.R = pose.R;
        if (alone) {
            fr.c = pose.c;
            if (turn_misses == 0) {
                fr.status = FrameStatus::Bridged;
                stats.bridged++;
            }
        }
        if (seeking && turn_misses > kSeekPatience) {
            abandon();
            return;
        }
        if (feats.size() < std::max<size_t>(40, kf_features * 2 / 5)) {
            // The last keyframe's view is gone before anything was built on it.
            if (alone && turn_misses == 0) {
                turnKeyframe();
            } else if (!seeking) {
                const BundleFrame at = pose;
                endChunk(slot());
                startChunk();
                // Still drawn where the lost chunk left the camera.
                if (start_depth > 0) {
                    pose = kfs.back().pose = at;
                    frame().R = at.R;
                    frame().c = at.c;
                }
            }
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
        // Images alone: four inlier radii of it at least, as wide as this
        // frame's are. Under that a smeared pan passes for a camera that moved.
        const double want = !alone ? opt.init_parallax_deg * kDeg
                                : std::max(opt.init_parallax_deg * kDeg, 4 * errRad());
        // Without a rotation the raw flow bounds the parallax from above.
        if (parallax(have_gyro ? R_init : mat3Identity(), nullptr) < (have_gyro ? want : 0.7 * want))
            return;
        if (!have_gyro && frames_since_kf % 2) return;
        // A turn that explains the flow leaves nothing to start from.
        if (alone && turn_misses == 0 && parallax(R_init, nullptr) < 0.5 * want) return;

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
            if (!alone) R_init = rel.R;
        }
        if (parallax(rel.R, &mask) < want) return;

        // In the last keyframe's own frame, the baseline the unit of length.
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

        // A chunk's first keyframe is its world; a map started again goes
        // where the old one left the camera, at the old one's scale where
        // that can be read. Whether the two are one path, the chunk's end says.
        const char* how = "";
        bool read = false;
        double scale = seeking ? carriedScale(made, A, how, read) : 1.0;
        if (seeking && !read) {
            // A guess rests on a map that shrank before it was lost, and
            // eight hundred in a row took the unit down ten orders. Held to
            // the pace of the piece that has gone longest, kPaceMost either way.
            const PieceRun* longest = nullptr;
            for (const PieceRun& r : piece_run)
                if (r.seconds >= opt.min_chunk_seconds && (!longest || r.seconds > longest->seconds)) longest = &r;
            const double step = longest ? longest->path / longest->seconds * (fr.t - kfs.back().t) : 0.0;
            if (step > 0) scale = std::clamp(scale, step / kPaceMost, step * kPaceMost);
        }
        if (!seeking && start_depth > 0) {
            // ... and a chunk begun where another was lost is drawn at the
            // size the scene last had: a picture's continuity, nothing more.
            std::vector<double> depth;
            for (const auto& m : made) depth.push_back(m.second.norm());
            const double d = medianOf(depth);
            if (d > 0) scale = start_depth / d;
            start_depth = 0;
        }
        const Mat3 At = transpose(A.R);
        pose.R = mul(rel.R, A.R);
        pose.c = A.c + mul(At, c1) * scale;
        const int anchor = (int)kfs.size() - 1, k = (int)kfs.size();
        if (seeking) {
            piece = ++pieces;
            piece_start.push_back({(size_t)anchor, seed_from, read, last_posed});
            kfs[(size_t)anchor].piece = piece;
            traj.frames[kfs[(size_t)anchor].slot].piece = piece;
        }
        kfs[(size_t)anchor].anchor = kfs[(size_t)anchor].held;
        kfs[(size_t)anchor].held = false;
        kfs.push_back({slot(), fr.t, pose, (float)slack});
        kfs.back().piece = piece;
        // What a map started again knows of a feature begins at its anchor:
        // an older sighting is in the old map's scale, or from a place assumed.
        if (seeking)
            for (Feature& f : feats)
                f.seen.erase(std::remove_if(f.seen.begin(), f.seen.end(),
                                            [&](const Seen& sn) { return sn.kf < anchor; }),
                             f.seen.end());
        int fresh = 0;
        for (const auto& m : made) {
            Feature& f = feats[m.first];
            if (f.point >= 0 && points[(size_t)f.point].alive) {
                // The old map's point stays only where the new map has it
                // too: a map that was lost bent before it went, and a point
                // of the bend lost the next map at its second frame.
                const Vec3& X = points[(size_t)f.point].X;
                const Vec3 da = mul(A.R, X - A.c), db = mul(pose.R, X - pose.c);
                if (!seeking || (da.dot(f.b_kf) > 0 && db.dot(f.b) > 0 && angleBetween(da, f.b_kf) < 2 * errRad() &&
                                 angleBetween(db, f.b) < 2 * errRad())) {
                    points[(size_t)f.point].obs.push_back({k, f.b, f.px});
                    continue;
                }
            }
            MapPoint p;
            p.piece = piece;
            p.born = anchor;
            p.X = A.c + mul(At, m.second) * scale;
            p.obs.push_back({anchor, f.b_kf, f.px_kf});
            p.obs.push_back({k, f.b, f.px});
            f.point = (int)points.size();
            f.seen.clear();
            points.push_back(std::move(p));
            fresh++;
        }
        for (Feature& f : feats) {
            if (f.point < 0) f.seen.push_back({k, f.b, f.px});
            f.b_kf = f.b;
            f.px_kf = f.px;
            f.inlier = true;
            f.strikes = 0;
        }
        if (dbg_trace && seeking)
            std::fprintf(stderr, "[slam] frame %lld: the map starts again, %d new points at scale %.3g by %s, %lld frames "
                         "after it last posed one\n", (long long)fr.index, fresh, scale, how,
                         (long long)(fr.index - traj.frames[last_posed].index));
        state = State::Tracking;
        fr.keyframe = true;
        for (size_t l = 0; l < rig.lens.size(); l++) detectInto(l, k);
        bundle();
        pose = kfs.back().pose;
        backfill();
        if (seeking) tell(TrackEvent::Rewrite);
        finishKeyframe((int)made.size());
        setFramePose(FrameStatus::Tracked, (int)made.size());
    }

    void detectInto(size_t lens, int kf) {
        const size_t before = feats.size();
        detect(lens);
        for (size_t i = before; i < feats.size(); i++)
            feats[i].seen.push_back({kf, feats[i].b, feats[i].px});
    }

    // The frames from where poses were last sure up to the keyframe the map
    // began at: a straight line and an even turn between the two.
    void backfill() {
        const Keyframe& b = kfs.back();
        const TrackedFrame a = traj.frames[seed_from];
        const Vec3 turn = so3Log(mul(b.pose.R, transpose(a.R)));
        for (size_t s = seed_from + 1; s < b.slot; s++) {
            TrackedFrame& fr = traj.frames[s];
            const double u = (fr.t - a.t) / std::max(1e-9, b.t - a.t);
            // With a gyro the rotation was already carried frame by frame.
            if (!gyro_ok) fr.R = mul(so3Exp(turn * u), a.R);
            fr.c = a.c + (b.pose.c - a.c) * u;
            fr.status = FrameStatus::Interpolated;
            // Laid along the new map's first baseline: its piece, its unit.
            fr.piece = b.piece;
        }
    }

    void setFramePose(FrameStatus status, int tracked) {
        TrackedFrame& fr = frame();
        fr.chunk = (int)traj.chunks.size() - 1;
        fr.status = status;
        fr.piece = piece;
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

    // This frame against the map. False when too few points agree; the
    // features are marked by how they fared either way.
    bool poseFromMap(bool have_gyro, const Mat3& R_pred, BundleFrame& bf, int& inliers) {
        std::vector<Vec3> Xs, bs;
        std::vector<size_t> who;
        for (size_t i = 0; i < feats.size(); i++) {
            const Feature& f = feats[i];
            if (f.point < 0 || !points[(size_t)f.point].alive) continue;
            Xs.push_back(points[(size_t)f.point].X);
            bs.push_back(f.b);
            who.push_back(i);
        }
        PnPResult pr;
        if ((int)Xs.size() >= opt.min_inliers) {
            const unsigned seed = (unsigned)frame().index;
            if (have_gyro)
                pr = ransacPnPKnownRotation(Xs, bs, R_pred, focal(), 1.5 * opt.max_error_px, seed, 300,
                                            bacpu::Pool::get().width());
            // On this thread: most of it is refits, and pooled trials made it slower.
            if (!pr.success || pr.num_inliers < opt.min_inliers)
                pr = ransacPnP(Xs, bs, focal(), opt.max_error_px * slack, seed, 500);
        }
        if (!pr.success || pr.num_inliers < opt.min_inliers) return false;
        bf.R = pr.pose.R;
        bf.c = cameraCenter(pr.pose);
        std::vector<BundleObs> obs;
        std::vector<float> err;
        for (int round = 0; round < 2; round++) {
            obs.clear();
            for (size_t j = 0; j < Xs.size(); j++) {
                if (round == 0 ? !pr.inlier_mask[j] : err[j] > 2 * opt.max_error_px * slack) continue;
                BundleObs o;
                o.point = (int)j;
                o.b = bs[j];
                o.sigma = (float)(sigma * slack);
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
        inliers = 0;
        for (size_t j = 0; j < Xs.size(); j++) {
            Feature& f = feats[who[j]];
            f.inlier = err[j] <= opt.max_error_px * slack;
            if (f.inlier) {
                inliers++;
                f.strikes = 0;
            } else {
                f.strikes++;
            }
        }
        return inliers >= opt.min_inliers;
    }

    // The map posed this frame: the frame's record, and a keyframe if it is time.
    void posed(const BundleFrame& bf, int inliers) {
        // A feature that keeps disagreeing has drifted or sits on something moving.
        feats.erase(std::remove_if(feats.begin(), feats.end(),
                                   [](const Feature& f) { return f.strikes >= 3; }),
                    feats.end());
        last_delta = mul(bf.R, transpose(pose.R));
        if (alone && slot() > 0) {
            if (piece_run.size() <= (size_t)piece) piece_run.resize((size_t)piece + 1);
            PieceRun& run = piece_run[(size_t)piece];
            const TrackedFrame& before = traj.frames[slot() - 1];
            if (run.last + 1 == slot() && before.status == FrameStatus::Tracked && frame().t > before.t) {
                run.seconds += frame().t - before.t;
                run.path += (bf.c - before.c).norm();
            }
            run.last = slot();
        }
        pose = bf;
        bridged = 0;
        frames_since_kf++;
        setFramePose(FrameStatus::Tracked, inliers);
        last_posed = slot();
        if (alone && inliers >= 2 * opt.min_inliers) {
            if (recent_depth.size() < 15) recent_depth.push_back(frame().depth);
            else recent_depth[recent_at++ % 15] = frame().depth;
            good.pyr = cur_pyr;
            good.feats.clear();
            for (const Feature& f : feats)
                if (f.point >= 0 && f.inlier) good.feats.push_back(f);
            good.pose = pose;
            good.slot = slot();
            good.t = frame().t;
            good.piece = piece;
            good.valid = true;
            if (views.empty() || good.t - views.back().t >= 2.0 ||
                so3Log(mul(pose.R, transpose(views.back().pose.R))).norm() >= 12 * kDeg) {
                if (views.size() >= kViews) views.pop_front();
                views.push_back(good);
            }
        }
    }

    void keyframeIfDue(int inliers) {
        // Keyframe: the view moved, or what the last one saw is thinning out.
        const Mat3 R_kf = mul(pose.R, transpose(kfs.back().pose.R));
        std::vector<double> par;
        for (const Feature& f : feats)
            if (f.point >= 0 && f.inlier) par.push_back(angleBetween(f.b, mul(R_kf, f.b_kf)));
        const double moved = medianOf(par);
        const bool thin = inliers * 10 < kf_inliers * 6 ||
                          feats.size() * 10 < kf_features * 6;
        if (moved >= opt.keyframe_parallax_deg * kDeg ||
            (thin && frames_since_kf >= 2 && moved >= thin_parallax))
            makeKeyframe(inliers);
    }

    void stepTrack(bool have_gyro, const Mat3& delta, double dt) {
        const double t0 = nowMs();
        const Mat3 R_pred = mul(delta, pose.R);
        BundleFrame bf;
        int inliers = 0;
        if (!poseFromMap(have_gyro, R_pred, bf, inliers)) {
            stats.ms_pose += nowMs() - t0;
            lost(have_gyro, R_pred, dt);
            return;
        }
        posed(bf, inliers);
        stats.ms_pose += nowMs() - t0;
        keyframeIfDue(inliers);
    }

    void lost(bool have_gyro, const Mat3& R_pred, double dt) {
        if (dbg_trace) {
            int with = 0;
            for (const Feature& f : feats) with += f.point >= 0 ? 1 : 0;
            std::fprintf(stderr, "[slam] lost at frame %lld: %zu features, %d with points, %zu kfs\n",
                         (long long)frame().index, feats.size(), with, kfs.size());
        }
        {
            BundleFrame bf;
            int inliers = 0;
            if (findByKeys(have_gyro, R_pred, bf, inliers)) {
                foundAgain(bf, inliers, "its keypoints");
                return;
            }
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
        if (alone) {
            // Images alone: the chunk stays open for as long as they say how it turned.
            state = State::Seeking;
            seek_began = slot();
            std::vector<double> depths = recent_depth;
            held_depth = depths.empty() ? traj.frames[last_posed].depth : medianOf(depths);
            seed_from = last_posed;
            turn_misses = 0;
            R_init = mul(pose.R, transpose(kfs.back().pose.R));
            frames_since_kf++;
            stepSeed(false, last_delta);
            return;
        }
        endChunk(slot() - 1);
        startChunk();
    }

    // Seeking: the map again, by the points still followed or by the last
    // well-posed frame's picture found in this one. The frames since are
    // laid between the two poses.
    bool regain() {
        BundleFrame bf;
        int inliers = 0;
        bool found = poseFromMap(false, pose.R, bf, inliers);
        const char* how = "the points still followed";
        if (!found && good.valid && slot() - good.slot <= 60 && reacquire(good, 2 * opt.min_inliers, bf, inliers)) {
            found = true;
            how = "the last good frame's picture";
            piece = good.piece;
        }
        if (!found && slot() % 3 == 0) {
            // Somewhere it looked before: the two views nearest in direction,
            // within 25 degrees, and on more points, being older ground.
            const Snapshot* near_by[2] = {nullptr, nullptr};
            double turn[2] = {25 * kDeg, 25 * kDeg};
            for (const Snapshot& v : views) {
                const double a = so3Log(mul(pose.R, transpose(v.pose.R))).norm();
                if (v.slot == good.slot || a >= turn[1]) continue;
                const int at = a < turn[0] ? 0 : 1;
                if (at == 0) near_by[1] = near_by[0], turn[1] = turn[0];
                near_by[at] = &v;
                turn[at] = a;
            }
            for (const Snapshot* v : near_by)
                if (!found && v && reacquire(*v, 3 * opt.min_inliers, bf, inliers)) {
                    found = true;
                    how = "the picture of a view from before";
                    piece = v->piece;
                }
        }
        if (!found && slot() % 2 == 0 && findByKeys(false, pose.R, bf, inliers)) {
            found = true;
            how = "its keypoints";
            piece = kfs[(size_t)recent.newest()].piece;
        }
        if (!found) return false;
        foundAgain(bf, inliers, how);
        return true;
    }

    // The map has this frame again: the frames since are laid between the two poses.
    void foundAgain(const BundleFrame& bf, int inliers, const char* how) {
        if (dbg_trace)
            std::fprintf(stderr, "[slam] frame %lld: the map found again by %s, %d points, %lld frames after\n",
                         (long long)frame().index, how, inliers,
                         (long long)(frame().index - traj.frames[last_posed].index));
        const TrackedFrame a = traj.frames[last_posed];
        const size_t from = last_posed;
        const double t1 = frame().t;
        state = State::Tracking;
        posed(bf, inliers);
        for (size_t s = from + 1; s + 1 < traj.frames.size(); s++) {
            TrackedFrame& fr = traj.frames[s];
            if (fr.chunk != a.chunk) continue;
            fr.c = a.c + (pose.c - a.c) * ((fr.t - a.t) / std::max(1e-9, t1 - a.t));
            if (fr.status == FrameStatus::Untracked) fr.status = FrameStatus::Interpolated;
        }
        tell(TrackEvent::Rewrite);
        makeKeyframe(inliers);
    }

    // This frame posed by the keypoints of the last keyframes, where the
    // features followed are lost. Those it finds are followed from here.
    bool findByKeys(bool have_gyro, const Mat3& R_pred, BundleFrame& bf, int& inliers) {
        if (!keys || recent.empty()) return false;
        const std::vector<RecentViews::Point>& known =
            recent.points(rig, keys, sigma, [&](int kf) { return kfs[(size_t)kf].pose; });
        KeyPoseOptions po;
        po.min_hits = std::max(25, 2 * opt.min_inliers);
        if ((int)known.size() < po.min_hits) return false;
        std::vector<FrameKeys> now;
        if (!readKeys(now)) return false;
        std::vector<KnownPoint> pts;
        for (const RecentViews::Point& p : known) pts.push_back(p.at);
        po.sigma = sigma * slack;
        po.seed = (unsigned)frame().index;
        po.guided = have_gyro;
        po.R = R_pred;
        po.c = pose.c;
        po.reach = 120;
        const KeyPose kp = poseOnPoints(rig, pts, now, po);
        const double depth = traj.frames[last_posed].depth;
        const bool ok = kp.ok && kp.support() >= 0.1 && (kp.c - pose.c).norm() <= 1.5 * depth &&
                        so3Log(mul(kp.R, transpose(R_pred))).norm() <= (have_gyro ? 5 : 40) * kDeg;
        if (dbg_trace)
            std::fprintf(stderr, "[slam] frame %lld: %zu points of the last views looked for, %d matched, %zu agree "
                         "(%.0f %% of those due)%s\n", (long long)frame().index, pts.size(), kp.offered,
                         kp.hits.size(), 100 * kp.support(), ok ? "" : " -- not taken");
        if (!ok) return false;
        bf.R = kp.R;
        bf.c = kp.c;
        // What was followed stays where this pose agrees with it.
        inliers = 0;
        std::vector<Feature> kept;
        for (Feature& f : feats) {
            if (f.point >= 0) {
                const Vec3 d = mul(bf.R, points[(size_t)f.point].X - bf.c);
                if (!points[(size_t)f.point].alive || angleBetween(d, f.b) > errRad()) continue;
                f.inlier = true;
                f.strikes = 0;
                inliers++;
            }
            kept.push_back(std::move(f));
        }
        const size_t followed = kept.size();
        for (const KeyHit& h : kp.hits) {
            const Pt px = now[(size_t)h.lens].at[(size_t)h.key];
            bool taken = false;
            for (size_t i = 0; i < followed && !taken; i++)
                taken = kept[i].lens == h.lens && kept[i].point >= 0 &&
                        std::hypot(kept[i].px.x - px.x, kept[i].px.y - px.y) < 3;
            if (taken) continue;
            const RecentViews::Point& p = known[(size_t)h.point];
            MapPoint mp;
            mp.X = p.at.X;
            mp.piece = kfs[(size_t)p.a.kf].piece;
            mp.born = p.a.kf;
            for (const RecentViews::Sight* s : {&p.b, &p.a})
                mp.obs.push_back({s->kf, rig.lens[(size_t)s->lens].bearing(s->px), s->px});
            Feature f;
            f.px = f.px_kf = px;
            f.lens = (uint8_t)h.lens;
            f.b = f.b_kf = rig.lens[(size_t)h.lens].bearing(px);
            f.id = next_track++;
            f.point = (int)points.size();
            points.push_back(std::move(mp));
            kept.push_back(std::move(f));
            inliers++;
        }
        feats.swap(kept);
        return true;
    }

    // The snapshot's features followed straight into this frame, started
    // from one shift of the whole picture, and the pose they give.
    bool reacquire(const Snapshot& good, int need, BundleFrame& bf, int& inliers) {
        KltOptions ko;
        std::vector<Feature> found;
        for (size_t lens = 0; lens < rig.lens.size(); lens++) {
            Pt shift;
            if (!coarseShift(good.pyr[lens], cur_pyr[lens], shift)) continue;
            const TrackLens& l = rig.lens[lens];
            std::vector<Pt> from, to;
            std::vector<size_t> idx;
            for (size_t i = 0; i < good.feats.size(); i++) {
                if (good.feats[i].lens != lens) continue;
                idx.push_back(i);
                from.push_back(good.feats[i].px);
                to.push_back({good.feats[i].px.x + shift.x, good.feats[i].px.y + shift.y});
            }
            std::vector<uint8_t> ok;
            trackPoints(good.pyr[lens], cur_pyr[lens], from, to, ok, ko);
            const int w = l.cam.width, h = l.cam.height;
            for (size_t k = 0; k < idx.size(); k++) {
                if (!ok[k]) continue;
                const int x = (int)std::lround(to[k].x), y = (int)std::lround(to[k].y);
                if (x < 0 || y < 0 || x >= w || y >= h) continue;
                if (!l.mask.empty() && !l.mask[(size_t)y * w + x]) continue;
                Feature f = good.feats[idx[k]];
                if (!points[(size_t)f.point].alive) continue;
                f.px = to[k];
                f.b = l.bearing(to[k]);
                found.push_back(std::move(f));
            }
        }
        if ((int)found.size() < need) return false;
        std::vector<Feature> mine = std::move(feats);
        feats = std::move(found);
        if (poseFromMap(false, good.pose.R, bf, inliers) && inliers >= need) return true;
        feats = std::move(mine);
        return false;
    }

    // ---- keyframes ------------------------------------------------------

    // Points this keyframe looks at again: those in the remembered views
    // that faced this way from before the window, followed from that picture
    // to where this pose has them. They hold the window to the older scale.
    void findAgain(int k) {
        if (!reuse_points || rig.lens.size() != 1 || views.empty()) return;
        const BundleFrame& P = kfs[(size_t)k].pose;
        const TrackLens& l = rig.lens[0];
        const double depth = traj.frames[kfs[(size_t)k].slot].depth;
        const size_t before = kfs[(size_t)std::max(0, k - 2 * opt.window)].slot;
        const Snapshot* near_by[2] = {nullptr, nullptr};
        double turn[2] = {25 * kDeg, 25 * kDeg};
        for (const Snapshot& v : views) {
            if (v.slot >= before || v.piece != piece) continue;
            if (depth > 0 && (v.pose.c - P.c).norm() > 0.5 * depth) continue;
            const double a = so3Log(mul(P.R, transpose(v.pose.R))).norm();
            if (a >= turn[1]) continue;
            const int at = a < turn[0] ? 0 : 1;
            if (at == 0) near_by[1] = near_by[0], turn[1] = turn[0];
            near_by[at] = &v;
            turn[at] = a;
        }
        if (!near_by[0]) return;
        std::vector<int> followed;
        for (const Feature& f : feats)
            if (f.point >= 0) followed.push_back(f.point);
        std::sort(followed.begin(), followed.end());
        struct Hit {
            int point;
            Pt px;
            Vec3 b, at;   // where it is seen, and where this pose has it
        };
        std::vector<Hit> hits;
        const double tol = 2 * errRad();
        KltOptions ko;
        for (const Snapshot* v : near_by) {
            if (!v) continue;
            std::vector<Pt> from, to;
            std::vector<int> pid;
            for (const Feature& f : v->feats) {
                if (f.lens != 0 || !points[(size_t)f.point].alive ||
                    std::binary_search(followed.begin(), followed.end(), f.point))
                    continue;
                Pt at;
                const Vec3 d = mul(P.R, points[(size_t)f.point].X - P.c);
                if (d.z <= 0 || !l.project(d, at)) continue;
                from.push_back(f.px);
                to.push_back(at);
                pid.push_back(f.point);
            }
            std::vector<uint8_t> ok;
            trackPoints(v->pyr[0], cur_pyr[0], from, to, ok, ko);
            for (size_t i = 0; i < pid.size(); i++) {
                if (!ok[i]) continue;
                const int x = (int)std::lround(to[i].x), y = (int)std::lround(to[i].y);
                if (x < 0 || y < 0 || x >= l.cam.width || y >= l.cam.height) continue;
                if (!l.mask.empty() && !l.mask[(size_t)y * l.cam.width + x]) continue;
                hits.push_back({pid[i], to[i], l.bearing(to[i]),
                                (mul(P.R, points[(size_t)pid[i]].X - P.c)).normalized()});
                followed.insert(std::lower_bound(followed.begin(), followed.end(), pid[i]), pid[i]);
            }
        }
        again_tried++;
        // Since it last looked this way the heading has drifted a degree or
        // two: one small turn is allowed the lot, and those it explains kept.
        if (hits.size() < 10) return;
        std::vector<Vec3> from, to;
        for (const Hit& h : hits) {
            from.push_back(h.at);
            to.push_back(h.b);
        }
        Mat3 fix;
        std::vector<char> mask;
        // Fewer than ten is a coincidence of corners, not the place; and a
        // turn that leaves two in five unexplained is a map that has shifted
        // or changed size, which a window cannot take up.
        const int in = fitRotation(from, to, tol, (unsigned)k, fix, mask);
        if (in < 10 || in * 5 < (int)hits.size() * 3 || so3Log(fix).norm() > 4 * kDeg) return;
        for (size_t i = hits.size(); i-- > 0;)
            if (!mask[i]) hits.erase(hits.begin() + (std::ptrdiff_t)i);
        for (const Hit& h : hits) {
            Feature f;
            f.px = f.px_kf = h.px;
            f.id = next_track++;
            f.b = f.b_kf = h.b;
            f.point = h.point;
            feats.push_back(std::move(f));
            points[(size_t)h.point].obs.push_back({k, h.b, h.px});
            points[(size_t)h.point].again = true;
            again_found++;
        }
    }

    void makeKeyframe(int inliers) {
        const double t0 = nowMs();
        TrackedFrame& fr = frame();
        const int k = (int)kfs.size();
        kfs.push_back({slot(), fr.t, pose, (float)slack});
        kfs.back().piece = piece;
        fr.keyframe = true;
        const double min_tri = opt.min_triangulation_deg * kDeg;
        for (Feature& f : feats) {
            if (f.point >= 0) {
                if (f.inlier) points[(size_t)f.point].obs.push_back({k, f.b, f.px});
            } else {
                f.seen.push_back({k, f.b, f.px});
                // The first sighting anchors the baseline; the middle ones go first.
                if (f.seen.size() > 8) f.seen.erase(f.seen.begin() + 1);
                triangulate(f, min_tri);
            }
            f.b_kf = f.b;
            f.px_kf = f.px;
        }
        findAgain(k);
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
        fitLens();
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
        if (keys) {
            if (!recent.empty() && kfs[(size_t)recent.newest()].piece != kfs.back().piece) recent.clear();
            recent.keep((int)kfs.size() - 1, cur_pyr, kfs.back().pose, frame().depth, rig.full_sphere);
        }
        if (!gyro_ok && imu && imu->hasRotation()) collectGyroPairs();
        tell(TrackEvent::Keyframe);
    }

    int dbg_tri[4] = {0, 0, 0, 0};
    void triangulate(Feature& f, double min_tri) {
        // A keyframe that only turned stands where it was assumed to: no
        // baseline is measured from it, and no point is made of its sighting.
        f.seen.erase(std::remove_if(f.seen.begin(), f.seen.end(),
                                    [&](const Seen& sn) { return kfs[(size_t)sn.kf].held; }),
                     f.seen.end());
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
            const double tol = 2 * opt.max_error_px * sigma * kfs[(size_t)s.kf].slack;
            if (d.dot(s.b) <= 0 || angleBetween(d, s.b) > tol) { dbg_tri[2]++; return; }
        }
        dbg_tri[3]++;
        MapPoint p;
        p.piece = piece;
        p.born = f.seen.back().kf;
        p.X = Xw;
        p.obs = std::move(f.seen);
        f.seen.clear();
        f.point = (int)points.size();
        f.inlier = true;
        points.push_back(std::move(p));
    }

    // The accelerometer's word on every three keyframes of the window, once the
    // last seconds of this map have said what a metre is in it.
    std::vector<BundleMotionPrior> motionPriors(int k0, int k1) {
        std::vector<BundleMotionPrior> out;
        if (!gyro_ok || !imu || !imu->canPreintegrate() || !use_motion) return out;
        auto at = [&](const Keyframe& k) {
            SensorFrame f;
            f.t = k.t + imu_dt;
            f.R = k.pose.R;
            f.c = k.pose.c;
            return f;
        };
        if (k1 >= motion_next || k1 < motion_kf) {
            motion_kf = k1;
            motion_next = k1 + 5;
            motion_piece = piece;
            std::vector<SensorFrame> fr;
            for (int k = k1; k >= 0; k--) {
                const Keyframe& kf = kfs[(size_t)k];
                if (kf.piece != piece || kfs[(size_t)k1].t - kf.t > kMotionSpan) break;
                if (!fr.empty() && fr.back().t - kf.t - imu_dt < 0.18) continue;
                fr.push_back(at(kf));
                fr.back().up = imu->upAt(fr.back().t);
            }
            std::reverse(fr.begin(), fr.end());
            motion_fit = fitMotion(fr, *imu, X, gyro_sign);
        }
        if (!motion_fit.ok || motion_piece != piece) return out;
        for (int step : {1, 4})
            for (int k = k0; k + 2 * step <= k1; k++) {
                const Keyframe &a = kfs[(size_t)k], &b = kfs[(size_t)(k + step)], &c = kfs[(size_t)(k + 2 * step)];
                BundleMotionPrior p;
                if (a.piece != piece || c.t - a.t > 2.0) continue;
                if (!motionPrior(motion_fit, *imu, X, gyro_sign, at(a), at(b), at(c), p)) continue;
                p.i = k - k0;
                p.j = p.i + step;
                p.k = p.j + step;
                out.push_back(p);
            }
        return out;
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
        // A point found again is where the older map has it: one sighting in
        // the window is enough of it, and the solve leaves it be.
        std::vector<uint8_t> stays;
        auto offer = [&](size_t p, bool followed) {
            MapPoint& mp = points[p];
            if (!mp.alive) return;
            int in_window = 0, moving = 0, held = 0;
            for (const Seen& s : mp.obs) {
                in_window += s.kf >= k0 ? 1 : 0;
                moving += s.kf >= kfree ? 1 : 0;
                held += s.kf > k1 - lens_hold ? 1 : 0;
            }
            if (in_window < (mp.again ? 1 : 2) || moving == 0) {
                // Out of every live view and of the window: only its place is kept.
                if (!followed && in_window == 0 && held == 0 && !mp.obs.empty()) {
                    if (keep_past)
                        for (const Seen& s : mp.obs) past.push_back({s.kf, (int)p, s.px});
                    std::vector<Seen>().swap(mp.obs);
                }
                return;
            }
            const int local = (int)X.size();
            X.push_back(mp.X);
            global.push_back((int)p);
            stays.push_back(mp.again ? 1 : 0);
            for (size_t j = 0; j < mp.obs.size(); j++) {
                const Seen& s = mp.obs[j];
                if (s.kf < k0) continue;
                BundleObs o;
                o.frame = s.kf - k0;
                o.point = local;
                o.b = s.b;
                o.sigma = (float)(sigma * kfs[(size_t)s.kf].slack);
                obs.push_back(o);
                src.push_back({(int)p, (int)j});
            }
        };
        // Those found again lie before `settled`, and are offered while seen.
        if (reuse_points) {
            std::vector<int> back;
            for (const Feature& f : feats)
                if (f.point >= 0 && f.point < (int)base) back.push_back(f.point);
            for (int p : again_open) back.push_back(p);
            std::sort(back.begin(), back.end());
            back.erase(std::unique(back.begin(), back.end()), back.end());
            again_open.clear();
            for (int p : back) {
                bool followed = false;
                for (const Feature& f : feats) followed = followed || f.point == p;
                offer((size_t)p, followed);
                if (!points[(size_t)p].obs.empty()) again_open.push_back(p);
            }
        }
        for (size_t p = base; p < points.size(); p++) offer(p, live[p - base] != 0);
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
        bo.held = &stays;
        const std::vector<BundleMotionPrior> motion = motionPriors(k0, k1);
        bo.motion = &motion;
        const LocalBundleResult res = solveLocalBundle(frames, X, obs, priors, bo);
        if (!res.ok) return;
        if (lens_fit.active && lens_fit.settled) {
            // Things disagree: the solve leaves a quarter more than it usually
            // does, three keyframes running. The lens is solved for again.
            const double left = std::sqrt(2.0 * res.cost_after / (double)obs.size());
            lens_fit.over = lens_fit.usual > 0 && left > 1.25 * lens_fit.usual ? lens_fit.over + 1 : 0;
            lens_fit.usual = lens_fit.usual > 0 ? 0.95 * lens_fit.usual + 0.05 * left : left;
            if (lens_fit.over >= 3 && k1 - lens_fit.solved_kf >= 30) {
                lens_fit.next_kf = std::min(lens_fit.next_kf, k1);
                lens_fit.calm = lens_fit.over = 0;
            }
        }
        // Images alone, the frames between keyframes go where the solve
        // takes those, each by its two neighbours' share: left behind while
        // a new map settles or an older one pulls, they are steps in the path.
        if (follow_keyframes)
            for (int k = kfree; k <= k1; k++) {
                const Keyframe& a = kfs[(size_t)k - 1];
                const Keyframe& b = kfs[(size_t)k];
                const BundleFrame& fa = frames[(size_t)(k - 1 - k0)];
                const BundleFrame& fb = frames[(size_t)(k - k0)];
                const Vec3 ta = so3Log(mul(fa.R, transpose(a.pose.R))), tb = so3Log(mul(fb.R, transpose(b.pose.R)));
                const Vec3 ca = fa.c - a.pose.c, cb = fb.c - b.pose.c;
                for (size_t s = a.slot + 1; s < b.slot && s < traj.frames.size(); s++) {
                    TrackedFrame& fr = traj.frames[s];
                    if (fr.chunk != traj.frames[b.slot].chunk || fr.status == FrameStatus::Untracked) continue;
                    // A frame the map before held stays where that left it.
                    if (fr.piece != b.piece) continue;
                    const double u = (double)(s - a.slot) / (double)(b.slot - a.slot);
                    fr.R = mul(so3Exp(ta * (1 - u) + tb * u), fr.R);
                    fr.c = fr.c + ca * (1 - u) + cb * u;
                }
            }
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
            if (mp.obs.size() < 2 && !mp.again) mp.alive = false;
        }
        // A feature lets go of a dead point, or of an older one the solve
        // threw this keyframe's sighting of out.
        for (Feature& f : feats)
            if (f.point >= 0) {
                const MapPoint& mp = points[(size_t)f.point];
                if (mp.alive && !(mp.again && (mp.obs.empty() || mp.obs.back().kf != k1))) continue;
                f.point = -1;
                f.seen.clear();
            }
    }

    // ---- a guessed lens, corrected as the map grows -------------------------
    //
    // A lens's shape is the a of r = f tan(a theta) / a: 1 rectilinear, a half
    // stereographic-like, 0 equidistant. docs/notes/slam-pass.md, section 5.

    // A lens is judged over the last forty keyframes, by every other one: a
    // point seen from twenty places says what one seen from forty does.
    static constexpr int kLensWindow = 40, kLensStep = 2;
    static constexpr int kLensSpan = 300;   // keyframes a settled lens is solved over
    // Keyframes apart a point's sightings are a loop closed, not a track
    // followed; and what factoring one solve's system may cost, in products.
    static constexpr int kLoopBand = 60;
    static constexpr double kSpanWork = 1.2e8;

    struct LensFit {
        bool active = false;    // the lens was guessed, not read from the file
        bool settled = false;   // the last looks left it where it was
        double shape = 1.0;
        int next_kf = 12;       // the open chunk's keyframe that brings the next look
        int calm = 0;           // looks in a row that left the focal nearly alone
        int looks = 0;
        int wide = 0;           // looks spent unsettled
        int solves = 0;         // times it was solved for with the poses (solveSpan)
        int solved_kf = 0;      // ... and the keyframe of the last
        bool refused = false;   // the last came out a lens nobody makes
        int refusals = 0;       // ... as have this many in a row
        double info[25] = {0};  // what those solves learnt of it (ChunkBundleOptions::lens_info)
        double usual = 0;       // what the window's solve usually leaves, in sigmas
        int over = 0;           // keyframes in a row it left a quarter more
    } lens_fit;
    int lens_hold = 0;          // keyframes back an observation is kept for those looks

    static Camera shapedCamera(int w, int h, double focal, double a) {
        Camera c = Camera::defaultFor(0, w, h, focal,
                                      a >= 1.0 ? CamModel::SimplePinhole : CamModel::OpenCVFisheye);
        if (a < 1.0) {
            const double a2 = a * a;
            c.k1 = a2 / 3.0;
            c.k2 = 2.0 * a2 * a2 / 15.0;
            c.k3 = 17.0 * a2 * a2 * a2 / 315.0;
            c.k4 = 62.0 * a2 * a2 * a2 * a2 / 2835.0;
        }
        return c;
    }

    // What a fisheye shape is read out to: the corners see further than the
    // long side's half field. 0, the whole frame, for a rectilinear lens.
    static double shapedHalfFov(const Camera& c, double a) {
        if (a >= 1.0) return 0;
        const double r = 0.5 * std::max(c.width, c.height) / c.focal();
        const double th = a > 0 ? std::atan(a * r) / a : r;
        return std::min(115.0 * kDeg, 1.25 * th);
    }

    static bool shapeFits(int w, int h, double focal, double a) {
        const double r = 0.5 * std::max(w, h) / focal;
        // A rectilinear lens past 125 degrees is not made, nor one under 12;
        // nor a fisheye under 80, where the shapes could not be told apart.
        return a < 1.0 ? r > 0.75 && r < 2.0 : r > 0.105 && r < 1.92;
    }

    void setLens(const Camera& cam, double shape) {
        TrackLens& l = rig.lens[0];
        l.cam = cam;
        l.half_fov = shapedHalfFov(cam, shape);
        buildLensMask(l);
        sigma = rig.pixelAngle();
        lens_fit.shape = shape;
        traj.lens_cameras.assign(1, l.cam);
        size_t usable = 0;
        for (uint8_t m : l.mask) usable += m ? 1 : 0;
        spacing[0] = std::max(8, (int)(0.8 * std::sqrt((double)usable / std::max(1, opt.max_features))));
        for (Feature& f : feats) {
            f.b = l.bearing(f.px);
            f.b_kf = l.bearing(f.px_kf);
            for (Seen& sn : f.seen) sn.b = l.bearing(sn.px);
        }
        for (size_t p = settled; p < points.size(); p++)
            for (Seen& sn : points[p].obs) sn.b = l.bearing(sn.px);
    }

    // Every `step`-th keyframe from `k0` on, the last always, and every
    // `stride`-th point two of them saw, as a bundle whose first frame is held.
    void lensProblem(int k0, int step, size_t stride, std::vector<BundleFrame>& frames,
                     std::vector<Vec3>& X, std::vector<BundleObs>& obs, std::vector<size_t>& global) const {
        frames.clear();
        X.clear();
        obs.clear();
        global.clear();
        std::vector<int> local(kfs.size(), -1);
        for (size_t k = (size_t)k0; k < kfs.size(); k++) {
            if ((k - (size_t)k0) % (size_t)step && k + 1 < kfs.size()) continue;
            local[k] = (int)frames.size();
            frames.push_back(kfs[k].pose);
            frames.back().fixed = k == (size_t)k0;
        }
        size_t seen = 0;
        for (size_t p = settled; p < points.size(); p++) {
            const MapPoint& mp = points[p];
            if (!mp.alive) continue;
            int n = 0;
            for (const Seen& sn : mp.obs) n += sn.kf >= k0 && local[(size_t)sn.kf] >= 0 ? 1 : 0;
            if (n < 2 || seen++ % stride) continue;
            for (const Seen& sn : mp.obs) {
                if (sn.kf < k0 || local[(size_t)sn.kf] < 0) continue;
                BundleObs o;
                o.frame = local[(size_t)sn.kf];
                o.point = (int)X.size();
                o.px = sn.px.x;
                o.py = sn.px.y;
                obs.push_back(o);
            }
            X.push_back(mp.X);
            global.push_back(p);
        }
    }

    // That bundle solved under `cam`, started from the map as it stands with
    // depth along the held frame's axis stretched by `stretch`: what a longer
    // focal does to a reconstruction, to first order. Returns the cost left.
    double solveUnder(const Camera& cam, double stretch, std::vector<BundleFrame>& frames,
                      std::vector<Vec3>& X, std::vector<BundleObs>& obs, int iterations) const {
        for (BundleObs& o : obs) {
            o.b = cam.bearing({(double)o.px, (double)o.py});
            o.sigma = (float)(1.0 / cam.focal());
        }
        const Mat3 R0 = frames[0].R;
        const Vec3 c0 = frames[0].c;
        auto stretched = [&](const Vec3& w) {
            Vec3 l = mul(R0, w - c0);
            l.z *= stretch;
            return c0 + mul(transpose(R0), l);
        };
        for (Vec3& x : X) x = stretched(x);
        for (BundleFrame& f : frames) f.c = stretched(f.c);
        LocalBundleOptions bo;
        bo.huber = 1.5;
        bo.max_iterations = iterations;
        if (!solveLocalBundle(frames, X, obs, {}, bo).ok) return 1e300;
        // Scored in the picture: the bundle's angles, read at the centre's
        // focal, count an error at a wide lens's edge as a third of itself.
        const double huber = opt.max_error_px;
        double cost = 0;
        for (const BundleObs& o : obs) {
            const BundleFrame& f = frames[(size_t)o.frame];
            const Vec3 d = mul(f.R, X[(size_t)o.point] - f.c);
            double e = 4 * huber;
            if (d.dot(o.b) > 0.05 * d.norm()) {
                const Vec2 q = cam.project(d);
                e = std::min(e, std::hypot(q.x - o.px, q.y - o.py));
            }
            cost += e <= huber ? 0.5 * e * e : huber * (e - 0.5 * huber);
        }
        return cost;
    }

    // Called at a keyframe, after its bundle. The focal is profiled, not
    // stepped: a bundle left to move its own focal slides out along the long
    // side, where depth relief absorbs it, and stays there.
    void fitLens() {
        if (!lens_fit.active || state != State::Tracking) return;
        const int k1 = (int)kfs.size() - 1;
        if (k1 < lens_fit.next_kf) return;
        if (lens_fit.settled) {
            // No longer profiled: solved for, with radial terms and a centre,
            // over the last keyframes. Twice as long to the next solve each
            // time one leaves the focal within two per cent of the last.
            const double f0 = rig.lens[0].cam.focal();
            lens_fit.refused = false;
            const bool ok = solveSpan(std::max(0, k1 - kLensSpan + 1), slot(), false);
            if (lens_fit.refused) {
                // Profiled again from a plain lens of this focal, until it settles.
                const TrackLens& l = rig.lens[0];
                setLens(shapedCamera(l.cam.width, l.cam.height, f0, lens_fit.shape), lens_fit.shape);
                lens_fit.settled = false;
                lens_fit.calm = lens_fit.wide = lens_fit.solves = 0;
                std::fill(std::begin(lens_fit.info), std::end(lens_fit.info), 0.0);
                // Twice as long to the next look each time: a scene that
                // will not say its lens is not asked at every turn.
                lens_fit.next_kf = k1 + (8 << std::min(lens_fit.refusals++, 6));
                return;
            }
            lens_fit.refusals = 0;
            const double moved = ok ? std::fabs(std::log(rig.lens[0].cam.focal() / f0)) : 1.0;
            lens_fit.calm = moved < 0.02 ? std::min(lens_fit.calm + 1, 3) : 0;
            if (lens_fit.calm == 0) std::fill(std::begin(lens_fit.info), std::end(lens_fit.info), 0.0);
            lens_fit.next_kf = k1 + (std::max(30, std::min(k1 / 2, kLensSpan / 2)) << lens_fit.calm);
            lens_fit.solved_kf = k1;
            return;
        }
        const int k0 = std::max(0, k1 - kLensWindow + 1);
        std::vector<BundleFrame> frames0, frames;
        std::vector<Vec3> X0, X;
        std::vector<BundleObs> obs0, obs;
        std::vector<size_t> global;
        lensProblem(k0, kLensStep, 1, frames0, X0, obs0, global);
        if (X0.size() > 400) lensProblem(k0, kLensStep, (X0.size() + 399) / 400, frames0, X0, obs0, global);
        if (X0.size() < 80) {
            lens_fit.next_kf = k1 + 4;
            return;
        }
        const double t0 = nowMs();
        const TrackLens& l = rig.lens[0];
        const int w = l.cam.width, h = l.cam.height;
        const double f0 = l.cam.focal();
        struct Trial {
            double shape, scale, cost;
        };
        std::vector<Trial> trials;
        // Each scale starts from its neighbour's solution, outwards from where
        // the lens stands: a bundle started two steps away does not arrive.
        auto chain = [&](double shape, std::initializer_list<double> scales) {
            frames = frames0;
            X = X0;
            obs = obs0;
            double from = 1.0;
            for (double sc : scales) {
                // A fisheye from a long guess fits only further down the chain.
                if (!shapeFits(w, h, f0 * sc, shape)) continue;
                // A long lens's profile is flat towards longer still, and the
                // noise would walk it there: lenses are likelier near 0.8 of
                // the frame, by 12 % of the cost at e times that either way.
                const double off = std::log(f0 * sc / (0.8 * std::max(w, h)));
                trials.push_back({shape, sc,
                                  solveUnder(shapedCamera(w, h, f0 * sc, shape), sc / from, frames, X, obs, 20) *
                                      (1.0 + 0.12 * off * off)});
                from = sc;
            }
        };
        for (double shape : {1.0, 0.5, 0.0}) {
            if (shape == 1.0 && rig.lens[0].fisheye) continue;
            const bool wide = lens_fit.looks == 0 || shape == lens_fit.shape;
            if (wide) {
                chain(shape, {1.0, 1.25, 1.6, 2.0});
                chain(shape, {0.8, 0.63, 0.5});
            } else {
                chain(shape, {1.0, 1.25});
                chain(shape, {0.8});
            }
        }
        lens_fit.looks++;
        int best = -1;
        for (int i = 0; i < (int)trials.size(); i++)
            if (best < 0 || trials[(size_t)i].cost < trials[(size_t)best].cost) best = i;
        if (best < 0 || trials[(size_t)best].cost >= 1e300) {
            lens_fit.next_kf = k1 + 8;
            return;
        }
        const Trial& tb = trials[(size_t)best];
        // Between its neighbours of the same shape, where a parabola through
        // the three costs bottoms out.
        double scale = tb.scale;
        const Trial* lo = nullptr;
        const Trial* hi = nullptr;
        for (const Trial& t : trials) {
            if (t.shape != tb.shape) continue;
            if (t.scale < tb.scale && (!lo || t.scale > lo->scale)) lo = &t;
            if (t.scale > tb.scale && (!hi || t.scale < hi->scale)) hi = &t;
        }
        const bool edge = !lo || !hi;
        if (!edge) {
            const double x0 = std::log(lo->scale), x1 = std::log(tb.scale), x2 = std::log(hi->scale);
            const double a = (x1 - x0) * (tb.cost - hi->cost), b = (x1 - x2) * (tb.cost - lo->cost);
            if (std::fabs(a - b) > 1e-12)
                scale = std::exp(std::min(x2, std::max(x0, x1 - 0.5 * ((x1 - x0) * a - (x1 - x2) * b) / (a - b))));
        }
        const bool reshaped = tb.shape != lens_fit.shape;
        const double moved = std::fabs(std::log(scale));
        if (dbg_trace) {
            std::fprintf(stderr, "[slam] lens look %d at kf %d frame %lld (%zu points, %.0f ms):", lens_fit.looks, k1,
                         (long long)frame().index, X0.size(), nowMs() - t0);
            for (const Trial& t : trials)
                if (dbg_trace >= 2 || t.shape == tb.shape)
                    std::fprintf(stderr, " %.1f/%.2f:%.0f", t.shape, t.scale, t.cost);
            std::fprintf(stderr, " -> shape %.1f, focal x%.3f = %.1f px%s\n", tb.shape, scale, f0 * scale,
                         edge ? " (edge)" : "");
        }
        // A few per cent the next bundles take up; more is solved for here.
        if (reshaped || moved > 0.05) applyLens(shapedCamera(w, h, f0 * scale, tb.shape), tb.shape, scale, k0);
        else if (moved > 0.004) setLens(shapedCamera(w, h, f0 * scale, tb.shape), tb.shape);
        // Settled once two looks in a row leave it within 6 %, or after eight:
        // a profile too flat to settle on is not worth more. The solve that
        // takes over (solveSpan) follows at the next keyframe but a few.
        lens_fit.calm = !edge && !reshaped && moved < 0.06 ? lens_fit.calm + 1 : 0;
        lens_fit.settled = lens_fit.calm >= 2 || ++lens_fit.wide >= 8;
        if (lens_fit.settled) lens_fit.calm = 0;
        lens_fit.next_kf = k1 + 8;
    }

    // The window re-solved under the new lens and written back: keyframes,
    // points, and the frames between keyframes carried along with theirs.
    void applyLens(const Camera& cam, double shape, double stretch, int k0) {
        std::vector<BundleFrame> frames;
        std::vector<Vec3> X;
        std::vector<BundleObs> obs;
        std::vector<size_t> global;
        lensProblem(k0, 1, 1, frames, X, obs, global);
        const BundleFrame held = frames[0];
        std::vector<char> solved(points.size(), 0);
        solveUnder(cam, stretch, frames, X, obs, 20);
        for (size_t i = 0; i < global.size(); i++) {
            points[global[i]].X = X[i];
            solved[global[i]] = 1;
        }
        // What the bundle did not hold is stretched as its start was.
        for (size_t p = settled; p < points.size(); p++) {
            if (solved[p]) continue;
            Vec3 loc = mul(held.R, points[p].X - held.c);
            loc.z *= stretch;
            points[p].X = held.c + mul(transpose(held.R), loc);
        }
        size_t s = kfs[(size_t)k0].slot;
        for (size_t k = (size_t)k0; k < kfs.size(); k++) {
            const BundleFrame was = kfs[k].pose;
            const BundleFrame& now = frames[k - (size_t)k0];
            const size_t end = k + 1 < kfs.size() ? kfs[k + 1].slot : traj.frames.size();
            const Mat3 turn = mul(transpose(now.R), was.R);
            for (; s < end; s++) {
                TrackedFrame& fr = traj.frames[s];
                if (fr.chunk != (int)traj.chunks.size() - 1) continue;
                fr.c = now.c + mul(turn, fr.c - was.c);
                fr.R = mul(fr.R, mul(transpose(was.R), now.R));
            }
            kfs[k].pose.R = now.R;
            kfs[k].pose.c = now.c;
        }
        pose = kfs.back().pose;
        // Rotations measured under the old lens skew the gyro fit: keep only
        // the window's, as just re-solved.
        if (!gyro_ok) {
            calib_pairs.clear();
            for (size_t k = (size_t)k0 + 1; k < kfs.size(); k++)
                for (size_t back = 1; back <= 2 && back <= k - (size_t)k0; back++)
                    calib_pairs.push_back({kfs[k - back].t, kfs[k].t,
                                           mul(kfs[k - back].pose.R, transpose(kfs[k].pose.R))});
            calib_next = 60;
        }
        setLens(cam, shape);
        tell(TrackEvent::Rewrite);
    }

    // ---- a lens nothing is known about (sfm/slam/LensSearch.h) --------------

    std::unique_ptr<LensSearch> lens_search;
    bool lens_guessed = false, lens_settled = true;
    double lens_since = -1;   // when the search began, seconds
    int64_t next_track = 0;

    void initLensSearch(double error_px) {
        const TrackLens& l = rig.lens[0];
        lens_search = std::make_unique<LensSearch>(l.cam.width, l.cam.height, error_px, l.fisheye);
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
        if (lens_since < 0) lens_since = frame().t;
        const bool found = lens_search->push(tracks);
        // Three seconds without an answer: a usual lens, and the map corrects it.
        if (!found && frame().t - lens_since < 3.0) return;
        LensResult r = lens_search->result();
        TrackLens& l = rig.lens[0];
        // From the long side: the profile comes down from twice the focal and
        // climbs only slowly from under it.
        const double side = std::max(l.cam.width, l.cam.height);
        if (!found || r.camera.focal() < 0.2 * side || r.camera.focal() > 2.5 * side) {
            r = LensResult();
            r.camera = l.fisheye ? shapedCamera(l.cam.width, l.cam.height, 0.4 * side, 0.0)
                                 : shapedCamera(l.cam.width, l.cam.height, 0.9 * side, 1.0);
            r.half_fov = shapedHalfFov(r.camera, l.fisheye ? 0.0 : 1.0);
        }
        l.cam = r.camera;
        l.half_fov = r.half_fov;
        buildLensMask(l);
        sigma = rig.pixelAngle();
        lens_settled = true;
        traj.lens_cameras.assign(1, l.cam);
        lens_fit.active = true;
        lens_fit.shape = l.cam.model == CamModel::SimplePinhole ? 1.0 : l.cam.k1 > 0.01 ? 0.5 : 0.0;
        lens_hold = kLensWindow;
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
        // A log longer than its video: the video was cut from the recording.
        const double ahead = opt.video_seconds > 0 ? imu->imuLast() - opt.video_seconds : 0;
        const bool cut = ahead > 1.0 && calib_pairs.size() >= 100 && calib_wide < 3;
        if (cut) calib_wide++;
        const TimeOffsetFit to = estimateTimeOffsetFrom(calib_pairs, *imu, 0.2, cut ? ahead : 0);
        std::vector<RotationPairObs> shifted = calib_pairs;
        for (RotationPairObs& rp : shifted) {
            rp.t0 += to.offset;
            rp.t1 += to.offset;
        }
        const ExtrinsicFit fit = calibrateImuExtrinsicFrom(shifted, {}, *imu);
        if (dbg_trace >= 2)
            std::fprintf(stderr, "[slam] gyro fit on %zu pairs: ok %d, degenerate %d, %.2f deg, offset %.3f s\n",
                         calib_pairs.size(), (int)fit.ok, (int)fit.degenerate, fit.sig_rot_deg, to.offset);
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

    // SS_SLAM_DUMP=DIR, SS_SLAM_DUMP_RANGE=a:b: lens 0 of each frame in the
    // range as a PPM with its features: green on a point and agreeing, red
    // disagreeing, yellow with no point yet.
    const char* dump_dir = spirula::env("SLAM_DUMP");
    int64_t dump_lo = 0, dump_hi = INT64_MAX;
    bool dump_ranged = false;
    void dumpFrame(const std::vector<const uint8_t*>& grey) {
        if (!dump_dir) return;
        if (!dump_ranged) {
            dump_ranged = true;
            if (const char* r = spirula::env("SLAM_DUMP_RANGE")) {
                long long a = 0, b = 0;
                if (std::sscanf(r, "%lld:%lld", &a, &b) == 2) dump_lo = a, dump_hi = b;
            }
        }
        const TrackedFrame& fr = frame();
        if (fr.index < dump_lo || fr.index > dump_hi) return;
        const int w = rig.lens[0].cam.width, h = rig.lens[0].cam.height;
        std::vector<uint8_t> rgb((size_t)w * h * 3);
        for (size_t i = 0; i < (size_t)w * h; i++) rgb[3 * i] = rgb[3 * i + 1] = rgb[3 * i + 2] = grey[0][i];
        for (const Feature& f : feats) {
            if (f.lens != 0) continue;
            const uint8_t c[3] = {(uint8_t)(f.point < 0 || !f.inlier ? 255 : 0),
                                  (uint8_t)(f.point < 0 || f.inlier ? 255 : 0), 0};
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++) {
                    const int x = (int)f.px.x + dx, y = (int)f.px.y + dy;
                    if (x < 0 || y < 0 || x >= w || y >= h || (std::abs(dx) < 2 && std::abs(dy) < 2)) continue;
                    std::copy_n(c, 3, rgb.data() + ((size_t)y * w + x) * 3);
                }
        }
        char name[512];
        std::snprintf(name, sizeof name, "%s/%06lld_c%d_s%d_k%d.ppm", dump_dir, (long long)fr.index,
                      fr.chunk, (int)state, fr.keyframe ? 1 : 0);
        if (FILE* f = std::fopen(name, "wb")) {
            std::fprintf(f, "P6\n%d %d\n255\n", w, h);
            std::fwrite(rgb.data(), 1, rgb.size(), f);
            std::fclose(f);
        }
    }

    // ---- places, and the loops between them ----------------------------------

    bool readKeys(std::vector<FrameKeys>& out) {
        const double t0 = nowMs();
        out.resize(rig.lens.size());
        bool ok = true;
        for (size_t l = 0; l < rig.lens.size() && ok; l++) ok = keys(cur_pyr[l].level[0].data(), rig.lens[l], out[l]);
        if (!ok) {
            // A device that failed once is not asked again.
            keys = nullptr;
            out.clear();
        }
        stats.ms_keys += nowMs() - t0;
        return ok;
    }

    // Keeps this frame as a place once the view is another than the last one's.
    void notePlace() {
        const TrackedFrame& f = frame();
        if (!keys || state != State::Tracking || f.status != FrameStatus::Tracked || !(f.depth > 0)) return;
        if (!places.empty()) {
            const TrackedFrame& was = traj.frames[places.back().slot];
            const double turn = rig.full_sphere ? 0 : so3Log(mul(f.R, transpose(was.R))).norm();
            if (was.chunk == f.chunk && was.piece == f.piece &&
                (f.c - was.c).norm() < place_every * opt.place_move * f.depth &&
                turn < place_every * opt.place_turn_deg * kDeg)
                return;
        }
        TrackPlace p;
        p.slot = slot();
        if (!readKeys(p.keys)) return;
        for (FrameKeys& k : p.keys) k = k.thinned(opt.place_keys);
        places.push_back(std::move(p));
        if ((int)places.size() <= opt.max_places) return;
        size_t kept = 0;
        for (size_t i = 0; i < places.size(); i += 2) {
            if (kept != i) places[kept] = std::move(places[i]);
            kept++;
        }
        places.resize(kept);
        place_every *= 2;
    }

    // Stretches the picture went dark between, joined by the IMU.
    void bridgeGaps() {
        if (!gyro_ok || !imu || traj.chunks.size() < 2 || spirula::env("SLAM_NO_BRIDGE")) return;
        ImuBridgeOptions bo;
        bo.verbose = dbg_trace;
        const int64_t before = (int64_t)traj.chunks.size();
        const ImuBridgeStats st = bridgeChunks(traj, {chunk_points, chunk_point_slots, chunk_point_ids}, *imu, X,
                                               gyro_sign, imu_dt, bo);
        if (st.joined == 0) return;
        stats.chunks += (int64_t)traj.chunks.size() - before;
        stats.bridged = 0;
        for (const TrackedFrame& f : traj.frames) stats.bridged += f.status == FrameStatus::Bridged ? 1 : 0;
        tell(TrackEvent::Loops);
    }

    void closeLoops() {
        if (places.empty() || spirula::env("SLAM_NO_LOOPS")) return;
        places.erase(std::remove_if(places.begin(), places.end(), [&](const TrackPlace& p) {
                         return traj.frames[p.slot].chunk < 0;
                     }), places.end());
        TrackLoopOptions lo;
        lo.sigma = sigma;
        lo.verbose = dbg_trace;
        stats.loops = closeTrackLoops(traj, chunk_points, chunk_point_slots, chunk_point_ids, rig, places, lo);
        const TrackLoopStats& st = stats.loops;
        stats.chunks -= st.joined;
        if (dbg_trace)
            std::fprintf(stderr, "[loop] %d places, %d pairs tried, %d fit in %d runs: %d closed, %d chunk(s) joined; "
                         "refused %d short, %d with a rival, %d too far, %d contradicted; moved up to %.2f depths, %.0f ms\n",
                         st.places, st.tried, st.found, st.runs, st.closed, st.joined, st.thin, st.rivalled,
                         st.too_far, st.contradicted, st.moved, st.ms);
        if (st.closed + st.joined > 0) tell(TrackEvent::Loops);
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
            slack = calm_flow > 0 && frame().flow > 0
                        ? std::min(3.0, std::max(1.0, (double)frame().flow / calm_flow))
                        : 1.0;
            stats.ms_track += nowMs() - t0;
            if (!lens_settled) {
                stepLens();
            } else if (state == State::Init || state == State::Seeking) {
                frames_since_kf++;
                stepSeed(have_gyro, delta);
            } else {
                stepTrack(have_gyro, delta, t - prev_t);
            }
        }
        notePlace();
        dumpFrame(grey);
        prev_pyr.swap(cur_pyr);
        prev_t = t;
        tell(TrackEvent::Frame);
    }
};

Tracker::Tracker(TrackRig rig, const TrackerOptions& options, const SensorTimeline* imu)
    : impl_(new Impl) {
    impl_->rig = std::move(rig);
    impl_->opt = options;
    const bool guessed = impl_->rig.lens.size() == 1 && !impl_->rig.lens[0].calibrated;
    const double search_error_px = options.max_error_px;
    if (guessed) {
        impl_->opt.max_error_px = options.guessed_error_px;
        impl_->calm_flow = options.calm_flow_px;
    }
    impl_->thin_parallax = 0.2 * options.keyframe_parallax_deg * kDeg;
    impl_->alone = !imu || (!imu->hasGyro() && !imu->canPreintegrate());
    if (impl_->alone) {
        impl_->opt.init_parallax_deg = options.plain_init_parallax_deg;
        impl_->opt.min_triangulation_deg = options.plain_min_triangulation_deg;
        impl_->opt.min_inliers = options.plain_min_inliers;
        impl_->opt.keyframe_parallax_deg = options.plain_keyframe_parallax_deg;
    }
    // For experiments (docs/notes/slam-pass.md, "Looking at a track").
    if (const char* e = spirula::env("SLAM_WINDOW")) impl_->opt.window = std::atoi(e);
    if (const char* e = spirula::env("SLAM_KF_DEG")) impl_->opt.keyframe_parallax_deg = std::atof(e);
    if (const char* e = spirula::env("SLAM_TRI_DEG")) impl_->opt.min_triangulation_deg = std::atof(e);
    if (const char* e = spirula::env("SLAM_INIT_DEG")) impl_->opt.init_parallax_deg = std::atof(e);
    if (const char* e = spirula::env("SLAM_ERR_PX")) impl_->opt.max_error_px = std::atof(e);
    impl_->imu = imu;
    impl_->keep_past = impl_->alone;
    impl_->reuse_points = impl_->alone && !spirula::env("SLAM_NO_REUSE");
    impl_->follow_keyframes = impl_->alone;
    impl_->sigma = impl_->rig.pixelAngle();
    impl_->traj.full_sphere = impl_->rig.full_sphere;
    if (impl_->rig.lens.size() == 1 && !impl_->rig.lens[0].calibrated) {
        TrackLens& l = impl_->rig.lens[0];
        // SS_SLAM_FOCAL: a rectilinear focal as a share of the long side, unsearched.
        if (const char* e = spirula::env("SLAM_FOCAL")) {
            l.cam = Camera::defaultFor(0, l.cam.width, l.cam.height,
                                       std::atof(e) * std::max(l.cam.width, l.cam.height),
                                       CamModel::SimplePinhole);
            // SS_SLAM_LENS: "k1,k2,cx,cy" beside it, the centre in grey pixels.
            if (const char* k = spirula::env("SLAM_LENS")) {
                l.cam.model = CamModel::Radial;
                std::sscanf(k, "%lf,%lf,%lf,%lf", &l.cam.k1, &l.cam.k2, &l.cam.cx, &l.cam.cy);
            }
            l.stated = true;
            l.exact = spirula::env("SLAM_LENS_HELD") != nullptr;
        }
        if (l.stated) {
            // A lens somebody gave is where the track starts: not searched
            // for, and solved for with the poses unless given as exact.
            buildLensMask(l);
            impl_->sigma = impl_->rig.pixelAngle();
            impl_->traj.lens_cameras.assign(1, l.cam);
            impl_->lens_guessed = true;
            impl_->lens_fit.shape = l.cam.model == CamModel::OpenCVFisheye ? 0.0 : 1.0;
            if (!l.exact) {
                impl_->lens_fit.active = true;
                impl_->lens_hold = Impl::kLensWindow;
            }
        } else {
            impl_->initLensSearch(search_error_px);
        }
    }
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

void Tracker::setKeys(KeySource keys) { impl_->keys = std::move(keys); }

void Tracker::push(int64_t index, double t, const std::vector<const uint8_t*>& grey) {
    impl_->push(index, t, grey);
}

void Tracker::finish() {
    if (!impl_->traj.frames.empty()) impl_->endChunk(impl_->traj.frames.size() - 1);
    impl_->bridgeGaps();
    impl_->dropShortChunks();
    impl_->chunk_points.resize(impl_->traj.chunks.size());
    impl_->chunk_point_ids.resize(impl_->traj.chunks.size());
    impl_->chunk_point_slots.resize(impl_->traj.chunks.size());
    impl_->closeLoops();
    // A lens the search never settled is nobody's starting point.
    if (!impl_->lens_guessed || !impl_->lens_settled) impl_->traj.lens_cameras.clear();
}

const Trajectory& Tracker::trajectory() const { return impl_->traj; }
const TrackerStats& Tracker::stats() const { return impl_->stats; }
const TrackRig& Tracker::rig() const { return impl_->rig; }
const std::vector<std::vector<Vec3>>& Tracker::chunkPoints() const { return impl_->chunk_points; }
const std::vector<std::vector<uint32_t>>& Tracker::chunkPointIds() const { return impl_->chunk_point_ids; }

void Tracker::watch(std::function<void(TrackEvent)> on_event) { impl_->on_event = std::move(on_event); }

size_t Tracker::mapSize() const { return impl_->points.size(); }
size_t Tracker::mapBase() const { return impl_->map_base; }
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
