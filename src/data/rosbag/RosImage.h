#pragma once

// A camera message as 8-bit RGB: JPEG or PNG in a CompressedImage, or a raw
// Image in the encodings cameras publish (mono, RGB/BGR with or without
// alpha, 16-bit, Bayer, packed YUV 4:2:2). Video codecs and depth are not
// pictures here and decode as false with a reason.

#include "data/rosbag/RosMessages.h"

#include <cstdint>
#include <string>
#include <vector>

namespace spirula::rosbag {

struct Rgb8 {
    int width = 0, height = 0;
    std::vector<uint8_t> rgb;   // width * height * 3
};

// How a 16-bit picture becomes 8 bits: the bits it really uses, settled on a
// topic's first frame so later frames keep its exposure.
struct Depth16 {
    int shift = -1;   // right shift to 8 bits; -1 = measure on the next frame
};

// Whether an Image encoding is a picture this reads (not depth, not float).
bool picture_encoding(const std::string& encoding);
// "jpeg", "png", "h264", "h265", "av1" or "" from a CompressedImage's bytes.
std::string sniff_codec(const uint8_t* data, size_t n);

bool decode_rgb8(const ImageMsg& m, Rgb8& out, Depth16& depth16, std::string& error);
bool decode_rgb8(const CompressedImageMsg& m, Rgb8& out, std::string& error);

// Either type, by the connection's. `depth16` may be null for a compressed one.
bool decode_rgb8(const Connection& c, const uint8_t* data, size_t n, Rgb8& out,
                 Depth16* depth16, std::string& error, Header* header = nullptr);

}  // namespace spirula::rosbag
