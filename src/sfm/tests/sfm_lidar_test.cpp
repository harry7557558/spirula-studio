// The LiDAR pass on a synthetic recording: a room with pillars seen from a
// sensor carried through it, with an IMU. Checks the neighbour search and the
// thinning, the followed track and its cloud against the truth, an IMU turned
// against the LiDAR, a camera's place on the rig by its poses and by what it
// saw of the mapped surface, a drifted track's loops closed (rooms, corridors)
// and its lean taken out, a model placed in a cloud by its shape alone, and a
// camera track the LiDAR posed through its file. Prints FAIL lines and returns
// the count.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "sfm/core/Pose.h"
#include "sfm/lidar/BlockCholesky.h"
#include "sfm/lidar/Dense.h"
#include "sfm/lidar/EyeFit.h"
#include "sfm/lidar/KdForest.h"
#include "sfm/lidar/Level.h"
#include "sfm/lidar/LidarSlam.h"
#include "sfm/lidar/Loops.h"
#include "sfm/lidar/RigFit.h"
#include "sfm/lidar/ShapeFit.h"
#include "sfm/lidar/Thin.h"
#include "sfm/slam/Trajectory.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;
using namespace sfm::lidar;

static int fails = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("  FAIL: %s\n", what.c_str());
        fails++;
    }
}

namespace {

constexpr double kG = 9.80665;

struct Box {
    Vec3 lo, hi;
};

// A room 16 x 11 x 4 m and what stands in it: a corner filled in and a few
// pillars, so no turn maps the place onto itself.
const Box kRoom{{-8, -5.5, 0}, {8, 5.5, 4}};
const std::vector<Box> kPillars{{{-4.0, -2.0, 0}, {-3.2, -1.0, 4}},
                                {{2.5, 1.5, 0}, {3.6, 2.2, 2.5}},
                                {{4.0, -5.5, 0}, {8.0, -2.5, 4}},
                                {{-6.5, 3.0, 0}, {-5.0, 5.5, 1.5}}};

// How far along `d` from `o` the nearest surface is.
double cast(const Vec3& o, const Vec3& d) {
    const double oo[3] = {o.x, o.y, o.z}, dd[3] = {d.x, d.y, d.z};
    double hit = 1e30;
    for (int c = 0; c < 3; c++) {
        const double lo = c == 0 ? kRoom.lo.x : c == 1 ? kRoom.lo.y : kRoom.lo.z;
        const double hi = c == 0 ? kRoom.hi.x : c == 1 ? kRoom.hi.y : kRoom.hi.z;
        if (dd[c] > 1e-12) hit = std::min(hit, (hi - oo[c]) / dd[c]);
        if (dd[c] < -1e-12) hit = std::min(hit, (lo - oo[c]) / dd[c]);
    }
    for (const Box& b : kPillars) {
        const double lo[3] = {b.lo.x, b.lo.y, b.lo.z}, hi[3] = {b.hi.x, b.hi.y, b.hi.z};
        double t0 = 0, t1 = 1e30;
        for (int c = 0; c < 3; c++) {
            if (std::fabs(dd[c]) < 1e-12) {
                if (oo[c] < lo[c] || oo[c] > hi[c]) t0 = 1e30;
                continue;
            }
            double a = (lo[c] - oo[c]) / dd[c], e = (hi[c] - oo[c]) / dd[c];
            if (a > e) std::swap(a, e);
            t0 = std::max(t0, a);
            t1 = std::min(t1, e);
        }
        if (t0 < t1 && t0 > 0) hit = std::min(hit, t0);
    }
    return hit;
}

// Distance from `x` to the nearest surface of the scene.
double offSurface(const Vec3& x) {
    double d = std::min({std::fabs(x.x - kRoom.lo.x), std::fabs(x.x - kRoom.hi.x), std::fabs(x.y - kRoom.lo.y),
                         std::fabs(x.y - kRoom.hi.y), std::fabs(x.z - kRoom.lo.z), std::fabs(x.z - kRoom.hi.z)});
    for (const Box& b : kPillars) {
        const double ox = std::max({b.lo.x - x.x, 0.0, x.x - b.hi.x});
        const double oy = std::max({b.lo.y - x.y, 0.0, x.y - b.hi.y});
        const double oz = std::max({b.lo.z - x.z, 0.0, x.z - b.hi.z});
        const double out = std::sqrt(ox * ox + oy * oy + oz * oz);
        const double in = std::min({x.x - b.lo.x, b.hi.x - x.x, x.y - b.lo.y, b.hi.y - x.y, b.hi.z - x.z});
        d = std::min(d, out > 0 ? out : std::fabs(in));
    }
    return d;
}

Mat3 turnZ(double a) {
    const double c = std::cos(a), s = std::sin(a);
    return {c, -s, 0, s, c, 0, 0, 0, 1};
}

// Seconds of the walk a recording leaves out: none starts it at rest.
double walk_from = 0;

// The sensor at time t: at rest at first, then a walk through the room that
// turns all the way round and nods as it goes.
void poseAt(double t, Mat3& R, Vec3& p) {
    t += walk_from;
    const double u = t - 1.5 * std::tanh(t / 1.5);
    p = {3.0 * std::sin(0.35 * u), 2.0 * std::sin(0.5 * u + 0.4), 1.3 + 0.15 * std::sin(0.9 * u)};
    R = mul(turnZ(0.45 * u), so3Exp(Vec3{0.08 * std::sin(1.7 * u), 0.10 * std::sin(1.3 * u), 0}));
}

struct Recording {
    std::vector<Sweep> sweeps;
    std::vector<ImuSample> imu;      // in the LiDAR's own axes
    double seconds = 0;
};

Vec3 unitDirection(std::mt19937& rng) {
    std::normal_distribution<double> g(0.0, 1.0);
    Vec3 d{g(rng), g(rng), g(rng)};
    return d.normalized();
}

Recording record(double seconds, int per_sweep) {
    Recording rec;
    rec.seconds = seconds;
    std::mt19937 rng(7);
    std::normal_distribution<double> noise(0.0, 0.01);
    for (double t0 = 0; t0 + 0.1 <= seconds; t0 += 0.1) {
        Sweep s;
        s.t0 = t0;
        s.span = 0.1;
        for (int i = 0; i < per_sweep; i++) {
            const double t = t0 + 0.1 * i / (per_sweep - 1);
            Mat3 R;
            Vec3 p;
            poseAt(t, R, p);
            Vec3 d = unitDirection(rng);
            if (d.z < -0.5) d.z = -d.z;
            const double r = cast(p, mul(R, d)) + noise(rng);
            const Vec3 x = d * r;
            s.points.push_back({(float)x.x, (float)x.y, (float)x.z, 50.0f, (float)(t - t0)});
        }
        rec.sweeps.push_back(std::move(s));
    }
    const double h = 1e-3;
    for (double t = 0; t <= seconds; t += 0.005) {
        Mat3 Ra, Rb, R;
        Vec3 pa, pb, p;
        poseAt(t - h, Ra, pa);
        poseAt(t + h, Rb, pb);
        poseAt(t, R, p);
        const Vec3 w = so3Log(mul(transpose(Ra), Rb)) * (0.5 / h);
        const Vec3 a = (pb + pa - p * 2.0) * (1.0 / (h * h));
        // With the biases a cheap IMU has.
        rec.imu.push_back({t, w + Vec3{0.003, -0.002, 0.001}, mul(transpose(R), a + Vec3{0, 0, kG}) + Vec3{0.08, -0.05, 0.06}});
    }
    return rec;
}

// R, t of the rigid motion taking `a` onto `b`, and the RMS left.
double rigid(const std::vector<Vec3>& a, const std::vector<Vec3>& b, Mat3& R, Vec3& t) {
    Vec3 ca{0, 0, 0}, cb{0, 0, 0};
    for (size_t i = 0; i < a.size(); i++) {
        ca = ca + a[i];
        cb = cb + b[i];
    }
    ca = ca * (1.0 / a.size());
    cb = cb * (1.0 / a.size());
    Mat3 S{0, 0, 0, 0, 0, 0, 0, 0, 0};
    for (size_t i = 0; i < a.size(); i++) {
        const Vec3 x = a[i] - ca, y = b[i] - cb;
        const double xv[3] = {x.x, x.y, x.z}, yv[3] = {y.x, y.y, y.z};
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) S[(size_t)(r * 3 + c)] += yv[r] * xv[c];
    }
    const Svd3 svd = svd3(S);
    Mat3 D = mat3Identity();
    if (det3(mul(svd.U, transpose(svd.V))) < 0) D[8] = -1;
    R = mul(svd.U, mul(D, transpose(svd.V)));
    t = cb - mul(R, ca);
    double sse = 0;
    for (size_t i = 0; i < a.size(); i++) {
        const Vec3 e = mul(R, a[i]) + t - b[i];
        sse += e.dot(e);
    }
    return std::sqrt(sse / a.size());
}

