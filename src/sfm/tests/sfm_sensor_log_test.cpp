// sfm_sensor_log_test -- core/SensorLog.h: a capture's sensors written as text
// and read back by telemetry_read() and video_lenses(), which is how a ROS
// bag's camera topic reaches the reconstruction and the camera tracker.

#include "sfm/core/SensorLog.h"
#include "sfm/core/Telemetry.h"
#include "sfm/tests/TestMain.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

bool close_to(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

int run(int, char**) {
    sfm::Telemetry t;
    t.camera = "/cam0/image_raw";
    t.video_fps = 20.0;
    t.video_duration = 2.0;
    t.video_unix_start = 1700000000.25;
    for (int i = 0; i < 40; i++) t.frame_times.push_back(i * 0.05 + (i == 7 ? 0.004 : 0.0));
    for (int i = 0; i < 400; i++) {
        const double s = i * 0.005;
        t.gyro.push_back({s, 0.1 * std::sin(s), -0.2, 1e-7});
        t.accel.push_back({s, 0.0, -9.81, 0.25});
    }
    t.orientation.push_back({0.5, 0.7071068, 0.0, 0.7071068, 0.0});
    sfm::TelemetryGps g;
    g.t = 1.0;
    g.unix_time = 1700000001.25;
    g.lat = 56.3398;
    g.lon = -2.7967;
    g.alt = 31.5;
    g.has_alt = true;
    g.fix = true;
    t.gps.push_back(g);
    t.notes.push_back("IMU /imu0");
    sfm::LensCalibration l;
    l.track = -1;
    l.form = sfm::LensForm::OpenCV;
    l.width = 752;
    l.height = 480;
    l.fx = 458.654;
    l.fy = 457.296;
    l.cx = 367.715;
    l.cy = 248.875;
    l.k[0] = -0.28340811;
    l.k[1] = 0.07395907;
    l.p1 = 0.00019359;
    l.p2 = 1.76187114e-05;

    const std::string text = sfm::sensor_log_text(t, {l});
    check(sfm::sensor_log_detect((const uint8_t*)text.data(), text.size()), "written text is detected");
    const char mp4[] = "\0\0\0\x18" "ftypmp42";
    check(!sfm::sensor_log_detect((const uint8_t*)mp4, sizeof mp4 - 1), "an mp4 is not a sensor log");

    const fs::path path = fs::temp_directory_path() / "spirula_sensor_log_test.sensors";
    std::ofstream(path, std::ios::binary) << text;
    sfm::Telemetry back;
    std::string err;
    check(sfm::telemetry_read(path.string(), back, err), "telemetry_read takes the file" + (err.empty() ? "" : ": " + err));
    check(back.carrier == sfm::TelemetryCarrier::SensorLog, "carrier is the sensor log");
    check(back.camera == t.camera && close_to(back.video_fps, 20.0, 1e-6) &&
              close_to(back.video_unix_start, t.video_unix_start, 1e-6),
          "camera, fps and start time");
    check(back.frame_times.size() == 40 && close_to(back.frame_times[7], 0.354, 1e-9), "frame times by stem");
    check(back.gyro.size() == 400 && close_to(back.gyro[123].x, 0.1 * std::sin(123 * 0.005), 1e-6) &&
              close_to(back.gyro[5].z, 1e-7, 1e-12),
          "gyro samples");
    check(back.accel.size() == 400 && close_to(back.accel[9].y, -9.81, 1e-6), "accelerometer samples");
    check(back.orientation.size() == 1 && close_to(back.orientation[0].y, 0.7071068, 1e-6), "attitude");
    check(back.gps.size() == 1 && close_to(back.gps[0].lat, 56.3398, 1e-9) && back.gps[0].has_alt &&
              close_to(back.gps[0].unix_time, g.unix_time, 1e-6),
          "GNSS fix");
    const std::vector<sfm::LensCalibration> lenses = sfm::video_lenses(path.string());
    check(lenses.size() == 1 && lenses[0].track == -1 && lenses[0].form == sfm::LensForm::OpenCV &&
              lenses[0].width == 752 && close_to(lenses[0].k[0], l.k[0], 1e-9) && close_to(lenses[0].p2, l.p2, 1e-12),
          "lens back through video_lenses");

    // An attitude with no accelerometer states its sense and its world's up.
    check(back.attitude_sense == 0 && back.attitude_world_up[2] == 0, "no sense said, none read");
    sfm::Telemetry odo;
    odo.carrier = sfm::TelemetryCarrier::SensorLog;
    odo.video_fps = 30;
    odo.frame_times = {0.0, 1.0 / 30};
    odo.orientation = {{0.0, 1, 0, 0, 0}, {0.01, 0.9999, 0.01, 0, 0}};
    odo.attitude_sense = 1;
    odo.attitude_world_up[2] = 1;
    odo.position = {{0.0, 1.5, -2.25, 1234567.1234}, {0.01, 1.5, -2.0, 1234567.5}};
    const std::string odo_text = sfm::sensor_log_text(odo, {});
    sfm::Telemetry odo_back;
    check(sfm::sensor_log_read(odo_text.data(), odo_text.size(), odo_back, nullptr, err) &&
              odo_back.attitude_sense == 1 && odo_back.attitude_world_up[0] == 0 &&
              odo_back.attitude_world_up[2] == 1 && odo_back.orientation.size() == 2,
          "attitude sense and world up");
    check(odo_back.position.size() == 2 && odo_back.position[1].y == -2.0 &&
              close_to(odo_back.position[0].z, 1234567.1234, 1e-3),
          "odometry positions");
    const sfm::TelemetryCheck oc = sfm::telemetry_check(odo_back);
    check(oc.attitude_is_sensor_to_world && oc.imu_usable, "a stated sense and up need no accelerometer");

    // A line it does not know is skipped; a broken number is an error.
    sfm::Telemetry odd;
    const std::string extra = text + "z 1 2 3\n";
    check(sfm::sensor_log_read(extra.data(), extra.size(), odd, nullptr, err) && odd.gyro.size() == 400,
          "an unknown key is skipped");
    const std::string bad = "spirula-sensors 1\nfps 20\ng 0.1 x 0 0\n";
    check(!sfm::sensor_log_read(bad.data(), bad.size(), odd, nullptr, err) && !err.empty(),
          "a malformed sample is refused");
    std::error_code ec;
    fs::remove(path, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) { return sfmTestMain(argc, argv, run); }
