#pragma once

// AlignRecorder -- the LiDAR alignment's placements as AlignLive takes them:
// a sample of each scan and model, and every step with how far the points it
// placed are from the scan's surface.

#include "app/AlignLive.h"
#include "app/LidarAlign.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app::lidar {

// A placement a fit is at, in the frame of the cloud it fits to.
struct AlignMove {
    AlignStage stage = AlignStage::Kept;
    sfm::Sim3 T;
    int attempt = 0, attempts = 0, iteration = 0;   // as AlignStep's
    double done = 0;                                // of the whole fit, 0 to 1
};
using AlignWatch = std::function<void(const AlignMove&)>;

class AlignRecorder {
public:
    // How many of each there are to share the points between.
    AlignRecorder(AlignLive& live, size_t scans, size_t models);

    // Each returns its body. The first scan is where every other is placed.
    int add_scan(const std::string& name, const AlignCloud& cloud);
    int add_scan(const std::string& name, const std::vector<double>& xyz, const std::vector<uint8_t>& rgb);
    int add_model(int index, const ModelGeometry& g);

    // `body` placed at `move.T` in `cloud`, which is in the first scan's frame.
    void step(int body, const AlignMove& move, const AlignCloud& cloud);
    // `moved` placed at `pose` because `measured` lies at `move.T` in `cloud`.
    void step(int moved, const sfm::Sim3& pose, int measured, const AlignMove& move, const AlignCloud& cloud);

private:
    struct Sample {
        double origin[3] = {0, 0, 0};
        std::vector<float> xyz;
    };
    int add(AlignBody body);

    AlignLive& live_;
    size_t scan_points_, model_points_;
    int scans_ = 0;
    std::vector<Sample> samples_;   // per body
    std::vector<AlignStep> latest_;   // per body moved; none yet while `measured` < 0
};

}  // namespace app::lidar
