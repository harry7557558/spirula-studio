#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace spirula {

// A private chunk after the image. Writing one switches the file to the
// extended (VP8X) layout, where readers skip chunks they do not know.
struct WebpChunk {
    char tag[4];
    std::string payload;
};

// Packed RGB/RGBA, top row first. Alpha and RGB under transparent pixels are preserved.
bool encode_webp_lossless(const uint8_t* pixels, size_t size, int width, int height,
                          int channels, std::vector<uint8_t>& output,
                          const WebpChunk* extra = nullptr);

}  // namespace spirula
