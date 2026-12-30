#pragma once

// app/ScanDepth.h's render_depth_normal on the inference layer's device: the
// scan's points stay there, and a view sends only which of them to draw and
// brings back its maps. One object per scan; it holds the device buffers until
// it is destroyed, which must come before nn::shutdown().

#include "app/ScanDepth.h"
#include "nn/vk/Memory.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace scandepth {

class ScanDepthGpu {
public:
    ScanDepthGpu() = default;
    ~ScanDepthGpu();
    ScanDepthGpu(const ScanDepthGpu&) = delete;
    ScanDepthGpu& operator=(const ScanDepthGpu&) = delete;

    // Uploads the scan for maps of up to `max_pixels`; "" when it holds, else
    // why the device cannot: none, a software one, or too little free memory.
    std::string open(const app::ScanCloud& cloud, size_t max_pixels);
    std::string device_name() const;

    // `cells` and `pose` are app::visible_cells()'. Depth in metres and
    // normals as RGB8, 127.5 + 127.5 n, 0 where there is none. False when the
    // device failed, which turns this object off for good. Any thread.
    bool render(const app::MapCamera& cam, double reach, const app::MapPose& pose,
                const std::vector<app::CellDraw>& cells, bool ray_depth,
                std::vector<float>& depth, std::vector<uint8_t>& normal);

private:
    void draw(const app::MapCamera& cam, double reach, const app::MapPose& pose,
              const std::vector<uint32_t>& chunks, bool ray_depth);
    void release();

    std::mutex _mu;
    bool _ready = false;
    size_t _max_pixels = 0;
    nn::vk::DevicePtr _xyz = 0, _maps = 0, _chunks = 0;
    uint64_t _chunk_cap = 0;
    app::MapCamera _lens;        // whose rays are in _maps
    bool _have_rays = false;
};

}  // namespace scandepth
