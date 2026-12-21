// The sensor gauge on a synthetic capture: a walking trajectory with a
// known IMU-to-lens rotation, IMU noise, biases, a GPS log, a clock offset
// and a random model gauge, recovered to a fraction of a degree and a
// percent. Prints FAIL lines and returns the count.
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "sfm/core/Model.h"
#include "sfm/core/SensorTimeline.h"
#include "sfm/core/Telemetry.h"
#include "sfm/map/Orient.h"
#include "sfm/map/SensorGauge.h"
#include "sfm/tests/SyntheticTelemetry.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;
using namespace synth_telemetry;

static int fails = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("  FAIL: %s\n", what.c_str());
        fails++;
    }
}

static double angleDeg(const Mat3& A, const Mat3& B) {
    const Mat3 D = mul(transpose(A), B);
    const double tr = std::max(-1.0, std::min(1.0, (D[0] + D[4] + D[8] - 1.0) * 0.5));
    return std::acos(tr) * 180.0 / M_PI;
}
static double angleDeg(const Vec3& a, const Vec3& b) {
    const double d = std::max(-1.0, std::min(1.0, a.dot(b) / (a.norm() * b.norm())));
    return std::acos(d) * 180.0 / M_PI;
}

static void printGroups(const SensorGaugeResult& r) {
    for (const TimeOffsetFit& t : r.time_offsets)
        std::printf("   offset: found=%d %.1f ms gain=%.2f pairs=%d\n", t.found, 1000 * t.offset, t.gain, t.pairs);
    for (const SensorGroupReport& g : r.groups)
        std::printf("   group %s: frames=%d triples=%d inl=%d s=%.4f sig=%.3f g=%.2f ang=%.1f "
                    "flipped=%d calib ok=%d reason=%d rms=%.2f gap=%.1f rot=%d grav=%d sig_rot=%.2f "
                    "sig_grav=%.2f | up ok=%d votes=%d spread=%.2f outliers=%d\n",
                    g.name.c_str(), g.frames, g.triples, g.triple_inliers, g.scale, g.scale_sigma,
                    g.g_norm, g.g_angle_deg, g.flipped, g.fit.ok, (int)g.fit.reason, g.fit.rms, g.fit.gap,
                    g.fit.rot_pairs, g.fit.grav_pairs, g.fit.sig_rot_deg, g.fit.sig_grav_deg, r.up.ok,
                    r.up.votes, r.up.spread_deg, r.up.outliers);
}

struct RunResult {
    SensorGaugeResult r;
    Sim3 M;
    Mat3 R_ci;
    double up_err_deg = 0, scale_err = 0, calib_err_deg = 0;
};

static RunResult runScenario(const Scenario& sc, SensorMode mode = SensorMode::Auto,
                             bool gps = true) {
    RunResult out;
    out.R_ci = angleAxisToRotation(Vec3{0.3, -1.2, 0.7});
    Telemetry t = synthesize(sc, out.R_ci);
    const TelemetryCheck c = telemetry_check(t);
    SensorTimeline tl;
    std::string err;
    check(tl.init(t, c, err), "timeline init: " + err);
    Sim3 M;
    M.scale = 0.37;
    M.R = angleAxisToRotation(Vec3{1.1, 0.4, -0.9});
    M.t = {2.0, -1.0, 0.5};
    out.M = M;
    Reconstruction rec = synthesizeModel(sc, M);
    SensorCapture cap;
    cap.prefix = "";
    cap.fps = 24;
    cap.timeline = &tl;
    SensorGaugeOptions opt;
    opt.mode = mode;
    opt.gps = gps;
    out.r = fitSensorGauge(rec, {cap}, opt);
    const SensorGaugeResult& r = out.r;
    // The recovered T must take model up to +Z and model units to metres.
    const Vec3 up_model = mul(transpose(M.R), Vec3{0, 0, 1});
    out.up_err_deg = angleDeg(mul(r.T.R, up_model), Vec3{0, 0, 1});
    out.scale_err = r.T.scale / M.scale - 1.0;
    if (!r.groups.empty()) {
        const Mat3 Dm = sc.mirrored ? Mat3{-1, 0, 0, 0, 1, 0, 0, 0, 1} : mat3Identity();
        out.calib_err_deg = angleDeg(mul(r.groups[0].fit.R_ci, Dm), out.R_ci);
    }
    return out;
}

