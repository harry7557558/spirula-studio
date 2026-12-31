// The camera tracker's parts (src/sfm/slam/) and what the mapper does with a
// track (map/PoseChain.h, map/TrackPriors.h), each on synthetic data: feature
// tracking on a shifted texture, the window bundle and its focal, the lens
// search, the track file and frame plan, the Insta360 lens string, and a
// drifted loop closed with a look-alike tie refused, places known again by
// their keypoints and copies of them left alone, seconds in the dark crossed
// on the IMU. No GPU, no video.
//
//   sfm_slam_test [--verbose]
//
// Prints FAIL lines and returns the count.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "sfm/core/CameraSetup.h"
#include "sfm/core/LensCalibration.h"
#include "sfm/core/Pose.h"
#include "sfm/core/SensorTimeline.h"
#include "sfm/map/GlobalPaths.h"
#include "sfm/map/ImuExtrinsic.h"
#include "sfm/map/LevelVote.h"
#include "sfm/map/Partition.h"
#include "sfm/map/PoseChain.h"
#include "sfm/map/TrackPriors.h"
#include "sfm/slam/ChunkBundle.h"
#include "sfm/slam/Gaps.h"
#include "sfm/slam/Slips.h"
#include "sfm/slam/TrackLoops.h"
#include "sfm/slam/ImuBridge.h"
#include "sfm/slam/InertialAlign.h"
#include "sfm/slam/Klt.h"
#include "sfm/slam/LensSearch.h"
#include "sfm/slam/LocalBundle.h"
#include "sfm/slam/MotionPrior.h"
#include "sfm/slam/Trajectory.h"
#include "sfm/tests/SyntheticTelemetry.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;
using namespace sfm::slam;

static int fails = 0;
static bool verbose = false;
static void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("  FAIL: %s\n", what.c_str());
        fails++;
    } else if (verbose) {
        std::printf("  ok: %s\n", what.c_str());
    }
}

static double angleBetween(const Vec3& a, const Vec3& b) {
    return std::atan2(a.cross(b).norm(), a.dot(b));
}

// ---------------------------------------------------------------------------
// Lucas-Kanade on a smooth random texture moved by a known amount
// ---------------------------------------------------------------------------

static std::vector<uint8_t> texture(int w, int h, double dx, double dy) {
    // A sum of sinusoids over a decade and a half of scales, coarse ones the
    // stronger, as a photograph's are: every pyramid level has something to hold.
    std::mt19937 rng(11);
    std::uniform_real_distribution<double> u(0, 1);
    struct Wave { double kx, ky, ph, a; };
    std::vector<Wave> waves;
    for (int i = 0; i < 60; i++) {
        const double k = 0.02 * std::pow(30.0, u(rng)), dir = 6.28 * u(rng);
        waves.push_back({k * std::cos(dir), k * std::sin(dir), u(rng) * 6.28, 2.5 / std::sqrt(k)});
    }
    std::vector<uint8_t> im((size_t)w * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double v = 128;
            for (const Wave& k : waves) v += k.a * std::sin(k.kx * (x - dx) + k.ky * (y - dy) + k.ph);
            im[(size_t)y * w + x] = (uint8_t)std::min(255.0, std::max(0.0, v));
        }
    return im;
}

static void testKlt() {
    std::printf("klt\n");
    const int w = 320, h = 240;
    const double dx = 7.3, dy = -4.6;
    Pyramid a, b;
    a.build(texture(w, h, 0, 0).data(), w, h, 4);
    b.build(texture(w, h, dx, dy).data(), w, h, 4);
    std::vector<Pt> corners;
    detectCorners(a, nullptr, {}, 20, 200, corners);
    check(corners.size() >= 60, "corners found on a textured frame (" + std::to_string(corners.size()) + ")");
    std::vector<Pt> to = corners;
    std::vector<uint8_t> ok;
    trackPoints(a, b, corners, to, ok, KltOptions());
    // Judged where the corner stays in the frame after the shift.
    int good = 0, tracked = 0, inside = 0;
    for (size_t i = 0; i < corners.size(); i++) {
        const float x = corners[i].x + (float)dx, y = corners[i].y + (float)dy;
        if (x < 8 || y < 8 || x > w - 9 || y > h - 9) continue;
        inside++;
        if (!ok[i]) continue;
        tracked++;
        good += std::hypot(to[i].x - x, to[i].y - y) < 0.15 ? 1 : 0;
    }
    if (verbose) std::printf("    %d of %d tracked, %d on the shift\n", tracked, inside, good);
    check(tracked * 10 >= inside * 8, "four in five corners tracked across a 9 px shift");
    check(good * 100 >= tracked * 95, "tracked corners land within 0.15 px of the shift");
    // A taken cell yields no second corner.
    std::vector<Pt> more;
    detectCorners(a, nullptr, corners, 20, 200, more);
    bool clash = false;
    for (const Pt& p : more)
        for (const Pt& q : corners)
            clash = clash || ((int)(p.x / 20) == (int)(q.x / 20) && (int)(p.y / 20) == (int)(q.y / 20));
    check(!clash, "no corner detected in a cell that holds one");

    // A shift past Lucas-Kanade's reach is found from the whole picture, and
    // the corners followed from there.
    Pyramid c;
    c.build(texture(w, h, 61, -37).data(), w, h, 4);
    Pt shift;
    check(coarseShift(a, c, shift) && std::fabs(shift.x - 61) <= 2 && std::fabs(shift.y + 37) <= 2,
          "a 71 px shift is found from the whole picture to 2 px");
    std::vector<Pt> far_to;
    for (const Pt& q : corners) far_to.push_back({q.x + shift.x, q.y + shift.y});
    trackPoints(a, c, corners, far_to, ok, KltOptions());
    int landed = 0, could = 0;
    for (size_t i = 0; i < corners.size(); i++) {
        const float x = corners[i].x + 61, y = corners[i].y - 37;
        if (x < 8 || y < 8 || x > w - 9 || y > h - 9) continue;
        could++;
        landed += ok[i] && std::hypot(far_to[i].x - x, far_to[i].y - y) < 0.3 ? 1 : 0;
    }
    check(could >= 20 && landed * 10 >= could * 8, "and the corners are followed from it");
    Pyramid other;
    other.build(texture(w, h, 4000, 2500).data(), w, h, 4);
    check(!coarseShift(a, other, shift), "another picture altogether matches at no shift");
    // A phone's frame, wider than tall, still gets its fourth level.
    Pyramid wide;
    wide.build(std::vector<uint8_t>(674 * 380, 90).data(), 674, 380, 4);
    check(wide.levels() == 4 && wide.h[3] == 47, "a 674 x 380 frame has four levels");
}

// ---------------------------------------------------------------------------
// A walk past a cloud of points, seen through a lens
// ---------------------------------------------------------------------------

struct Scene {
    std::vector<Vec3> points;
    std::vector<BundleFrame> frames;
};

// `reach` scales how far the camera goes: 1 is two metres past points 6 m off.
static Scene makeScene(int nframes, bool turn_only, unsigned seed, double reach = 1.0) {
    Scene s;
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(-1, 1);
    for (int i = 0; i < 400; i++) s.points.push_back({8 * u(rng), 4 * u(rng), 6 + 5 * u(rng)});
    for (int k = 0; k < nframes; k++) {
        const double t = (double)k / (nframes - 1);
        BundleFrame f;
        // Looking down +z, panning a little as it goes.
        f.R = so3Exp(Vec3{0.05 * std::sin(6 * t), (turn_only ? 0.5 * reach : 0.15) * (t - 0.5), 0.03 * t});
        f.c = turn_only ? Vec3{0, 0, 0}
                        : Vec3{(2.0 * t - 1.0) * reach, 0.2 * std::sin(5 * t), 0.6 * t * reach};
        s.frames.push_back(f);
    }
    return s;
}

static void testBundle() {
    std::printf("local bundle\n");
    const Scene truth = makeScene(8, false, 3);
    const Camera cam = Camera::defaultFor(0, 640, 480, 420, CamModel::SimplePinhole);
    std::vector<BundleObs> obs;
    std::mt19937 rng(5);
    std::normal_distribution<double> noise(0, 0.2);
    for (size_t f = 0; f < truth.frames.size(); f++)
        for (size_t p = 0; p < truth.points.size(); p++) {
            const Vec3 d = mul(truth.frames[f].R, truth.points[p] - truth.frames[f].c);
            if (d.z < 0.5) continue;
            Vec2 px = cam.project(d);
            if (px.x < 5 || px.y < 5 || px.x > 634 || px.y > 474) continue;
            px.x += noise(rng);
            px.y += noise(rng);
            BundleObs o;
            o.frame = (int)f;
            o.point = (int)p;
            o.b = cam.bearing(px);
            o.sigma = (float)(1.0 / cam.focal());
            o.px = (float)px.x;
            o.py = (float)px.y;
            obs.push_back(o);
        }
    auto perturbed = [&](Scene& s, double amount, unsigned seed) {
        std::mt19937 r(seed);
        std::normal_distribution<double> n(0, amount);
        s = truth;
        for (size_t f = 2; f < s.frames.size(); f++) {
            s.frames[f].R = mul(so3Exp(Vec3{n(r), n(r), n(r)} * 0.3), s.frames[f].R);
            s.frames[f].c = s.frames[f].c + Vec3{n(r), n(r), n(r)};
        }
        for (Vec3& X : s.points) X = X + Vec3{n(r), n(r), n(r)} * 3.0;
        s.frames[0].fixed = s.frames[1].fixed = true;
    };
    Scene s;
    perturbed(s, 0.03, 9);
    LocalBundleOptions bo;
    bo.max_iterations = 15;
    LocalBundleResult res = solveLocalBundle(s.frames, s.points, obs, {}, bo);
    double worst_c = 0, med = 0;
    for (size_t f = 0; f < s.frames.size(); f++)
        worst_c = std::max(worst_c, (s.frames[f].c - truth.frames[f].c).norm());
    std::vector<float> e = res.error;
    std::nth_element(e.begin(), e.begin() + (std::ptrdiff_t)(e.size() / 2), e.end());
    med = e[e.size() / 2];
    check(res.ok && res.cost_after < 0.05 * res.cost_before, "the solve cuts the cost twentyfold");
    check(worst_c < 0.02, "every centre within 2 cm of the truth (" + std::to_string(worst_c) + ")");
    check(med < 0.5, "median error under half a sigma of a 0.2 px noise (" + std::to_string(med) + ")");

    // Points held where they are: the poses come to them, and they do not move.
    {
        Scene h = truth;
        std::mt19937 r(21);
        std::normal_distribution<double> n(0, 0.03);
        for (size_t f = 2; f < h.frames.size(); f++) h.frames[f].c = h.frames[f].c + Vec3{n(r), n(r), n(r)};
        h.frames[0].fixed = h.frames[1].fixed = true;
        std::vector<uint8_t> held(h.points.size(), 0);
        for (size_t p = 0; p < h.points.size(); p += 2) held[p] = 1;
        for (size_t p = 1; p < h.points.size(); p += 2) h.points[p] = h.points[p] + Vec3{n(r), n(r), n(r)} * 3.0;
        const std::vector<Vec3> before = h.points;
        LocalBundleOptions ho;
        ho.max_iterations = 15;
        ho.held = &held;
        const LocalBundleResult hr = solveLocalBundle(h.frames, h.points, obs, {}, ho);
        double moved_held = 0, worst = 0;
        for (size_t p = 0; p < h.points.size(); p += 2) moved_held = std::max(moved_held, (h.points[p] - before[p]).norm());
        for (size_t f = 0; f < h.frames.size(); f++) worst = std::max(worst, (h.frames[f].c - truth.frames[f].c).norm());
        check(hr.ok && moved_held == 0, "a held point stays where it is");
        check(worst < 0.02, "the poses are solved against the held points (" + std::to_string(worst) + ")");
    }

    // A rotation prior that disagrees with a frame pulls it only as far as its sigma allows.
    perturbed(s, 0.03, 9);
    BundleRotationPrior pr;
    pr.i = 2;
    pr.j = 3;
    pr.R_ji = mul(truth.frames[3].R, transpose(truth.frames[2].R));
    pr.sigma = 1e-4;
    res = solveLocalBundle(s.frames, s.points, obs, {pr}, bo);
    const Mat3 rel = mul(s.frames[3].R, transpose(s.frames[2].R));
    check(so3Log(mul(rel, transpose(pr.R_ji))).norm() < 5e-4, "a tight rotation prior is met");

    // Bearings made with a focal 15 % long: the solve finds the factor back.
    perturbed(s, 0.01, 4);
    Camera wrong = cam;
    wrong.fx = wrong.fy = cam.focal() * 1.15;
    std::vector<BundleObs> wobs = obs;
    for (BundleObs& o : wobs) {
        o.b = wrong.bearing({(double)o.px, (double)o.py});
        o.sigma = (float)(1.0 / wrong.focal());
    }
    bo.refine_focal = true;
    bo.camera = &wrong;
    bo.max_iterations = 25;
    res = solveLocalBundle(s.frames, s.points, wobs, {}, bo);
    check(std::fabs(res.focal_scale * 1.15 - 1.0) < 0.02,
          "a focal 15 % long is scaled back to within 2 % (" + std::to_string(res.focal_scale) + ")");

    // One thread or the whole pool: the same bits, whatever the solve is asked for.
    std::vector<uint8_t> some_held(truth.points.size(), 0);
    for (size_t p = 0; p < some_held.size(); p += 7) some_held[p] = 1;
    for (const bool focal : {false, true}) {
        LocalBundleOptions to;
        to.max_iterations = 8;
        to.held = &some_held;
        to.refine_focal = focal;
        to.camera = &wrong;
        Scene one_thread, pooled;
        perturbed(one_thread, 0.03, 9);
        pooled = one_thread;
        to.threads = 1;
        const LocalBundleResult a = solveLocalBundle(one_thread.frames, one_thread.points, focal ? wobs : obs, {pr}, to);
        to.threads = 0;
        const LocalBundleResult b = solveLocalBundle(pooled.frames, pooled.points, focal ? wobs : obs, {pr}, to);
        bool same = a.ok && b.ok && a.iterations == b.iterations && a.cost_before == b.cost_before &&
                    a.cost_after == b.cost_after && a.focal_scale == b.focal_scale && a.error == b.error;
        for (size_t f = 0; f < truth.frames.size(); f++) {
            const Vec3 &p = one_thread.frames[f].c, &q = pooled.frames[f].c;
            same = same && one_thread.frames[f].R == pooled.frames[f].R && p.x == q.x && p.y == q.y && p.z == q.z;
        }
        for (size_t i = 0; i < truth.points.size(); i++) {
            const Vec3 &p = one_thread.points[i], &q = pooled.points[i];
            same = same && p.x == q.x && p.y == q.y && p.z == q.z;
        }
        check(same && a.cost_after < a.cost_before,
              std::string("the pool gives one thread's answer to the bit") + (focal ? ", focal refined" : ""));
    }

    // One pose against the fixed points.
    BundleFrame one = truth.frames[5];
    one.R = mul(so3Exp(Vec3{0.01, -0.02, 0.01}), one.R);
    one.c = one.c + Vec3{0.05, -0.03, 0.04};
    std::vector<BundleObs> mine;
    for (const BundleObs& o : obs)
        if (o.frame == 5) mine.push_back(o);
    refineFramePose(one, truth.points, mine, mat3Identity(), 0.0);
    check((one.c - truth.frames[5].c).norm() < 0.01, "a single pose refines onto its points");
}

