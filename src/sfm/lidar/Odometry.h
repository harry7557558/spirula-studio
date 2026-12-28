// LiDAR(-inertial) odometry: each sweep is un-skewed by the motion the IMU
// measured through it, thinned, and fitted to planes of the map built so far,
// in an iterated filter whose prior is the IMU's own prediction (the scheme of
// FAST-LIO2, Xu et al. 2022). Without an IMU the same filter runs on a
// constant-velocity prediction. docs/notes/lidar-slam.md.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "sfm/core/Preintegration.h"
#include "sfm/lidar/KdForest.h"
#include "sfm/lidar/Thin.h"

namespace sfm::lidar {

struct Point {
    float x = 0, y = 0, z = 0;   // the sensor's frame
    float intensity = 0;
    float t = 0;                 // seconds after the sweep's first point
};

struct Sweep {
    double t0 = 0;               // of its first point, seconds on the track's clock
    double span = 0;             // to its last
    std::vector<Point> points;
};

// The body's motion between two sweeps' ends, as integrated from the IMU.
struct MotionSample {
    double t = 0;
    Mat3 R = mat3Identity();     // the LiDAR in the world
    Vec3 p, v;
    Vec3 w, a;                   // its rate and world acceleration since the sample before
};

struct SweepState {
    double t0 = 0, t1 = 0;       // its first and last point
    Mat3 R = mat3Identity();     // the LiDAR in the world at t1, as the filter left it
    Vec3 p, v, bg, ba, g;
    Mat3 R_imu = mat3Identity(); // the IMU against the LiDAR, as estimated by then
    Vec3 p_imu;
    double lag = 0;              // seconds the IMU's clock reads ahead of the LiDAR's
    double drift = 0;            // ... and the rate that was fed forward, seconds per second
    Vec3 fix_r, fix_p;           // what the fit moved the prediction by at t1
    uint32_t motion = 0, motions = 0;   // its samples in Track::motion, t1 of the last sweep to t1
    int points = 0, matched = 0; // thinned, and of them on a plane
    int sighted = 0;             // residuals a camera riding along added to the fit
    float rms = 0;               // metres, of the matched
    float depth = 0, near_depth = 0;   // the returns' median range and lower quartile
    float scale = 0;             // metres: `depth` smoothed, what distances here are measured by
    // J'WJ of the fit a return, of the turn and the place in the LiDAR's axes
    // (its lower triangle, row by row): small along what it hardly saw.
    float info[21] = {};
    bool tracked = false;
    int submap = 0;
    double path = 0;             // metres travelled so far
    double views = 0;            // ... and in depths of view: each metre over `scale` there
};

// Where the LiDAR was at any instant of the recording.
struct Track {
    std::vector<SweepState> sweeps;
    std::vector<MotionSample> motion;
    // Each sweep's pose once loops are closed; empty until then.
    std::vector<Mat3> closed_R;
    std::vector<Vec3> closed_p;
    bool imu = false;
    bool upright = false;        // +Z is up

    double begin() const { return sweeps.empty() ? 0 : sweeps.front().t0; }
    double end() const { return sweeps.empty() ? 0 : sweeps.back().t1; }
    // The sweep whose interval holds `t`; -1 outside the track.
    int sweepAt(double t) const;
    // As predicted through sweep `k`, before its fit: what un-skews it.
    void predicted(int k, double t, Mat3& R, Vec3& p) const;
    // As it ended up: the fit's correction spread over the sweep, loops closed.
    bool poseAt(double t, Mat3& R, Vec3& p) const;
    Mat3 sweepR(size_t k) const { return closed_R.empty() ? sweeps[k].R : closed_R[k]; }
    Vec3 sweepP(size_t k) const { return closed_p.empty() ? sweeps[k].p : closed_p[k]; }
};

struct OdometryOptions {
    // The IMU in the LiDAR's frame: its axes (v_lidar = R v_imu) and where it
    // sits. A start: the filter refines both, and the clocks' offset, from
    // how the IMU's readings and the LiDAR's motion disagree as the two turn.
    Mat3 R_imu = mat3Identity();
    Vec3 p_imu{0, 0, 0};
    double turn_sigma = 0.01, arm_sigma = 0.05;   // rad and metres, of that start
    double lag_sigma = 0.01;     // seconds, of the IMU's clock against the LiDAR's
    double lag_walk = 2e-4;      // seconds per sqrt(second): clocks drift apart
    // A lag that keeps growing is a clock running fast: its rate, read off the
    // last `drift_window` seconds of lag, is fed forward once past `drift_least`.
    double drift_window = 120.0, drift_least = 1e-4;
    double blind = 0.5;          // metres: nearer returns are the operator or the mount
    int target_points = 2500;    // a sweep is thinned to about this many
    Spacing map{0.03f, 0.25f, 1.0f};   // the map's own spacing, by range when seen
    double point_sigma = 0.03;   // metres, a return against its plane
    int iterations = 5;
    // Continuous-time IMU noise; coarse on purpose, so vibration and stamp
    // jitter are the LiDAR's to correct.
    double gyro_noise = 1e-2, accel_noise = 0.15;     // rad/s, m/s^2 per sqrt(Hz)
    double gyro_walk = 2e-4, accel_walk = 2e-3;
    // Path is measured in depths of view, a room's and a flight's alike: a new
    // submap every so many, a keyframe every such share of one or such a turn.
    double submap_views = 4.0;
    double key_views = 0.18, key_turn = 0.35;
    // A fit looks only at what was mapped within this much path behind it, and
    // a place come back to is closed by Loops.h; 0 fits to all of the map.
    double window = 0.0;
};

// A sweep kept to register places against each other (Loops.h): its thinned
// points in the LiDAR's frame at the sweep's end.
struct Keyframe {
    uint32_t sweep = 0;
    std::vector<float> xyz;      // [n, 3]
};

// The map the sweeps are fitted to: its points in the world, and each in the
// frame of the submap that first saw it, so a closed loop can move them.
struct OdometryMap {
    std::vector<float> xyz;         // [n, 3], world
    std::vector<float> local;       // [n, 3], in the submap's frame
    std::vector<uint32_t> submap;   // [n]
    KdForest forest;
    struct Submap {
        size_t first_sweep = 0, last_sweep = 0;
        Mat3 R = mat3Identity();    // its frame in the world: the LiDAR at its first sweep
        Vec3 p;
        double path = 0, views = 0;   // of the track where it opened
    };
    std::vector<Submap> submaps;
    size_t size() const { return submap.size(); }
};

// A surface of the map near `q`: the plane through its five nearest points
// within `reach`, where those lie on one. `nearest2` is the nearest's squared
// distance, -1 for none. `eligible`, when given, is indexed by submap.
bool mapPlane(const OdometryMap& map, const float q[3], float reach, const std::vector<uint8_t>* eligible,
              float n[3], float& d, float& nearest2);

// What else rides the LiDAR and sees the world (Sight.h): what it saw joins
// each sweep's fit as residuals of the same pose.
class Rider {
public:
    virtual ~Rider() = default;
    // Sweep `k` is predicted and about to be fitted.
    virtual void observe(const Track& track, int k) = 0;
    // Its residuals about the LiDAR at the sweep's end: J'WJ onto `H` (6 x 6,
    // the turn then the place) and J'Wr onto `g`. Returns how many were used.
    virtual int rows(const Mat3& R, const Vec3& p, double* H, double* g) = 0;
    // The sweep is fitted, or was not, and its points are in the map.
    virtual void settle(const Track& track, int k, const OdometryMap& map, const Spacing& spacing) = 0;
};

class Odometry {
public:
    // `imu` is time-sorted on the sweeps' clock, specific force in m/s^2; empty
    // runs without one.
    Odometry(const OdometryOptions& opt, const std::vector<ImuSample>& imu);

