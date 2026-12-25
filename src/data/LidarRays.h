#pragma once

#include "config/TrainConfig.h"
#include "core/MappedFile.h"
#include "data/LasLayout.h"

#include <array>
#include <vector>

namespace spirula {

struct LidarWeightSchedule {
    explicit LidarWeightSchedule(const TrainConfig& cfg);
    float weight(int step) const;  // zero-based global training step

    int fixed_steps, decay_steps;
    float fixed, start, minimum;
};

class LidarRays {
public:
    LidarRays(const TrainConfig& cfg, const std::array<double, 3>& center);
    const std::vector<float>& sample(int step);
    double pose_time() const { return pose_time_; }
    double gps_time() const { return gps_time_; }
    const LidarWeightSchedule schedule;
    size_t frames() const { return frames_.size(); }

private:
    struct Span { uint64_t first, end; };  // cumulative end in the valid returns of this frame
    struct Frame {
        double time, xyz[3], stamp = 0;
        bool seen = false;
        std::vector<Span> spans;
    };
    double delta(const Frame& f, const uint8_t* p, double* d) const;
    MappedFile file_;
    cloud::LasLayout layout_;
    std::array<double, 3> center_;
    double pose_time_ = 0, gps_time_ = 0;
    float scale_;
    int seed_, rays_;
    std::vector<Frame> frames_;
    std::vector<float> batch_;
    std::vector<uint64_t> offsets_;
    std::vector<uint8_t> selected_;
};

}  // namespace spirula