// ---------------------------------------------------------------------------
// Lens search: tracks through a lens the search is not told
// ---------------------------------------------------------------------------

static bool findLens(const Camera& lens, bool turn_only, LensResult& out) {
    const Scene s = makeScene(400, turn_only, 21, 4.0);
    LensSearch search(lens.width, lens.height, 1.5);
    std::mt19937 rng(8);
    std::normal_distribution<double> noise(0, 0.15);
    for (const BundleFrame& f : s.frames) {
        std::vector<std::pair<int64_t, Pt>> tracks;
        for (size_t p = 0; p < s.points.size(); p++) {
            const Vec3 d = mul(f.R, s.points[p] - f.c);
            if (d.z < 0.2 * d.norm()) continue;
            const Vec2 px = lens.project(d);
            if (px.x < 4 || px.y < 4 || px.x > lens.width - 5 || px.y > lens.height - 5) continue;
            tracks.push_back({(int64_t)p, Pt{(float)(px.x + noise(rng)), (float)(px.y + noise(rng))}});
        }
        if (search.push(tracks)) break;
    }
    out = search.result();
    return out.found;
}

// The angle a lens puts at a tenth and at 45 % of the frame's width from its centre.
static double lensAngle(const Camera& c, double frac) {
    return angleBetween(c.bearing({c.cx, c.cy}), c.bearing({c.cx + frac * c.width, c.cy}));
}

static void testLensSearch() {
    std::printf("lens search\n");
    {
        // A turn read off directions, a fifth of them something else's.
        std::mt19937 rng(5);
        std::normal_distribution<double> g(0, 1);
        const Mat3 R = so3Exp(Vec3{0.05, -0.21, 0.08});
        std::vector<Vec3> a, b;
        for (int i = 0; i < 200; i++) {
            const Vec3 d = Vec3{0.6 * g(rng), 0.4 * g(rng), 1.0}.normalized();
            a.push_back(d);
            b.push_back(i % 5 ? (mul(R, d) + Vec3{g(rng), g(rng), g(rng)} * 0.0005).normalized()
                              : Vec3{g(rng), g(rng), 1.0}.normalized());
        }
        Mat3 got;
        std::vector<char> mask;
        const int in = fitRotation(a, b, 0.003, 1, got, mask);
        check(in >= 155 && in <= 168 && so3Log(mul(got, transpose(R))).norm() < 0.0005,
              "a turn is read off directions a fifth of which are not its (" + std::to_string(in) + ")");
    }
    struct Case { const char* name; Camera cam; bool turn; };
    std::vector<Case> cases;
    cases.push_back({"a phone's main lens, walking", Camera::defaultFor(0, 640, 360, 470, CamModel::SimplePinhole), false});
    cases.push_back({"an ultra-wide, walking", Camera::defaultFor(0, 640, 360, 240, CamModel::SimplePinhole), false});
    cases.push_back({"an ultra-wide, turning on the spot", Camera::defaultFor(0, 640, 360, 240, CamModel::SimplePinhole), true});
    Camera fish = Camera::defaultFor(0, 640, 480, 250, CamModel::OpenCVFisheye);
    cases.push_back({"an equidistant fisheye, walking", fish, false});
    for (const Case& c : cases) {
        LensResult r;
        const bool found = findLens(c.cam, c.turn, r);
        check(found, std::string(c.name) + ": a lens is named");
        if (!found) continue;
        // Judged where it matters: the angle the lens gives a pixel near the edge.
        const double want = lensAngle(c.cam, 0.45), got = lensAngle(r.camera, 0.45);
        if (verbose)
            std::printf("    %s: edge angle %.2f deg against %.2f, focal %.1f, error %.2f px, %s\n",
                        c.name, got * 180 / M_PI, want * 180 / M_PI, r.camera.focal(), r.error_px,
                        r.rotation ? "rotation" : "reconstruction");
        check(std::fabs(got / want - 1.0) < 0.08, std::string(c.name) + ": edge angle within 8 %");
        check(r.rotation == c.turn, std::string(c.name) + ": judged the way it moved");
    }
}

// ---------------------------------------------------------------------------
// Track file, pose lookup, frame plan
// ---------------------------------------------------------------------------

static Trajectory straightTrack(int n, double step, double depth, int stride) {
    Trajectory tr;
    tr.fps = 30;
    tr.lens_from_file = true;
    tr.lenses.push_back({});
    TrackedChunk ch;
    ch.metric = ch.upright = true;
    ch.scale_sigma = 0.01;
    for (int i = 0; i < n; i++) {
        TrackedFrame f;
        f.index = (int64_t)i * stride;
        f.t = f.index / 30.0;
        f.chunk = 0;
        f.status = FrameStatus::Tracked;
        f.R = so3Exp(Vec3{0, 0.002 * i, 0});
        f.c = {step * i, 0, 0};
        f.depth = (float)depth;
        f.near_depth = (float)depth;
        f.path = step * i;
        f.tracked = 100;
        tr.frames.push_back(f);
    }
    ch.first = 0;
    ch.last = tr.frames.size() - 1;
    tr.chunks.push_back(ch);
    return tr;
}

static void testTrajectory() {
    std::printf("track file and plan\n");
    Trajectory tr = straightTrack(300, 0.05, 3.0, 2);
    tr.imu_calibrated = true;
    tr.imu_time_offset = -0.012;
    tr.rig_from_imu = so3Exp(Vec3{0.1, -0.2, 0.3});
    const std::string path =
        (std::filesystem::temp_directory_path() / "sfm_slam_test.track").string();
    check(writeTrajectory(path, tr), "the track is written");
    Trajectory back;
    std::string err;
    check(readTrajectory(path, back, err), "and read back");
    double clock = 0;
    check(trackClockOffset(path, clock) && std::fabs(clock + 0.012) < 1e-9,
          "its clock offset is read from the head alone");
    std::filesystem::remove(path);
    bool same = back.frames.size() == tr.frames.size() && back.chunks.size() == 1 &&
                back.chunks[0].metric && back.imu_calibrated && back.lenses.size() == 1;
    for (size_t i = 0; same && i < tr.frames.size(); i++)
        same = back.frames[i].index == tr.frames[i].index &&
               (back.frames[i].c - tr.frames[i].c).norm() < 1e-6 &&
               std::fabs(back.frames[i].near_depth - tr.frames[i].near_depth) < 1e-5 &&
               so3Log(mul(back.frames[i].R, transpose(tr.frames[i].R))).norm() < 1e-6;
    check(same, "every frame survives the round trip");
    {
        // Which of a chunk's maps posed a frame is kept; a file from before
        // pieces were written is still read, and says it has none.
        Trajectory pieced = tr;
        for (size_t i = 100; i < pieced.frames.size(); i++) pieced.frames[i].piece = 2;
        writeTrajectory(path, pieced);
        Trajectory got;
        const bool ok = readTrajectory(path, got, err);
        check(ok && got.pieced && got.frames[99].piece == 0 && got.frames[100].piece == 2,
              "and the piece each frame is of");
        FILE* f = std::fopen(path.c_str(), "w");
        std::fprintf(f, "spirula-track 3\nvideo 30 0 0\nlens 0 1 0 0 0 0 0 0\nchunk 0 0 0 0 4\n"
                        "frame 7 0 1 0.2 1 0 0 0 0.5 0 0 3 0.5 120 2\n");
        std::fclose(f);
        const bool old = readTrajectory(path, got, err);
        check(old && !got.pieced && got.frames.size() == 1 && got.frames[0].index == 7,
              "a file from before pieces is read as having none");
        std::filesystem::remove(path);
    }
    {
        // A phone held upright: the pictures kept are the followed ones turned.
        Camera lens = Camera::defaultFor(0, 674, 380, 316.0, CamModel::Radial);
        lens.k1 = -0.02;
        lens.cx = 330.0;
        lens.cy = 186.0;
        const Vec3 d = Vec3{0.31, -0.22, 1.0}.normalized();
        const Vec2 p = lens.project(d);
        bool fits = true;
        for (int turn : {90, 180, 270}) {
            Trajectory t;
            t.lenses.push_back({});
            t.lens_cameras.push_back(lens);
            turnPictures(t, turn);
            const Vec2 q = t.lens_cameras[0].project(mul(transpose(t.lenses[0].R), d));
            const Vec2 want = turn == 90 ? Vec2{379 - p.y, p.x} : turn == 180 ? Vec2{673 - p.x, 379 - p.y}
                                                                               : Vec2{p.y, 673 - p.x};
            fits = fits && std::hypot(q.x - want.x, q.y - want.y) < 1e-6 &&
                   t.lens_cameras[0].width == (turn == 180 ? 674 : 380);
        }
        check(fits, "a turned picture's lens puts a ray on the turned pixel");
    }

    // A frame the tracker skipped sits between its neighbours.
    TrackedFrame f;
    check(poseAt(tr, 101, f) && std::fabs(f.c.x - 0.05 * 50.5) < 1e-9, "an odd frame is interpolated");
    check(!poseAt(tr, 5000, f), "a frame past the track has no pose");
    check(!poseAt(tr, 600, f) && poseAt(tr, 598, f), "nor one two frames past its last, which has");

    // Things 3.1 m away at overlap 0.8 is a frame every 0.62 m: 13 steps of 5 cm.
    Trajectory walk = straightTrack(1500, 0.05, 3.0, 2);
    for (TrackedFrame& fr : walk.frames) fr.near_depth = 3.1f;
    const std::vector<int64_t> plan = planByOverlap(walk, 0.8, 0.0, 2, 15);
    bool even = plan.size() > 100;
    for (size_t i = 2; even && i < plan.size(); i++) even = plan[i] - plan[i - 1] == 26;
    check(even, "a steady walk is spaced evenly, 0.65 m apart (" + std::to_string(plan.size()) + " frames)");
    // Fifteen metres past the same things is one place: sixty frames of it, not twenty-three.
    for (TrackedFrame& fr : tr.frames) fr.near_depth = 3.1f;
    const size_t pass = planByOverlap(tr, 0.8, 0.0, 2, 15).size();
    check(pass >= 56 && pass <= 66, "a short pass is cut finer (" + std::to_string(pass) + " frames)");
    // ... at any overlap no finer than a fortieth of the depth.
    const size_t most = planByOverlap(tr, 0.95, 0.0, 2, 15).size();
    check(most >= 140 && most <= 194, "but never finer than a fortieth of the depth (" + std::to_string(most) + ")");
    // Of the frames that would serve, the one the picture moved least in.
    for (size_t i = 0; i < walk.frames.size(); i++) walk.frames[i].flow = i % 13 == 11 ? 1.0f : 5.0f;
    const std::vector<int64_t> calm = planByOverlap(walk, 0.8, 0.0, 2, 15);
    bool least = calm.size() > 100;
    for (size_t i = 1; least && i < calm.size(); i++) least = calm[i] % 26 == 22;
    check(least, "the frame the picture moved least in is the one kept");
    // Standing still keeps nothing more.
    Trajectory still = straightTrack(300, 0.0, 3.0, 1);
    tr.full_sphere = still.full_sphere = true;
    check(planByOverlap(still, 0.8, 0.0, 2, 15).size() == 1, "a camera that stands still keeps one frame");
    // Turning counts for a lens that does not see everything.
    still.full_sphere = false;
    check(planByOverlap(still, 0.8, 1.2, 2, 15).size() > 1, "a rectilinear lens keeps frames as it turns");
    // Twice round a thing 3 m away, looking at it: the turn that keeps it in
    // view is not counted on top of the way round, 2 pi / 0.2 frames a circle.
    Trajectory orbit = straightTrack(1200, 0.0, 3.0, 1);
    for (size_t i = 0; i < orbit.frames.size(); i++) {
        const double th = 4.0 * M_PI * (double)i / (double)orbit.frames.size();
        orbit.frames[i].R = so3Exp(Vec3{0, -th, 0});
        orbit.frames[i].c = {-3.0 * std::sin(th), 0, -3.0 * std::cos(th)};
    }
    const size_t round = planByOverlap(orbit, 0.8, 1.2, 2, 15).size();
    check(round >= 60 && round <= 66, "circling a subject is spaced by the way round alone (" + std::to_string(round) + ")");
}

