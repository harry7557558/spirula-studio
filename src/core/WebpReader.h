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

}  // namespace spirula