void testNeighbours() {
    std::printf("neighbour search and thinning\n");
    std::mt19937 rng(3);
    std::uniform_real_distribution<float> u(-5.0f, 5.0f);
    const uint32_t n = 4000;
    std::vector<float> xyz(n * 3), range(n);
    for (float& v : xyz) v = u(rng);
    for (uint32_t i = 0; i < n; i++)
        range[i] = std::sqrt(xyz[i * 3] * xyz[i * 3] + xyz[i * 3 + 1] * xyz[i * 3 + 1] + xyz[i * 3 + 2] * xyz[i * 3 + 2]);
    KdTree tree;
    tree.build(xyz.data(), 0, n);
    auto d2 = [&](const float* q, uint32_t i) {
        float s = 0;
        for (int c = 0; c < 3; c++) s += (q[c] - xyz[i * 3 + c]) * (q[c] - xyz[i * 3 + c]);
        return s;
    };
    int wrong = 0;
    for (int trial = 0; trial < 200; trial++) {
        const float q[3] = {u(rng), u(rng), u(rng)};
        Nearest best(5, 1e30f);
        tree.nearest(q, best, [](uint32_t) { return true; });
        std::vector<float> all(n);
        for (uint32_t i = 0; i < n; i++) all[i] = d2(q, i);
        std::sort(all.begin(), all.end());
        for (int k = 0; k < 5; k++) wrong += std::fabs(best.d2[k] - all[(size_t)k]) > 1e-5f;
        int inside = 0, counted = 0;
        tree.within(q, 1.0f, [&](uint32_t, float) { counted++; });
        for (float v : all) inside += v <= 1.0f;
        wrong += inside != counted;
    }
    check(wrong == 0, "kd-tree neighbours differ from a full search: " + std::to_string(wrong));

    const Spacing sp{0.05f, 0.1f, 1.0f};
    KdTree scratch;
    const std::vector<uint32_t> kept = thinByRange(xyz.data(), range.data(), n, sp, scratch);
    std::vector<uint8_t> is_kept(n, 0);
    for (uint32_t k : kept) is_kept[k] = 1;
    int crowded = 0, bare = 0;
    for (uint32_t i = 0; i < n; i++) {
        float nearest = 1e30f, cover = 1e30f;
        for (uint32_t k : kept) {
            if (k == i) continue;
            const float d = std::sqrt(d2(&xyz[i * 3], k));
            nearest = std::min(nearest, d / std::min(sp.at(range[i]), sp.at(range[k])));
            cover = std::min(cover, d / sp.at(range[k]));
        }
        if (is_kept[i]) crowded += nearest < 0.999f;
        else bare += cover > 1.001f;
    }
    check(!kept.empty() && kept.size() < n, "thinning kept all or nothing");
    check(crowded == 0, "kept points nearer than their spacing: " + std::to_string(crowded));
    check(bare == 0, "dropped points with no kept point within its spacing: " + std::to_string(bare));
}

// Follows `rec` with its IMU readings turned by `mount` (v_lidar = mount v_imu).
bool follow(const Recording& rec, const Mat3& mount, bool find_mount, SlamResult& out) {
    std::vector<ImuSample> imu = rec.imu;
    const Mat3 back = transpose(mount);
    for (ImuSample& s : imu) {
        s.w = mul(back, s.w);
        s.a = mul(back, s.a);
    }
    SlamOptions opt;
    opt.mount_given = !find_mount;
    const SweepSource source = [&](const SweepSink& sink, std::string&) {
        for (const Sweep& s : rec.sweeps) {
            Sweep copy = s;
            if (!sink(copy)) return false;
        }
        return true;
    };
    std::string error;
    if (!runLidarSlam(source, imu, rec.seconds, opt, {}, out, error)) {
        check(false, "the recording was not followed: " + error);
        return false;
    }
    return true;
}

// The followed track against the truth: RMS of the positions after a rigid fit, and how far up is off.
void trackError(const Track& track, double& rms, double& tilt_deg) {
    std::vector<Vec3> ours, truth;
    for (const SweepState& s : track.sweeps) {
        Mat3 R;
        Vec3 p;
        poseAt(s.t1, R, p);
        ours.push_back(s.p);
        truth.push_back(p);
    }
    Mat3 R;
    Vec3 t;
    rms = rigid(ours, truth, R, t);
    tilt_deg = std::acos(std::min(1.0, R[8])) * 57.29577951308232;
}

void testFollow(const Recording& rec) {
    std::printf("following a recording\n");
    SlamResult out;
    if (!follow(rec, mat3Identity(), false, out)) return;
    double rms = 0, tilt = 0;
    trackError(out.track, rms, tilt);
    std::printf("  sweeps %d of %d, path %.1f m, track rms %.3f m, up off by %.2f deg, cloud %zu points\n",
                out.stats.tracked, out.stats.sweeps, out.stats.path, rms, tilt, out.stats.cloud_points);
    check(out.stats.tracked == (int)rec.sweeps.size(), "not every sweep was followed");
    check(rms < 0.03, "the track is off by " + std::to_string(rms) + " m");
    check(out.track.upright && tilt < 0.5, "up is off by " + std::to_string(tilt) + " deg");
    check(out.track.closed_p.empty(), "a track that needed no closing was moved");

    // The cloud lies on the room's surfaces, in the track's world.
    std::vector<Vec3> ours, truth;
    for (const SweepState& s : out.track.sweeps) {
        Mat3 R;
        Vec3 p;
        poseAt(s.t1, R, p);
        ours.push_back(s.p);
        truth.push_back(p);
    }
    Mat3 R;
    Vec3 t;
    rigid(ours, truth, R, t);
    size_t on = 0;
    const size_t n = out.xyz.size() / 3;
    for (size_t i = 0; i < n; i++)
        on += offSurface(mul(R, Vec3{out.xyz[i * 3], out.xyz[i * 3 + 1], out.xyz[i * 3 + 2]}) + t) < 0.04;
    check(n > 20000, "the cloud is thin: " + std::to_string(n));
    check(n > 0 && on > 0.97 * n, "cloud points off the surfaces: " + std::to_string(n - on) + " of " + std::to_string(n));
}