// ---------------------------------------------------------------------------
// Insta360 offset string
// ---------------------------------------------------------------------------

static void testLensString() {
    std::printf("lens string\n");
    // Two lenses, generation 3 (tail 3 << 16 | 4 << 8), in a 2000 x 1000 frame.
    const std::string v3 =
        "2_2.0_1600_1601_500_502_0.5_-0.2_90.5_0_0_0_0.2_2.0_-3.0_0.0003_-0.003_2000_1000_113_"
        "2.0_1590_1591_1498_497_-0.6_-0.3_90.1_-0.0015_0.0_-0.032_0.19_2.0_-3.1_-0.002_-0.002_2000_1000_113_"
        "197632";
    const std::vector<LensCalibration> l = insta360_lenses(v3);
    check(l.size() == 2, "two lenses parsed");
    if (l.size() != 2) return;
    check(l[0].form == LensForm::Mei && l[0].xi == 2.0 && l[0].fx == 1600 && l[0].width == 2000,
          "the unified-sphere fields land where the string has them");
    check(l[0].mei[0] == 0.2 && l[0].mei[6] == 0.0003 && l[0].mei[5] == -0.003,
          "Brown's k and p map onto the 13-term block");
    // Back to back: a half turn, 32 mm apart along the axis.
    const double* R = l[1].rig_from_cam;
    const double turn = std::acos(std::max(-1.0, std::min(1.0, (R[0] + R[4] + R[8] - 1) / 2)));
    check(std::fabs(turn - M_PI) < 0.03, "the second lens faces the other way");
    check(std::fabs(l[1].rig_from_cam_t[2] + 0.032) < 0.002 && std::fabs(l[1].rig_from_cam_t[0]) < 0.004,
          "its centre is 32 mm behind the first, along the axis");
    check(insta360_lenses("2_1_2_3").empty() && insta360_lenses("").empty() &&
              insta360_lenses("2_nan_3_4_5_197632").empty(),
          "a string that is not one is refused");

    // One lens of it, scaled to a track, fitted by the fisheye model.
    LensCalibration one = l[0];
    one.width = 1000;
    one.height = 1000;
    LensFit fit;
    check(lensParams(one, CamModel::ThinPrismFisheye, fit), "the fisheye model fits the lens");
    Camera cam;
    cam.model = CamModel::ThinPrismFisheye;
    cam.width = cam.height = 1000;
    unpackColmap(cam, fit.params.data());
    double worst = 0;
    for (int i = 0; i < 200; i++) {
        const double th = fit.theta_max * 0.9 * (i % 20 + 1) / 20.0, ph = 0.31 * i;
        const Vec3 ray{std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th)};
        Vec2 want;
        if (!lensProject(one, ray, want)) continue;
        const Vec2 got = cam.project(ray);
        worst = std::max(worst, std::hypot(got.x - want.x, got.y - want.y));
    }
    check(worst < 1.5, "and agrees with it to 1.5 px inside the fitted field (" + std::to_string(worst) + ")");
}

// ---------------------------------------------------------------------------
// A drifted loop, and the look-alike place beside it
// ---------------------------------------------------------------------------

static void testPoseChain() {
    std::printf("pose chain\n");
    // Twice round a 10 m circle, the second lap a metre up the stairs it is not.
    const int n = 400;
    std::vector<ChainNode> truth((size_t)n), drifted;
    for (int k = 0; k < n; k++) {
        const double a = 4 * M_PI * k / n;
        truth[(size_t)k].Q = so3Exp(Vec3{0, 0, a});
        truth[(size_t)k].p = {10 * std::cos(a), 10 * std::sin(a), 0};
    }
    // Drift: each step a little long and turned a little, so the lap does not close.
    drifted = truth;
    for (int k = 1; k < n; k++) {
        const Mat3 dQ = mul(transpose(truth[(size_t)k - 1].Q), truth[(size_t)k].Q);
        const Vec3 step = mul(transpose(truth[(size_t)k - 1].Q), truth[(size_t)k].p - truth[(size_t)k - 1].p);
        drifted[(size_t)k].Q = mul(mul(drifted[(size_t)k - 1].Q, so3Exp(Vec3{0, 2e-4, 3e-4})), dQ);
        drifted[(size_t)k].p = drifted[(size_t)k - 1].p + mul(drifted[(size_t)k - 1].Q, step * 1.004 + Vec3{0, 0, 0.004});
    }
    const double gap = (drifted[(size_t)n - 1].p - truth[(size_t)n - 1].p).norm();
    check(gap > 0.5, "the drifted lap ends well off the truth (" + std::to_string(gap) + " m)");
    // Ties: the second lap's nodes to the first lap's, as the truth relates them.
    std::vector<ChainTie> ties;
    for (int k = n / 2 + 5; k < n; k += 3) {
        const int a = k - n / 2;
        ChainTie t;
        t.a = (uint32_t)a;
        t.b = (uint32_t)k;
        t.Q_ab = mul(transpose(truth[(size_t)a].Q), truth[(size_t)k].Q);
        t.step = mul(transpose(truth[(size_t)a].Q), truth[(size_t)k].p - truth[(size_t)a].p);
        t.sigma_pos = 0.03;
        ties.push_back(t);
    }
    std::vector<ChainNode> relaxed = drifted;
    ChainStats st = relaxChain(relaxed, ties);
    check(st.after < 0.05 && st.held * 10 >= st.ties * 9,
          "the ties are met: " + std::to_string(st.before) + " -> " + std::to_string(st.after) + " m");
    double worst = 0;
    for (int k = n / 2; k < n; k++)
        worst = std::max(worst, (relaxed[(size_t)k].p - relaxed[(size_t)(k - n / 2)].p).norm());
    check(worst < 0.1, "the second lap lies on the first (" + std::to_string(worst) + " m)");

    // A few ties to a place 3 m off among them lose to the rest.
    std::vector<ChainTie> mixed = ties;
    for (size_t i = 0; i < mixed.size(); i += 9) mixed[i].step = mixed[i].step + Vec3{0, 0, 3.0};
    relaxed = drifted;
    st = relaxChain(relaxed, mixed);
    worst = 0;
    for (int k = n / 2; k < n; k++)
        worst = std::max(worst, (relaxed[(size_t)k].p - relaxed[(size_t)(k - n / 2)].p).norm());
    check(worst < 0.3, "a ninth of the ties pointing a floor up do not lift the lap (" +
                           std::to_string(worst) + " m)");

    // A camera-only path: its unit grows by half over the second lap, and
    // past a join three quarters of the way everything is half as large again.
    {
        std::vector<ChainNode> swollen = truth;
        std::vector<uint8_t> joint((size_t)n - 1, 0);
        joint[(size_t)(3 * n / 4)] = 1;
        for (int k = 1; k < n; k++) {
            double unit = k < n / 2 ? 1.0 : 1.0 + 0.5 * (k - n / 2) / (n / 2.0);
            if (k > 3 * n / 4) unit *= 1.5;
            swollen[(size_t)k].p = swollen[(size_t)k - 1].p + (truth[(size_t)k].p - truth[(size_t)k - 1].p) * unit;
        }
        auto offLap = [&](const std::vector<ChainNode>& nodes) {
            double w = 0;
            for (int k = n / 2 + 5; k < n; k++)
                w = std::max(w, (nodes[(size_t)k].p - nodes[(size_t)(k - n / 2)].p).norm());
            return w;
        };
        std::vector<ChainNode> rigid = swollen, scaled = swollen;
        relaxChain(rigid, ties);
        ChainOptions co;
        co.step_scale = 0.02;
        co.joint = &joint;
        co.joint_pos = 1.0;
        st = relaxChain(scaled, ties, co);
        check(offLap(swollen) > 5.0 && offLap(scaled) < 0.3 && st.held * 10 >= st.ties * 9,
              "a path whose unit wanders is laid on its first lap (" + std::to_string(offLap(swollen)) +
                  " -> " + std::to_string(offLap(scaled)) + " m, " + std::to_string(offLap(rigid)) +
                  " with the unit held)");
        // The path's own size is nobody's to say: one stretch against another is.
        const double shrunk = scaled[(size_t)n - 10].scale / scaled[100].scale;
        check(std::fabs(shrunk * 2.2 - 1.0) < 0.1,
              "and says by how much one stretch was scaled against another (" + std::to_string(shrunk) + ")");
        // Ties that contradict the steps beside them do not shrink the path onto a point.
        std::vector<ChainTie> sour = ties;
        for (int k = 10; k + 1 < n; k += 4) {
            ChainTie t;
            t.a = (uint32_t)k;
            t.b = (uint32_t)k + 1;
            t.Q_ab = mul(transpose(truth[(size_t)k].Q), truth[(size_t)k + 1].Q);
            t.step = mul(transpose(truth[(size_t)k].Q), truth[(size_t)k + 1].p - truth[(size_t)k].p) * 1.6 +
                     Vec3{0, 0.1, 0};
            t.sigma_pos = 0.03;
            sour.push_back(t);
        }
        std::vector<ChainNode> held = swollen;
        relaxChain(held, sour, co);
        double least = 1e300, across = 0;
        for (const ChainNode& nd : held) least = std::min(least, nd.scale);
        for (int k = 0; k < n; k++) across = std::max(across, (held[(size_t)k].p - held[0].p).norm());
        check(least > 0.25 && across > 12.0,
              "ties at odds with the steps beside them leave the path its size (" + std::to_string(across) + " m across)");
    }

    // How much drift a tie may claim: more along a long path, little across a
    // loop already closed.
    std::vector<double> sig;
    for (int k = 0; k + 1 < n; k++) sig.push_back(0.03 * (drifted[(size_t)k + 1].p - drifted[(size_t)k].p).norm());
    const std::vector<double> open =
        chainDrift(drifted, sig, {}, 0.05, 0.004, {10, 10}, {40, 390});
    check(open[1] > 3 * open[0], "a long way round allows more drift than a short one");
    const std::vector<double> closed =
        chainDrift(drifted, sig, {{12, 388}}, 0.05, 0.004, {10}, {390});
    check(closed[0] < 0.3 * open[1], "a closed loop between two places takes most of it back");
    // Height's systematic share follows what was climbed: on a level lap, none.
    const std::vector<double> level(sig.size(), 0.0);
    std::vector<double> stairs(sig.size(), 0.0);
    for (int k = 100; k < 140; k++) stairs[(size_t)k] = 0.2;
    const double flat = chainDrift(drifted, sig, {}, 0.05, 0.02, {10}, {390}, &level)[0];
    const double climbed = chainDrift(drifted, sig, {}, 0.05, 0.02, {10}, {390}, &stairs)[0];
    check(flat < open[1] && climbed > flat, "height drifts less than the plan, and more past stairs");
}

// ---------------------------------------------------------------------------
// The track as a prior source
// ---------------------------------------------------------------------------

