#include "app/DepthPng.h"

#include "core/PngWrite.h"

#include <algorithm>
#include <cstdio>

namespace app {

namespace {

bool save(const std::string& path, const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) return false;
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    if (std::fclose(f) != 0) ok = false;
    if (!ok) std::remove(path.c_str());
    return ok;
}

}  // namespace

bool save_depth_png16(const std::string& path, const uint16_t* data, int width,
                      int height) {
    return save(path, png::encode(data, width, height, 1, 16));
}

bool save_scan_maps(const std::string& depth_path, const std::string& normal_path,
                    const std::vector<float>& depth, const std::vector<uint8_t>& normal, int width,
                    int height) {
    // 16 bits of millimetres end at 65.5 m; further is left as no data rather
    // than clamped onto a wall at that range.
    std::vector<uint16_t> mm(depth.size(), 0);
    for (size_t j = 0; j < depth.size(); j++) {
        const double v = depth[j] * 1000.0;
        if (v > 0 && v <= 65535.0) mm[j] = (uint16_t)std::max(1, (int)(v + 0.5));
    }
    return save(depth_path, png::encode(mm.data(), width, height, 1, 16, 1, png::Filter::Sub)) &&
           save(normal_path, png::encode(normal.data(), width, height, 3, 8, 1, png::Filter::Sub));
}

}  // namespace app
