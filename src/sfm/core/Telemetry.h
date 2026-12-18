#pragma once
// The IMU and GPS a video file carries alongside its pictures, recognised by
// content rather than by extension: a GoPro `gpmd` track (GPMF), the Insta360
// trailer after the MP4, a DJI `djmd` track (protobuf, field numbers per
// proto; an Xtra 360 names it `xtmd`), a CAMM track, a Kandao `kvar` box, or
// a DJI drone's .SRT subtitles (core/DjiSrt.h), also read beside a video, a
// sensor log (core/SensorLog.h) a ROS bag's camera topic was given, or the
// logs an Android capture app writes beside its video (core/AndroidCapture.h).
//
// map/SensorGauge.h consumes it through core/SensorTimeline.h;
// `sfm_telemetry_test FILE` prints what a file carries. Only the sample
// tables and the telemetry bytes are read, never a picture.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sfm {

// What a camera says its pictures ARE, rather than what their shape suggests:
// a GoPro's PRJT ("EACO" on a MAX and a MAX 2 alike) and the PMOD beside it,
// kept for the telemetry dump; app/Pano360.h needs only the projection.
struct VideoProjection {
    std::string name;
    std::vector<uint32_t> mode;
};

// Every `t` is seconds from the first video frame, on the container's clock.
struct TelemetryVec {
    double t = 0;
    double x = 0, y = 0, z = 0;
};

struct TelemetryQuat {
    double t = 0;
    double w = 1, x = 0, y = 0, z = 0;
};

struct TelemetryGps {
    double t = 0;
    double unix_time = 0;      // 0 when the carrier stamps nothing absolute
    double lat = 0, lon = 0;   // degrees, WGS-84
    double alt = 0;            // metres; read only with has_alt
    bool has_alt = false;
    bool fix = false;          // the receiver itself called this a fix
    double speed = -1;         // m/s over ground; < 0 unknown
    double track = -1;         // degrees clockwise from north; < 0 unknown
    double dop = 0;            // dilution of precision; 0 unknown
    double rel_alt = 0;        // metres above take-off; read only with has_rel_alt
    bool has_rel_alt = false;
};

struct TelemetryExposure {
    double t = 0;
    double iso = -1, shutter = -1, fnum = -1, color_temp = -1;  // < 0 unknown; shutter in s, colour in K
    double ev = 0;
    bool has_ev = false;
};

enum class TelemetryCarrier {
    None, Gpmf, Insta360, DjiDvtm, Camm, Kandao, DjiSrt, SensorLog, OpenCameraSensors, VideoImuCapture, AiCapture
};
const char* telemetry_carrier_name(TelemetryCarrier c);
// The same as one lowercase word, for files a program reads: "gpmf", "dji", ...
const char* telemetry_carrier_token(TelemetryCarrier c);

struct Telemetry {
    TelemetryCarrier carrier = TelemetryCarrier::None;
    std::string camera, firmware, serial;
    VideoProjection projection;
    double video_duration = 0;   // seconds, from the movie header
    double video_fps = 0;        // first video track; 0 unknown
    double video_unix_start = 0; // 0 unknown
    double frame_readout = 0;    // rolling-shutter readout, seconds; 0 unknown
    double lens_focal = 0;       // px on a video track, where the carrier states it; 0 unknown

    // Sensor frames are the camera's own and differ per maker; `notes` says
    // what is known. GoPro axes are already permuted by ORIN into the frame
    // its GPMF spec documents.
    std::vector<TelemetryVec> gyro;         // rad/s
    std::vector<TelemetryVec> accel;        // m/s^2, gravity included
    std::vector<TelemetryVec> magnet;       // microtesla
    std::vector<TelemetryVec> gravity;      // unit vector in the sensor frame
    std::vector<TelemetryQuat> orientation; // fused attitude, as the camera wrote it
    // The order of accel-frame components the attitude acts on. GoPro's CORI
    // takes (X, Z, Y) of the ORIN frame: measured, see the note it carries.
    std::string orientation_axes = "XYZ";
    // Up in the frame the attitude maps sensor vectors into, when the carrier
    // says so; zero when it does not. Only read with no accelerometer.
    double attitude_world_up[3] = {0, 0, 0};
    // The attitude's sense where the carrier states it: +1 it maps sensor
    // vectors into the world, -1 the reverse; 0 for the accelerometer to tell.
    int attitude_sense = 0;
    std::vector<TelemetryVec> position;   // metres, in the attitude's world: an odometry's
    std::vector<TelemetryGps> gps;
    size_t gps_zero = 0;   // samples at 0, 0 -- a receiver with no fix -- dropped on read
    std::vector<TelemetryExposure> exposure;  // not sensor data: empty() ignores it
    // When each video frame was taken, where the carrier stamps frames on the
    // sensors' clock: an Insta360's runs 0.14 ms a second off its frame count.
    // Empty: frame i is at i / video_fps (telemetry_frame_time).
    std::vector<double> frame_times;
    std::vector<std::string> notes;