static void testLevelVote() {
    std::printf("level vote\n");
    std::mt19937 rng(31);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    std::normal_distribution<double> nz(0.0, 1.0);
    const double yaw = 1.0;
    const Vec3 shift{12, -7, 3};
    // The second model's own frame, bent 1.5 m over its length as a drifted walk is.
    auto inSrc = [&](const Vec3& p) {
        const Vec3 q = p - shift;
        const double c = std::cos(-yaw), sn = std::sin(-yaw);
        return Vec3{c * q.x - sn * q.y, sn * q.x + c * q.y, q.z} +
               Vec3{0, 1.5 * std::sin(p.x / 60.0), 0} + Vec3{nz(rng), nz(rng), nz(rng)} * 0.2;
    };
    auto onFloor = [&](double w, double d, int floors) {
        return Vec3{w * u(rng), d * u(rng), 4.0 * (int)(floors * u(rng))};
    };
    typedef std::vector<std::pair<Vec3, Vec3>> Corr;
    auto junk = [&](Corr& corr, size_t n) {
        for (size_t k = 0; k < n; k++) corr.push_back({onFloor(60, 40, 3), onFloor(60, 40, 3)});
    };
    // A building's three floors, and the look-alike: the same plan a floor up.
    auto building = [&](size_t right, size_t above) {
        Corr corr;
        for (size_t k = 0; k < right; k++) {
            const Vec3 p = onFloor(60, 40, 3);
            corr.push_back({p, inSrc(p)});
        }
        for (size_t k = 0; k < above; k++) {
            const Vec3 p = onFloor(60, 40, 3);
            corr.push_back({p + Vec3{0, 0, 4}, inSrc(p)});
        }
        junk(corr, 300);
        std::shuffle(corr.begin(), corr.end(), rng);
        return corr;
    };
    const LevelAlign a = levelVote(building(3000, 600), 2.0);
    const double turn = std::atan2(a.T.R[3], a.T.R[0]);
    if (verbose)
        std::printf("  building: %zu of %zu agree, rival %zu (%.1f m up), turn %.3f, shift %.2f %.2f %.2f\n",
                    a.agree, a.points, a.rival, a.rival_off.z, turn, a.T.t.x, a.T.t.y, a.T.t.z);
    check(a.ok && a.agree > 2700 && std::fabs(turn - yaw) < 0.02 && (a.T.t - shift).norm() < 1.0,
          "two bent models of one building are laid on each other");
    check(a.rival > 400 && a.rival < 800 && std::fabs(std::fabs(a.rival_off.z) - 4.0) < 1.0 && a.taken(),
          "the rival is the floor above, and a fifth of the vote does not stop the join");
    check(!levelVote(building(1000, 800), 2.0).taken(), "a floor above with nearly as many stops it");

    // Points close together agree with a placement and with its turn by 21 degrees.
    Corr near_by;
    for (size_t k = 0; k < 1000; k++) {
        const Vec3 p{30 + 4 * nz(rng), 20 + 4 * nz(rng), 1.5 * u(rng)};
        near_by.push_back({p, inSrc(p)});
    }
    junk(near_by, 150);
    const LevelAlign c = levelVote(near_by, 2.0);
    if (verbose) std::printf("  one room: %zu of %zu agree, rival %zu\n", c.agree, c.points, c.rival);
    check(c.agree > 800 && c.rival < 200 && c.taken(), "one room's points are not their own rival");

    // Seventy among five hundred that agree on nothing.
    Corr few;
    for (size_t k = 0; k < 70; k++) {
        const Vec3 p = onFloor(60, 40, 1);
        few.push_back({p, inSrc(p)});
    }
    junk(few, 470);
    const LevelAlign f = levelVote(few, 2.0);
    if (verbose) std::printf("  a few: %zu of %zu agree, rival %zu\n", f.agree, f.points, f.rival);
    check(!f.taken(), "a small vote that is a small share joins nothing");
}

static void testTrackLenses() {
    std::printf("track lenses\n");
    Trajectory one = straightTrack(4, 0.5, 4.0, 10), two = one;
    two.lenses.resize(2);
    const std::vector<std::string> nested = {"x6/cam0/00000", "x6/cam1/00000"}, apart = {"x6/cam0/00000", "x6/cam1/00010"};
    const std::vector<std::string> direct = {"cam0/00000", "cam1/00000"}, parts = {"a/00000", "b/00010"};
    auto bad = [](const std::string& prefix, const Trajectory& tr, const std::vector<std::string>& names) {
        return ambiguousTrack({TrackFile{prefix, tr}}, names) == 0;
    };
    check(bad("", two, nested) && bad("", two, apart), "a track over nested lens folders is refused");
    check(bad("", one, nested), "so is a one-lens track that would pose two photos at one frame");
    check(!bad("x6", two, nested) && !bad("", two, direct), "lens folders right under the prefix are told apart");
    check(!bad("", one, parts), "one lens's frames split over folders are fine");
    check(!bad("", two, {"00000", "00010"}), "and so is one folder");
    Trajectory stated = two;
    stated.lens_folders = {"front", "back"};
    check(!bad("", stated, {"front/00000", "back/00000"}), "folders the track states are the lenses");
    Trajectory idle = two;
    dropChunk(idle, 0);
    check(!bad("", idle, nested), "a track with no pose to give stops nothing");
    check(!bad("", two, {"x6/cam0/09000", "x6/cam1/09000"}), "nor does one posed only outside these photos");
    TrackPriors named({TrackFile{"", stated}}, {"front/00000", "back/00000"}, nullptr);
    check(named.tracked(0) && named.tracked(1) && named.placed(0).lens == 0 && named.placed(1).lens == 1, "and each photo takes its own");
    TrackPriors priors({TrackFile{"x6", two}}, nested, nullptr);
    check(priors.tracked(0) && priors.tracked(1) && priors.placed(0).lens == 0 && priors.placed(1).lens == 1, "as do those under cam0 and cam1");
}

static void testTrackPriors() {
    std::printf("track priors\n");
    // Out along x and back again a little to the side, a frame every 0.5 m.
    Trajectory tr = straightTrack(120, 0.5, 4.0, 10);
    for (int i = 60; i < 120; i++) {
        tr.frames[(size_t)i].c = {0.5 * (119 - i), 0.3, 0};
        tr.frames[(size_t)i].path = 0.5 * i;
    }
    std::vector<std::string> names;
    for (const TrackedFrame& f : tr.frames) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%05lld", (long long)f.index);
        names.push_back(buf);
    }
    names.push_back("photo_a");
    TrackPriors priors({TrackFile{"", tr}}, names, nullptr);
    check(priors.trackedImages() == 120 && !priors.tracked(120), "every frame is placed, the photograph is not");

    const std::vector<std::pair<uint32_t, uint32_t>> pairs = priors.pairs();
    auto has = [&](uint32_t a, uint32_t b) {
        return std::find(pairs.begin(), pairs.end(), std::make_pair(a, b)) != pairs.end();
    };
    check(has(10, 11) && has(10, 16) && !has(10, 30), "neighbours along the path are paired, six deep");
    check(has(20, 99), "a frame is paired with the one that came back past it");
    check(!has(5, 60), "and not with one 27 m away");

    RelativePlace place;
    check(priors.relativePlace(10, 14, place) && std::fabs(place.t.norm() - 2.0) < 1e-6 &&
              place.sigma < 0.5,
          "two frames 2 m apart are placed 2 m apart, surely");
    Mat3 R;
    double sigma = 0;
    check(priors.relativeRotation(10, 14, R, sigma) &&
              so3Log(mul(R, transpose(so3Exp(Vec3{0, 0.008, 0})))).norm() < 1e-9,
          "and turned as the track turned");
    check(!priors.relativePlace(10, 120, place), "the photograph has no place");

    // Factors: one step per consecutive pair, in the model's own gauge.
    std::vector<PosedImage> posed;
    const Mat3 G = so3Exp(Vec3{0.3, -0.2, 0.5});   // the model's world, turned and doubled
    for (uint32_t i = 0; i < 120; i++) {
        PosedImage p;
        p.image = i;
        p.pose.R = mul(priors.placed(i).pose.R, transpose(G));
        const Vec3 c = mul(G, priors.placed(i).c) * 2.0;
        p.pose.t = mul(p.pose.R, c) * -1.0;
        posed.push_back(p);
    }
    const PosePriors pf = priors.factors(posed);
    check(priors.lastSteps() == 119, "a step per consecutive pair");
    // 120 frames: strides of 8 from every fourth frame, of 64 from every 32nd.
    size_t far_apart = 0, turns_far = 0;
    for (const PriorCentre& c : pf.centres) far_apart += c.img[1] - c.img[0] > 1 ? 1 : 0;
    for (const PriorRotation& r : pf.rotations) turns_far += r.j - r.i > 1 ? 1 : 0;
    check(far_apart == 28 + 2 && turns_far == far_apart,
          "and frames 8 and 64 apart are tied as well, turn and displacement");
    double worst = 0, worst_turn = 0;
    for (const PriorCentre& c : pf.centres)
        worst = std::max(worst, (mul(c.A[0], cameraCenter(posed[c.img[0]].pose)) +
                                 mul(c.A[1], cameraCenter(posed[c.img[1]].pose)) - c.b).norm());
    // Height walks with the root of the path: tighter than the level's share
    // of it once the two frames are far enough apart, never looser.
    bool never_looser = true, tighter_far = false;
    for (const PriorCentre& c : pf.centres) {
        never_looser = never_looser && c.sigma.z <= c.sigma.x;
        tighter_far = tighter_far || (c.img[1] - c.img[0] >= 64 && c.sigma.z < c.sigma.x);
    }
    check(never_looser && tighter_far, "the far ties are tighter in height than on the level");
    for (const PriorRotation& r : pf.rotations)
        worst_turn = std::max(worst_turn, so3Log(mul(transpose(r.R_ji), mul(posed[r.j].pose.R,
                                                     transpose(posed[r.i].pose.R)))).norm());
    check(worst < 1e-6 && worst_turn < 1e-9, "each is stated in the model's rotation and scale");
    // Gravity: every frame's up against the one the model's frames agree on.
    double worst_up = 0;
    for (const PriorUp& u : pf.ups)
        worst_up = std::max(worst_up, (mul(posed[u.i].pose.R, pf.up_w) - u.u).norm());
    check(pf.ups.size() == 120 && worst_up < 1e-9, "every frame's up is held to the model's");
    Vec3 own_up;
    check(pf.level.ok && pf.level.measured && priors.declaredUp(5, own_up) &&
              (mul(posed[5].pose.R, pf.level.up_w) - own_up).norm() < 1e-9,
          "and a registration tilted against it would be refused, however many are");

    // A model whose steps wander off their ties' directions (8 degrees or so)
    // is as long by its steps and shorter by the ties: they must pull neither way.
    std::vector<PosedImage> rough = posed;
    std::mt19937 rng(17);
    std::normal_distribution<double> nz(0.0, 0.1);
    for (PosedImage& p : rough) {
        const Vec3 c = cameraCenter(p.pose) + Vec3{nz(rng), nz(rng), nz(rng)};
        p.pose.t = mul(p.pose.R, c) * -1.0;
    }
    const PosePriors rf = priors.factors(rough);
    auto pull = [&](double k) {
        double cost = 0;
        for (const PriorCentre& c : rf.centres) {
            const Vec3 r = (mul(c.A[0], cameraCenter(rough[c.img[0]].pose)) +
                            mul(c.A[1], cameraCenter(rough[c.img[1]].pose))) * k - c.b;
            const double e = std::sqrt(r.x * r.x / (c.sigma.x * c.sigma.x) + r.y * r.y / (c.sigma.y * c.sigma.y) +
                                       r.z * r.z / (c.sigma.z * c.sigma.z));
            cost += e <= 1.345 ? e * e : 2 * 1.345 * e - 1.345 * 1.345;
        }
        return cost;
    };
    if (verbose) std::printf("  tie cost at 0.99, 1, 1.01 of the model: %.1f %.1f %.1f\n", pull(0.99), pull(1.0), pull(1.01));
    check(pull(1.0) < pull(0.99) && pull(1.0) < pull(1.01), "the ties pull a rough model's size neither way");

    // The same accelerometer read between kept frames says nothing a firm chunk needs.
    struct Coarse : PriorSource {
        bool has(uint32_t) const override { return true; }
        bool relativeRotation(uint32_t, uint32_t, Mat3&, double&) const override { return false; }
        std::vector<uint32_t> neighbours(uint32_t) const override { return {}; }
        PosePriors factors(const std::vector<PosedImage>&) override {
            PosePriors out;
            PriorCentre triple, fix;
            triple.n = 3;
            triple.img[0] = 3, triple.img[1] = 4, triple.img[2] = 5;
            fix.n = 1;
            fix.img[0] = 7;
            out.centres = {triple, fix};
            return out;
        }
    } coarse;
    auto count = [](const PosePriors& f, int n) {
        size_t k = 0;
        for (const PriorCentre& c : f.centres) k += c.n == n ? 1 : 0;
        return k;
    };
    TrackPriors over(std::vector<TrackFile>{TrackFile{"", tr}}, names, &coarse);
    const PosePriors of = over.factors(posed);
    check(count(of, 3) == 0 && count(of, 1) == 1, "a firm chunk drops the kept-frame triples and keeps the fix");

    // Through a lens the file did not calibrate the same track only advises.
    Trajectory loose = tr;
    loose.lens_from_file = false;
    TrackPriors advice({TrackFile{"", loose}}, names, nullptr);
    check(!advice.firm(0) && !advice.holds(0), "a track through a guessed lens holds no image");
    check(advice.factors(posed).centres.empty(), "and ties no step");
    Mat3 R_adv;
    double s_adv = 0;
    RelativePlace place_adv;
    check(!advice.relativeRotation(0, 1, R_adv, s_adv) && !advice.relativePlace(0, 1, place_adv),
          "nor vetoes a pair");
    check(advice.pairs().size() >= priors.pairs().size(), "but proposes pairs all the same");
    TrackPriors under(std::vector<TrackFile>{TrackFile{"", loose}}, names, &coarse);
    check(count(under.factors(posed), 3) == 1, "and leaves the triples to the mapper");

    // Its path still says which image comes next -- within one of its maps,
    // past frames a map posed; a firm chunk's says so of every frame.
    for (size_t i = 80; i < loose.frames.size(); i++) loose.frames[i].piece = 1;
    loose.frames[40].status = FrameStatus::Bridged;
    TrackPriors pieced({TrackFile{"", loose}}, names, nullptr);
    check(pieced.placed(10).piece == 0 && pieced.placed(90).piece == 1, "a frame's piece is read");
    check(pieced.nextOnPath(10) == 11 && pieced.nextOnPath(79) == ~0u && pieced.nextOnPath(39) == ~0u &&
              pieced.nextOnPath(40) == ~0u,
          "the next image on the path is one the same map posed");
    check(priors.nextOnPath(10) == 11 && priors.nextOnPath(119) == ~0u && priors.holds(10),
          "a firm chunk's path runs through all of it");
    Trajectory before = loose;
    before.pieced = false;
    TrackPriors unpieced({TrackFile{"", before}}, names, nullptr);
    check(unpieced.placed(10).piece < 0 && unpieced.nextOnPath(10) == ~0u,
          "a track from before pieces says nothing of them");

    // Inside one of its maps it still says how the camera turned: enough to
    // refuse a pair facing elsewhere by, not to fit one.
    Mat3 R_pair;
    double s_pair = 0;
    bool fit = true;
    check(pieced.pairRotation(10, 30, R_pair, s_pair, fit) && !fit && s_pair > 0 && s_pair < 10 * M_PI / 180 &&
              so3Log(mul(R_pair, mul(pieced.placed(10).pose.R, transpose(pieced.placed(30).pose.R)))).norm() < 1e-9,
          "a chunk that is not firm offers the turn inside one map, to refuse a pair by");
    check(!pieced.pairRotation(10, 90, R_pair, s_pair, fit) && !pieced.pairRotation(10, 40, R_pair, s_pair, fit),
          "not across two of its maps, nor to a frame no map posed");
    check(priors.pairRotation(10, 30, R_pair, s_pair, fit) && fit, "a firm chunk's is one to fit by");

    // What a mapper seeds from: a chunk is a stretch, with the map each
    // frame was posed on; a frame no map posed is not on it.
    const std::vector<FollowedStretch> firm_s = priors.stretches(), loose_s = pieced.stretches();
    check(firm_s.size() == 1 && firm_s[0].firm && firm_s[0].poses.size() == 120 && firm_s[0].drift.scale_step == 0,
          "a firm chunk is one stretch of all its frames");
    bool maps = loose_s.size() == 1 && !loose_s[0].firm && loose_s[0].poses.size() == 119 &&
                loose_s[0].map.size() == 119 && loose_s[0].drift.scale_step > 0 && loose_s[0].depth > 0;
    for (size_t k = 0; maps && k < loose_s[0].poses.size(); k++)
        maps = loose_s[0].poses[k].first != 40 && loose_s[0].map[k] == (loose_s[0].poses[k].first >= 80 ? 1 : 0);
    check(maps, "one that is not, a stretch of the frames a map posed, each with its map");
    check(unpieced.stretches().empty(), "and none where the file does not say which map");
    // Through a renumbering a stretch is whole or it is not there.
    std::vector<uint32_t> part, all;
    for (uint32_t i = 0; i < 121; i++) {
        all.push_back(120 - i);
        if (i < 60) part.push_back(i);
    }
    RemappedPriorSource whole(pieced, all), cut(pieced, part);
    const std::vector<FollowedStretch> seen = whole.stretches();
    check(seen.size() == 1 && seen[0].poses.size() == 119 && seen[0].poses[0].first == 120 &&
              cut.stretches().empty() && whole.nextOnPath(110) == 109,
          "an atom sees a stretch it holds whole, renumbered, and none it holds part of");
}