int cmdSensorGaugeTest(int, char**) {
    // ---- T1: IMU + GPS, the ordinary case -----------------------------------
    {
        Scenario sc;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T1 imu+gps: applied=%d metric=%d up=%.3f deg scale_err=%.4f calib=%.3f deg "
                    "s_imu=%.4f(%.2f%%) s_gps=%.4f(%.2f%%) offset=%.1f ms lm=%d\n",
                    r.applied, r.metric, rr.up_err_deg, rr.scale_err, rr.calib_err_deg,
                    r.scale_imu, 100 * r.scale_imu_sigma, r.scale_gps, 100 * r.scale_gps_sigma,
                    1000 * r.time_offsets[0].offset, r.lm_iterations);
        printGroups(r);
        check(r.applied && r.metric, "T1 applied metric");
        check(r.up_from_imu && rr.up_err_deg < 0.5, "T1 up within 0.5 deg");
        check(std::fabs(rr.scale_err) < 0.01, "T1 scale within 1%");
        check(rr.calib_err_deg < 1.0, "T1 extrinsic within 1 deg");
        check(r.scale_from_imu && r.scale_from_gps, "T1 both scale sources");
        check(!r.groups[0].fit.mirrored, "T1 right-handed");
        check(std::fabs(r.time_offsets[0].offset) < 0.005, "T1 no spurious clock offset");
    }
    // ---- T2: IMU only, indoor -------------------------------------------------
    {
        Scenario sc;
        sc.gps = false;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T2 imu only: up=%.3f deg scale_err=%.4f sigma=%.2f%% g=%.2f m/s^2 %.2f deg\n",
                    rr.up_err_deg, rr.scale_err, 100 * r.scale_imu_sigma, r.groups[0].g_norm,
                    r.groups[0].g_angle_deg);
        check(r.applied && r.metric && r.scale_from_imu && !r.scale_from_gps, "T2 metric from IMU");
        check(std::fabs(rr.scale_err) < 0.02, "T2 scale within 2%");
        check(std::fabs(r.groups[0].g_norm - 9.81) < 0.3, "T2 gravity norm");
    }
    // ---- T3: stale GPS, mirrored IMU axes, a clock offset ----------------------
    {
        Scenario sc;
        sc.stale_gps = true;
        sc.mirrored = true;
        sc.clock_offset = 0.037;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T3 stale gps, mirrored, offset: up=%.3f scale_err=%.4f calib=%.3f mirrored=%d "
                    "sign=%.0f offset=%.1f ms gps_ok=%d\n",
                    rr.up_err_deg, rr.scale_err, rr.calib_err_deg, r.groups[0].fit.mirrored,
                    r.groups[0].fit.gyro_sign, 1000 * r.time_offsets[0].offset, r.gps.ok);
        check(r.applied && r.metric && r.scale_from_imu, "T3 metric from IMU");
        check(!r.scale_from_gps && r.gps_frames == 0, "T3 stale GPS refused");
        check(r.groups[0].fit.mirrored, "T3 mirror detected");
        check(rr.calib_err_deg < 1.0, "T3 extrinsic within 1 deg");
        check(std::fabs(r.time_offsets[0].offset - 0.037) < 0.004, "T3 clock offset recovered");
        check(std::fabs(rr.scale_err) < 0.02, "T3 scale within 2%");
    }
    // ---- T4: a camera that turns on the spot: up, no scale --------------------
    {
        Scenario sc;
        sc.motion = 0;
        sc.gps = false;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T4 pan only: applied=%d metric=%d up=%.3f deg imu_sigma=%.1f%% fail=%d\n",
                    r.applied, r.metric, rr.up_err_deg, 100 * r.scale_imu_sigma, (int)r.fail);
        printGroups(r);
        check(r.applied && !r.metric, "T4 upright, not metric");
        check(rr.up_err_deg < 1.0, "T4 up within 1 deg without translation");
        check(r.no_scale == SensorNoScale::ImuWeak, "T4 scale refused as weak");
    }
    // ---- T4b: a camera that never moves at all: nothing to say --------------
    {
        Scenario sc;
        sc.motion = 0;
        sc.turning = 0;
        sc.gps = false;
        RunResult rr = runScenario(sc);
        std::printf("T4b static: applied=%d fail=%d calib=%d\n", rr.r.applied, (int)rr.r.fail,
                    (int)rr.r.groups[0].fit.reason);
        printGroups(rr.r);
        check(!rr.r.applied, "T4b declined");
    }
    // ---- T5: up only mode ------------------------------------------------------
    {
        Scenario sc;
        RunResult rr = runScenario(sc, SensorMode::Up, false);
        check(rr.r.applied && !rr.r.metric && rr.up_err_deg < 0.5, "T5 up-only mode");
        check(rr.r.no_scale == SensorNoScale::NotAsked, "T5 scale not asked");
    }
    {
        Scenario sc;
        RunResult rr = runScenario(sc, SensorMode::Up);
        std::printf("T5b up + GPS: up %.3f deg, scale err %.4f\n", rr.up_err_deg, rr.scale_err);
        check(rr.r.applied && rr.r.metric && rr.r.scale_from_gps && !rr.r.scale_from_imu &&
                  rr.r.up_from_imu && rr.up_err_deg < 0.5,
              "T5b IMU up, GPS scale");
    }
    {
        Scenario sc;
        RunResult rr = runScenario(sc, SensorMode::Auto, false);
        check(rr.r.applied && rr.r.metric && rr.r.scale_from_imu && !rr.r.scale_from_gps &&
                  !rr.r.place_from_gps,
              "T5c GPS off");
    }
    // ---- T6: GPS only (no IMU streams) ----------------------------------------
    {
        Scenario sc;
        RunResult rr;
        Telemetry t = synthesize(sc, mat3Identity());
        t.gyro.clear();
        t.accel.clear();
        const TelemetryCheck c = telemetry_check(t);
        SensorTimeline tl;
        std::string err;
        check(tl.init(t, c, err), "T6 timeline init: " + err);
        Sim3 M;
        M.scale = 2.2;
        M.R = angleAxisToRotation(Vec3{0.0, 0.0, 0.7});
        Reconstruction rec = synthesizeModel(sc, M);
        SensorCapture cap;
        cap.fps = 24;
        cap.timeline = &tl;
        SensorGaugeOptions opt;
        const SensorGaugeResult r = fitSensorGauge(rec, {cap}, opt);
        std::printf("T6 gps only: applied=%d metric=%d scale=%.4f (true %.4f) frames=%d inl=%d\n",
                    r.applied, r.metric, r.T.scale, M.scale, r.gps_frames, r.gps.inliers);
        check(r.applied && r.metric && r.scale_from_gps && !r.up_from_imu, "T6 metric from GPS");
        check(std::fabs(r.T.scale / M.scale - 1.0) < 0.03, "T6 scale within 3%");
    }
    // ---- T7: a fused attitude and one accelerometer reading per frame ---------
    {
        Scenario sc;
        sc.gps = false;
        sc.attitude_only = true;
        sc.accel_rate = 30;
        sc.accel_noise = 0.06;   // what the DJI's own stream measures at 30 Hz
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T7 attitude, 30 Hz accel: up=%.3f deg scale_err=%.4f sigma=%.2f%% "
                    "triples=%d g=%.2f m/s^2 %.2f deg\n",
                    rr.up_err_deg, rr.scale_err, 100 * r.scale_imu_sigma, r.groups[0].triples,
                    r.groups[0].g_norm, r.groups[0].g_angle_deg);
        printGroups(r);
        check(r.applied && r.metric && r.scale_from_imu, "T7 metric with no gyro");
        check(std::fabs(rr.scale_err) < 0.03, "T7 scale within 3%");
        check(rr.up_err_deg < 1.0, "T7 up within 1 deg");
        check(rr.calib_err_deg < 1.0, "T7 extrinsic within 1 deg");
        check(std::fabs(r.groups[0].g_norm - 9.81) < 0.3, "T7 gravity norm");
    }
    // ---- T8: the Avata 360 -- an attitude into a z-down world, no accelerometer
    {
        Scenario sc;
        sc.attitude_only = true;
        sc.no_accel = true;
        sc.z_down_world = true;
        sc.declare_up = true;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T8 attitude, no accel: applied=%d metric=%d up=%.3f deg calib=%.3f deg sign=%.0f "
                    "scale_err=%.4f\n", r.applied, r.metric, rr.up_err_deg, rr.calib_err_deg,
                    r.groups[0].fit.gyro_sign, rr.scale_err);
        printGroups(r);
        check(r.groups[0].fit.ok && rr.calib_err_deg < 1.0, "T8 extrinsic within 1 deg, no accelerometer");
        check(r.up_from_imu && rr.up_err_deg < 0.5, "T8 up from the declared vertical within 0.5 deg");
        check(r.applied && r.metric && r.scale_from_gps && !r.scale_from_imu, "T8 metric from GPS alone");
    }
    // ---- T8b: the same with no vertical declared ------------------------------
    {
        Scenario sc;
        sc.attitude_only = true;
        sc.no_accel = true;
        sc.z_down_world = true;
        RunResult rr = runScenario(sc);
        check(!rr.r.up_from_imu && rr.r.groups[0].fit.reason == ExtrinsicFail::NoStream,
              "T8b no vertical declared, no up");
    }
    // ---- T9: a T265 -- an odometry's attitude and positions, nothing else ----
    {
        Scenario sc;
        sc.gps = false;
        sc.attitude_only = true;
        sc.no_accel = true;
        sc.declare_up = true;
        sc.odometry = true;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T9 odometry: applied=%d metric=%d up=%.3f deg scale_err=%.4f sigma=%.2f%% "
                    "intervals=%d/%d spread=%.2f%%\n", r.applied, r.metric, rr.up_err_deg, rr.scale_err,
                    100 * r.scale_odom_sigma, r.odom_inliers, r.odom_intervals, 100 * r.odom_spread);
        check(r.applied && r.metric && r.scale_from_odom && !r.scale_from_imu, "T9 metric from odometry");
        check(std::fabs(rr.scale_err) < 0.01, "T9 scale within 1%");
        check(r.up_from_imu && rr.up_err_deg < 0.5, "T9 up from the attitude");
        check(r.scale_sigma > 0, "T9 scale uncertainty reported");
    }
    // ---- T9b: an accelerometer outranks an odometry 30% off -------------------
    {
        Scenario sc;
        sc.gps = false;
        sc.odometry = true;
        sc.odometry_scale = 1.3;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T9b imu + odometry: scale_err=%.4f odom_tried=%d\n", rr.scale_err, r.odom_tried);
        check(r.metric && r.scale_from_imu && !r.scale_from_odom && !r.odom_tried, "T9b IMU over odometry");
        check(std::fabs(rr.scale_err) < 0.02, "T9b scale within 2%");
    }
    // ---- T9c: an odometry that slips a quarter of the time -------------------
    {
        Scenario sc;
        sc.gps = false;
        sc.attitude_only = true;
        sc.no_accel = true;
        sc.declare_up = true;
        sc.odometry = true;
        sc.odometry_slip = 0.25;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T9c slipping odometry: scale_err=%.4f intervals=%d/%d\n", rr.scale_err,
                    r.odom_inliers, r.odom_intervals);
        check(r.metric && r.scale_from_odom, "T9c metric from a slipping odometry");
        check(std::fabs(rr.scale_err) < 0.02, "T9c scale within 2%");
    }
    // ---- T9d: an odometry that never moves gives up, no scale -----------------
    {
        Scenario sc;
        sc.gps = false;
        sc.motion = 0;
        sc.attitude_only = true;
        sc.no_accel = true;
        sc.declare_up = true;
        sc.odometry = true;
        RunResult rr = runScenario(sc);
        check(rr.r.applied && !rr.r.metric && rr.r.no_scale == SensorNoScale::OdomWeak,
              "T9d still odometry, no scale");
    }
    // ---- T10: frames held sideways, turning on the spot ------------------------
    // Their image up says nothing about X's sign and no scale can settle it, so
    // the IMU's handedness must: a coin toss once mirrored X and turned up over.
    for (double roll : {M_PI / 2, -M_PI / 2}) {
        Scenario sc;
        sc.motion = 0;
        sc.gps = false;
        sc.image_roll = roll;
        RunResult rr = runScenario(sc);
        const SensorGaugeResult& r = rr.r;
        std::printf("T10 sideways %+.0f deg: up=%.3f deg calib=%.3f deg mirrored=%d\n", roll * 180 / M_PI,
                    rr.up_err_deg, rr.calib_err_deg, r.groups[0].fit.mirrored);
        check(r.applied && rr.up_err_deg < 1.0, "T10 sideways: up within 1 deg");
        check(!r.groups[0].fit.mirrored && rr.calib_err_deg < 1.0, "T10 sideways: proper extrinsic within 1 deg");
    }
    std::printf("%s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, cmdSensorGaugeTest); }
