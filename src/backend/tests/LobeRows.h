#pragma once

// Colour rows with spherical-beta lobes for the dump-compare parity tools:
// an SH-only row's bands, then lobes from their own stream (so the SH-only
// configs keep their inputs), in sb_parity's ranges: n = 4 exp(beta) > 1,
// and axes over the whole sphere.

#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>

namespace lobe_rows {

// rows [n, k_sh + 2 * lobes, 3] from sh [n, k_sh, 3].
inline std::vector<float> append(const std::vector<float>& sh, int64_t n,
                                 int k_sh, int lobes, uint32_t seed) {
    std::mt19937 rng(seed);
    auto uf = [&](float lo, float hi) {
        return lo + (hi - lo) * (float)(rng() & 0xffffff) / 16777215.0f;
    };
    const int k = k_sh + 2 * lobes;
    std::vector<float> rows((size_t)(n * k * 3));
    for (int64_t i = 0; i < n; i++) {
        std::copy(sh.begin() + i * k_sh * 3, sh.begin() + (i + 1) * k_sh * 3,
                  rows.begin() + i * k * 3);
        float* lobe = &rows[(size_t)((i * k + k_sh) * 3)];
        for (int l = 0; l < lobes; l++, lobe += 6) {
            for (int c = 0; c < 3; c++) lobe[c] = uf(-0.6f, 0.8f);
            lobe[3] = uf(0.f, 3.1416f);
            lobe[4] = uf(-3.1416f, 6.2832f);
            lobe[5] = uf(-0.6f, 1.5f);
        }
    }
    return rows;
}

// Value-codec cells and per-block (min, max) bounds for rows of any width:
// random codes, so no host rounding enters the reference.
struct Codec {
    std::vector<uint8_t> q8;
    std::vector<uint16_t> q16;
    std::vector<float> bounds;  // [nb, 2]
};

inline Codec random_codec(int64_t cells, int64_t cells_per_bound, uint32_t seed) {
    std::mt19937 rng(seed);
    auto uf = [&](float lo, float hi) {
        return lo + (hi - lo) * (float)(rng() & 0xffffff) / 16777215.0f;
    };
    Codec c;
    c.q8.resize((size_t)cells);
    c.q16.resize((size_t)cells);
    for (auto& v : c.q8) v = (uint8_t)(rng() & 0xff);
    for (auto& v : c.q16) v = (uint16_t)(rng() & 0xffff);
    const int64_t nb = (cells + cells_per_bound - 1) / cells_per_bound;
    c.bounds.resize((size_t)(2 * nb));
    for (int64_t b = 0; b < nb; b++) {
        c.bounds[2 * b] = uf(-0.5f, 0.1f);
        c.bounds[2 * b + 1] = c.bounds[2 * b] + uf(0.05f, 0.8f);
    }
    return c;
}

}  // namespace lobe_rows
