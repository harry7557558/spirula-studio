#pragma once
// A ROS bag's part (data/rosbag/BagScan.h): which camera topics are written,
// each to its own folder, and which sensors go with them.

#include <map>
#include <string>
#include <vector>

namespace app {

struct BagSelect {
    std::vector<std::string> topics;   // empty = the scan's suggestion
    std::string imu = "auto";          // a topic, "auto" or "none"
    std::string gps = "auto";
    // The LiDAR followed into a cloud and a track (app/BagLidar.h), and the
    // IMU that rode with it: a topic, "auto" or "none".
    std::string lidar = "auto";
    std::string lidar_imu = "auto";
    std::string lidar_dir;   // their folder; "" = lidar/ beside the image folder
    bool calibration = true;           // CameraInfo into the manifest and sensor logs
    bool rig = true;                   // cameras triggered together share stems
    // The sensor logs and manifest.yaml; empty = <image_dir>/../sensors/<image_dir's name>.
    std::string sensor_dir;
    // A camera's lens model (--camera-model's spelling) by its folder or topic,
    // where one is given; the rest take what the bag says (rosbag::topic_lens_model).
    std::map<std::string, std::string> models;
    std::string model_for(const std::string& topic, const std::string& folder) const {
        auto it = models.find(folder);
        if (it == models.end()) it = models.find(topic);
        return it == models.end() ? std::string() : it->second;
    }
    bool operator==(const BagSelect& o) const {
        return topics == o.topics && imu == o.imu && gps == o.gps && lidar == o.lidar &&
               lidar_imu == o.lidar_imu && lidar_dir == o.lidar_dir && calibration == o.calibration && rig == o.rig &&
               sensor_dir == o.sensor_dir && models == o.models;
    }
    bool operator!=(const BagSelect& o) const { return !(*this == o); }
};

}  // namespace app
