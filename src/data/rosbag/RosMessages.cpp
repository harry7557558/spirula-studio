#include "data/rosbag/RosMessages.h"

#include "data/rosbag/RosReader.h"

#include <cstring>

namespace spirula::rosbag {

namespace {

bool ends_with(const std::string& s, const std::string& t) {
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

void pose(MsgReader& r, double* p, double* q) {
    r.f64s(p, 3);
    r.f64s(q, 4);
}

}  // namespace

const char* role_name(Role r) {
    switch (r) {
        case Role::Camera: return "camera";
        case Role::Video: return "video";
        case Role::Depth: return "depth";
        case Role::CameraInfo: return "camera_info";
        case Role::Imu: return "imu";
        case Role::Gps: return "gps";
        case Role::Odometry: return "odometry";
        case Role::Pose: return "pose";
        case Role::Tf: return "tf";
        case Role::TfStatic: return "tf_static";
        case Role::Lidar: return "lidar";
        case Role::Other: return "other";
    }
    return "other";
}

Role classify(const Connection& c) {
    const std::string& t = c.type;
    const bool depthy = c.topic.find("depth") != std::string::npos ||
                        c.topic.find("Depth") != std::string::npos;
    if (t == "sensor_msgs/msg/Image" || t == "sensor_msgs/msg/CompressedImage")
        return depthy ? Role::Depth : Role::Camera;
    if (t == "foxglove_msgs/msg/CompressedVideo") return Role::Video;
    if (t == "sensor_msgs/msg/CameraInfo") return Role::CameraInfo;
    if (t == "sensor_msgs/msg/Imu") return Role::Imu;
    if (t == "sensor_msgs/msg/NavSatFix") return Role::Gps;
    if (t == "nav_msgs/msg/Odometry") return Role::Odometry;
    if (t == "geometry_msgs/msg/PoseStamped" || t == "geometry_msgs/msg/PoseWithCovarianceStamped" ||
        t == "geometry_msgs/msg/TransformStamped")
        return Role::Pose;
    if (t == "tf2_msgs/msg/TFMessage" || t == "tf/msg/tfMessage")
        return ends_with(c.topic, "tf_static") ? Role::TfStatic : Role::Tf;
    if (t == "sensor_msgs/msg/PointCloud2" || t == "sensor_msgs/msg/LaserScan" ||
        t == "livox_ros_driver/msg/CustomMsg" || t == "livox_ros_driver2/msg/CustomMsg")
        return Role::Lidar;
    return Role::Other;
}

bool has_header(const std::string& t) {
    static const char* kTypes[] = {
        "sensor_msgs/msg/Image",       "sensor_msgs/msg/CompressedImage",
        "sensor_msgs/msg/CameraInfo",  "sensor_msgs/msg/Imu",
        "sensor_msgs/msg/NavSatFix",   "nav_msgs/msg/Odometry",
        "geometry_msgs/msg/PoseStamped", "geometry_msgs/msg/PoseWithCovarianceStamped",
        "geometry_msgs/msg/TransformStamped", "sensor_msgs/msg/PointCloud2",
        "sensor_msgs/msg/LaserScan",   "livox_ros_driver/msg/CustomMsg",
        "livox_ros_driver2/msg/CustomMsg", "foxglove_msgs/msg/CompressedVideo"};
    for (const char* k : kTypes)
        if (t == k) return true;
    return false;
}

bool decode_header(const Connection& c, const uint8_t* data, size_t n, Header& h) {
    MsgReader r(c, data, n);
    if (c.type == "foxglove_msgs/msg/CompressedVideo") {   // timestamp, frame_id, no Header
        h.stamp_ns = r.time();
        h.frame_id = r.str();
        return r.ok();
    }
    r.header(h);
    return r.ok();
}

bool decode_image(const Connection& c, const uint8_t* data, size_t n, ImageMsg& out) {
    MsgReader r(c, data, n);
    r.header(out.header);
    out.height = r.u32();
    out.width = r.u32();
    out.encoding = r.str();
    out.big_endian = r.u8() != 0;
    out.step = r.u32();
    const uint32_t len = r.u32();
    out.data = r.bytes(len);
    out.size = len;
    return r.ok() && out.data;
}

bool decode_compressed_image(const Connection& c, const uint8_t* data, size_t n,
                             CompressedImageMsg& out) {
    MsgReader r(c, data, n);
    if (c.type == "foxglove_msgs/msg/CompressedVideo") {
        out.header.stamp_ns = r.time();
        out.header.frame_id = r.str();
        const uint32_t len = r.u32();
        out.data = r.bytes(len);
        out.size = len;
        out.format = r.str();
        return r.ok() && out.data;
    }
    r.header(out.header);
    out.format = r.str();
    const uint32_t len = r.u32();
    out.data = r.bytes(len);
    out.size = len;
    return r.ok() && out.data;
}

bool decode_camera_info(const Connection& c, const uint8_t* data, size_t n, CameraInfoMsg& out) {
    MsgReader r(c, data, n);
    r.header(out.header);
    out.height = r.u32();
    out.width = r.u32();
    out.model = r.str();
    const uint32_t nd = r.u32();
    if (nd > 64) return false;
    out.d.resize(nd);
    r.f64s(out.d.data(), nd);
    r.f64s(out.k, 9);
    r.f64s(out.r, 9);
    r.f64s(out.p, 12);
    out.binning_x = r.u32();
    out.binning_y = r.u32();
    out.roi_x = r.u32();
    out.roi_y = r.u32();
    out.roi_h = r.u32();
    out.roi_w = r.u32();
    out.rectify = r.u8() != 0;
    return r.ok();
}

bool decode_imu(const Connection& c, const uint8_t* data, size_t n, ImuMsg& out) {
    MsgReader r(c, data, n);
    r.header(out.header);
    r.f64s(out.q, 4);
    out.q_cov0 = r.f64();
    r.skip_f64(8);
    r.f64s(out.gyro, 3);
    out.gyro_cov0 = r.f64();
    r.skip_f64(8);
    r.f64s(out.accel, 3);
    out.accel_cov0 = r.f64();
    r.skip_f64(8);
    return r.ok();
}

bool decode_navsatfix(const Connection& c, const uint8_t* data, size_t n, NavSatFixMsg& out) {
    MsgReader r(c, data, n);
    r.header(out.header);
    out.status = (int8_t)r.u8();
    r.u16();   // service
    out.lat = r.f64();
    out.lon = r.f64();
    out.alt = r.f64();
    r.f64s(out.cov, 9);
    out.cov_type = r.u8();
    return r.ok();
}

bool decode_pose(const Connection& c, const uint8_t* data, size_t n, PoseMsg& out) {
    MsgReader r(c, data, n);
    r.header(out.header);
    const std::string& t = c.type;
    if (t == "nav_msgs/msg/Odometry") {
        out.child = r.str();
        pose(r, out.p, out.q);
    } else if (t == "geometry_msgs/msg/PoseStamped" ||
               t == "geometry_msgs/msg/PoseWithCovarianceStamped") {
        pose(r, out.p, out.q);
    } else if (t == "geometry_msgs/msg/TransformStamped") {
        out.child = r.str();
        pose(r, out.p, out.q);
    } else {
        return false;
    }
    return r.ok();
}

bool decode_tf(const Connection& c, const uint8_t* data, size_t n, std::vector<PoseMsg>& out) {
    MsgReader r(c, data, n);
    out.clear();
    const uint32_t count = r.u32();
    if (!r.ok() || count > 100000) return false;
    for (uint32_t i = 0; i < count && r.ok(); i++) {
        PoseMsg m;
        r.header(m.header);
        m.child = r.str();
        pose(r, m.p, m.q);
        out.push_back(std::move(m));
    }
    return r.ok();
}

}  // namespace spirula::rosbag