    bool empty() const {
        return gyro.empty() && accel.empty() && gravity.empty() &&
               orientation.empty() && gps.empty();
    }
};

// Frame `index` in the samples' seconds: the carrier's stamp where it wrote
// one, the frame rate otherwise and past the last stamp.
inline double telemetry_frame_time(const std::vector<double>& stamps, double fps, int64_t index) {
    if (stamps.empty() || index < 0) return (double)index / fps;
    if ((size_t)index < stamps.size()) return stamps[(size_t)index];
    return stamps.back() + (double)(index - (int64_t)stamps.size() + 1) / fps;
}

// False with `error` when the file is unreadable or not a container this reads;
// one carrying no telemetry reads as empty. By path, a video takes an Android
// app's logs beside it if it has no telemetry, and a <stem>.SRT if no GPS.
bool telemetry_read(const std::string& path, Telemetry& out, std::string& error);

bool telemetry_read(const uint8_t* data, size_t size, Telemetry& out, std::string& error);

// The same over random access the caller supplies: `read` fills `n` bytes at
// `off` and returns false past the end. For a file too large to hold at once
// -- the browser tool reads it back through the File API.
using TelemetryRead = std::function<bool(uint64_t off, void* dst, size_t n)>;
bool telemetry_read(uint64_t size, const TelemetryRead& read, Telemetry& out, std::string& error);

// `Telemetry::projection` alone, without reading a sensor sample: a 360 layout
// is settled per file before anything else about it is wanted, and the
// container's own boxes carry it. Empty when the file names none.
VideoProjection video_projection(const std::string& path);

// `Telemetry::camera` and `serial` alone, without reading a sensor sample:
// from an Insta360 trailer, the first djmd sample or a Kandao kfix box.
struct VideoCamera {
    std::string camera, serial;
};
VideoCamera video_camera(const std::string& path);

// The log profile a camera original was recorded in, from the maker's own
// metadata -- never the colour tags, which say BT.709 or BT.2020 on log too.
// `log`: "dji-d-log", "dji-d-log-m", "gp-log", "s-log3-cine", "v-log" or "".
struct VideoLogProfile {
    std::string log;
    std::string camera;   // DJI: the dvtm proto; GoPro: the 360 projection
};
VideoLogProfile video_log_profile(const std::string& path);

// A factory calibration's projection: DJI's theta polynomial with k1..k5, an
// Insta360 offset string's unified sphere, or a DJI photo's OpenCV pinhole with
// `den` k4..k6. LensCalibration.h evaluates all three; imu-gps-for-sfm.md §2.1.
enum class LensForm { ThetaPoly, Mei, OpenCV };

