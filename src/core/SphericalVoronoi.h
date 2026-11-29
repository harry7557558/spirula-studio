#pragma once

// Host side of the spherical Voronoi skybox: its parameter layout, its
// versions, the seed the engine starts from, and an evaluation that matches
// the kernels (shaders/spherical_voronoi.slang) for exports and tests.
// Parameters are one float array: sites [K,3], log sharpness [K], colors [K,3].

#include "shaders/spherical_voronoi.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

inline constexpr int kSvMaxCells = SV_MAX_CELLS;
inline constexpr int kSvFloatsPerCell = SV_FLOATS_PER_CELL;

// Versions, by skybox format name: `sv` (0) is the paper's logit
// tau * s . d, `sv_1` (1) shifts it to tau * (s . d - 1). -1 for anything else.
inline int sv_version_of(const std::string& format) {
    return format == "sv" ? 0 : format == "sv_1" ? 1 : -1;
}
inline const char* sv_format_name(int version) { return version == 1 ? "sv_1" : "sv"; }
inline float sv_logit_shift(int version) { return version >= 1 ? 1.0f : 0.0f; }

// Sites on a Fibonacci sphere, colours zero (mid-grey after the +0.5). The
// sharpness K/8 puts neighbours at the mean spacing pi/4 apart in logit, as
// the paper's tau = 1 does at its 8 cells.
inline std::vector<float> sv_seed_params(int K) {
    std::vector<float> p((size_t)kSvFloatsPerCell * K, 0.0f);
    const double golden = 3.14159265358979323846 * (3.0 - std::sqrt(5.0));
    const float log_tau = std::log(std::max(K / 8.0f, 0.125f));
    for (int k = 0; k < K; k++) {
        const double y = 1.0 - 2.0 * (k + 0.5) / K, r = std::sqrt(std::max(0.0, 1.0 - y * y));
        p[3 * (size_t)k] = (float)(r * std::cos(golden * k));
        p[3 * (size_t)k + 1] = (float)y;
        p[3 * (size_t)k + 2] = (float)(r * std::sin(golden * k));
        p[3 * (size_t)K + k] = log_tau;
    }
    return p;
}

// Per cell (tau * s_hat, tau) and its colour, prepared once for many
// directions; the logit is site . d - shift * tau.
struct SvHostCells {
    int K = 0;
    float shift = 0.0f;
    std::vector<float> site, tau, color;  // [K,3], [K], [K,3]
};

inline SvHostCells sv_host_cells(int K, const float* params, int version) {
    SvHostCells c;
    c.K = K;
    c.shift = sv_logit_shift(version);
    c.site.resize(3 * (size_t)K);
    c.tau.resize((size_t)K);
    c.color.assign(params + 4 * (size_t)K, params + 7 * (size_t)K);
    for (int k = 0; k < K; k++) {
        const float* s = params + 3 * (size_t)k;
        const float n2 = std::max(s[0] * s[0] + s[1] * s[1] + s[2] * s[2], 1e-30f);
        c.tau[k] = std::exp(std::min(params[3 * (size_t)K + k], SV_MAX_LOG_TAU));
        for (int i = 0; i < 3; i++) c.site[3 * (size_t)k + i] = s[i] * c.tau[k] / std::sqrt(n2);
    }
    return c;
}

// The softmax colour along `n` unit directions close together (a tile),
// before the +0.5 offset and clamp. As in the kernels, cells that cannot come
// within SV_CULL_LOGIT of the best anywhere in the tile are skipped.
inline void sv_host_eval_tile(const SvHostCells& c, int n, const float* dirs, float* rgb,
                              std::vector<int>& cand) {
    float axis[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < n; i++)
        for (int a = 0; a < 3; a++) axis[a] += dirs[3 * i + a];
    const float len = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    float cos_a = -1.0f;
    if (len > 0.0f) {
        cos_a = 1.0f;
        for (int a = 0; a < 3; a++) axis[a] /= len;
        for (int i = 0; i < n; i++)
            cos_a = std::min(cos_a, axis[0] * dirs[3 * i] + axis[1] * dirs[3 * i + 1] +
                                        axis[2] * dirs[3 * i + 2]);
        cos_a = std::max(cos_a, -1.0f);
    }
    const float sin_a = std::sqrt(std::max(1.0f - cos_a * cos_a, 0.0f));
    // Per cell (lower, upper) bound of its logit over the cone.
    auto bounds = [&](int k, float& lo, float& hi) {
        const float* s = &c.site[3 * (size_t)k];
        const float tau = c.tau[k];
        const float cb = tau > 0.0f ? std::clamp((s[0] * axis[0] + s[1] * axis[1] + s[2] * axis[2]) / tau,
                                                 -1.0f, 1.0f) : 1.0f;
        const float sb = std::sqrt(std::max(1.0f - cb * cb, 0.0f));
        hi = tau * ((cb >= cos_a ? 1.0f : cb * cos_a + sb * sin_a) - c.shift);
        lo = tau * ((cb <= -cos_a ? -1.0f : cb * cos_a - sb * sin_a) - c.shift);
    };
    float floor_logit = -INFINITY;
    for (int k = 0; k < c.K; k++) {
        float lo, hi;
        bounds(k, lo, hi);
        floor_logit = std::max(floor_logit, lo);
    }
    cand.clear();
    for (int k = 0; k < c.K; k++) {
        float lo, hi;
        bounds(k, lo, hi);
        if (hi >= floor_logit - SV_CULL_LOGIT) cand.push_back(k);
    }
    for (int i = 0; i < n; i++) {
        const float* d = dirs + 3 * i;
        float m = -INFINITY;
        for (int k : cand) {
            const float* s = &c.site[3 * (size_t)k];
            m = std::max(m, s[0] * d[0] + s[1] * d[1] + s[2] * d[2] - c.shift * c.tau[k]);
        }
        float z = 0.0f, acc[3] = {0.0f, 0.0f, 0.0f};
        for (int k : cand) {
            const float* s = &c.site[3 * (size_t)k];
            const float e = std::exp(s[0] * d[0] + s[1] * d[1] + s[2] * d[2] - c.shift * c.tau[k] - m);
            z += e;
            for (int a = 0; a < 3; a++) acc[a] += e * c.color[3 * (size_t)k + a];
        }
        for (int a = 0; a < 3; a++) rgb[3 * i + a] = acc[a] / z;
    }
}