void testMovingStart() {
    std::printf("a recording that starts on the move\n");
    walk_from = 4.0;
    const Recording rec = record(30.0, 3000);
    SlamResult out;
    if (follow(rec, mat3Identity(), false, out)) {
        double rms = 0, tilt = 0;
        trackError(out.track, rms, tilt);
        std::printf("  track rms %.3f m, up off by %.2f deg\n", rms, tilt);
        check(rms < 0.03, "the track is off by " + std::to_string(rms) + " m");
        check(tilt < 0.5, "up is off by " + std::to_string(tilt) + " deg");
    }
    walk_from = 0;
}

void testMount(const Recording& rec) {
    std::printf("an IMU turned against the LiDAR\n");
    const Mat3 mount = so3Exp(Vec3{1.2, -0.4, 0.3});
    SlamResult out;
    if (!follow(rec, mount, true, out)) return;
    double rms = 0, tilt = 0;
    trackError(out.track, rms, tilt);
    const double turned = so3Log(mount).norm() * 57.29577951308232;
    std::printf("  mount found %.2f deg (true %.2f), track rms %.3f m, up off by %.2f deg\n", out.stats.mount_deg,
                turned, rms, tilt);
    check(std::fabs(out.stats.mount_deg - turned) < 1.5, "the mount was not found");
    check(rms < 0.04, "the track is off by " + std::to_string(rms) + " m");
    check(tilt < 0.7, "up is off by " + std::to_string(tilt) + " deg");
}

void testRig() {
    std::printf("a camera on the rig\n");
    const Mat3 Rc = so3Exp(Vec3{-1.3, 0.5, 0.9});
    const Vec3 tc{0.08, -0.03, 0.12};
    const double lag = 0.03, scale = 0.2;
    const Mat3 Rg = so3Exp(Vec3{0.4, -1.0, 2.0});
    const Vec3 tg{3, -2, 5};
    std::vector<RigView> views;
    for (double tau = 2.0; tau < 28.0; tau += 0.25) {
        Mat3 R;
        Vec3 p;
        poseAt(tau, R, p);
        RigView v;
        v.t = tau - lag;
        v.R = mul(transpose(Rg), mul(R, Rc));
        v.c = mul(transpose(Rg), mul(R, tc) + p - tg) * (1.0 / scale);
        views.push_back(v);
    }
    const PoseAt lidar = [](double t, Mat3& R, Vec3& p) {
        if (t < 0 || t > 30) return false;
        poseAt(t, R, p);
        return true;
    };
    const RigFit fit = fitRig(lidar, views);
    const double turn = so3Log(mul(transpose(Rc), fit.R)).norm() * 57.29577951308232;
    std::printf("  ok %d, turn off by %.3f deg, lag %.4f s, arm off by %.3f m (%d axes), scale %.4f\n", (int)fit.ok, turn,
                fit.lag, (fit.t - tc).norm(), fit.arm_axes, fit.groups.empty() ? 0.0 : fit.groups[0].s);
    check(fit.ok, "the rig was not fitted");
    check(turn < 0.2, "the camera's turn is off");
    check(std::fabs(fit.lag - lag) < 0.005, "the clock offset is off");
    // A walk turns about up alone: the arm's height is left as it was given.
    const Vec3 arm = fit.t - tc;
    check(fit.arm_axes >= 2 && std::hypot(arm.x, arm.y) < 0.02, "the camera's arm is off");
    check(!fit.groups.empty() && fit.groups[0].placed && std::fabs(fit.groups[0].s - scale) < 0.01 * scale,
          "the group's size is off");

    // A visual track wanders: its heading by a degree a second, its size by
    // half. Too loose to place by, and still the LiDAR's rig by how it turns.
    std::vector<RigView> wander = views;
    for (RigView& v : wander) {
        const double tau = v.t + lag;
        v.R = mul(so3Exp(Vec3{0.004, -0.006, 0.018} * tau), v.R);
        v.c = mul(so3Exp(Vec3{0.004, -0.006, 0.018} * tau), v.c) * (1.0 + 0.02 * tau);
    }
    const RigFit loose = fitRig(lidar, wander);
    const double loose_turn = so3Log(mul(transpose(Rc), loose.R)).norm() * 57.29577951308232;
    std::printf("  wandering: ok %d, one rig %d, turns shared %d of %d, turn off by %.2f deg, lag %.4f s\n", (int)loose.ok,
                (int)loose.turns_agree, loose.turns_shared, loose.turns, loose_turn, loose.lag);
    check(!loose.ok && loose.turns_agree, "a wandering track was not taken as the LiDAR's rig by its turns");
    check(loose_turn < 3.0, "a wandering track's turn on the rig is off");

    // A camera carried by something else turns its own way.
    std::vector<RigView> other = views;
    for (RigView& v : other) {
        const double tau = v.t;
        v.R = so3Exp(Vec3{0.5 * std::sin(0.7 * tau), 0.4 * std::cos(1.1 * tau), 0.9 * std::sin(0.4 * tau + 1.0)});
    }
    const RigFit apart = fitRig(lidar, other);
    std::printf("  another's camera: ok %d, one rig %d, turns shared %d of %d\n", (int)apart.ok, (int)apart.turns_agree,
                apart.turns_shared, apart.turns);
    check(!apart.ok && !apart.turns_agree, "a camera that moved its own way was taken as the LiDAR's rig");
}

// The outward normal of the face `x` lies on, and that face's offset.
bool faceAt(const Vec3& x, Vec3& n, double& d) {
    const double xs[3] = {x.x, x.y, x.z};
    auto on = [&](const Box& b, bool inside) {
        const double lo[3] = {b.lo.x, b.lo.y, b.lo.z}, hi[3] = {b.hi.x, b.hi.y, b.hi.z};
        for (int c = 0; c < 3; c++)
            if (xs[c] < lo[c] - 1e-6 || xs[c] > hi[c] + 1e-6) return false;
        for (int c = 0; c < 3; c++)
            for (int side = 0; side < 2; side++) {
                const double at = side ? hi[c] : lo[c];
                if (std::fabs(xs[c] - at) > 1e-6) continue;
                const double out = (side ? 1.0 : -1.0) * (inside ? -1.0 : 1.0);
                n = {c == 0 ? out : 0.0, c == 1 ? out : 0.0, c == 2 ? out : 0.0};
                d = -out * at;
                return true;
            }
        return false;
    };
    for (const Box& b : kPillars)
        if (on(b, false)) return true;
    return on(kRoom, true);
}

