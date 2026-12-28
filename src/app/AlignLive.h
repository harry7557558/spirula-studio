#pragma once

// AlignLive -- reconstructions and scans as the LiDAR alignment places them
// (app/LidarDataset.h), step by step, for a panel that draws it. The aligning
// thread appends; nothing added changes again, so a viewer shares it.

#include "sfm/core/Pose.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace app {

// What is moved as one: the scans of one frame, or a reconstruction.
struct AlignBody {
    bool scan = false;
    std::string name;             // the scan's file; "" for a model
    int index = 0;                // the model's number, as the log has it; scans past the first
    double origin[3] = {0, 0, 0}; // what `xyz` and `cameras` are offsets from, in its own frame
    std::vector<float> xyz;       // a sample of its points
    std::vector<uint8_t> rgb;     // a scan's; empty for a model
    std::vector<float> cameras;   // a model's camera centres
};

enum class AlignStage : uint8_t {
    Search,     // the best placement by shape at one of the scales swept
    Settle,     // one of the best few brought onto the surface
    Anchors,    // by the images whose pose in the scan is known
    Surface,    // one step of the fit to the scan's surface
    Reverted,   // that fit drifted off the anchors: back where they put it
    Kept,       // where it already was
    Dropped,    // it fits nowhere
};

struct AlignStep {
    AlignStage stage = AlignStage::Kept;
    int moved = 0;                // the body this step places
    int measured = 0;             // the body `gap` is of
    sfm::Sim3 pose;               // `moved`'s own frame -> the first scan's
    int attempt = 0, attempts = 0;   // which of the placements tried, from 1
    int iteration = 0;            // of that settling, or of the surface fit
    std::vector<uint8_t> gap;     // align_gap_code, per point of `measured`'s sample
    float median = 0;             // of those distances, metres
};

// A distance to the scan in a byte: 1 mm to 10 m in even ratios.
inline constexpr double kAlignGapLo = 1e-3, kAlignGapHi = 10.0;
uint8_t align_gap_code(double metres);
double align_gap_metres(uint8_t code);

class AlignLive {
public:
    // What a viewer keeps between looks, starting from a default one.
    struct View {
        std::vector<std::shared_ptr<const AlignBody>> bodies;
        std::vector<std::shared_ptr<const AlignStep>> steps;
        bool done = false;
        uint64_t serial = 0;      // moves with every write
        uint64_t generation = 0;  // ... and this one when it starts over
    };

    // ---- the aligning thread ----
    void reset();
    int add(AlignBody body);      // its index
    void add(AlignStep step);
    void finish();

    // ---- a viewer ----
    // False when nothing changed since `v` was last brought up to date.
    bool read(View& v) const;

private:
    mutable std::mutex mu_;
    View now_;
};

// The steps under a dataset, for a finished one opened again. `signature`
// ties them to the alignment they are of: another's are not read.
inline constexpr const char* kAlignSteps = "lidar/alignment.steps";
bool write_align_steps(const std::string& path, const std::string& signature, const AlignLive& live);
bool read_align_steps(const std::string& path, const std::string& signature, AlignLive& out);

}  // namespace app
