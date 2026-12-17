#pragma once

// The three codecs a bag compresses with: bzip2 and LZ4 chunks in ROS 1, LZ4
// and Zstandard chunks in MCAP, Zstandard messages in rosbag2. Each appends
// to `out`; `expected` (0 unknown) only reserves. False with `error` on a
// stream that is not the codec's or is cut short.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace spirula::rosbag {

// One or more bzip2 streams back to back, each block's CRC checked.
bool bzip2_decompress(const uint8_t* src, size_t n, std::vector<uint8_t>& out,
                      size_t expected, std::string& error);

// LZ4 frames (and the legacy frame), skippable frames passed over.
bool lz4_decompress(const uint8_t* src, size_t n, std::vector<uint8_t>& out,
                    size_t expected, std::string& error);

bool zstd_decompress(const uint8_t* src, size_t n, std::vector<uint8_t>& out,
                     size_t expected, std::string& error);

// By the name a bag gives it: "none" / "" copy, "bz2", "lz4", "zstd".
bool decompress(const std::string& codec, const uint8_t* src, size_t n,
                std::vector<uint8_t>& out, size_t expected, std::string& error);

}  // namespace spirula::rosbag