void testRay() {
    std::printf("a ray onto the map\n");
    // The room's surfaces as a LiDAR would leave them: a point every 6 cm.
    OdometryMap map;
    std::mt19937 rng(11);
    std::uniform_real_distribution<double> uni(-1.0, 1.0);
    const Vec3 eye{0.5, 0.3, 1.4};
    for (int i = 0; i < 260000; i++) {
        Vec3 dir{uni(rng), uni(rng), uni(rng)};
        if (dir.norm() < 0.1 || dir.norm() > 1.0) continue;
        dir = dir.normalized();
        const Vec3 x = eye + dir * cast(eye, dir);
        map.xyz.insert(map.xyz.end(), {(float)x.x, (float)x.y, (float)x.z});
        map.submap.push_back(0);
    }
    map.local = map.xyz;
    map.submaps.emplace_back();
    map.forest.grow(map.xyz.data(), (uint32_t)map.size());
    const Spacing spacing;
    int met = 0, asked = 0;
    double worst = 0, tilt = 0;
    for (int i = 0; i < 400; i++) {
        Vec3 dir{uni(rng), uni(rng), 0.6 * uni(rng)};
        if (dir.norm() < 0.1) continue;
        dir = dir.normalized();
        const Vec3 o = eye + Vec3{0.4 * uni(rng), 0.4 * uni(rng), 0.2 * uni(rng)};
        const Vec3 truth = o + dir * cast(o, dir);
        Vec3 tn;
        double td = 0;
        // Edges are anyone's guess: only rays that meet a face well inside it count.
        if (!faceAt(truth, tn, td) || std::fabs(tn.dot(dir)) < 0.4) continue;
        if (offSurface(truth + tn * 0.3) < 0.29 || offSurface(truth - tn * 0.3) < 0.29) continue;
        asked++;
        Vec3 X;
        float n[3], d = 0;
        if (!castRay(map, spacing, o, dir, 80.0, X, n, d)) continue;
        if ((X - truth).norm() > 0.3) continue;   // met the next face over, at an edge
        met++;
        worst = std::max(worst, (X - truth).norm());
        tilt = std::max(tilt, std::acos(std::min(1.0, std::fabs(Vec3{n[0], n[1], n[2]}.dot(tn)))) * 57.29577951308232);
    }
    std::printf("  %d of %d rays met their face, off by at most %.3f m, normals by %.2f deg\n", met, asked, worst, tilt);
    check(asked > 200 && met > asked * 9 / 10, "rays miss the mapped surface");
    check(worst < 0.03, "a ray met the surface " + std::to_string(worst) + " m off");
    check(tilt < 3.0, "a surface's normal is off");
}

// A camera's corners on the room, as Sight.h would log them from a start that
// is a little wrong: where it sits, its clock and its lens come back.
void testEye() {
    std::printf("a camera placed by what it saw\n");
    Eye truth;
    truth.lens.cam.model = CamModel::OpenCVFisheye;
    truth.lens.cam.width = 960;
    truth.lens.cam.height = 720;
    truth.lens.cam.fx = truth.lens.cam.fy = 320.0;
    truth.lens.cam.cx = 479.5;
    truth.lens.cam.cy = 359.5;
    truth.lens.cam.k1 = -0.02;
    truth.lens.cam.k2 = 0.004;
    truth.lens.R = so3Exp(Vec3{-1.3, 0.5, 0.9});
    truth.lens.t = {0.08, -0.03, 0.12};
    truth.lag = 0.03;
    const PoseAt lidar = [](double t, Mat3& R, Vec3& p) {
        if (t < 0 || t > 30) return false;
        poseAt(t, R, p);
        return true;
    };
    auto cameraAt = [&](double stamp, Mat3& R, Vec3& c) {
        Mat3 Rl;
        Vec3 pl;
        poseAt(stamp + truth.lag, Rl, pl);
        R = mul(Rl, truth.lens.R);
        c = pl + mul(Rl, truth.lens.t);
    };
    std::mt19937 rng(5);
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    std::normal_distribution<double> noise(0.0, 0.3);
    std::vector<Sighting> sightings;
    std::vector<Placement> placements;
    uint32_t corner = 1;
    const double period = 0.1;
    for (double stamp = 2.0; stamp < 27.0; stamp += 0.5) {
        Mat3 R;
        Vec3 c;
        cameraAt(stamp, R, c);
        for (int k = 0; k < 60; k++) {
            const Vec2 px{60.0 + 840.0 * uni(rng), 60.0 + 600.0 * uni(rng)};
            const Vec3 dir = mul(R, truth.lens.cam.bearing(px).normalized());
            const Vec3 X = c + dir * cast(c, dir);
            Vec3 n;
            double d = 0;
            if (!faceAt(X, n, d) || std::fabs(n.dot(dir)) < 0.2) continue;
            Placement pl;
            pl.corner = corner;
            pl.t = stamp;
            pl.x = (float)px.x;
            pl.y = (float)px.y;
            pl.n[0] = (float)n.x, pl.n[1] = (float)n.y, pl.n[2] = (float)n.z;
            pl.d = (float)d;
            placements.push_back(pl);
            for (int later = 1; later <= 8; later++) {
                Mat3 Ra;
                Vec3 ca;
                cameraAt(stamp + later * period, Ra, ca);
                const Vec3 q = mul(transpose(Ra), X - ca);
                // Hidden behind a pillar from there.
                if (cast(ca, (X - ca).normalized()) < (X - ca).norm() - 1e-3) break;
                const Vec2 at = truth.lens.cam.project(q);
                if (at.x < 4 || at.y < 4 || at.x > 955 || at.y > 715) break;
                Sighting s;
                s.corner = corner;
                s.t = stamp + later * period;
                s.x = (float)(at.x + noise(rng));
                s.y = (float)(at.y + noise(rng));
                sightings.push_back(s);
            }
            corner++;
        }
    }
    Eye start = truth;
    start.lens.R = mul(truth.lens.R, so3Exp(Vec3{0.02, -0.03, 0.025}));
    start.lens.t = {0, 0, 0};
    start.lag = 0;
    start.lens.cam.fx = start.lens.cam.fy = 320.0 * 1.03;
    start.lens.cam.k1 = start.lens.cam.k2 = 0;
    const EyeFit fit = solveEye(lidar, start, sightings, placements);
    const double turn = so3Log(mul(transpose(truth.lens.R), fit.eye.lens.R)).norm() * 57.29577951308232;
    const double arm = (fit.eye.lens.t - truth.lens.t).norm();
    std::printf("  ok %d over %d sightings: turn off by %.3f deg, arm by %.4f m, lag %.4f s, focal %.2f px, "
                "k %.4f %.4f, error %.2f px\n", (int)fit.ok, fit.sightings, turn, arm, fit.eye.lag, fit.eye.lens.cam.fx,
                fit.eye.lens.cam.k1, fit.eye.lens.cam.k2, fit.error_px);
    check(fit.ok, "the camera was not placed");
    check(turn < 0.05, "the camera's turn is off");
    check(arm < 0.01, "the camera's arm is off by " + std::to_string(arm) + " m");
    check(std::fabs(fit.eye.lag - truth.lag) < 0.003, "the camera's clock offset is off");
    check(std::fabs(fit.eye.lens.cam.fx - 320.0) < 1.0, "the focal length is off");
    check(std::fabs(fit.eye.lens.cam.k1 + 0.02) < 0.005, "the lens's first radial term is off");
    check(fit.arm_sigma < 0.02 && fit.turn_sigma < 0.002, "the fit is unsure of a camera it saw plenty with");
}

// Where a ray from `o` along `d` ends, and the surface's normal there.
using Ray = std::function<double(const Vec3& o, const Vec3& d, Vec3& n)>;

double castRoom(const Vec3& o, const Vec3& d, Vec3& n) {
    const double r = cast(o, d);
    double off = 0;
    if (!faceAt(o + d * r, n, off)) n = {0, 0, 1};
    return r;
}

