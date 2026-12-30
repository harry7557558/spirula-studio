#pragma once
// Exact Euclidean distance transform and signed offsets on binary masks.

#include "core/Parallel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>

namespace edt {

// Felzenszwalb-Huttenlocher 1D lower-envelope squared-Euclidean DT:
// d[q] = min over i of f[i] + (q-i)^2, over the i whose f[i] is finite.
// v / z are scratch of length n / n+1.
inline void dt_1d_squared(const float* f, float* d, int n,
                          int* v, double* z)
{
    const float  INF_F = std::numeric_limits<float>::infinity();
    const double INF_D = std::numeric_limits<double>::infinity();
    int first = 0;
    while (first < n && !std::isfinite(f[first])) ++first;
    if (first >= n) {
        for (int q = 0; q < n; ++q) d[q] = INF_F;
        return;
    }
    int k = 0;
    v[0] = first;
    z[0] = -INF_D;
    z[1] = +INF_D;
    for (int q = first + 1; q < n; ++q) {
        if (!std::isfinite(f[q])) continue;   // NaN too: it makes s NaN below
        double s;
        for (;;) {
            int vk = v[k];
            // Intersections in double though f is float: at 4K the operands
            // reach ~3e7 and the subtraction cancels, which is where a float
            // envelope would start picking the wrong parabola.
            double aq = (double)f[q]  + (double)q  * (double)q;
            double av = (double)f[vk] + (double)vk * (double)vk;
            s = (aq - av) / (2.0 * (double)(q - vk));
            if (k == 0 || s > z[k]) break;    // k == 0: never index v below 0
            --k;
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k+1] = +INF_D;
    }
    const int kmax = k;
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (k < kmax && z[k+1] < (double)q) ++k;
        double dq = (double)(q - v[k]);
        d[q] = (float)(dq * dq + (double)f[v[k]]);
    }
}

// One row of the 2D DT, straight off the mask bytes. Along a single row the
// Euclidean distance is just |dx| to the nearest source, so two linear sweeps
// give the same answer as the parabola envelope for half the time.
inline void dt_row_squared(const uint8_t* m, int w, uint8_t src_value, float* d)
{
    const float INF_F = std::numeric_limits<float>::infinity();
    int last = -1;
    for (int x = 0; x < w; ++x) {
        if (m[x] == src_value) last = x;
        d[x] = (last < 0) ? INF_F : (float)(x - last);
    }
    int next = -1;
    for (int x = w - 1; x >= 0; --x) {
        if (m[x] == src_value) next = x;
        const float back = (next < 0) ? INF_F : (float)(next - x);
        const float best = d[x] < back ? d[x] : back;
        d[x] = best * best;                   // INF squared stays INF
    }
}

// Columns are transformed a block at a time rather than one at a time: 16
// floats is one cache line, and the naive per-column walk strides the whole
// image twice per column, which measured 64% of the transform at 3840^2.
inline constexpr int kColBlock = 16;

inline size_t column_scratch_bytes(int h, int w) {
    return (size_t)h * (2 * std::min(kColBlock, w) * sizeof(float) +
                        sizeof(int) + sizeof(double)) + sizeof(double);
}

// Squared distance to the nearest pixel equal to src_value, or infinity.
inline void squared_distance_to(const uint8_t* mask, int h, int w,
                                uint8_t src_value, float* d2_out, unsigned threads = 1)
{
    if (h <= 0 || w <= 0) return;
    constexpr int64_t min_pixels = 128 * 1024;
    spirula::parallel_for(h, [&](int64_t lo, int64_t hi) {
        for (int64_t y = lo; y < hi; ++y)
            dt_row_squared(mask + (size_t)y * w, w, src_value, d2_out + (size_t)y * w);
    }, threads, 1 + (min_pixels - 1) / w);

    // Column blocks overwrite disjoint parts of the completed row pass.
    const int blocks = 1 + (w - 1) / kColBlock;
    spirula::parallel_for(blocks, [&](int64_t lo, int64_t hi) {
        const size_t scratch = (size_t)std::min(kColBlock, w) * h;
        std::unique_ptr<float[]> cols(new float[scratch]), cols_out(new float[scratch]);
        std::unique_ptr<int[]> v_buf(new int[h]);
        std::unique_ptr<double[]> z_buf(new double[(size_t)h + 1]);
        for (int64_t block = lo; block < hi; ++block) {
            const int x0 = (int)(block * kColBlock);
            const int nc = std::min(kColBlock, w - x0);
            for (int y = 0; y < h; ++y) {
                const float* src = d2_out + (size_t)y * w + x0;
                for (int c = 0; c < nc; ++c) cols[(size_t)c * h + y] = src[c];
            }
            for (int c = 0; c < nc; ++c)
                dt_1d_squared(cols.get() + (size_t)c * h, cols_out.get() + (size_t)c * h,
                              h, v_buf.get(), z_buf.get());
            for (int y = 0; y < h; ++y) {
                float* dst = d2_out + (size_t)y * w + x0;
                for (int c = 0; c < nc; ++c) dst[c] = cols_out[(size_t)c * h + y];
            }
        }
    }, threads, 1 + (min_pixels - 1) / ((int64_t)kColBlock * h));
}

// Shrink (offset_px < 0) or dilate (offset_px > 0) a binary mask in place
// by abs(offset_px) Euclidean pixels. Output: 1 where signed-distance <=
// offset_px, signed-distance = (dist to foreground) - (dist to background).
inline void apply_mask_boundary_offset_in_place(uint8_t* mask, int h, int w,
                                                float offset_px, unsigned threads = 1)
{
    if (offset_px == 0.0f || h <= 0 || w <= 0 || (h == 1 && w == 1)) return;

    // The row pass overwrites every distance; avoid zero-initializing it.
    std::unique_ptr<float[]> d2(new float[(size_t)h * w]);

    // Inside pixels have zero foreground distance; outside pixels have zero
    // background distance. Only the opposite set matters for the chosen sign.
    const bool grow = offset_px > 0.0f;
    squared_distance_to(mask, h, w, grow ? 1 : 0, d2.get(), threads);

    const float* d = d2.get();
    spirula::parallel_for((int64_t)h * w, [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; ++i)
            mask[i] = grow ? (mask[i] || std::sqrt(d[i]) <= offset_px)
                           : (mask[i] && std::sqrt(d[i]) >= -offset_px);
    }, threads, 128 * 1024);
}

}  // namespace edt
