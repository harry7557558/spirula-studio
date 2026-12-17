#pragma once
// A capture's sensors as a text file of their own, for sources whose pictures
// and samples arrive apart -- a ROS bag's camera topic and its IMU. One line a
// sample, keyed by its first word, times in seconds from the first frame:
//
//   spirula-sensors 1
//   camera /cam0/image_raw      fps 20      f 0.05 (a frame, in stem order)
//   g t x y z (rad/s)   a t x y z (m/s^2)   q t w x y z   p t unix lat lon alt
//   o t x y z (an odometry's position in metres, in q's world)
//   attitude 1 (q maps sensor into world; -1 the reverse)   up 0 0 1 (in that world)
//   lens -1 opencv W H fx fy cx cy k1 k2 k3 k4 k5 p1 p2 d1 d2 d3
//
// telemetry_read() and video_lenses() take one as they take a video.

#include "sfm/core/Telemetry.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sfm {

constexpr const char* kSensorLogExt = ".sensors";

bool sensor_log_detect(const uint8_t* head, size_t n);

bool sensor_log_read(const char* text, size_t n, Telemetry& out,
                     std::vector<LensCalibration>* lenses, std::string& error);

std::string sensor_log_text(const Telemetry& t, const std::vector<LensCalibration>& lenses);

}  // namespace sfm