// A building as the boxes of air in it: a ray leaves one for the next until
// there is none, at a wall.
Ray building(std::vector<Box> air) {
    return [air = std::move(air)](const Vec3& o, const Vec3& d, Vec3& n) {
        const double dd[3] = {d.x, d.y, d.z};
        double t = 0;
        for (int step = 0; step < 100; step++) {
            const Vec3 x = o + d * (t + 1e-6);
            const double xx[3] = {x.x, x.y, x.z};
            double on = -1;
            int face = 0;
            for (const Box& b : air) {
                const double lo[3] = {b.lo.x, b.lo.y, b.lo.z}, hi[3] = {b.hi.x, b.hi.y, b.hi.z};
                bool in = true;
                double leave = 1e30;
                int by = 0;
                for (int c = 0; c < 3; c++) {
                    in = in && xx[c] > lo[c] && xx[c] < hi[c];
                    if (std::fabs(dd[c]) < 1e-12) continue;
                    const double at = ((dd[c] > 0 ? hi[c] : lo[c]) - xx[c]) / dd[c];
                    if (at < leave) leave = at, by = c;
                }
                if (in && leave > on) on = leave, face = by;
            }
            if (on < 0) break;
            t += on + 1e-6;
            n = {face == 0 ? 1.0 : 0.0, face == 1 ? 1.0 : 0.0, face == 2 ? 1.0 : 0.0};
        }
        return t;
    };
}

// A walk and what a drifting track made of it, one sweep a step.
struct Walk {
    Track track;
    std::vector<Keyframe> keys;
    std::vector<OdometryMap::Submap> submaps;
    std::vector<Vec3> truth;
    std::vector<Mat3> truth_R;
    // The furthest the track is from the truth, held at the first sweep.
    double off() const {
        double w = 0;
        const Mat3 D = mul(track.sweepR(0), transpose(truth_R[0]));
        for (size_t k = 0; k < truth.size(); k++)
            w = std::max(w, (track.sweepP(k) - track.sweepP(0) - mul(D, truth[k] - truth[0])).norm());
        return w;
    }
    // The furthest two visits of one place lie apart, `later` sweeps on or more.
    double apart(size_t later) const {
        double w = 0;
        for (size_t k = later; k < truth.size(); k++) {
            size_t at = 0;
            for (size_t j = 0; j + later <= k; j++)
                if ((truth[j] - truth[k]).norm() < (truth[at] - truth[k]).norm()) at = j;
            const Vec3 way = truth[k] - truth[at];
            if (way.norm() < 0.02 * track.sweeps[k].scale + 0.1)
                w = std::max(w, (track.sweepP(k) - track.sweepP(at) - way).norm());
        }
        return w;
    }
};

// `slip(k, dR, dp)` is what the track gets wrong of step k, in the LiDAR's
// axes. Everything is `size` times as large, sensor and slips too.
Walk walkAlong(const std::vector<Vec3>& path, const std::vector<double>& heading, const Ray& ray, double range,
               const std::function<void(int, Mat3&, Vec3&)>& slip, double size = 1.0) {
    Walk w;
    std::mt19937 rng(11);
    std::normal_distribution<double> noise(0.0, 0.01 * size);
    w.track.imu = w.track.upright = true;
    double walked = 0, views = 0;
    for (size_t k = 0; k < path.size(); k++) {
        const Vec3 p = path[k];
        const Mat3 R = turnZ(heading[k]);
        SweepState s;
        s.t0 = 0.1 * (double)k;
        s.t1 = s.t0 + 0.1;
        std::vector<float> xyz, ranges;
        double info[36] = {0};
        for (int i = 0; i < 900; i++) {
            Vec3 d = unitDirection(rng), n;
            if (d.z < -0.5) d.z = -d.z;
            const double r = ray(p, mul(R, d), n);
            if (r > range) continue;
            const Vec3 x = d * (r * size + noise(rng));
            for (double v : {x.x, x.y, x.z}) xyz.push_back((float)v);
            ranges.push_back((float)(r * size));
            const Vec3 nl = mul(transpose(R), n), turn = x.cross(nl);
            const double J[6] = {turn.x, turn.y, turn.z, nl.x, nl.y, nl.z};
            for (int u = 0; u < 6; u++)
                for (int v = 0; v < 6; v++) info[u * 6 + v] += J[u] * J[v];
        }
        std::nth_element(ranges.begin(), ranges.begin() + (std::ptrdiff_t)(ranges.size() / 2), ranges.end());
        s.depth = s.scale = ranges[ranges.size() / 2];
        for (int u = 0, at = 0; u < 6; u++)
            for (int v = 0; v <= u; v++, at++) s.info[at] = (float)(info[u * 6 + v] / (double)ranges.size());
        s.R = R;
        s.p = p * size;
        if (k > 0) {
            const SweepState& b = w.track.sweeps.back();
            const Mat3 back = transpose(w.truth_R.back());
            Mat3 dR = mul(back, R);
            Vec3 dp = mul(back, p - path[k - 1]);
            walked += dp.norm() * size;
            views += dp.norm() * size / s.scale;
            slip((int)k, dR, dp);
            s.R = mul(b.R, dR);
            s.p = b.p + mul(b.R, dp * size);
        }
        s.tracked = true;
        s.points = s.matched = (int)ranges.size();
        s.rms = (float)(0.012 * size);
        s.path = walked;
        s.views = views;
        if (w.submaps.empty() || views - w.submaps.back().views > OdometryOptions().submap_views)
            w.submaps.push_back({k, k, s.R, s.p, walked, views});
        w.submaps.back().last_sweep = k;
        s.submap = (int)w.submaps.size() - 1;
        w.track.sweeps.push_back(s);
        w.truth.push_back(p * size);
        w.truth_R.push_back(R);
        Keyframe key;
        key.sweep = (uint32_t)k;
        key.xyz = std::move(xyz);
        w.keys.push_back(std::move(key));
    }
    return w;
}

// Straight lines between `corners`, a step of `step` at a time, looking ahead
// and turning at each corner.
void route(const std::vector<Vec3>& corners, double step, std::vector<Vec3>& path, std::vector<double>& heading) {
    for (size_t c = 0; c + 1 < corners.size(); c++) {
        const Vec3 d = corners[c + 1] - corners[c];
        const double to = std::atan2(d.y, d.x);
        if (!heading.empty()) {
            double turn = to - heading.back();
            while (turn > 3.14159265358979) turn -= 6.28318530717959;
            while (turn < -3.14159265358979) turn += 6.28318530717959;
            const double from = heading.back();
            for (int i = 1; i <= 8; i++) {
                path.push_back(corners[c]);
                heading.push_back(from + turn * i / 8.0);
            }
        }
        const int n = (int)(d.norm() / step);
        for (int i = path.empty() ? 0 : 1; i <= n; i++) {
            path.push_back(corners[c] + d * ((double)i / n));
            heading.push_back(to);
        }
    }
}

void testLoops() {
    std::printf("loops of a drifted track\n");
    // Two laps of the room, a little turned and stretched as it goes.
    std::vector<Vec3> path;
    std::vector<double> heading;
    const int per_lap = 120;
    for (int k = 0; k < 2 * per_lap; k++) {
        const double a = 2 * 3.14159265358979 * k / per_lap;
        path.push_back({4.5 * std::cos(a), 3.0 * std::sin(a), 1.3});
        heading.push_back(a + 1.5707963);
    }
    const auto slip = [](int, Mat3& dR, Vec3& dp) {
        dR = mul(dR, turnZ(0.00015));
        dp = dp * 1.006 + Vec3{0, 0, 0.0004};
    };
    // As large again ten times over, and with nothing to say which way is up.
    double moved = 0;
    for (int kind = 0; kind < 3; kind++) {
        const double size = kind == 1 ? 10.0 : 1.0;
        Walk w = walkAlong(path, heading, castRoom, 100.0, slip, size);
        if (kind == 2) w.track.imu = w.track.upright = false;
        const auto apart = [&] { return w.apart(60) / size; };
        const double before = w.off() / size, before_apart = apart();
        const LoopStats st = closeLoops(w.track, w.submaps, w.keys, {});
        std::printf("  %s: %zu submaps, loops %d of %d tried; laps apart %.3f -> %.3f; off the truth %.3f -> %.3f\n",
                    kind == 0 ? "a room" : kind == 1 ? "ten times the room" : "no IMU", w.submaps.size(), st.closed, st.tried,
                    before_apart, apart(), before, w.off() / size);
        check(st.closed >= 1, "no loop was closed");
        check(!w.track.closed_p.empty(), "the track was not moved");
        check(apart() < 0.06, "the laps still lie apart");
        check(w.off() / size < 0.6 * before, "closing did not bring the track nearer the truth");
        check(st.loose == 0, "a room's loops are held all round");
        if (kind == 0) moved = st.moved;
        if (kind == 1) check(std::fabs(st.moved / size - moved) < 0.2 * moved, "a larger room is closed another way");
    }
}