// ---------------------------------------------------------------------------
// Which maps of a chunk stay one chunk across their gaps
// ---------------------------------------------------------------------------

static void testGaps() {
    std::printf("\n-- gaps between a chunk's maps --\n");
    // A run from `t0` for `secs`, a scene ten deep passed at one unit a
    // second, in a map whose unit is `unit`; facing `yaw` degrees throughout.
    auto run = [](double t0, double secs, double yaw = 0, bool tied = false, double unit = 1) {
        PosedRun r;
        r.t0 = t0;
        r.t1 = t0 + secs;
        r.seconds = secs;
        r.R0 = r.R1 = so3Exp(Vec3{0, 0, yaw * M_PI / 180});
        if (secs >= 2) {
            r.pace0 = r.pace1 = unit;
            r.depth0 = r.depth1 = 10 * unit;
        }
        r.tied = tied;
        return r;
    };
    auto groups = [](const std::vector<PosedRun>& runs) { return groupAcrossGaps(runs, GapRule()); };
    check(groups({run(0, 20), run(24, 20)}) == std::vector<int>({0, 0}),
          "a gap the camera can have crossed two fifths of the scene's depth in is bridged");
    check(groups({run(0, 20), run(26, 20)}) == std::vector<int>({0, 1}), "one of three fifths is not");
    check(groups({run(0, 20), run(21, 20, 90)}) == std::vector<int>({0, 1}),
          "nor a second in which it turned a quarter round");
    check(groups({run(0, 20), run(24, 20, 0, false, 1000)}) == std::vector<int>({0, 0}),
          "a map's own unit does not enter: its speed is taken over its depth");
    PosedRun close = run(24, 20);
    close.depth0 = 4;
    check(groups({run(0, 20), close}) == std::vector<int>({0, 1}),
          "the nearer scene of the two sides is the one the gap is held against");
    PosedRun slow = run(24, 20);
    slow.pace0 = 0.4;
    check(groups({run(0, 20), slow}) == std::vector<int>({0, 1}),
          "nor is one after which the camera goes at under half the speed against the same depth");
    check(groups({run(0, 100), run(101, 1), run(102.5, 1), run(104, 50)}) == std::vector<int>({0, 0, 0, 0}),
          "two that stand join across specks neither takes alone, and keep them");
    check(groups({run(0, 100), run(130, 1), run(161, 50)}) == std::vector<int>({0, -1, 1}),
          "a speck between two long gaps is given up where others stand");
    check(groups({run(0, 20, 0, true), run(80, 20, 170)}) == std::vector<int>({0, 0}),
          "runs one map ties are one group whatever lies between");
    check(groups({run(0, 1), run(30, 2)}) == std::vector<int>({0, 1}), "where none stands, none is given up");
    check(std::isinf(gapCost(run(0, 1), run(1.1, 1), GapRule())),
          "between two too short to have a pace nothing is taken on trust");
}

// ---------------------------------------------------------------------------
// Where a map's unit of length changed under it
// ---------------------------------------------------------------------------

static void testSlips() {
    std::printf("\n-- slips of a map's unit --\n");
    const size_t rate = 30, n = 60 * rate;
    std::mt19937 rng(5);
    std::uniform_real_distribution<double> jitter(-0.15, 0.15);
    // A minute at one speed past a scene five deep; `speed_by` and `depth_by`
    // are what each is multiplied by from second `a` to second `b`.
    auto clip = [&](double a, double b, double speed_by, double depth_by, std::vector<double>& speed,
                    std::vector<double>& depth) {
        speed.assign(n, 0.0);
        depth.assign(n, std::log(5.0));
        for (size_t i = 0; i < n; i++) {
            const double t = (double)i / (double)rate;
            const bool in = t >= a && t < b;
            speed[i] += (in ? std::log(speed_by) : 0.0) + jitter(rng);
            depth[i] += (in ? std::log(depth_by) : 0.0) + jitter(rng);
        }
    };
    std::vector<double> speed, depth;
    int steps = 0;
    double largest = 0;
    clip(30, 60, 0.1, 0.1, speed, depth);
    std::vector<double> shift = unitSteps(speed, depth, rate, SlipRule(), &steps, &largest);
    check(steps == 1 && std::fabs(shift[n - 1] - std::log(0.1)) < 0.1 && shift[25 * rate] == 0 &&
              std::fabs(largest - std::log(10.0)) < 0.1,
          "speed and depth a tenth of what they were, and staying so, is the unit a tenth");
    check(shift[29 * rate] == 0 && shift[31 * rate] != 0, "... from within a second of where it happened");
    clip(30, 45, 0.1, 1.0, speed, depth);
    unitSteps(speed, depth, rate, SlipRule(), &steps);
    check(steps == 0, "a camera that stands for a quarter minute has not slipped: the depth did not follow");
    clip(30, 60, 1.0, 0.1, speed, depth);
    unitSteps(speed, depth, rate, SlipRule(), &steps);
    check(steps == 0, "nor has one that turned to something near and went on as fast");
    clip(30, 60, 0.001, 0.05, speed, depth);
    unitSteps(speed, depth, rate, SlipRule(), &steps);
    check(steps == 0, "nor one a thousand times slower before a scene a twentieth as deep: no unit does both");
    clip(20, 40, 8.0, 6.0, speed, depth);
    shift = unitSteps(speed, depth, rate, SlipRule(), &steps);
    check(steps == 2 && std::fabs(shift[30 * rate] - std::log(8.0)) < 0.15 && std::fabs(shift[n - 1]) < 0.15,
          "a unit that grew and came back is two steps, and ends where it began");
    clip(30, 60, 0.4, 0.4, speed, depth);
    unitSteps(speed, depth, rate, SlipRule(), &steps);
    check(steps == 0, "under the rule's factor a change is the operator's to make");
    speed.assign(n, kNoReading);
    check(unitSteps(speed, depth, rate, SlipRule(), &steps).size() == n && steps == 0, "no readings, no steps");
}

// ---------------------------------------------------------------------------
// The start a followed path gives the global position solve
// ---------------------------------------------------------------------------

static void testGlobalPaths() {
    std::printf("\n-- global positions started from followed stretches --\n");
    std::mt19937 rng(11);
    std::uniform_real_distribution<double> uni(-1, 1);
    const int n = 14, np = 240;
    std::vector<Vec3> centre(n), X(np);
    std::vector<Mat3> R(n);
    for (int i = 0; i < n; i++) {
        const double a = 2 * M_PI * i / n;
        centre[(size_t)i] = {4 * std::cos(a), 4 * std::sin(a), 0.3 * uni(rng)};
        // Looking at the middle: any rotation will do for rays kept in the world.
        R[(size_t)i] = so3Exp(Vec3{0.2 * uni(rng), 0.2 * uni(rng), a});
    }
    for (Vec3& x : X) x = {uni(rng), uni(rng), uni(rng)};
    GlobalPositionProblem problem;
    problem.cameras.resize((size_t)n);
    problem.points.resize((size_t)np);
    for (int q = 0; q < np; q++)
        for (int i = 0; i < n; i++)
            problem.observations.push_back({(uint32_t)i, (uint32_t)q, (X[(size_t)q] - centre[(size_t)i]).normalized(), 1.0, {0, 0, 0}});
    initializeGlobalPosition(problem, 3);
    const GlobalPositionProblem random = problem;
    // Two stretches, each in a turned frame and at a size of its own, the
    // first of two maps; the last camera on neither.
    const Mat3 G = so3Exp(Vec3{0.4, -0.7, 1.1}), G2 = so3Exp(Vec3{-0.9, 0.2, 0.5});
    FollowedStretch s, s2;
    for (int i = 0; i + 1 < n; i++) {
        const bool second = i >= 8;
        const Mat3& turn = second ? G2 : G;
        const Vec3 c = mul(turn, centre[(size_t)i] - (second ? Vec3{-2, 0, 1} : Vec3{1, 2, 3})) * (second ? 0.2 : 3.0);
        Pose pose;
        pose.R = mul(R[(size_t)i], transpose(turn));
        pose.t = mul(pose.R, c) * -1.0;
        FollowedStretch& into = second ? s2 : s;
        into.poses.push_back({(uint32_t)i, pose});
        into.map.push_back(i < 4 ? 0 : 1);
    }
    std::vector<uint32_t> local((size_t)n);
    for (int i = 0; i < n; i++) local[(size_t)i] = (uint32_t)i;
    const std::vector<Vec3> offsets((size_t)n, Vec3{0, 0, 0});
    const GlobalPathStart start = startFromPaths(problem, {s, s2}, R, local, offsets);
    check(start.used && start.units == 3 && start.cameras == (size_t)n && start.points == (size_t)np,
          "every map is laid, the camera on neither stretch placed from the points, every point met");
    // The same shape as the truth: every distance in one ratio.
    double lo = 1e300, hi = 0;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) {
            const double r = (problem.cameras[(size_t)i] - problem.cameras[(size_t)j]).norm() /
                             (centre[(size_t)i] - centre[(size_t)j]).norm();
            lo = std::min(lo, r);
            hi = std::max(hi, r);
        }
    check(hi / lo < 1.0 + 1e-6, "the cameras stand as they truly do, up to one size");
    check(globalPositionCost(problem, 0.1) < 1e-9 * globalPositionCost(random, 0.1),
          "and the solve starts where it would end");
    // A map whose frames turn every which way against the average is not laid.
    FollowedStretch bent = s2;
    for (size_t k = 0; k < bent.poses.size(); k++)
        bent.poses[k].second.R = mul(bent.poses[k].second.R, so3Exp(Vec3{0, 0, 0.9 * (double)k}));
    GlobalPositionProblem again = random;
    check(startFromPaths(again, {s, bent}, R, local, offsets).units == 2,
          "a map whose frames turn against the rotations is left to the points");
    // Where the average disagrees with a map's own turns, the map keeps them.
    std::vector<Mat3> averaged = R;
    for (int i = 0; i < 8; i += 2) averaged[(size_t)i] = mul(so3Exp(Vec3{0.3, 0, 0}), averaged[(size_t)i]);
    std::vector<Mat3> sound = R;
    const std::vector<uint8_t> has((size_t)n, 1);
    FollowedStretch one = s;
    std::fill(one.map.begin(), one.map.end(), 0);
    bool kept = turnOntoPaths(sound, has, {one}).maps == 0;
    for (int i = 0; i < n; i++) kept = kept && so3Log(mul(transpose(sound[(size_t)i]), R[(size_t)i])).norm() < 1e-12;
    check(kept, "rotations a map's frames agree with are left as averaged");
    double worst = 0;
    const GlobalPathTurns turns = turnOntoPaths(averaged, has, {one});
    const bool turned = turns.maps == 1 && turns.frames == 8 && turns.of == 8;
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 8; j++)
            worst = std::max(worst, so3Log(mul(mul(averaged[(size_t)j], transpose(averaged[(size_t)i])),
                                               mul(R[(size_t)i], transpose(R[(size_t)j])))).norm());
    check(turned && worst < 1e-9, "where half its frames were averaged elsewhere, the map takes the track's turns");
}

