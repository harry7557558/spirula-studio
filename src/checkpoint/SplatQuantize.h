#pragma once

// The two quantizers SOG needs: a 256-entry codebook for scalar columns, a
// port of splat-transform's quantize-1d-core.ts, and a weighted k-means
// palette for SH vectors, two-level so it fits on the CPU (docs/notes/splat-formats.md).

#include <cstdint>
#include <functional>
#include <vector>

namespace spirula::codec {

struct Codebook {
    std::vector<float> centroids;  // 256, ascending
    std::vector<uint8_t> labels;   // one per input value, columns back to back
};

// `columns` arrays of `rows` values share one codebook. `alpha` flattens the
// density weight, `gamma` favours large values (exp(gamma * value)).
Codebook quantize_1d(const std::vector<const float*>& columns, int64_t rows, float alpha = 0.5f,
                     float gamma = 0.0f);

struct Palette {
    std::vector<float> centroids;  // [count, dims]
    std::vector<uint32_t> labels;  // [rows]
    int64_t count = 0;
};

// Weighted k-means of `rows` points of `dims` floats into at most `size`
// entries. Deterministic. Returns early, incomplete, once `cancelled` says so.
Palette kmeans_palette(const float* points, int64_t rows, int dims, const float* weights, int64_t size,
                       int iterations, const std::function<bool()>& cancelled = {});

// splat-transform's SH palette weights: opacity times area^(1/4), mean one.
std::vector<float> sh_palette_weights(const float* opacity_linear, const float* log_scales, int64_t rows);

// Weighted RMS SH error in 8-bit colour levels, as splat-transform reports it.
double sh_color_error(const float* points, const float* decoded, int64_t rows, int dims, const float* weights);

}  // namespace spirula::codec
