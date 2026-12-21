#pragma once

// The message types a capture is made of, decoded from either serialization
// (ROS 1, or ROS 2's CDR) by their fixed layouts: images, camera calibration,
// IMU, GNSS, poses and transforms. A message too short for its type, or not
// in an encoding these read, decodes as false rather than as garbage.
//
// LiDAR (PointCloud2, Livox CustomMsg) is only recognized, not decoded yet.

#include "data/rosbag/RosBag.h"

#include <cstdint>
#include <string>
#include <vector>

namespace spirula::rosbag {

enum class Role {
    Camera,       // Image / CompressedImage of a picture
    Video,        // a codec stream (h264 in CompressedImage, CompressedVideo): not read yet
    Depth,        // a depth image: not used
    CameraInfo,
    Imu,
    Gps,
    Odometry,     // nav_msgs/Odometry
    Pose,         // PoseStamped, PoseWithCovarianceStamped, TransformStamped
    Tf,
    TfStatic,
    Lidar,        // TODO: point clouds are listed but not read
    Other,
};

const char* role_name(Role r);   // "camera", "imu", ... for files and logs

// By type and topic name; Camera may still turn out Video or Depth once a
// message is seen (refine_role).
Role classify(const Connection& c);

struct Header {
    int64_t stamp_ns = 0;   // 0 when the sender left it unset
    std::string frame_id;
};

// Any message type that starts with a std_msgs/Header.
bool has_header(const std::string& type);
bool decode_header(const Connection& c, const uint8_t* data, size_t n, Header& h);

struct ImageMsg {
    Header header;
    uint32_t width = 0, height = 0, step = 0;
    std::string encoding;
    bool big_endian = false;
    const uint8_t* data = nullptr;   // into the message
    size_t size = 0;
};
bool decode_image(const Connection& c, const uint8_t* data, size_t n, ImageMsg& out);

struct CompressedImageMsg {
    Header header;
    std::string format;
    const uint8_t* data = nullptr;
    size_t size = 0;
};
bool decode_compressed_image(const Connection& c, const uint8_t* data, size_t n,
                             CompressedImageMsg& out);

struct CameraInfoMsg {
    Header header;
    uint32_t width = 0, height = 0;
    std::string model;            // distortion_model
    std::vector<double> d;
    double k[9] = {}, r[9] = {}, p[12] = {};
    uint32_t binning_x = 0, binning_y = 0;
    uint32_t roi_x = 0, roi_y = 0, roi_w = 0, roi_h = 0;
    bool rectify = false;
};
bool decode_camera_info(const Connection& c, const uint8_t* data, size_t n, CameraInfoMsg& out);

struct ImuMsg {
    Header header;
    double q[4] = {0, 0, 0, 1};   // x y z w
    double gyro[3] = {}, accel[3] = {};
    // Element 0 of each covariance: -1 is ROS's "this field is not filled in".
    double q_cov0 = 0, gyro_cov0 = 0, accel_cov0 = 0;
};
bool decode_imu(const Connection& c, const uint8_t* data, size_t n, ImuMsg& out);

struct NavSatFixMsg {
    Header header;
    int status = -1;    // -1 no fix, 0 fix, 1 SBAS, 2 GBAS (RTK)
    double lat = 0, lon = 0, alt = 0;
    double cov[9] = {};
    int cov_type = 0;   // 0 unknown, 1 approximated, 2 diagonal known, 3 known
};
bool decode_navsatfix(const Connection& c, const uint8_t* data, size_t n, NavSatFixMsg& out);

// Odometry, PoseStamped, PoseWithCovarianceStamped and TransformStamped alike:
// a body frame placed in `header.frame_id`'s.
struct PoseMsg {
    Header header;
    std::string child;        // child_frame_id where the type has one
    double p[3] = {}, q[4] = {0, 0, 0, 1};   // q as x y z w
};
bool decode_pose(const Connection& c, const uint8_t* data, size_t n, PoseMsg& out);

// tf2_msgs/TFMessage (tf/tfMessage in old ROS 1 bags).
bool decode_tf(const Connection& c, const uint8_t* data, size_t n, std::vector<PoseMsg>& out);

}  // namespace spirula::rosbag