// ---------------------------------------------------------------------------
// A track in metres with +Z up: the scale and the tilt both wandering
// ---------------------------------------------------------------------------

// The walk as a camera-only tracker would leave it: in a frame `G` of its own,
// its unit `growth` times larger by the end, its up leaning four degrees if
// asked, and blind to a lift ride the scenario takes.
static Trajectory cameraOnlyTrack(const synth_telemetry::Scenario& sc, const Mat3& G, double fps,
                                  bool lean, double growth) {
    Trajectory tr;
    tr.fps = fps;
    tr.chunks.push_back({});
    Vec3 at{0, 0, 0}, last{0, 0, 0};
    for (int i = 0; i * (1.0 / fps) < sc.duration; i++) {
        const double t = i / fps, u = t / sc.duration;
        Mat3 R_wc;
        Vec3 p;
        synth_telemetry::poseAt(sc, t, R_wc, p);
        const Mat3 W = mul(angleAxisToRotation(Vec3{lean ? 0.07 * u : 0.0, 0, 0}), G);
        // What the camera sees: the cabin, not the shaft.
        p.z -= synth_telemetry::liftHeight(sc, t);
        if (i > 0) at = at + mul(W, p - last) * (0.3 * std::pow(growth, u));
        last = p;
        TrackedFrame f;
        f.index = i;
        f.t = t;
        f.chunk = 0;
        f.status = FrameStatus::Tracked;
        f.R = mul(transpose(R_wc), transpose(W));
        f.c = at;
        f.depth = 1.0f;
        tr.frames.push_back(f);
    }
    tr.chunks[0].first = 0;
    tr.chunks[0].last = tr.frames.size() - 1;
    return tr;
}

// The worst two-second step against the truth's, as a share of it.
static double worstStepScale(const synth_telemetry::Scenario& sc, const Trajectory& tr, double skip_at = -1) {
    double worst = 0;
    for (size_t i = 0; i + 48 < tr.frames.size(); i += 48) {
        if (skip_at >= 0 && std::fabs(tr.frames[i].t - skip_at) < 9.0) continue;
        Mat3 R;
        Vec3 p, q;
        synth_telemetry::poseAt(sc, tr.frames[i].t, R, p);
        synth_telemetry::poseAt(sc, tr.frames[i + 48].t, R, q);
        const double step = (tr.frames[i + 48].c - tr.frames[i].c).norm();
        worst = std::max(worst, std::fabs(step / (q - p).norm() - 1.0));
    }
    return worst;
}

static void testGpsScale() {
    std::printf("GPS scale\n");
    const Mat3 R_ci = angleAxisToRotation(Vec3{0.3, -1.2, 0.7});
    const Mat3 G = angleAxisToRotation(Vec3{1.1, 0.4, -0.9});
    // An accelerometer whose fit is refused, as a motorcycle's vibration has
    // it: nothing to scale by but the fixes, 1 Hz and a metre off.
    InertialAlignOptions refuse;
    refuse.max_sigma = 1e-6;
    for (const bool stale : {false, true}) {
        synth_telemetry::Scenario sc;
        sc.duration = 150;
        sc.stale_gps = stale;
        const Telemetry tel = synth_telemetry::synthesize(sc, R_ci);
        SensorTimeline tl;
        std::string err;
        check(tl.init(tel, telemetry_check(tel), err), "the synthetic IMU is read: " + err);
        Trajectory tr = cameraOnlyTrack(sc, G, 24, true, 1.5);
        std::vector<Vec3> points;
        Mat3 X = R_ci;
        const InertialAlignResult ar =
            inertialAlign(tr, 0, tr.frames.size() - 1, 0, points, tl, X, 1.0, 0.0, refuse);
        if (verbose)
            std::printf("    %s: metric %d by GPS %d, scale +- %.1f %%, %.1f m off over %.0f m, steps within %.1f %%\n",
                        stale ? "stuck fixes" : "1 Hz fixes", (int)ar.metric, (int)ar.gps,
                        100 * ar.scale_sigma, ar.gps_rms, ar.gps_span, 100 * worstStepScale(sc, tr));
        if (stale) {
            check(!ar.metric, "a receiver that never moves scales nothing");
            continue;
        }
        check(ar.metric && ar.gps, "a track the accelerometer cannot scale is scaled by the fixes");
        check(worstStepScale(sc, tr) < 0.05, "every two-second step within 5 % of the truth");
    }
}

static void testInertialAlign() {
    std::printf("inertial alignment\n");
    const Mat3 R_ci = angleAxisToRotation(Vec3{0.3, -1.2, 0.7});
    const Mat3 G = angleAxisToRotation(Vec3{1.1, 0.4, -0.9});
    const double fps = 24;
    // The walk as a camera-only tracker would leave it: in a frame of its own,
    // its unit `growth` times larger by the end, its up leaning four degrees,
    // and blind to a `lift` ride of that many metres part way through.
    struct Case { double duration; bool lean; double growth; double lift; const char* what; };
    for (const Case& cs : {Case{150, false, 1.5, 0, "a track that stays level"},
                           Case{150, true, 1.5, 0, "a track that leans"},
                           Case{600, true, 20.0, 0, "a track whose unit grows twentyfold"},
                           Case{150, true, 1.5, 11.4, "a track that took a lift three floors up"}}) {
        synth_telemetry::Scenario sc;
        sc.duration = cs.duration;
        sc.gps = false;
        sc.lift_at = 70;
        sc.lift_time = 12;
        sc.lift_height = cs.lift;
        const Telemetry tel = synth_telemetry::synthesize(sc, R_ci);
        SensorTimeline tl;
        std::string err;
        check(tl.init(tel, telemetry_check(tel), err), "the synthetic IMU is read: " + err);
        Trajectory tr = cameraOnlyTrack(sc, G, fps, cs.lean, cs.growth);
        std::vector<Vec3> points;
        Mat3 X = R_ci;
        const InertialAlignResult ar =
            inertialAlign(tr, 0, tr.frames.size() - 1, 0, points, tl, X, 1.0, 0.0);
        const std::string what = cs.what;
        check(ar.metric, what + ": scaled by the accelerometer");
        // Steps of two seconds against the truth's (the ride itself is the
        // accelerometer's, not a walked step), and the height against it.
        const double worst_scale = worstStepScale(sc, tr, cs.lift != 0 ? 76.0 : -1.0);
        double worst_up = 0, z0 = 0;
        for (size_t i = 0; i < tr.frames.size(); i++) {
            Mat3 R;
            Vec3 p;
            synth_telemetry::poseAt(sc, tr.frames[i].t, R, p);
            if (i == 0) z0 = tr.frames[i].c.z - p.z;
            worst_up = std::max(worst_up, std::fabs(tr.frames[i].c.z - p.z - z0));
        }
        if (verbose)
            std::printf("    %s: steps within %.1f %%, height within %.2f m, tilt found %.2f deg, "
                        "%d lift(s) of %.2f m\n",
                        what.c_str(), 100 * worst_scale, worst_up, ar.tilt_max_deg, ar.lifts,
                        ar.lift_height);
        check(ar.lifts == (cs.lift != 0 ? 1 : 0), what + ": lift rides counted");
        // Knots that follow a fast drift are held less: 3 % where it is slow, 8 %.
        check(worst_scale < (cs.growth > 2 ? 0.08 : 0.03), what + ": every two-second step in scale");
        check(worst_up < 0.4 * cs.duration / 150, what + ": height within 0.4 m per 140 m walked");
    }
}

// Atoms cut along a sequence are stretches of it that overlap, and an exact
// camera survives the trip through a match database.
static void testAlongSequence() {
    std::printf("atoms along a sequence, exact cameras\n");
    std::vector<std::string> names;
    for (const char* lens : {"cam0", "cam1"})
        for (int i = 0; i < 130; i++) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%s/%05d.jpg", lens, i * 7);
            names.push_back(buf);
        }
    for (int i = 0; i < 40; i++) names.push_back("photos/p" + std::to_string(100 + i) + ".jpg");
    SequenceDef def;
    def.members = {"cam0", "cam1"};
    const SequenceTable seqs = buildSequenceTable(names, {def});
    MatchesDatabase db;
    db.images.resize(names.size());
    for (uint32_t i = 260; i + 1 < names.size(); i++)
        for (uint32_t j = i + 1; j < names.size() && j < i + 6; j++) {
            TwoViewMatches p;
            p.image1 = i;
            p.image2 = j;
            p.matches.resize(50);
            db.pairs.push_back(std::move(p));
        }
    const std::vector<std::vector<uint32_t>> atoms = partitionAlongSequences(db, seqs, {48, 12, 16});
    std::vector<int> cover(names.size(), 0);
    bool stretches = true;
    size_t along = 0;
    for (const std::vector<uint32_t>& a : atoms) {
        int lo = 1 << 30, hi = -1;
        bool in_seq = false;
        for (uint32_t i : a) {
            cover[i]++;
            if (!seqs.has(i)) continue;
            in_seq = true;
            lo = std::min(lo, (int)seqs.pos[i]);
            hi = std::max(hi, (int)seqs.pos[i]);
        }
        if (!in_seq) continue;
        along++;
        // Both lenses of every position between its ends, and nothing else.
        stretches = stretches && a.size() == (size_t)(2 * (hi - lo + 1));
    }
    bool all = true, shared = false;
    for (size_t i = 0; i < names.size(); i++) {
        all = all && cover[i] >= 1;
        shared = shared || (i < 260 && cover[i] == 2);
    }
    check(along >= 5 && stretches, "a sequence is cut into stretches of itself (" + std::to_string(along) + ")");
    check(all && shared, "every image is in an atom, and neighbouring stretches share some");

    // About followed stretches: a long one is an atom whole, a short one and
    // the images beside it ride with the stretch they match, the rest is cut.
    MatchesDatabase vdb;
    vdb.images.resize(300);
    auto pair = [&](uint32_t a, uint32_t b) {
        TwoViewMatches p;
        p.image1 = a;
        p.image2 = b;
        p.matches.resize(40);
        vdb.pairs.push_back(std::move(p));
    };
    for (uint32_t i = 0; i + 1 < 300; i++)
        for (uint32_t j = i + 1; j < 300 && j < i + 4; j++) pair(i, j);
    std::vector<std::vector<uint32_t>> blocks(3);
    for (uint32_t i = 0; i < 120; i++) blocks[0].push_back(i);          // long
    for (uint32_t i = 120; i < 128; i++) blocks[1].push_back(i);        // short, beside it
    for (uint32_t i = 140; i < 240; i++) blocks[2].push_back(i);        // long
    const std::vector<std::vector<uint32_t>> about = partitionAboutStretches(vdb, nullptr, blocks, {48, 12, 16});
    auto holds = [&](const std::vector<uint32_t>& atom, const std::vector<uint32_t>& block) {
        for (uint32_t i : block)
            if (std::find(atom.begin(), atom.end(), i) == atom.end()) return false;
        return true;
    };
    size_t whole0 = 0, whole2 = 0, with_short = 0;
    std::vector<int> in_atoms(300, 0);
    for (const std::vector<uint32_t>& a : about) {
        whole0 += holds(a, blocks[0]) ? 1 : 0;
        whole2 += holds(a, blocks[2]) ? 1 : 0;
        with_short += holds(a, blocks[0]) && holds(a, blocks[1]) ? 1 : 0;
        for (uint32_t i : a) in_atoms[i]++;
    }
    bool covered = true;
    for (int c : in_atoms) covered = covered && c >= 1;
    check(whole0 == 1 && whole2 == 1, "a followed stretch is whole in one atom and in no other");
    check(with_short == 1, "a short stretch rides, whole, with the one beside it");
    check(covered && in_atoms[130] >= 2, "every image is in an atom, and atoms share what lies between");

    CameraSetup cs;
    cs.cameras[1] = Camera::defaultFor(1, 640, 480, 500, CamModel::Radial);
    cs.cameras[2] = Camera::defaultFor(2, 640, 480, 420, CamModel::Radial);
    cs.cameras[3] = Camera::defaultFor(3, 640, 480, 450, CamModel::Radial);
    cs.focal_given = cs.focal_known = {1, 2, 3};
    cs.held = {2};
    cs.focal_from[1] = FocalFrom::Track;
    cs.ids = {1, 2, 3};
    MatchesDatabase mdb;
    mdb.images.resize(3);
    storeCameraSetup(mdb, cs);
    CameraSetup back;
    check(loadCameraSetup(mdb, back) && back.held == cs.held && back.focal_known == cs.focal_known,
          "a camera given as exact is still held after the match database");
    check(back.focal_from.at(1) == FocalFrom::Track && back.focal_from.at(3) == FocalFrom::Unrecorded,
          "where a focal came from survives the match database");
}