struct LensCalibration {
    int track = -1;        // the video track, i.e. the camN folder
    std::string lens;      // "master" | "slave", or the offset string's generation
    int width = 0, height = 0;
    LensForm form = LensForm::ThetaPoly;
    double fx = 0, fy = 0, cx = 0, cy = 0;
    double k[5] = {0, 0, 0, 0, 0};
    double p1 = 0, p2 = 0;
    double xi = 0;
    double mei[13] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    double den[3] = {0, 0, 0};   // OpenCV: the rational model's denominator
    bool mirror = false;   // the picture is flipped left to right about cx
    // Half the field the maker reads the picture to, radians; 0 unknown.
    double fov_limit = 0;
    // The lens on its body, when the file states it: x_rig = R x_cam + t, R
    // row-major, t in metres. The rig frame is the first lens's.
    bool has_pose = false;
    double rig_from_cam[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    double rig_from_cam_t[3] = {0, 0, 0};
    // Up in the rig frame when the body stands as its maker means it to (a
    // drone in level flight); zero where that is the first lens's picture's up.
    double rig_up[3] = {0, 0, 0};
    // Where the camera's own body hides the picture: a closed outline, x y
    // pairs in calibration pixels; empty when the file draws none.
    std::vector<double> occlusion;
};
std::vector<LensCalibration> djmd_lenses(const uint8_t* sample, size_t n);
// One Insta360 offset string's lenses, in its own calibration frame (both
// lenses side by side, `width` the whole of it) and lens order; empty for a
// string that is not one or a generation that states no lens model.
std::vector<LensCalibration> insta360_lenses(const std::string& offset);
// A QooCam's kvar LENS string: its lenses in their own square frames, the
// rig the first's; empty for a string that is not one.
std::vector<LensCalibration> kandao_lenses(const std::string& hex);
// From the first djmd sample that holds a calibration, an Insta360 trailer's
// newest offset string or a QooCam's kvar box, scaled to the tracks (or the
// halves of a proxy, an .insp photo or a stacked QooCam frame); empty for none.
std::vector<LensCalibration> video_lenses(const std::string& path);
std::vector<LensCalibration> video_lenses(const uint8_t* data, size_t size);

// Whether the readings look like a working sensor, not whether they are
// precise: units, coverage of the video, sample-rate regularity, a gravity
// norm, a GPS that moves rather than repeating one stale fix.
struct TelemetryStreamCheck {
    size_t count = 0;
    double t_first = 0, t_last = 0;
    double rate_hz = 0;        // 1 / median interval
    double max_gap = 0;        // seconds
    size_t non_monotonic = 0;
    size_t non_finite = 0;
};

struct TelemetryCheck {
    TelemetryStreamCheck gyro, accel, gravity, orientation, gps;
    double accel_norm_median = 0;  // m/s^2 after a 0.5 s average; ~9.81 when the units are right
    double accel_norm_spread = 0;  // median |raw - averaged|: vibration
    double gyro_norm_median = 0;   // rad/s
    double orientation_norm_err = 0;  // max | |q| - 1 |
    double orientation_max_step_deg = 0;
    // Gravity consistency across streams, degrees; < 0 when not computable.
    double grav_vs_accel_deg = -1;        // GRAV against the accelerometer (both sensor frame)
    double accel_in_world_spread_deg = -1;  // accel rotated by the attitude, over the capture
    bool attitude_is_sensor_to_world = false;  // the sense of the quaternion that made it constant
    double gps_fix_fraction = 0;
    double gps_frozen_fraction = 0;  // consecutive samples repeating a position bit for bit
    size_t gps_distinct = 0;         // positions that differ from the previous sample
    double gps_longest_hold = 0;     // seconds one position was repeated
    size_t gps_outliers = 0;         // fixes dropped: DOP over 10, or over 50 m/s from the last kept
    double gps_spread_m = 0;         // RMS radius of the kept fixes about their mean
    double gps_path_m = 0;           // summed distance between consecutive kept fixes
    double gps_speed_max = 0;        // reported, m/s
    bool imu_usable = false;
    bool gps_usable = false;
    std::vector<std::string> warnings;
};

TelemetryCheck telemetry_check(const Telemetry& t);

// The fixes worth positioning from: valid, with a DOP of 10 or better, and no
// jump over 50 m/s from the previous distinct position. Returns the count
// dropped by the last two gates -- one wild MAX fix passed its own DOP.
size_t telemetry_gps_filter(const Telemetry& t, std::vector<TelemetryGps>& kept);
bool gps_valid(const TelemetryGps& g);
double telemetry_haversine_m(double lat1, double lon1, double lat2, double lon2);

// The table `sfm_telemetry_test FILE` prints: a diagnostic, English only.
std::string telemetry_report(const Telemetry& t, const TelemetryCheck& c);

}  // namespace sfm
