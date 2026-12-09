#pragma once

// Equirectangular pictures from disk, for the render page's backdrop and the
// viewport's background.

#include <cstdint>
#include <string>
#include <vector>

namespace ckpt {
enum class SkyImageFrame;
}

namespace gui::render {

// A panorama as 8-bit RGB through `transfer`'s tone curve from linear Rec.709,
// as a model's sky is made: HDR and EXR as stored, the rest decoded from sRGB.
// "" on success, else why not, for the user.
std::string load_panorama(const std::string& path, int transfer, std::vector<uint8_t>& rgb,
                          int& w, int& h, ckpt::SkyImageFrame* frame = nullptr);

// A 2x2 box down, for a panorama past what its renderer holds.
void halve(std::vector<uint8_t>& rgb, int& w, int& h);

// How a panorama's axes are turned into the scene's. Y-up to Z-up puts its top
// row on the scene's up: an ordinary panorama, or a sky Spirula saved Y-up.
enum class PanoramaAxes { YUpToZUp = 0, ZUpToYUp, Unchanged };
constexpr int kNumPanoramaAxes = 3;

PanoramaAxes detected_axes(ckpt::SkyImageFrame frame);

// Rows taking model directions into the picture's frame (x right, y up, z the
// middle column, as ckpt's equirect_dir): the model levelled so `up` (model
// axes) is +Z, then turned by `axes` and by `heading` degrees about up.
void panorama_rows(PanoramaAxes axes, const double up[3], double heading, double out[9]);

}  // namespace gui::render
