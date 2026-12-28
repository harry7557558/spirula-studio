#pragma once

// A 16-bit grayscale PNG writer (core/PngWrite.h). The trainer reads depth as
// 16-bit (data/DataManager.cpp's decode_depth_into refuses anything else)
// because 8 is visibly banded in a log-space loss.

#include <cstdint>
#include <string>
#include <vector>

namespace app {

// `data` is w*h host-order uint16 samples, row-major. False on any write or
// compression failure, with nothing left behind.
bool save_depth_png16(const std::string& path, const uint16_t* data, int width,
                      int height);

// A laser scan's maps (app/ScanDepth.h, MapRenderer), written for speed: depth
// in metres as 16-bit millimetres, 0 where none or past 65.5 m, and RGB normals.
bool save_scan_maps(const std::string& depth_path, const std::string& normal_path,
                    const std::vector<float>& depth, const std::vector<uint8_t>& normal, int width,
                    int height);

}  // namespace app