    // Sweeps in time order. False when the sweep held nothing to use.
    bool add(const Sweep& sweep);

    const Track& track() const { return track_; }
    Track& track() { return track_; }
    const OdometryMap& map() const { return map_; }
    OdometryMap& map() { return map_; }
    const std::vector<Keyframe>& keys() const { return keys_; }
    // Up as the filter ended with it, in the world frame.
    Vec3 up() const;
    // Must outlive the sweeps added after it.
    void setRider(Rider* rider) { rider_ = rider; }
    // The IMU against the LiDAR and the clocks' lag as the filter has them
    // now, and how sure it is of each (radians, metres, seconds).
    void mount(Mat3& R_imu, Vec3& p_imu, double& lag, double& turn_sigma, double& arm_sigma, double& lag_sigma) const;

    // The points of `sweep` in the LiDAR's frame at its last instant, by the
    // track's poses: predicted ones while it is fitted, final ones afterwards.
    static void deskew(const Sweep& sweep, const Track& track, int k, bool final_poses,
                       double blind, std::vector<float>& xyz, std::vector<float>& range,
                       std::vector<uint32_t>* source = nullptr);

private:
    static constexpr int kN = 25;
    struct State {
        double t = 0;                // on the IMU's clock
        Mat3 R = mat3Identity();
        Vec3 p, v, bg, ba, g;
        Mat3 R_imu = mat3Identity();
        Vec3 p_imu;
        double lag = 0;
        double P[kN * kN] = {};
    };
    struct Plane {
        float n[3] = {0, 0, 0}, d = 0;   // n . x + d = 0, world
        float nearest2 = -1;             // to the map, squared; < 0 none
        bool ok = false;
    };

    void initialise(double t);
    double clockDrift() const;
    void propagate(double t_end);
    void step(double dt, const Vec3& w_meas, const Vec3& a_meas);
    void imuAt(double t, Vec3& w, Vec3& a);
    void findPlanes(const std::vector<float>& pts, const std::vector<float>& range,
                    const Mat3& R, const Vec3& p, std::vector<Plane>& planes) const;
    void pushMotion(const Vec3& w, const Vec3& a);
    bool fit(const std::vector<float>& pts, const std::vector<float>& range, const Vec3& rate,
             std::vector<Plane>& planes, SweepState& out);
    void insert(const std::vector<float>& pts, const std::vector<float>& range,
                const std::vector<Plane>& planes, bool all);

    OdometryOptions opt_;
    const std::vector<ImuSample>& imu_;
    bool has_imu_ = false;
    size_t imu_at_ = 0;
    Vec3 rate_before_{0, 0, 0};   // the IMU's last reading and when, for the turn's own rate of change
    double rate_before_t_ = -1;
    State x_;
    double drift_ = 0;           // seconds of lag the clocks gain per second, as fed forward
    bool started_ = false;
    Track track_;
    OdometryMap map_;
    std::vector<uint8_t> eligible_;   // submaps a fit may use, under `window`; empty = all
    Rider* rider_ = nullptr;
    int seen_rows_ = 0;           // the rider's residuals in the last fit
    Spacing thin_{0.06f, 0.1f, 2.0f};
    KdTree scratch_;
    double gate_boost_ = 1.0;     // widens the residual gate while predictions are poor
    double path_ = 0, views_ = 0;
    float scale_ = 0;
    Vec3 path_anchor_{0, 0, 0};
    std::vector<Keyframe> keys_;
    Mat3 key_R_ = mat3Identity();   // where the last one was kept
    Vec3 key_p_{0, 0, 0};
};

}  // namespace sfm::lidar