void testCorridors() {
    std::printf("corridors, whose walls say nothing of where along them\n");
    // A ring of plain corridors, seen no further than a stretch of it, walked
    // until the corner the first lap turned at comes into view again.
    const Ray ring = building({{{0, 0, 0}, {44, 2, 2.6}}, {{42, 0, 0}, {44, 26, 2.6}}, {{0, 24, 0}, {44, 26, 2.6}},
                               {{0, 0, 0}, {2, 26, 2.6}}});
    std::vector<Vec3> path;
    std::vector<double> heading;
    route({{18, 1, 1.3}, {43, 1, 1.3}, {43, 25, 1.3}, {1, 25, 1.3}, {1, 1, 1.3}, {43, 1, 1.3}, {43, 8, 1.3}}, 0.15, path, heading);
    // Along the far side it reads long: that is where nothing holds it.
    Walk w = walkAlong(path, heading, ring, 7.0, [](int k, Mat3& dR, Vec3& dp) {
        dR = mul(dR, turnZ(2e-5));
        if (k > 350 && k < 600) dp.x *= 1.03;
    });
    double before = w.off(), before_apart = w.apart(400);
    LoopStats st = closeLoops(w.track, w.submaps, w.keys, {});
    std::printf("  ring: %zu submaps, loops %d of %d; laps apart %.3f -> %.3f m, off the truth %.3f -> %.3f m; loose %d by %.2f m\n",
                w.submaps.size(), st.closed, st.tried, before_apart, w.apart(400), before, w.off(), st.loose, st.loose_by);
    check(st.closed >= 1, "no loop of the ring was closed");
    check(w.apart(400) < 0.35 * before_apart, "the ring was not closed along its corridor");
    check(w.apart(400) < std::max(0.1, st.loose_by), "the ring is said to be held better than it is");
    check(w.off() < 0.7 * before, "closing did not bring the ring nearer the truth");

    // There and back in a corridor without an end: only across it can be held.
    const Ray endless = building({{{-200, 0, 0}, {200, 2, 2.6}}});
    path.clear();
    heading.clear();
    route({{0, 0.9, 1.3}, {36, 0.9, 1.3}, {0, 1.1, 1.3}}, 0.15, path, heading);
    const auto longer = [](int k, Mat3&, Vec3& dp) {
        if (k < 240) dp = Vec3{dp.x * 1.03, dp.y + 0.0006, dp.z};
    };
    w = walkAlong(path, heading, endless, 7.0, longer);
    st = closeLoops(w.track, w.submaps, w.keys, {});
    const Vec3 end = w.track.sweepP(path.size() - 1) - w.track.sweepP(0) - (path.back() - path[0]);
    std::printf("  endless: loops %d of %d, the end off by %.2f m along and %.3f m across; loose %d by %.2f m\n", st.closed,
                st.tried, end.x, end.y, st.loose, st.loose_by);
    check(st.closed >= 1, "the walls were not used across the corridor");
    check(std::fabs(end.y) < 0.06, "the corridor was not closed across");
    check(st.loose >= 1, "nothing says the corridor is loose along its walls");
    check(st.loose_by > 0.6 * std::fabs(end.x), "it is said to be held better than it is");

    // The same with a door every 2.5 m, half of that out: as likely one door
    // as the next, and to be taken for neither.
    std::vector<Box> doors{{{-200, 0, 0}, {200, 2, 2.6}}};
    for (int i = -20; i < 40; i++) doors.push_back({{2.5 * i, 1.9, 0}, {2.5 * i + 0.9, 2.5, 2.1}});
    w = walkAlong(path, heading, building(doors), 7.0, [](int k, Mat3&, Vec3& dp) {
        if (k < 240) dp.x *= 1.0347;
    });
    before = w.off();
    st = closeLoops(w.track, w.submaps, w.keys, {});
    std::printf("  doors: loops %d of %d, off the truth %.3f -> %.3f m; loose %d by %.2f m\n", st.closed, st.tried, before,
                w.off(), st.loose, st.loose_by);
    check(w.off() < 1.2 * before, "one door was taken for the next");
}

void testSlip() {
    std::printf("a track that slips once, on the way back\n");
    // Rooms of all sizes off a corridor. At (24, 1) it jumps by five degrees
    // and 1.6 m, which no fit tells of: each loop past it alone is refused.
    std::vector<Box> rooms{{{0, 0, 0}, {60, 2, 2.6}}};
    const double at[] = {1.0, 6.5, 13.0, 17.5, 25.0, 31.5, 41.0, 45.5, 53.0}, wide[] = {2.5, 4.0, 1.5, 3.0, 4.5, 2.0, 3.0, 5.0, 2.5};
    for (int i = 0; i < 9; i++)
        rooms.push_back({{at[i], i % 2 ? 1.9 : -1.5 - 0.3 * i, 0}, {at[i] + wide[i], i % 2 ? 3.5 + 0.25 * i : 0.1, 2.6}});
    std::vector<Vec3> path;
    std::vector<double> heading;
    route({{1, 0.9, 1.3}, {58, 0.9, 1.3}, {1, 1.1, 1.3}}, 0.15, path, heading);
    int turned = 0;
    for (int k = (int)path.size() - 1; k > 0 && !turned; k--)
        if (path[(size_t)k].x > 24) turned = k;
    Walk w = walkAlong(path, heading, building(rooms), 7.0, [&](int k, Mat3& dR, Vec3& dp) {
        if (k != turned) return;
        dR = mul(dR, turnZ(0.087));
        dp = dp + Vec3{1.5, 0.6, 0};
    });
    const auto end_off = [&] { return (w.track.sweepP(path.size() - 1) - w.track.sweepP(0) - (path.back() - path[0])).norm(); };
    const double before = w.off(), end = end_off();
    LoopStats st = closeLoops(w.track, w.submaps, w.keys, {});
    std::printf("  slip: %zu submaps, loops %d of %d; off the truth %.3f -> %.3f m, at the end %.3f -> %.3f m\n", w.submaps.size(),
                st.closed, st.tried, before, w.off(), end, end_off());
    check(end > 1.5 && end_off() < 0.15, "the slip was not taken out");
    check(w.off() < 0.5 * before, "taking the slip out bent the rest");

    // Two halves alike, and only passed once each: nothing to close, whatever agrees.
    std::vector<Box> twins{{{0, 0, 0}, {80, 2, 2.6}}};
    for (int half = 0; half < 2; half++)
        for (int i = 0; i < 6; i++)
            twins.push_back({{40.0 * half + at[i], i % 2 ? 1.9 : -1.5 - 0.3 * i, 0},
                             {40.0 * half + at[i] + wide[i], i % 2 ? 3.5 + 0.25 * i : 0.1, 2.6}});
    path.clear();
    heading.clear();
    route({{1, 0.9, 1.3}, {79, 0.9, 1.3}}, 0.15, path, heading);
    w = walkAlong(path, heading, building(twins), 7.0, [](int, Mat3&, Vec3& dp) { dp.x *= 1.004; });
    const double alone = w.off();
    st = closeLoops(w.track, w.submaps, w.keys, {});
    std::printf("  twins: loops %d of %d; off the truth %.3f -> %.3f m\n", st.closed, st.tried, alone, w.off());
    check(w.off() < 1.2 * alone, "one half was taken for the other");
}

