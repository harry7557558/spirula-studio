#pragma once

// What SplatFormats.cpp shares with the per-format files: a decoder that holds a
// file's packed rows and unpacks any of them, and the writers' common helpers.

#include "checkpoint/SplatFormats.h"

#include <cmath>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace spirula::codec {

constexpr float kShC0 = 0.28209479177387814f;
// A decoded alpha of exactly 0 or 1 becomes this logit rather than infinity.
constexpr float kMaxLogit = 30.0f;

inline float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }
inline float logit(float a) {
    if (!(a > 0.0f)) return -kMaxLogit;
    if (a >= 1.0f) return kMaxLogit;
    return std::fmax(-kMaxLogit, std::fmin(kMaxLogit, std::log(a / (1.0f - a))));
}

// The SH sign flips of a half turn about Z: every coefficient with odd |m|.
inline bool odd_m(int coefficient) {
    int l = 1;
    while ((l + 1) * (l + 1) - 1 <= coefficient) ++l;
    const int m = coefficient - (l * l - 1) - l;
    return (m < 0 ? -m : m) % 2 == 1;
}

// (w, x, y, z) times the half turn about Z, on the left.
inline void half_turn(float* q) {
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    q[0] = -z; q[1] = -y; q[2] = x; q[3] = w;
}

class Decoder {
public:
    virtual ~Decoder() = default;
    // The file's frame: GLB's turn and an SPZ coordinate system are undone here.
    // Row `index` into dst row `at`; dst is sized for info's basis. Thread-safe.
    virtual void read_row(int64_t index, SplatCloud& dst, int64_t at, bool want_sh) const = 0;
    SplatFileInfo info;
};

std::unique_ptr<Decoder> open_compressed_ply(const std::string& path);
std::unique_ptr<Decoder> open_spz(const std::string& path);
std::unique_ptr<Decoder> open_glb(const std::string& path);
std::unique_ptr<Decoder> open_sog(const std::string& path);
std::unique_ptr<Decoder> open_usd(const std::string& path);
SplatFileInfo sog_file_info(const std::string& path);
SplatFileInfo usd_file_info(const std::string& path);
bool glb_has_gaussian_primitive(std::istream& file);
bool usd_has_gaussian_splat(const std::string& path);

void write_compressed_ply(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o);
void write_spz(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o);
void write_glb(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o);
void write_sog(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o);
void write_usd(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o);

std::vector<uint8_t> read_file(const std::string& path);
void write_file(const std::string& path, const std::vector<uint8_t>& bytes);
// Indices of the means in Morton order, as splat-transform sorts them.
std::vector<uint32_t> morton_order(const float* means, int64_t n);
void normalize_quat(const float* in, float out[4]);  // (w, x, y, z); zero -> identity
void check_cancel(const SplatWriteOptions& o);
void report(const SplatWriteOptions& o, double fraction);

}  // namespace spirula::codec