// A video cut out of a longer recording keeps the whole sensor log: where it
// starts in the log is found from the turns, and the track then scales.
static void testCutVideo() {
    std::printf("a video cut from a longer recording\n");
    const Mat3 R_ci = angleAxisToRotation(Vec3{0.3, -1.2, 0.7});
    const Mat3 G = angleAxisToRotation(Vec3{1.1, 0.4, -0.9});
    synth_telemetry::Scenario sc;
    sc.duration = 150;
    sc.gps = false;
    const Telemetry tel = synth_telemetry::synthesize(sc, R_ci);
    SensorTimeline tl;
    std::string err;
    check(tl.init(tel, telemetry_check(tel), err), "the synthetic IMU is read: " + err);
    // The video is the recording from 37.5 s to 100 s, on a clock of its own.
    const double cut = 37.5, fps = 24;
    Trajectory whole = cameraOnlyTrack(sc, G, fps, false, 1.5), tr;
    tr.fps = fps;
    tr.chunks.push_back({});
    for (const TrackedFrame& f : whole.frames) {
        if (f.t < cut || f.t > 100) continue;
        TrackedFrame g = f;
        g.t = f.t - cut;
        g.index = (int64_t)tr.frames.size();
        tr.frames.push_back(g);
    }
    tr.chunks[0].last = tr.frames.size() - 1;
    std::vector<RotationPairObs> pairs;
    for (size_t i = 6; i < tr.frames.size() && pairs.size() < 160; i += 6)
        pairs.push_back({tr.frames[i - 6].t, tr.frames[i].t,
                         mul(tr.frames[i - 6].R, transpose(tr.frames[i].R))});
    const TimeOffsetFit near_by = estimateTimeOffsetFrom(pairs, tl);
    const TimeOffsetFit far_off = estimateTimeOffsetFrom(pairs, tl, 0.2, sc.duration - 62.5);
    check(!near_by.found || std::fabs(near_by.offset - cut) > 1, "a fifth of a second either way does not find it");
    check(far_off.found && std::fabs(far_off.offset - cut) < 0.02,
          "the whole log searched does (" + std::to_string(far_off.offset) + " s)");
    std::vector<Vec3> points;
    Mat3 X = R_ci;
    const InertialAlignResult ar = inertialAlign(tr, 0, tr.frames.size() - 1, 0, points, tl, X, 1.0, cut);
    check(ar.metric && ar.triples > 100,
          "frames a clock offset apart are still spaced for the accelerometer (" +
              std::to_string(ar.triples) + " triples)");
}

// ---------------------------------------------------------------------------
// The IMU between two chunks, and inside one
// ---------------------------------------------------------------------------

static void testImuBridge() {
    std::printf("bridged by the IMU\n");
    const Mat3 R_ci = angleAxisToRotation(Vec3{0.3, -1.2, 0.7});
    synth_telemetry::Scenario sc;
    sc.duration = 120;
    sc.gps = false;
    const Telemetry tel = synth_telemetry::synthesize(sc, R_ci);
    SensorTimeline tl;
    std::string err;
    check(tl.init(tel, telemetry_check(tel), err), "the synthetic IMU is read: " + err);
    const Mat3 W = so3Exp(Vec3{0, 0, 2.1});
    // The walk in metres, dark from 60 s for `gap`; what follows is a chunk of
    // its own, turned about up, elsewhere, and `size` times as large.
    auto walk = [&](double gap, double size) {
        Trajectory tr;
        tr.fps = 24;
        tr.chunks.resize(2);
        for (int i = 0; i / tr.fps < sc.duration; i++) {
            TrackedFrame f;
            f.index = i;
            f.t = i / tr.fps;
            f.depth = f.near_depth = 1.0f;
            Mat3 R_wc;
            Vec3 p;
            synth_telemetry::poseAt(sc, f.t, R_wc, p);
            f.R = transpose(R_wc);
            f.c = p;
            if (f.t >= 60) {
                f.R = mul(f.R, transpose(W));
                f.c = mul(W, p) * size + Vec3{40, -7, 3};
            }
            f.chunk = f.t < 60 ? 0 : f.t < 60 + gap ? -1 : 1;
            f.status = f.chunk < 0 ? FrameStatus::Untracked : FrameStatus::Tracked;
            tr.frames.push_back(f);
            if (f.chunk < 0) continue;
            TrackedChunk& c = tr.chunks[(size_t)f.chunk];
            if (c.last == 0) c.first = tr.frames.size() - 1;
            c.last = tr.frames.size() - 1;
            c.metric = c.upright = true;
        }
        tr.chunks[0].first = 0;
        return tr;
    };
    std::vector<std::vector<Vec3>> points;
    std::vector<std::vector<uint32_t>> slots, ids;
    for (const double gap : {1.0, 3.0, 5.0}) {
        points.clear(), slots.clear(), ids.clear();
        Trajectory tr = walk(gap, 1.0);
        const ImuBridgeStats st = bridgeChunks(tr, {points, slots, ids}, tl, R_ci, 1.0, 0.0);
        double off = 0;
        bool whole = st.joined == 1 && tr.chunks.size() == 1;
        for (const TrackedFrame& f : tr.frames) {
            Mat3 R;
            Vec3 p;
            synth_telemetry::poseAt(sc, f.t, R, p);
            off = std::max(off, (f.c - p).norm());
            whole = whole && f.chunk == 0 && f.status != FrameStatus::Untracked;
        }
        const std::string what = std::to_string((int)gap) + " s in the dark";
        check(whole, what + ": one chunk, every frame placed");
        check(off < 0.1 * gap, what + ": within " + std::to_string(off) + " m of the walk");
    }
    points.clear(), slots.clear(), ids.clear();
    Trajectory longer = walk(9.0, 1.0), wrong = walk(2.0, 4.0);
    check(bridgeChunks(longer, {points, slots, ids}, tl, R_ci, 1.0, 0.0).joined == 0, "nine seconds are too many");
    check(bridgeChunks(wrong, {points, slots, ids}, tl, R_ci, 1.0, 0.0).joined == 0 && wrong.chunks.size() == 2,
          "ends whose speeds do not meet are left apart");
}

static void testMotionPrior() {
    std::printf("three frames held by the accelerometer\n");
    const Mat3 R_ci = angleAxisToRotation(Vec3{0.3, -1.2, 0.7});
    synth_telemetry::Scenario sc;
    sc.duration = 40;
    sc.gps = false;
    const Telemetry tel = synth_telemetry::synthesize(sc, R_ci);
    SensorTimeline tl;
    std::string err;
    check(tl.init(tel, telemetry_check(tel), err), "the synthetic IMU is read: " + err);
    const Trajectory tr = cameraOnlyTrack(sc, angleAxisToRotation(Vec3{1.1, 0.4, -0.9}), 24, false, 1.0);
    std::vector<SensorFrame> fr;
    for (size_t i = 0; i < 24 * 25; i += 5) {
        SensorFrame f;
        f.t = tr.frames[i].t;
        f.R = tr.frames[i].R;
        f.c = tr.frames[i].c;
        f.up = tl.upAt(f.t);
        fr.push_back(f);
    }
    const MotionFit fit = fitMotion(fr, tl, R_ci, 1.0);
    check(fit.ok && std::fabs(fit.s * 0.3 - 1) < 0.03, "a metre is read from 25 s of poses (" + std::to_string(fit.s * 0.3) + ")");
    std::vector<BundleFrame> frames(3);
    BundleMotionPrior pr;
    check(motionPrior(fit, tl, R_ci, 1.0, fr[60], fr[62], fr[64], pr), "and three of them are tied");
    pr.i = 0, pr.j = 1, pr.k = 2;
    const Vec3 miss = (fr[64].c - fr[62].c) * pr.d1 - (fr[62].c - fr[60].c) * pr.d2 - pr.want;
    check(miss.norm() < 4 * pr.sigma, "where they stand is where it says");
    // Points two frames see well and the middle one badly: the tie places it.
    std::mt19937 rng(3);
    std::normal_distribution<double> bad(0, 0.05);
    std::vector<Vec3> X;
    std::vector<BundleObs> obs;
    for (int k = 0; k < 3; k++) {
        frames[(size_t)k].R = fr[(size_t)(60 + 2 * k)].R;
        frames[(size_t)k].c = fr[(size_t)(60 + 2 * k)].c;
        frames[(size_t)k].fixed = k != 1;
    }
    for (int i = 0; i < 30; i++) {
        X.push_back(frames[1].c + Vec3{std::cos(i * 0.7), std::sin(i * 0.7), 0.05 * (i - 15)});
        for (int k = 0; k < 3; k++) {
            BundleObs o;
            o.frame = k;
            o.point = i;
            o.b = mul(frames[(size_t)k].R, X.back() - frames[(size_t)k].c).normalized();
            if (k == 1) o.b = (o.b + Vec3{bad(rng), bad(rng), bad(rng)}).normalized();
            o.sigma = k == 1 ? 0.05f : 0.005f;
            obs.push_back(o);
        }
    }
    const Vec3 truth = frames[1].c;
    frames[1].c = frames[1].c + Vec3{0.02, -0.03, 0.02};
    const std::vector<BundleMotionPrior> ties{pr};
    LocalBundleOptions bo;
    bo.max_iterations = 20;
    std::vector<BundleFrame> loose = frames;
    std::vector<Vec3> X2 = X;
    solveLocalBundle(loose, X2, obs, {}, bo);
    bo.motion = &ties;
    solveLocalBundle(frames, X, obs, {}, bo);
    const double with = (frames[1].c - truth).norm(), without = (loose[1].c - truth).norm();
    check(with < 0.5 * without, "a frame that sees badly is put nearer its place (" + std::to_string(without) + " -> " + std::to_string(with) + ")");
}

// ---------------------------------------------------------------------------
// A chunk solved whole, its lens with it
// ---------------------------------------------------------------------------