void testLevel() {
    std::printf("a track that leans more and more\n");
    // Round the room for two minutes; the accelerometer feels which way is down.
    Walk w;
    std::vector<ImuSample> imu;
    const double turn = 2 * 3.14159265358979 / 30.0;
    const auto place = [&](double t) { return Vec3{4.5 * std::cos(turn * t), 3.0 * std::sin(turn * t), 1.3}; };
    const auto pull = [&](double t) { return Vec3{-4.5 * std::cos(turn * t), -3.0 * std::sin(turn * t), 0} * (turn * turn); };
    const auto facing = [&](double t) { return turnZ(turn * t + 1.5707963); };
    std::mt19937 rng(4);
    std::normal_distribution<double> noise(0.0, 1.0);
    for (double t = 0; t < 120.0; t += 0.005)
        imu.push_back({t, Vec3{0, 0, turn}, mul(transpose(facing(t)), pull(t) + Vec3{0, 0, kG}) +
                                                Vec3{noise(rng), noise(rng), noise(rng)} * 0.05});
    std::vector<Vec3> path;
    std::vector<double> heading;
    for (int k = 0; k < 1200; k++) {
        path.push_back(place(0.1 * k + 0.1));
        heading.push_back(turn * (0.1 * k + 0.1) + 1.5707963);
    }
    const Vec3 lean{0.03, 0.012, 0};   // radians by the end
    w = walkAlong(path, heading, castRoom, 100.0, [&](int k, Mat3& dR, Vec3&) {
        const Mat3 R = w.truth_R.empty() ? turnZ(heading[(size_t)k]) : w.truth_R.back();
        dR = mul(dR, so3Exp(mul(transpose(R), lean * (1.0 / 1200))));
    });
    for (size_t k = 0; k < w.track.sweeps.size(); k++) {
        SweepState& s = w.track.sweeps[k];
        const Mat3 D = mul(s.R, transpose(w.truth_R[k]));
        for (double t : {s.t0, s.t1}) {
            MotionSample m;
            m.t = t;
            m.R = mul(D, facing(t));
            m.p = s.p + mul(D, place(t) - path[k]);
            m.v = mul(D, Vec3{-4.5 * std::sin(turn * t), 3.0 * std::cos(turn * t), 0} * turn);
            m.w = {0, 0, turn};
            m.a = mul(D, pull(t));
            w.track.motion.push_back(m);
        }
        s.motion = (uint32_t)(2 * k);
        s.motions = 2;
        s.p_imu = {0, 0, 0};
    }
    const Vec3 down = pullOver(w.track, imu, Vec3{0, 0, -9.0});
    const std::vector<Tilt> tilts = leanOver(w.track, w.submaps, imu, down.norm());
    const auto worst = [&] {
        double most = 0;
        for (size_t k = 0; k < path.size(); k++) most = std::max(most, std::acos(std::min(1.0, w.track.sweepR(k)[8])));
        return most * 57.29578;
    };
    const double before = worst(), before_off = w.off();
    const double taken = levelTrack(w.track, w.submaps, tilts) * 57.29578;
    std::printf("  gravity %.3f m/s^2; leaning %.2f -> %.2f deg, %.2f taken out; off the truth %.3f -> %.3f m\n", down.norm(),
                before, worst(), taken, before_off, w.off());
    check(std::fabs(down.norm() - kG) < 0.05, "gravity is not what it was");
    check(tilts.size() == w.submaps.size() + 1, "not every submap was levelled");
    check(worst() < 0.25 * before, "the track still leans");
    check(w.off() < 0.5 * before_off, "levelling did not bring the track nearer the truth");
}

void testGraph() {
    std::printf("the sparse solver against the dense one\n");
    std::mt19937 rng(3);
    std::normal_distribution<double> g(0.0, 1.0);
    const int n = 14, d = n * 6;
    std::vector<std::pair<int, int>> pairs;
    for (int i = 0; i + 1 < n; i++) pairs.push_back({i, i + 1});
    for (int i = 5; i < n; i += 2) pairs.push_back({i, i - 5});
    BlockCholesky<6> sparse(n, pairs);
    std::vector<double> dense((size_t)d * d, 0.0), inverse((size_t)d * d);
    const auto put = [&](int a, int b, const double* M) {
        sparse.add(a, b, M);
        for (int r = 0; r < 6; r++)
            for (int c = 0; c < 6; c++) {
                dense[(size_t)((a * 6 + r) * d + b * 6 + c)] += M[r * 6 + c];
                if (a != b) dense[(size_t)((b * 6 + c) * d + a * 6 + r)] += M[r * 6 + c];
            }
    };
    for (const auto& [a, b] : pairs) {
        // Of a term both blocks share, J'J.
        double J[2][36], M[36];
        for (auto& block : J)
            for (double& v : block) v = g(rng);
        for (int u = 0; u < 2; u++)
            for (int v = u; v < 2; v++) {
                for (int r = 0; r < 6; r++)
                    for (int c = 0; c < 6; c++) {
                        M[r * 6 + c] = 0;
                        for (int k = 0; k < 6; k++) M[r * 6 + c] += J[u][k * 6 + r] * J[v][k * 6 + c];
                    }
                put(u ? b : a, v ? b : a, M);
            }
    }
    double eye[36] = {0};
    for (int i = 0; i < 6; i++) eye[i * 7] = 0.3;
    for (int i = 0; i < n; i++) put(i, i, eye);
    std::vector<double> x((size_t)d), rhs((size_t)d);
    for (double& v : rhs) v = g(rng);
    x = rhs;
    check(sparse.factor(), "the matrix was not factored");
    sparse.solve(x, 1);
    double left = 0, apart = 0;
    for (int r = 0; r < d; r++) {
        double sum = -rhs[(size_t)r];
        for (int c = 0; c < d; c++) sum += dense[(size_t)(r * d + c)] * x[(size_t)c];
        left = std::max(left, std::fabs(sum));
    }
    check(spdInverse(d, dense.data(), inverse.data()), "the dense solver failed");
    const std::vector<double> blocks = sparse.inverseDiagonal();
    for (int i = 0; i < n; i++)
        for (int r = 0; r < 6; r++)
            for (int c = 0; c < 6; c++)
                apart = std::max(apart, std::fabs(blocks[(size_t)(i * 36 + r * 6 + c)] -
                                                  inverse[(size_t)((i * 6 + r) * d + i * 6 + c)]));
    std::printf("  left over %.1e, its inverse %.1e apart\n", left, apart);
    check(left < 1e-9 && apart < 1e-9, "the sparse solver differs");
}

