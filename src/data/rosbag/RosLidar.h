#pragma once

// A LiDAR topic's messages as sweeps of timed points: Livox CustomMsg (either
// driver) and sensor_msgs/PointCloud2 with whatever fields its driver wrote.
// A point's time is its own where the message carries one, else its share of
// the turn by azimuth. docs/notes/lidar-slam.md.

#include "data/rosbag/RosMessages.h"

#include <cstdint>
#include <string>
#include <vector>

namespace spirula::rosbag {

struct LidarPoint {
    float x = 0, y = 0, z = 0;   // metres, the sensor's frame
    float intensity = 0;         // as the sensor states it
    float t = 0;                 // seconds after the sweep's first point
    uint8_t line = 0;            // laser ring or Livox line; 0 where not stated
    uint8_t tag = 0;             // Livox return tag; 0 elsewhere
};

struct LidarSweep {
    Header header;
    std::vector<LidarPoint> points;   // finite and off the origin
    uint32_t declared = 0;            // points in the message
    double lead = 0;                  // seconds from the header stamp to the first point
    double span = 0;                  // seconds from the first point to the last
    bool timed = false;               // the points carry their own times
};

// What a PointCloud2 topic's fields turned out to be, settled on its first
// messages and then held: a time unit read anew each sweep would flip.
struct LidarLayout {
    bool settled = false;
    std::string fields;          // "x y z intensity ring time", for a report
    double time_unit = 0;        // seconds per unit of the time field; 0 none
    bool time_absolute = false;  // the field is a clock reading, not an offset
    int spans = 0;               // sweeps the unit was judged on
};

// Whether `type` is a point cloud this reads (not a 2D LaserScan).
bool lidar_type(const std::string& type);

// `period_s` is the topic's sweep period, for clouds that state no times.
bool decode_lidar(const Connection& c, const uint8_t* data, size_t n, double period_s,
                  LidarLayout& layout, LidarSweep& out);

// The header and point count alone.
bool decode_lidar_head(const Connection& c, const uint8_t* data, size_t n, Header& h,
                       uint32_t& points);

}  // namespace spirula::rosbag