static void testChunkBundle() {
    std::printf("chunk bundle\n");
    // A walk past a room of points, seen through a lens with a little barrel
    // and its centre off the middle; started from a plain lens an eighth long.
    Camera truth = Camera::defaultFor(0, 674, 380, 316.0, CamModel::Radial);
    truth.k1 = -0.02;
    truth.k2 = 0.01;
    truth.cx = 330.0;
    truth.cy = 186.0;
    std::mt19937 rng(11);
    std::uniform_real_distribution<double> u(-1, 1);
    std::normal_distribution<double> g(0, 1);
    std::vector<Vec3> points;
    for (int i = 0; i < 1500; i++) points.push_back({14 * u(rng), 4 * u(rng), 7 + 5 * u(rng)});
    std::vector<BundleFrame> frames;
    const int n = 60;
    for (int k = 0; k < n; k++) {
        const double t = (double)k / (n - 1);
        BundleFrame f;
        f.R = so3Exp(Vec3{0.12 * std::sin(7 * t), 0.5 * (t - 0.5), 0.1 * std::sin(3 * t)});
        f.c = {12 * (t - 0.5), 0.4 * std::sin(5 * t), 1.5 * std::sin(4 * t)};
        frames.push_back(f);
    }
    std::vector<ChunkObs> obs;
    for (int k = 0; k < n; k++)
        for (size_t p = 0; p < points.size(); p++) {
            const Vec3 d = mul(frames[(size_t)k].R, points[p] - frames[(size_t)k].c);
            if (d.z < 0.5) continue;
            const Vec2 px = truth.project(d);
            if (px.x < 4 || px.y < 4 || px.x > 669 || px.y > 375) continue;
            obs.push_back({k, (int)p, (float)(px.x + 0.3 * g(rng)), (float)(px.y + 0.3 * g(rng)), 1.0f});
        }
    std::vector<BundleFrame> est = frames;
    std::vector<Vec3> X = points;
    for (size_t k = 1; k < est.size(); k++) {
        est[k].R = mul(so3Exp(Vec3{0.004 * g(rng), 0.004 * g(rng), 0.004 * g(rng)}), est[k].R);
        est[k].c = est[k].c + Vec3{0.05 * g(rng), 0.05 * g(rng), 0.05 * g(rng)};
    }
    for (Vec3& x : X) x = x + Vec3{0.15 * g(rng), 0.15 * g(rng), 0.15 * g(rng)};
    est[0].fixed = true;
    Camera cam = Camera::defaultFor(0, 674, 380, 316.0 * 1.12, CamModel::SimplePinhole);
    ChunkBundleOptions bo;
    bo.max_iterations = 30;
    const ChunkBundleResult res = solveChunkBundle(est, X, obs, {}, cam, bo);
    if (verbose)
        std::printf("  %zu sightings, %d iterations, %.2f -> %.2f px, lens %.2f px, k %.4f %.4f, centre %.2f %.2f\n",
                    obs.size(), res.iterations, res.rms_before, res.rms_after, cam.focal(), cam.k1, cam.k2, cam.cx,
                    cam.cy);
    check(res.ok && res.rms_after < 0.5 && res.rms_after < 0.3 * res.rms_before,
          "the solve brings the sightings to their noise (" + std::to_string(res.rms_after) + " px)");
    check(cam.model == CamModel::Radial && std::fabs(cam.focal() / 316.0 - 1.0) < 0.01,
          "the focal comes back from an eighth long (" + std::to_string(cam.focal()) + " px)");
    check(std::fabs(cam.k1 + 0.02) < 0.006 && std::fabs(cam.k2 - 0.01) < 0.01 &&
              std::fabs(cam.cx - 330.0) < 1.5 && std::fabs(cam.cy - 186.0) < 1.5,
          "and with it the radial terms and the centre");
    check(res.lens_info[0] > 0 && res.lens_info[6] > 0 && res.lens_info[18] > 0,
          "and what the sightings say of the lens is handed on");
    // The gauge is the first frame and the steps' lengths: the path keeps its size.
    const double span0 = (frames.back().c - frames.front().c).norm();
    const double span1 = (est.back().c - est.front().c).norm();
    check(std::fabs(span1 / span0 - 1.0) < 0.05, "the path keeps its size (" + std::to_string(span1 / span0) + ")");
}

// ---------------------------------------------------------------------------
// Loops closed by how places look, and look-alikes left alone
// ---------------------------------------------------------------------------

namespace {

struct LoopScene {
    std::vector<Vec3> X;
    std::vector<uint8_t> desc;
    std::mt19937 rng{5};
    void add(const Vec3& x, const uint8_t* like = nullptr) {
        X.push_back(x);
        std::normal_distribution<double> g(0, 1);
        double v[kKeyDim], n = 0;
        for (double& e : v) e = std::fabs(g(rng)), n += e * e;
        for (double e : v) desc.push_back((uint8_t)std::min(255.0, 512 * e / std::sqrt(n)));
        if (like) std::copy_n(like, kKeyDim, desc.end() - kKeyDim);
    }
};

TrackRig loopRig() {
    TrackRig rig;
    TrackLens l;
    l.cam = Camera::defaultFor(0, 640, 480, 400, CamModel::SimplePinhole);
    buildLensMask(l);
    rig.lens.push_back(l);
    return rig;
}

// The camera at `c` looking along `yaw` (world Z up), what it sees of the
// scene, and the track's own idea of where that was.
void shoot(const LoopScene& sc, const TrackRig& rig, double yaw, const Vec3& c, const Mat3& R_said,
           const Vec3& c_said, Trajectory& tr, std::vector<TrackPlace>& places, double path, std::mt19937& rng) {
    const Vec3 z{std::cos(yaw), std::sin(yaw), 0}, y{0, 0, -1}, x = y.cross(z);
    const Mat3 R{x.x, x.y, x.z, y.x, y.y, y.z, z.x, z.y, z.z};
    TrackedFrame f;
    f.index = (int64_t)tr.frames.size();
    f.t = 0.5 * (double)f.index;
    f.chunk = 0;
    f.status = FrameStatus::Tracked;
    f.R = mul(R, transpose(R_said));
    f.c = c_said;
    f.depth = 4;
    f.path = path;
    tr.frames.push_back(f);
    TrackPlace p;
    p.slot = tr.frames.size() - 1;
    p.keys.resize(1);
    FrameKeys& k = p.keys[0];
    k.width = 640;
    k.height = 480;
    std::normal_distribution<double> px(0, 0.3), wobble(0, 6);
    for (size_t i = 0; i < sc.X.size(); i++) {
        Pt at;
        const Vec3 d = mul(R, sc.X[i] - c);
        if (d.norm() > 9 || !rig.lens[0].project(d, at)) continue;
        k.at.push_back({(float)(at.x + px(rng)), (float)(at.y + px(rng))});
        k.scale.push_back(2);
        for (int e = 0; e < kKeyDim; e++)
            k.desc.push_back((uint8_t)std::clamp(sc.desc[i * kKeyDim + (size_t)e] + wobble(rng), 0.0, 255.0));
    }
    k.bin();
    places.push_back(std::move(p));
}

}  // namespace

static void testTrackLoops() {
    std::printf("loops by appearance\n");
    const TrackRig rig = loopRig();
    TrackLoopOptions opt;
    opt.sigma = rig.pixelAngle();
    std::vector<std::vector<Vec3>> points;
    std::vector<std::vector<uint32_t>> slots, ids;
    std::uniform_real_distribution<double> u(0, 1);
    {
        // Twice around a ring inside a round wall, one panel of it repeated
        // every eighth of the way; the track turns and swells as it goes.
        LoopScene sc;
        for (int i = 0; i < 2600; i++) {
            const double a = 2 * M_PI * u(sc.rng);
            sc.add({10 * std::cos(a), 10 * std::sin(a), 4 * u(sc.rng) - 2});
        }
        const size_t panel = sc.X.size();
        for (int i = 0; i < 60; i++) {
            const double a = 0.3 * u(sc.rng), h = 3 * u(sc.rng) - 1.5;
            for (int k = 0; k < 8; k++)
                sc.add({9.8 * std::cos(a + k * M_PI / 4), 9.8 * std::sin(a + k * M_PI / 4), h},
                       k ? &sc.desc[(panel + (size_t)i * 8) * kKeyDim] : nullptr);
        }
        Trajectory tr;
        std::vector<TrackPlace> places;
        std::vector<Vec3> truth;
        std::mt19937 rng(9);
        Vec3 said{6, 0, 0}, was{6, 0, 0};
        double path = 0, worst = 0;
        for (int i = 0; i < 150; i++) {
            const double a = 2 * 2 * M_PI * i / 150, err = 0.0012 * i;
            const Vec3 c{6 * std::cos(a), 6 * std::sin(a), 0};
            const Mat3 Q = so3Exp({0, 0, err});
            said = said + mul(Q, c - was) * (1 + 0.0008 * i);
            path += (c - was).norm();
            was = c;
            shoot(sc, rig, a, c, Q, said, tr, places, path, rng);
            truth.push_back(c);
            worst = std::max(worst, (said - c).norm());
        }
        tr.chunks.push_back({0, tr.frames.size() - 1});
        const TrackLoopStats st = closeTrackLoops(tr, points, slots, ids, rig, places, opt);
        double left = 0;
        for (size_t i = 0; i < truth.size(); i++) left = std::max(left, (tr.frames[i].c - truth[i]).norm());
        check(st.closed >= 1 && st.settled > 40, "a second lap closes on the first (" + std::to_string(st.closed) + " runs, " + std::to_string(st.settled) + " settled)");
        check(left < 0.45 * worst, "the drift is taken out: " + std::to_string(worst) + " -> " + std::to_string(left));
    }
    {
        // A corridor whose second half is the first again, to the last mark:
        // only how far the camera has walked says it is not the same place.
        LoopScene sc;
        const double again = 24;
        for (int i = 0; i < 700; i++) {
            const Vec3 x{again * u(sc.rng), u(sc.rng) < 0.5 ? 4.0 : 4.6, 4 * u(sc.rng) - 2};
            sc.add(x);
            const std::vector<uint8_t> d(sc.desc.end() - kKeyDim, sc.desc.end());
            sc.add({x.x + again, x.y, x.z}, d.data());
        }
        Trajectory tr;
        std::vector<TrackPlace> places;
        std::mt19937 rng(9);
        for (int i = 0; i < 90; i++) {
            const Vec3 c{0.5 * i, 0, 0};
            shoot(sc, rig, M_PI / 2, c, mat3Identity(), c, tr, places, 0.5 * i, rng);
        }
        tr.chunks.push_back({0, tr.frames.size() - 1});
        const TrackLoopStats st = closeTrackLoops(tr, points, slots, ids, rig, places, opt);
        double moved = 0;
        for (size_t i = 0; i < tr.frames.size(); i++) moved = std::max(moved, (tr.frames[i].c - Vec3{0.5 * (double)i, 0, 0}).norm());
        check(st.found > 5, "the copy is taken for the place it copies (" + std::to_string(st.found) + " sightings)");
        check(st.closed == 0 && moved == 0, "... and refused: the track cannot be out by that much");
    }
}

// ---------------------------------------------------------------------------
// Images that stand away from the path they were followed along
// ---------------------------------------------------------------------------

static void testOffPath() {
    std::printf("off the path\n");
    // Followed with no metres, its unit growing 2 % a frame, and seen by a
    // model of another gauge.
    for (const bool lens_known : {true, false}) {
        Trajectory tr = straightTrack(60, 0.5, 4.0, 10);
        tr.lens_from_file = lens_known;
        tr.pieced = true;
        tr.chunks[0].metric = tr.chunks[0].upright = false;
        std::vector<Vec3> truth;
        for (int i = 0; i < 60; i++) truth.push_back({0.5 * i, std::sin(0.3 * i), 0.2 * std::cos(0.5 * i)});
        double unit = 1;
        for (int i = 0; i < 60; i++) {
            TrackedFrame& f = tr.frames[(size_t)i];
            if (i > 0) f.c = tr.frames[(size_t)i - 1].c + (truth[(size_t)i] - truth[(size_t)i - 1]) * unit;
            else f.c = truth[0];
            f.depth = (float)(4.0 * unit);
            unit *= 1.02;
        }
        std::vector<std::string> names;
        for (const TrackedFrame& f : tr.frames) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%05lld", (long long)f.index);
            names.push_back(buf);
        }
        const TrackPriors priors({TrackFile{"", tr}}, names, nullptr);
        const Mat3 G = so3Exp(Vec3{0.3, -0.2, 0.5});
        auto model = [&](uint32_t moved, uint32_t turned) {
            std::vector<PosedImage> posed;
            for (uint32_t i = 0; i < 60; i++) {
                PosedImage p;
                p.image = i;
                p.pose.R = mul(priors.placed(i).pose.R, transpose(G));
                if (i == turned) p.pose.R = mul(so3Exp(Vec3{0, 0.2, 0}), p.pose.R);
                const Vec3 c = mul(G, truth[i] + (i == moved ? Vec3{0, 0.8, 1.0} : Vec3{0, 0, 0})) * 2.0;
                p.pose.t = mul(p.pose.R, c) * -1.0;
                posed.push_back(p);
            }
            return posed;
        };
        if (!lens_known) {
            check(priors.offPath(model(20, 40)).empty(), "a guessed lens names nobody");
            continue;
        }
        check(priors.offPath(model(~0u, ~0u)).empty(), "every image on it: none named, whatever the unit does");
        check(priors.offPath(model(20, 40)) == std::vector<uint32_t>({19, 20, 21, 39, 40, 41}),
              "one moved and one turned: they and those beside them");
        const std::vector<uint32_t> local{15, 17, 19, 20, 22, 23, 24, 25, 26, 27, 28};
        TrackPriors whole({TrackFile{"", tr}}, names, nullptr);
        const RemappedPriorSource part(whole, local);
        std::vector<PosedImage> few;
        const std::vector<PosedImage> all = model(20, ~0u);
        for (uint32_t k = 0; k < local.size(); k++) {
            few.push_back(all[local[k]]);
            few.back().image = k;
        }
        check(part.offPath(few) == std::vector<uint32_t>({2, 3, 4}), "and through a renumbering, by its numbers");
    }
}

static int cmdTest(int argc, char** argv) {
    for (int i = 1; i < argc; i++)
        if (std::string(argv[i]) == "--verbose") verbose = true;
    testKlt();
    testBundle();
    testChunkBundle();
    testTrackLoops();
    testLensSearch();
    testTrajectory();
    testLensString();
    testPoseChain();
    testLevelVote();
    testTrackLenses();
    testTrackPriors();
    testOffPath();
    testInertialAlign();
    testCutVideo();
    testImuBridge();
    testMotionPrior();
    testAlongSequence();
    testGaps();
    testSlips();
    testGlobalPaths();
    testGpsScale();
    std::printf("%s (%d failure%s)\n", fails ? "FAIL" : "PASS", fails, fails == 1 ? "" : "s");
    return fails;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, cmdTest); }
