#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace spirula {

// Lossless (VP8L) WebP to packed RGBA, top row first, RGB under zero alpha
// kept. Lossy files and animations are refused; `error` says why.
bool decode_webp_lossless(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba,
                          int& width, int& height, std::string* error = nullptr);

// The payload of the file's first `tag` chunk; false if it has none.
bool find_webp_chunk(const uint8_t* data, size_t size, const char tag[4], std::string& payload);

}  // namespace spirula