// Points on the scene's surfaces, about `n` of them.
std::vector<Vec3> surfacePoints(int n, unsigned seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    std::vector<Vec3> out;
    while ((int)out.size() < n) {
        // From places all over the room, so every face is seen.
        const Vec3 o{-7.5 + 15.0 * u(rng), -5.0 + 10.0 * u(rng), 0.3 + 3.4 * u(rng)};
        if (offSurface(o) < 0.05) continue;
        bool inside = false;
        for (const Box& b : kPillars)
            inside = inside || (o.x > b.lo.x && o.x < b.hi.x && o.y > b.lo.y && o.y < b.hi.y && o.z < b.hi.z);
        if (inside) continue;
        for (int i = 0; i < 40; i++) {
            const Vec3 d = unitDirection(rng);
            out.push_back(o + d * cast(o, d));
        }
    }
    return out;
}

void testShape() {
    std::printf("a model placed by its shape\n");
    const std::vector<Vec3> cloud = surfacePoints(200000, 5);
    // The model: other points of the same surfaces, in a frame and a unit of its own.
    const double scale = 14.6;
    const Mat3 R = turnZ(2.1);
    const Vec3 t{3.5, -1.2, 0.4};
    std::mt19937 rng(9);
    std::normal_distribution<double> noise(0.0, 0.005);
    std::vector<Vec3> model;
    for (const Vec3& x : surfacePoints(40000, 6))
        model.push_back(mul(transpose(R), x + Vec3{noise(rng), noise(rng), noise(rng)} - t) * (1.0 / scale));
    ShapeOptions opt;
    opt.scale_lo = 0.8 * scale;
    opt.scale_hi = 1.25 * scale;
    int searched = 0, settled = 0;
    double done = 0;
    bool forward = true;
    opt.watch = [&](const ShapeStep& s) {
        (s.settling ? settled : searched)++;
        forward = forward && s.done >= done && s.done <= 1.0;
        done = s.done;
    };
    const ShapeFit fit = fitShape(model, cloud, opt);
    double sse = 0;
    for (const Vec3& m : model) {
        const Vec3 e = transformPoint(fit.T, m) - (mul(R, m * scale) + t);
        sse += e.dot(e);
    }
    const double rms = std::sqrt(sse / model.size());
    std::printf("  ok %d, scale %.3f (true %.3f), off by %.3f m rms, %d hypotheses\n", (int)fit.ok, fit.T.scale, scale, rms,
                fit.hypotheses);
    for (const ShapePlacement& q : fit.tried)
        std::printf("    score %.1f, on the surface %.0f%%\n", q.score, 100 * q.on_surface);
    check(fit.ok, "the model was not placed");
    check(rms < 0.05, "the model is placed " + std::to_string(rms) + " m off");
    std::printf("  told of %d placements searched, %d steps settling, up to %.2f\n", searched, settled, done);
    check(searched > 0 && settled > 0 && forward && done > 0.9, "the search was not told step by step");
    opt.watch = nullptr;
    const ShapeFit alone = fitShape(model, cloud, opt);
    check(alone.T.R == fit.T.R && alone.T.scale == fit.T.scale, "watching the search changed it");

    // A cloud of another place takes no model.
    std::uniform_real_distribution<double> u(-1.0, 1.0);
    std::vector<Vec3> elsewhere;
    for (int i = 0; i < 40000; i++) elsewhere.push_back({0.5 * u(rng), 0.3 * u(rng), 0.1 * u(rng)});
    const ShapeFit none = fitShape(elsewhere, cloud, opt);
    check(!none.ok, "a model of another place was placed");
}

void testTrackFile() {
    std::printf("a camera track posed by the LiDAR, written and read\n");
    slam::Trajectory tr;
    tr.fps = 10;
    tr.ranged = true;
    tr.lenses.resize(2);
    tr.lenses[1].R = so3Exp(Vec3{0.1, -0.2, 0.3});
    tr.lenses[1].t = {0.12, 0.0, -0.03};
    tr.lens_folders = {"", "right"};
    slam::TrackedChunk chunk;
    chunk.first = 0;
    chunk.last = 4;
    chunk.metric = chunk.upright = true;
    chunk.scale_sigma = 0.005;
    chunk.scale_lo = chunk.scale_hi = 1.0;
    chunk.gravity = 9.81;
    tr.chunks.push_back(chunk);
    for (int i = 0; i < 5; i++) {
        slam::TrackedFrame f;
        f.index = 3 * i;
        f.t = 0.3 * i;
        f.chunk = 0;
        f.status = slam::FrameStatus::Tracked;
        f.R = so3Exp(Vec3{0.02 * i, 0.1, -0.05 * i});
        f.c = {0.4 * i, -0.1 * i, 1.5};
        f.depth = 3.5f;
        f.near_depth = 1.25f;
        f.tracked = 900;
        f.path = 0.41 * i;
        tr.frames.push_back(f);
    }
    const std::string path = (std::filesystem::temp_directory_path() / "spirula_lidar_test.track").string();
    slam::Trajectory back;
    std::string error;
    const bool ok = slam::writeTrajectory(path, tr) && slam::readTrajectory(path, back, error);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    check(ok, "the track file was not written and read back: " + error);
    if (!ok) return;
    check(back.ranged, "the file lost that a LiDAR posed the track");
    check(back.lens_folders == tr.lens_folders, "the file lost the lenses' folders");
    check(back.frames.size() == 5 && back.chunks.size() == 1 && back.chunks[0].metric && back.chunks[0].upright,
          "the file lost frames or the chunk's unit");
    check(slam::lensPrefix(back, "left/", 1) != slam::lensPrefix(back, "left/", 0), "both lenses read from one folder");
    double moved = 0, turned = 0;
    for (size_t i = 0; i < back.frames.size() && i < tr.frames.size(); i++) {
        moved = std::max(moved, (back.frames[i].c - tr.frames[i].c).norm());
        turned = std::max(turned, so3Log(mul(transpose(back.frames[i].R), tr.frames[i].R)).norm());
    }
    check(moved < 1e-6 && turned < 1e-6, "poses changed through the file");
    check(back.lenses.size() == 2 && (back.lenses[1].t - tr.lenses[1].t).norm() < 1e-6, "the second lens moved through the file");
}

void testTrackingLoss() {
    for (const int first_lost : {1, 16}) {
        SweepSource source = [=](const SweepSink& sink, std::string&) {
            for (int k = 0; k < 20; k++) {
                Sweep sweep;
                sweep.t0 = k * 0.1;
                sweep.span = 0.09;
                for (int i = 0; i < 30; i++)
                    for (int j = 0; j < 30; j++)
                        sweep.points.push_back({k < first_lost ? 2.0f : 22.0f,
                                                (i - 15) * 0.2f, (j - 15) * 0.2f, 1.0f, 0.0f});
                if (!sink(sweep)) return false;
            }
            return true;
        };
        SlamResult result;
        std::string error;
        const bool ok = runLidarSlam(source, {}, 2.0, {}, {}, result, error);
        if (first_lost == 1) {
            check(!ok && !error.empty() && result.xyz.empty(), "a run cannot succeed on its seed sweep");
        } else {
            check(ok && result.stats.tracked == first_lost && !result.xyz.empty(),
                  "a short tracking loss preserves the supported map");
            for (size_t i = 0; i < result.xyz.size(); i += 3)
                if (result.xyz[i] > 10.0f) {
                    check(false, "the final cloud contains an untracked return");
                    break;
                }
        }
    }
}

int run(int, char**) {
    testNeighbours();
    const Recording rec = record(30.0, 3000);
    testFollow(rec);
    testTrackingLoss();
    testMount(rec);
    testMovingStart();
    testRig();
    testRay();
    testEye();
    testGraph();
    testLoops();
    testCorridors();
    testSlip();
    testLevel();
    testShape();
    testTrackFile();
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails;
}

}  // namespace

int main(int argc, char** argv) { return sfmTestMain(argc, argv, run); }
