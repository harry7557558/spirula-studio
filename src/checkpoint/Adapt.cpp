// Adapt.cpp -- see Adapt.h.

#include "checkpoint/Adapt.h"
#include "checkpoint/Resume.h"

#include "core/CheckpointIO.h"
#include "core/SphericalBeta.h"
#include "core/Tensor.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <map>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace ckpt {
namespace {

constexpr int64_t kBlock = 256;

// Per-splat non-SH attributes and their channel counts.
const std::map<std::string, int> kAttrCh = {
    {"means", 3}, {"quats", 4}, {"scales", 3}, {"opacities", 1},
    {"features_dc", 3},
};


// ===========================================================================
// Host-side buffer I/O
// ===========================================================================

// One .npy member, kept as raw bytes plus its numpy descr.
struct Buffer {
    std::string descr;         // "<f4", "<i4", "|u1"
    std::vector<char> bytes;

    size_t elem_size() const {
        return descr.size() >= 3 ? (size_t)(descr[2] - '0') : 1;
    }
    size_t numel() const { return bytes.size() / elem_size(); }
    const float*   f32() const { return (const float*)bytes.data(); }
    const int32_t* i32() const { return (const int32_t*)bytes.data(); }
    const uint32_t* u32() const { return (const uint32_t*)bytes.data(); }
    const uint8_t* u8()  const { return (const uint8_t*)bytes.data(); }
};

Buffer make_buffer(const char* descr, const void* src, size_t nbytes) {
    Buffer b;
    b.descr = descr;
    b.bytes.resize(nbytes);
    if (nbytes) std::memcpy(b.bytes.data(), src, nbytes);
    return b;
}

Buffer from_floats(const std::vector<float>& v) {
    return make_buffer("<f4", v.data(), v.size() * sizeof(float));
}
Buffer from_bytes(const std::vector<uint8_t>& v) {
    return make_buffer("|u1", v.data(), v.size());
}
Buffer from_u32(const std::vector<uint32_t>& v) {
    return make_buffer("<u4", v.data(), v.size() * sizeof(uint32_t));
}

std::map<std::string, Buffer> read_tar_npy(std::istream& in,
                                           const std::vector<TarMember>& members) {
    std::map<std::string, Buffer> out;
    for (const auto& m : members) {
        if (m.name.size() < 4 ||
            m.name.compare(m.name.size() - 4, 4, ".npy") != 0) continue;
        NpyInfo info = npy_locate(in, m.data_offset, m.size);
        const std::string& d = info.descr;
        if (d.size() != 3 || (d[2] != '1' && d[2] != '2' && d[2] != '4' && d[2] != '8'))
            throw std::runtime_error("checkpoint adapt: unsupported array type in " + m.name);
        Buffer b;
        b.descr = std::move(info.descr);
        b.bytes.resize((size_t)info.data_bytes);
        if (!b.bytes.empty() && !in.read(b.bytes.data(), (std::streamsize)b.bytes.size()))
            throw std::runtime_error("truncated checkpoint TAR member " + m.name);
        out.emplace(m.name.substr(0, m.name.size() - 4), std::move(b));
    }
    return out;
}

void write_npy_member(std::ostream& out, const std::string& name,
                      const Buffer& b) {
    std::string hdr = npy_header(b.descr.c_str(), b.numel());
    size_t member = hdr.size() + b.bytes.size();
    tar_header(out, name, member);
    out.write(hdr.data(), (std::streamsize)hdr.size());
    out.write(b.bytes.data(), (std::streamsize)b.bytes.size());
    tar_pad(out, member);
}


// ===========================================================================
// Block-quantized buffers, through the engine's own codecs (core/Tensor.h)
// ===========================================================================
//
// The kernels reduce each block's bounds in shared memory and then encode; on
// the host the reduction is an ordinary pass. A "block" is `bbc` CONTIGUOUS
// cells: the cell-block layout uses bbc = 256, the per-splat-block (FPBO)
// layout uses bbc = 256 * cells_per_splat.

int64_t num_blocks(int64_t n, int64_t bbc) { return n ? (n + bbc - 1) / bbc : 0; }

// state.json's counts size every read below, so each array has to back them.
void require_bytes(const std::string& name, const Buffer& b, int64_t count, int64_t item) {
    if (b.bytes.size() / (size_t)item < (size_t)count)
        throw std::runtime_error("checkpoint adapt: " + name + " is shorter than state.json says");
}

template <int BITS>
void decode_linear_t(const uint8_t* packed, const float* bounds, int64_t n,
                     int64_t bbc, std::vector<float>& out) {
    using Q = QuantizedTensor<BITS>;
    out.resize((size_t)n);
    for (int64_t i = 0; i < n; i++) {
        int64_t b = i / bbc;
        float2 mm{bounds[b * 2 + 0], bounds[b * 2 + 1]};
        out[(size_t)i] = Q::decode_v(packed, i, mm);
    }
}

template <int BITS>
void encode_linear_t(const std::vector<float>& v, int64_t bbc,
                     std::vector<uint8_t>& packed, std::vector<float>& bounds) {
    using Q = QuantizedTensor<BITS>;
    const int64_t n = (int64_t)v.size();
    const int64_t nb = num_blocks(n, bbc);
    bounds.assign((size_t)nb * 2, 0.0f);
    for (int64_t b = 0; b < nb; b++) {
        int64_t lo = b * bbc, hi = std::min(n, lo + bbc);
        float mn = v[(size_t)lo], mx = mn;
        for (int64_t i = lo + 1; i < hi; i++) {
            mn = std::min(mn, v[(size_t)i]);
            mx = std::max(mx, v[(size_t)i]);
        }
        bounds[(size_t)(b * 2 + 0)] = mn;
        bounds[(size_t)(b * 2 + 1)] = mx;
    }
    packed.assign((size_t)(n * Q::kBytesPerCell), 0);
    for (int64_t i = 0; i < n; i++) {
        int64_t b = i / bbc;
        float2 mm{bounds[(size_t)(b * 2)], bounds[(size_t)(b * 2 + 1)]};
        Q::encode_v(packed.data(), i, v[(size_t)i], mm);
    }
}

template <int BITS>
void decode_adam_t(const uint8_t* packed, const float* bounds, int64_t n,
                   int64_t bbc, std::vector<float>& g1, std::vector<float>& g2) {
    using A = QuantizedAdamState<BITS>;
    g1.resize((size_t)n);
    g2.resize((size_t)n);
    for (int64_t i = 0; i < n; i++) {
        int64_t b = i / bbc;
        float4 mm{bounds[b * 4 + 0], bounds[b * 4 + 1],
                  bounds[b * 4 + 2], bounds[b * 4 + 3]};
        float2 g = A::decode_g1g2(packed, i, mm);
        g1[(size_t)i] = g.x;
        g2[(size_t)i] = g.y;
    }
}

template <int BITS>
void encode_adam_t(const std::vector<float>& g1, const std::vector<float>& g2,
                   int64_t bbc, std::vector<uint8_t>& packed,
                   std::vector<float>& bounds) {
    using A = QuantizedAdamState<BITS>;
    const int64_t n = (int64_t)g1.size();
    // The primitives (u, log_s) are what the bounds live in, so reduce those.
    std::vector<float> u((size_t)n), s((size_t)n);
    for (int64_t i = 0; i < n; i++) {
        float2 us = A::g1g2_to_us(g1[(size_t)i], g2[(size_t)i]);
        u[(size_t)i] = us.x;
        s[(size_t)i] = us.y;
    }
    const int64_t nb = num_blocks(n, bbc);
    bounds.assign((size_t)nb * 4, 0.0f);
    for (int64_t b = 0; b < nb; b++) {
        int64_t lo = b * bbc, hi = std::min(n, lo + bbc);
        float umn = u[(size_t)lo], umx = umn, smn = s[(size_t)lo], smx = smn;
        for (int64_t i = lo + 1; i < hi; i++) {
            umn = std::min(umn, u[(size_t)i]); umx = std::max(umx, u[(size_t)i]);
            smn = std::min(smn, s[(size_t)i]); smx = std::max(smx, s[(size_t)i]);
        }
        bounds[(size_t)(b * 4 + 0)] = umn; bounds[(size_t)(b * 4 + 1)] = umx;
        bounds[(size_t)(b * 4 + 2)] = smn; bounds[(size_t)(b * 4 + 3)] = smx;
    }
    packed.assign((size_t)(n * A::kBytesPerCell), 0);
    for (int64_t i = 0; i < n; i++) {
        int64_t b = i / bbc;
        float4 mm{bounds[(size_t)(b * 4 + 0)], bounds[(size_t)(b * 4 + 1)],
                  bounds[(size_t)(b * 4 + 2)], bounds[(size_t)(b * 4 + 3)]};
        A::encode_us(packed.data(), i, u[(size_t)i], s[(size_t)i], mm);
    }
}

// Runtime bit-depth dispatch. QuantizedTensor supports 8/16, QuantizedAdamState
// 4/8/16; the checkpoint only ever writes the widths listed here.
[[noreturn]] void bad_bits(int bits) {
    throw std::runtime_error("checkpoint adapt: unsupported quantization width " +
                             std::to_string(bits));
}

void decode_linear(int bits, const uint8_t* p, const float* b, int64_t n,
                   int64_t bbc, std::vector<float>& out) {
    if (bits == 8)       decode_linear_t<8>(p, b, n, bbc, out);
    else if (bits == 16) decode_linear_t<16>(p, b, n, bbc, out);
    else                 bad_bits(bits);
}
void encode_linear(int bits, const std::vector<float>& v, int64_t bbc,
                   std::vector<uint8_t>& p, std::vector<float>& b) {
    if (bits == 8)       encode_linear_t<8>(v, bbc, p, b);
    else if (bits == 16) encode_linear_t<16>(v, bbc, p, b);
    else                 bad_bits(bits);
}
void decode_adam(int bits, const uint8_t* p, const float* b, int64_t n,
                 int64_t bbc, std::vector<float>& g1, std::vector<float>& g2) {
    if (bits == 8)       decode_adam_t<8>(p, b, n, bbc, g1, g2);
    else if (bits == 16) decode_adam_t<16>(p, b, n, bbc, g1, g2);
    else if (bits == 4)  decode_adam_t<4>(p, b, n, bbc, g1, g2);
    else                 bad_bits(bits);
}
void encode_adam(int bits, const std::vector<float>& g1,
                 const std::vector<float>& g2, int64_t bbc,
                 std::vector<uint8_t>& p, std::vector<float>& b) {
    if (bits == 8)       encode_adam_t<8>(g1, g2, bbc, p, b);
    else if (bits == 16) encode_adam_t<16>(g1, g2, bbc, p, b);
    else if (bits == 4)  encode_adam_t<4>(g1, g2, bbc, p, b);
    else                 bad_bits(bits);
}


// ===========================================================================
// Per-splat slot classification
// ===========================================================================

struct SlotClass {
    bool is_sh   = false;
    int  ch      = 0;      // channels per splat, for non-SH plain buffers
    int  cpp     = 0;      // cells per splat, for quantized buffers
    bool quant   = false;
    bool adam    = false;  // quant kind: adam vs linear
    int  bits    = 0;
    bool fpbo    = false;
    bool is_int  = false;  // plain buffer holds int32, not float
    bool is_uint = false;  // plain buffer holds uint32, not float
};

bool starts_with(const std::string& s, const char* p) {
    return s.rfind(p, 0) == 0;
}
bool ends_with(const std::string& s, const char* p) {
    size_t n = std::strlen(p);
    return s.size() >= n && s.compare(s.size() - n, n, p) == 0;
}

// Describe a per-splat slot's transform, or nothing if the slot is not
// per-splat (appearance tables, fixed-size buffers).
std::optional<SlotClass> classify(const std::string& name) {
    for (const char* pfx : {"world.", "eng.g1_", "eng.g2_"}) {
        if (!starts_with(name, pfx)) continue;
        std::string attr = name.substr(std::strlen(pfx));
        if (attr == "features_sh") { SlotClass c; c.is_sh = true; return c; }
        auto it = kAttrCh.find(attr);
        if (it != kAttrCh.end()) { SlotClass c; c.ch = it->second; return c; }
    }
    if (name == "eng.radii")        { SlotClass c; c.ch = 1; return c; }
    if (name == "eng.accum_buffer") { SlotClass c; c.ch = 2; return c; }
    if (name == "eng.projective_state")       { SlotClass c; c.ch = 4; return c; }
    if (name == "eng.projective_information") { SlotClass c; c.ch = 1; return c; }
    if (name == "eng.bias_correction_steps") {
        SlotClass c; c.ch = 1; c.is_int = true; return c;
    }
    if (name == "eng.visit_counters") {
        SlotClass c; c.ch = 1; c.is_uint = true; return c;
    }
    // Quantized Adam moments, FPBO (means/quats/scales/opacities/features_dc).
    if (ends_with(name, "_qfpbo") && starts_with(name, "eng.")) {
        std::string attr = name.substr(4, name.size() - 4 - 6);
        auto it = kAttrCh.find(attr);
        if (it != kAttrCh.end()) {
            SlotClass c;
            c.cpp = it->second; c.quant = true; c.adam = true;
            c.bits = 16; c.fpbo = true;
            return c;
        }
    }
    // Quantized SH Adam state (cell-block or FPBO).
    if (name == "eng.sh_quant" || name == "eng.sh_quant_fpbo") {
        SlotClass c;
        c.is_sh = true; c.quant = true; c.adam = true;
        c.bits = 8; c.fpbo = ends_with(name, "_fpbo");
        return c;
    }
    // Quantized SH VALUE store.
    if (starts_with(name, "eng.world.sh_vq")) {
        SlotClass c;
        c.is_sh = true; c.quant = true; c.adam = false;
        c.bits = name.find("16") != std::string::npos ? 16 : 8;
        c.fpbo = ends_with(name, "_fpbo");
        return c;
    }
    return std::nullopt;
}


// ===========================================================================
// Transforms
// ===========================================================================

// Indices (ascending) of the `target` splats to keep out of the first `cur`:
// tail-first up to the unsaturated slack, then lowest opacity.
std::vector<int64_t> keep_indices(const float* opac, int64_t cur,
                                  int64_t max_ckpt, int64_t target) {
    std::vector<int64_t> out;
    if (target >= cur) {
        out.resize((size_t)cur);
        std::iota(out.begin(), out.end(), (int64_t)0);
        return out;
    }
    std::vector<char> keep((size_t)cur, 1);
    int64_t d = cur - target;
    int64_t n_tail = std::min(d, std::max<int64_t>(0, max_ckpt - cur));
    for (int64_t i = cur - n_tail; i < cur; i++) keep[(size_t)i] = 0;
    d -= n_tail;
    if (d > 0) {
        std::vector<int64_t> idx;
        idx.reserve((size_t)cur);
        for (int64_t i = 0; i < cur; i++) if (keep[(size_t)i]) idx.push_back(i);
        // Ascending opacity, ties broken by index -- matches numpy's stable sort.
        std::stable_sort(idx.begin(), idx.end(), [&](int64_t a, int64_t b) {
            return opac[a] < opac[b];
        });
        for (int64_t k = 0; k < d; k++) keep[(size_t)idx[(size_t)k]] = 0;
    }
    for (int64_t i = 0; i < cur; i++) if (keep[(size_t)i]) out.push_back(i);
    if ((int64_t)out.size() != target)
        throw std::runtime_error("checkpoint adapt: keep-set size mismatch");
    return out;
}

// [max_ckpt, ch] -> [max_new, ch]; kept rows at the front, rest zero.
std::vector<float> gather_rows(const float* src, int ch,
                               const std::vector<int64_t>& keep,
                               int64_t max_new) {
    std::vector<float> out((size_t)(max_new * ch), 0.0f);
    for (size_t k = 0; k < keep.size(); k++)
        std::memcpy(&out[k * ch], &src[keep[k] * ch], (size_t)ch * sizeof(float));
    return out;
}

std::vector<uint32_t> gather_u32_rows(const uint32_t* src, int ch,
                                       const std::vector<int64_t>& keep,
                                       int64_t max_new) {
    std::vector<uint32_t> out((size_t)(max_new * ch), 0);
    for (size_t k = 0; k < keep.size(); k++)
        std::memcpy(&out[k * ch], &src[keep[k] * ch], (size_t)ch * sizeof(uint32_t));
    return out;
}

// A features_sh row's split: float3 coefficients, the last 2 * lobes of
// them spherical-beta lobes (core/ColorBasis.h).
struct ColorRow {
    int coeffs = 0;
    int lobes = 0;
    int sh() const { return coeffs - 2 * lobes; }
};

// [max_ckpt, K_ck, 3] -> [max_new, K_new, 3]: bands clamped and zero-padded,
// lobes kept by index. A lobe the checkpoint lacks starts fresh when these
// are the values (`values`), at zero when they are optimizer moments.
std::vector<float> resample_sh(const float* src, ColorRow ck,
                               const std::vector<int64_t>& keep,
                               ColorRow nw, int64_t max_new, bool values) {
    const int Kc = std::min(ck.sh(), nw.sh());
    const int Lc = std::min(ck.lobes, nw.lobes);
    std::vector<float> out((size_t)(max_new * nw.coeffs * 3), 0.0f);
    for (size_t k = 0; k < keep.size(); k++) {
        const float* s = &src[keep[k] * ck.coeffs * 3];
        float* d = &out[k * nw.coeffs * 3];
        std::memcpy(d, s, (size_t)Kc * 3 * sizeof(float));
        std::memcpy(d + nw.sh() * 3, s + ck.sh() * 3,
                    (size_t)Lc * spirula::sb::kLobeFloats * sizeof(float));
        for (int l = Lc; l < nw.lobes && values; l++) {
            const uint32_t h = (uint32_t)(k * 2654435761u) ^ (uint32_t)(l * 40503u);
            spirula::sb::init_lobe((float)(h & 0xffff) / 65536.0f,
                                   (float)(h >> 16) / 65536.0f,
                                   d + nw.sh() * 3 + spirula::sb::kLobeFloats * l);
        }
    }
    return out;
}

// Trilinear (L,H,W) grid resample with align-corners sampling and edge clamp
// -- scipy.ndimage.zoom(order=1, mode="nearest"), which is what the Python
// implementation used. Layout is [n_grids][L][H][W][C], C interleaved.
std::vector<float> resample_grid(const float* src, int64_t n_grids,
                                 std::array<int, 3> from, int C,
                                 std::array<int, 3> to) {
    const int L = from[0], H = from[1], W = from[2];
    const int L2 = to[0], H2 = to[1], W2 = to[2];
    auto step = [](int in, int out) {
        return out > 1 ? (double)(in - 1) / (double)(out - 1) : 0.0;
    };
    const double sl = step(L, L2), sh = step(H, H2), sw = step(W, W2);
    std::vector<float> out((size_t)(n_grids * L2 * H2 * W2 * C), 0.0f);

    auto at = [&](int64_t g, int l, int h, int w, int c) -> double {
        l = std::min(std::max(l, 0), L - 1);
        h = std::min(std::max(h, 0), H - 1);
        w = std::min(std::max(w, 0), W - 1);
        return src[((((g * L + l) * H + h) * W + w) * C) + c];
    };

    for (int64_t g = 0; g < n_grids; g++)
    for (int l2 = 0; l2 < L2; l2++) {
        double fl = l2 * sl; int l0 = (int)std::floor(fl); double tl = fl - l0;
        for (int h2 = 0; h2 < H2; h2++) {
            double fh = h2 * sh; int h0 = (int)std::floor(fh); double th = fh - h0;
            for (int w2 = 0; w2 < W2; w2++) {
                double fw = w2 * sw; int w0 = (int)std::floor(fw); double tw = fw - w0;
                for (int c = 0; c < C; c++) {
                    double v =
                        at(g, l0,   h0,   w0,   c) * (1-tl)*(1-th)*(1-tw) +
                        at(g, l0,   h0,   w0+1, c) * (1-tl)*(1-th)*(  tw) +
                        at(g, l0,   h0+1, w0,   c) * (1-tl)*(  th)*(1-tw) +
                        at(g, l0,   h0+1, w0+1, c) * (1-tl)*(  th)*(  tw) +
                        at(g, l0+1, h0,   w0,   c) * (  tl)*(1-th)*(1-tw) +
                        at(g, l0+1, h0,   w0+1, c) * (  tl)*(1-th)*(  tw) +
                        at(g, l0+1, h0+1, w0,   c) * (  tl)*(  th)*(1-tw) +
                        at(g, l0+1, h0+1, w0+1, c) * (  tl)*(  th)*(  tw);
                    out[(size_t)((((g * L2 + l2) * H2 + h2) * W2 + w2) * C + c)] =
                        (float)v;
                }
            }
        }
    }
    return out;
}


// ===========================================================================
// state.json helpers
// ===========================================================================

constexpr std::array<const char*, 3> kBilagridNames{"rgb", "depth", "normal"};
constexpr int kMaxGridDimension = 1 << 15;

CheckpointLayout::Bilagrid bilagrid_state(const JsonValue& state, size_t index) {
    CheckpointLayout::Bilagrid b;
    const JsonValue* g = state.find(std::string("bilagrid_") + kBilagridNames[index]);
    if (!g) return b;
    b.enabled = read_state_int(*g, "enabled", 1) != 0;
    if (!b.enabled) return b;
    b.lhw = {read_state_int(*g, "L", kMaxGridDimension), read_state_int(*g, "H", kMaxGridDimension),
             read_state_int(*g, "W", kMaxGridDimension)};
    b.value_bits = read_state_int(*g, "value_bits", INT_MAX, 16);
    // RGB stores its channel count; depth and normal use 2 and 3.
    const int fixed_channels = index == 1 ? 2 : 3;
    b.channels = index == 0 ? read_state_int(*g, "C", kMaxGridDimension, 12) : fixed_channels;
    if (b.channels == 0 || std::find(b.lhw.begin(), b.lhw.end(), 0) != b.lhw.end())
        throw std::runtime_error("checkpoint state.json: bilagrid shape has a zero dimension");
    return b;
}

int64_t grid_cells(const CheckpointLayout::Bilagrid& b) {
    if (!b.enabled) throw std::runtime_error("checkpoint adapt: missing bilagrid layout");
    return (int64_t)b.lhw[0] * b.lhw[1] * b.lhw[2] * b.channels;
}

const std::optional<std::array<int, 3>>& target_grid(const TargetLayout& t, size_t index) {
    if (index == 0) return t.bilagrid_rgb;
    if (index == 1) return t.bilagrid_depth;
    return t.bilagrid_normal;
}

[[noreturn]] void image_count_error(const char* what, int64_t ck, int64_t tgt) {
    throw std::runtime_error(
        std::string("resume: ") + what + " image count changed (" +
        std::to_string(ck) + " -> " + std::to_string(tgt) + "). The dataset, "
        "train/eval split or warp_to_pinhole changed in a way that would need "
        "the per-image " + what + " tables rewritten, which is not supported. "
        "Resume on the original dataset/split, or turn " + what + " off for "
        "this run.");
}

// The checkpoint's calibration-warp table layout, as TargetLayout holds it.
std::optional<std::array<int, 2>> calib_warp_layout(const JsonValue& state) {
    const JsonValue* c = state.find("calib_warp");
    if (!c || read_state_int(*c, "enabled", 1) == 0) return std::nullopt;
    const int grid = read_state_int(*c, "grid", kMaxGridDimension);
    const int channels = read_state_int(*c, "D", 4);
    if (!grid || (channels != 2 && channels != 4))
        throw std::runtime_error("checkpoint state.json: invalid calibration warp shape");
    return std::array<int, 2>{grid, channels};
}

}  // namespace


// ===========================================================================
// Public entry points
// ===========================================================================

CheckpointLayout read_checkpoint_layout(const JsonValue& state) {
    if (!state.is_object()) throw std::runtime_error("checkpoint state.json: expected an object");
    CheckpointLayout layout{};
    layout.max_num_splats = read_state_int(state, "max_num_splats", INT32_MAX);
    layout.cur_num_splats = read_state_int(state, "cur_num_splats", (int)layout.max_num_splats);
    layout.num_sh = read_state_int(state, "num_sh", 1024);
    layout.sb_lobes = read_state_int(state, "sb_lobes", layout.num_sh / 2);
    for (size_t i = 0; i < layout.bilagrids.size(); ++i)
        layout.bilagrids[i] = bilagrid_state(state, i);
    layout.calib_warp = calib_warp_layout(state);
    if (const auto* p = state.find("ppisp")) {
        layout.ppisp = read_state_int(*p, "enabled", 1) != 0;
        layout.ppisp_params = read_state_int(*p, "num_params", INT_MAX);
    }
    return layout;
}

namespace {

bool needs_adapt(const CheckpointLayout& layout, const TargetLayout& t) {
    if (layout.max_num_splats != t.max_num_splats || layout.num_sh != t.num_sh ||
        layout.sb_lobes != t.sb_lobes || layout.ppisp != t.ppisp || layout.calib_warp != t.calib_warp)
        return true;
    for (size_t i = 0; i < layout.bilagrids.size(); ++i) {
        const auto& b = layout.bilagrids[i];
        const auto& tg = target_grid(t, i);
        if (b.enabled != tg.has_value()) return true;
        if (b.enabled && tg && b.lhw != *tg) return true;
    }
    return false;
}

}  // namespace

bool needs_adapt(const JsonValue& state, const TargetLayout& t) {
    return needs_adapt(read_checkpoint_layout(state), t);
}

namespace {

struct AdaptedCheckpoint {
    std::string state;
    std::map<std::string, Buffer> arrays;
};

std::optional<AdaptedCheckpoint> prepare_adaptation(std::istream& in, const TargetLayout& t) {
    const auto members = tar_index(in);
    std::string state_text;
    for (const auto& m : members)
        if (m.name == "state.json") { state_text = tar_read_member(in, m); break; }
    if (state_text.empty())
        throw std::runtime_error("state.json missing in checkpoint TAR");
    const auto layout = read_checkpoint_layout(json_parse(state_text));

    if (!needs_adapt(layout, t)) return std::nullopt;

    const int64_t max_ck = layout.max_num_splats;
    const int64_t cur_ck = layout.cur_num_splats;
    const int     K_ck   = layout.num_sh;
    const int64_t max_new = t.max_num_splats;
    const int     K_new   = t.num_sh;
    const ColorRow row_ck{K_ck, layout.sb_lobes};
    const ColorRow row_new{K_new, t.sb_lobes};
    if (row_new.sh() < 0)
        throw std::runtime_error("checkpoint adapt: lobe count exceeds the colour row");
    const int64_t n_img   = t.num_images;

    std::map<std::string, Buffer> arrs = read_tar_npy(in, members);

    // Group the ".q" / ".qb" halves of a quantized slot under one logical name.
    struct Logical { const Buffer* plain = nullptr; const Buffer* q = nullptr;
                     const Buffer* qb = nullptr; };
    std::map<std::string, Logical> logical;
    for (const auto& [name, buf] : arrs) {
        if (ends_with(name, ".qb"))     logical[name.substr(0, name.size()-3)].qb = &buf;
        else if (ends_with(name, ".q")) logical[name.substr(0, name.size()-2)].q = &buf;
        else                            logical[name].plain = &buf;
    }

    auto it_op = logical.find("world.opacities");
    if (it_op == logical.end() || !it_op->second.plain)
        throw std::runtime_error(
            "checkpoint adapt: world.opacities missing -- a checkpoint saved "
            "with save_full_checkpoint is required to resume with a different "
            "number of Gaussians.");
    require_bytes("world.opacities", *it_op->second.plain, max_ck, 4);
    const int64_t target_cur = std::min(cur_ck, max_new);
    std::vector<int64_t> keep = keep_indices(it_op->second.plain->f32(),
                                             cur_ck, max_ck, target_cur);

    std::map<std::string, Buffer> emit;

    for (const auto& [base, parts] : logical) {
        std::optional<SlotClass> cls = classify(base);

        if (cls && !cls->quant) {                       // plain per-splat float
            if (!parts.plain) continue;
            require_bytes(base, *parts.plain, max_ck * (cls->is_sh ? 3 * K_ck : cls->ch), 4);
            if (cls->is_int) {
                // bias_correction_steps: gather int32 rows the same way.
                const int32_t* src = parts.plain->i32();
                std::vector<int32_t> out((size_t)(max_new * cls->ch), 0);
                for (size_t k = 0; k < keep.size(); k++)
                    out[k] = src[keep[k]];
                emit[base] = make_buffer("<i4", out.data(),
                                         out.size() * sizeof(int32_t));
            } else if (cls->is_uint) {
                emit[base] = from_u32(gather_u32_rows(parts.plain->u32(), cls->ch,
                                                       keep, max_new));
            } else if (cls->is_sh) {
                emit[base] = from_floats(resample_sh(
                    parts.plain->f32(), row_ck, keep, row_new, max_new,
                    starts_with(base, "world.")));
            } else {
                emit[base] = from_floats(gather_rows(parts.plain->f32(), cls->ch,
                                                     keep, max_new));
            }
            continue;
        }

        if (cls && cls->quant) {                        // quantized per-splat
            if (!parts.q || !parts.qb) continue;
            const int cpp_ck  = cls->is_sh ? 3 * K_ck  : cls->cpp;
            const int cpp_new = cls->is_sh ? 3 * K_new : cls->cpp;
            const int64_t n_ck  = max_ck  * cpp_ck;
            const int64_t n_new = max_new * cpp_new;
            // The FPBO SH stream is neither splat-major nor exactly n cells
            // long (docs/notes/sh-quant-layout.md); the reindex below wants
            // splat-major, so transpose in and back out.
            const bool sh_fpbo = cls->fpbo && cls->is_sh;
            const ShQuantAddr a_ck =
                sh_quant_addr((uint32_t)K_ck, sh_fpbo ? 0 : 256);
            const ShQuantAddr a_new =
                sh_quant_addr((uint32_t)K_new, sh_fpbo ? 0 : 256);
            const int64_t lin_ck = sh_fpbo
                ? sh_fpbo_cells(max_ck, (uint32_t)K_ck) : n_ck;
            const int64_t lin_new = sh_fpbo
                ? sh_fpbo_cells(max_new, (uint32_t)K_new) : n_new;
            const int64_t bbc_ck = sh_fpbo ? a_ck.bounds_stride
                                           : (cls->fpbo ? kBlock * cpp_ck : kBlock);
            const int64_t bbc_new = sh_fpbo ? a_new.bounds_stride
                                            : (cls->fpbo ? kBlock * cpp_new : kBlock);

            auto to_splat_major = [&](std::vector<float>& v) {
                if (!sh_fpbo) return;
                std::vector<float> out((size_t)n_ck, 0.0f);
                for (int64_t i = 0; i < max_ck; i++)
                    for (int c = 0; c < cpp_ck; c++)
                        out[(size_t)(i * cpp_ck + c)] =
                            v[(size_t)a_ck.cell(a_ck.base(i), c)];
                v.swap(out);
            };
            auto from_splat_major = [&](std::vector<float>& v) {
                if (!sh_fpbo) return;
                std::vector<float> out((size_t)lin_new, 0.0f);
                for (int64_t i = 0; i < max_new; i++)
                    for (int c = 0; c < cpp_new; c++)
                        out[(size_t)a_new.cell(a_new.base(i), c)] =
                            v[(size_t)(i * cpp_new + c)];
                v.swap(out);
            };

            auto reindex_stream = [&](const std::vector<float>& v) {
                if (cls->is_sh)
                    return resample_sh(v.data(), row_ck, keep, row_new, max_new,
                                       !cls->adam);
                return gather_rows(v.data(), cpp_ck, keep, max_new);
            };

            const int64_t cell_bytes = cls->adam ? cls->bits / 4 : cls->bits / 8;
            require_bytes(base + ".q", *parts.q, lin_ck * cell_bytes, 1);
            require_bytes(base + ".qb", *parts.qb, num_blocks(lin_ck, bbc_ck),
                          cls->adam ? sizeof(float4) : sizeof(float2));

            std::vector<uint8_t> pk;
            std::vector<float> bd;
            if (cls->adam) {
                std::vector<float> g1, g2;
                decode_adam(cls->bits, parts.q->u8(), parts.qb->f32(),
                            lin_ck, bbc_ck, g1, g2);
                to_splat_major(g1);
                to_splat_major(g2);
                std::vector<float> g1n = reindex_stream(g1);
                std::vector<float> g2n = reindex_stream(g2);
                if ((int64_t)g1n.size() != n_new)
                    throw std::runtime_error("checkpoint adapt: adam reindex size");
                from_splat_major(g1n);
                from_splat_major(g2n);
                encode_adam(cls->bits, g1n, g2n, bbc_new, pk, bd);
            } else {
                std::vector<float> v;
                decode_linear(cls->bits, parts.q->u8(), parts.qb->f32(),
                              lin_ck, bbc_ck, v);
                to_splat_major(v);
                std::vector<float> vn = reindex_stream(v);
                if ((int64_t)vn.size() != n_new)
                    throw std::runtime_error("checkpoint adapt: linear reindex size");
                from_splat_major(vn);
                encode_linear(cls->bits, vn, bbc_new, pk, bd);
            }
            emit[base + ".q"]  = from_bytes(pk);
            emit[base + ".qb"] = from_floats(bd);
            continue;
        }

        // --- bilagrid ------------------------------------------------------
        if (starts_with(base, "eng.bg.") && !starts_with(base, "eng.bg_sky.")) {
            // eng.bg.<t>.<field...>
            std::string rest = base.substr(7);
            size_t dot = rest.find('.');
            if (dot == std::string::npos) continue;
            const auto which = std::find(kBilagridNames.begin(), kBilagridNames.end(), rest.substr(0, dot));
            if (which == kBilagridNames.end()) continue;
            const size_t index = which - kBilagridNames.begin();
            std::string field = rest.substr(dot + 1);
            const auto& tg = target_grid(t, index);
            if (!tg) continue;                       // target dropped it
            const auto& bs = layout.bilagrids[index];
            const bool same = bs.lhw == *tg;

            if (field == "scalars") {                // per-image, shape-invariant
                if (parts.plain) emit[base] = *parts.plain;
                continue;
            }
            if (field == "grids") {
                if (!parts.plain) continue;
                const int64_t cells = grid_cells(bs);
                if (parts.plain->bytes.size() % (size_t)(cells * 4))
                    throw std::runtime_error("checkpoint adapt: " + base +
                                             " is not a whole number of grids");
                const int64_t n_grids = (int64_t)parts.plain->bytes.size() / (cells * 4);
                if (n_grids != n_img) image_count_error("bilagrid", n_grids, n_img);
                emit[base] = same ? *parts.plain
                                  : from_floats(resample_grid(parts.plain->f32(),
                                                              n_grids, bs.lhw,
                                                              bs.channels, *tg));
                continue;
            }
            if (field == "grids_q") {
                if (!parts.q || !parts.qb) continue;
                const int bits = bs.value_bits == 16 ? 16 : 8;
                const int64_t cells = grid_cells(bs);
                const int64_t grid_bytes = cells * (bits == 16 ? 2 : 1);
                if (parts.q->bytes.size() % (size_t)grid_bytes)
                    throw std::runtime_error("checkpoint adapt: " + base +
                                             " is not a whole number of grids");
                const int64_t n_grids = (int64_t)parts.q->bytes.size() / grid_bytes;
                if (n_grids != n_img) image_count_error("bilagrid", n_grids, n_img);
                if (same) {
                    emit[base + ".q"] = *parts.q;
                    emit[base + ".qb"] = *parts.qb;
                    continue;
                }
                require_bytes(base + ".qb", *parts.qb, num_blocks(n_grids * cells, kBlock),
                              sizeof(float2));
                std::vector<float> v;
                decode_linear(bits, parts.q->u8(), parts.qb->f32(),
                              n_grids * cells, kBlock, v);
                std::vector<float> vr = resample_grid(v.data(), n_grids, bs.lhw,
                                                      bs.channels, *tg);
                std::vector<uint8_t> pk;
                std::vector<float> bd;
                encode_linear(bits, vr, kBlock, pk, bd);
                emit[base + ".q"]  = from_bytes(pk);
                emit[base + ".qb"] = from_floats(bd);
                continue;
            }
            // Optimizer state (g1/g2/accum/adagrad): keep only when the
            // resolution is unchanged; otherwise drop and let the engine
            // re-init it to zero.
            if (same) {
                if (parts.plain) emit[base] = *parts.plain;
                else if (parts.q && parts.qb) {
                    emit[base + ".q"] = *parts.q;
                    emit[base + ".qb"] = *parts.qb;
                }
            }
            continue;
        }

        // --- calibration warp: kept as is, or dropped to be fitted again ---
        if (starts_with(base, "eng.calib_warp.")) {
            const auto& ck = layout.calib_warp;
            if (!t.calib_warp || ck != t.calib_warp || !parts.plain) continue;
            const int64_t row = (int64_t)(*ck)[0] * (*ck)[0] * (*ck)[1];
            if ((int64_t)parts.plain->numel() != row * n_img) continue;
            emit[base] = *parts.plain;
            continue;
        }

        // --- PPISP ---------------------------------------------------------
        if (starts_with(base, "eng.ppisp.")) {
            if (!t.ppisp || !parts.plain) continue;   // target dropped it
            const int P = layout.ppisp_params;
            if (P > 0) {
                const int64_t n_cam = (int64_t)parts.plain->numel() / P;
                if (n_cam != n_img) image_count_error("PPISP", n_cam, n_img);
            }
            emit[base] = *parts.plain;               // per-image table
            continue;
        }

        // --- everything else (bg_sky, colour matrices): fixed size ---------
        PoolSlot slot;
        if (pool_slot_from_name(base, slot) &&
            slot_category(slot) == VramCategory::Splat)
            throw std::runtime_error("checkpoint adapt: no rule to resize "
                                     "per-splat buffer '" + base + "'");
        if (parts.plain) emit[base] = *parts.plain;
        else if (parts.q && parts.qb) {
            emit[base + ".q"] = *parts.q;
            emit[base + ".qb"] = *parts.qb;
        }
    }

    // state.json with the counts retargeted. Rewriting the numbers in place
    // keeps every other field (quant widths, FPBO flags, camera block) exactly
    // as the writer emitted it.
    std::string& st = state_text;
    auto set_int = [&st](const char* key, int64_t v) {
        std::string pat = std::string("\"") + key + "\":";
        size_t k = st.find(pat);
        if (k == std::string::npos) return;
        size_t b = st.find_first_not_of(" \t", k + pat.size());
        size_t e = st.find_first_of(",\n}", b);
        st.replace(b, e - b, std::to_string(v));
    };
    set_int("cur_num_splats", target_cur);
    set_int("max_num_splats", max_new);
    set_int("num_sh", K_new);
    if (st.find("\"sb_lobes\":") == std::string::npos) {
        const size_t k = st.find("\"num_sh\":");
        if (k != std::string::npos)
            st.insert(k, "\"sb_lobes\": 0,\n  ");
    }
    set_int("sb_lobes", t.sb_lobes);

    return AdaptedCheckpoint{std::move(st), std::move(emit)};
}

void write_adaptation(std::ostream& out, const AdaptedCheckpoint& adapted) {
    tar_write_bytes(out, "state.json", adapted.state.data(), adapted.state.size());
    if (!out) throw std::runtime_error("failed to write adapted state.json");
    for (const auto& [name, buf] : adapted.arrays) {
        write_npy_member(out, name + ".npy", buf);
        if (!out) throw std::runtime_error("failed to write adapted checkpoint array " + name);
    }
    tar_finish(out);
    if (!out.flush()) throw std::runtime_error("failed to flush adapted checkpoint TAR");
}

}  // namespace

bool detail::adapt_checkpoint_stream(std::istream& in, const TargetLayout& t, std::ostream& out) {
    const auto adapted = prepare_adaptation(in, t);
    if (!adapted) return false;
    write_adaptation(out, *adapted);
    return true;
}

bool adapt_checkpoint(const fs::path& ckpt_dir, const TargetLayout& t,
                      const fs::path& out_dir) {
    const auto src = resolve_checkpoint(ckpt_dir).tar_path;
    const auto adapted = [&] {
        spirula::BufferedInputFile in(src, std::ios::binary);
        if (!in) throw std::runtime_error("cannot open " + src.string());
        return prepare_adaptation(in, t);
    }();
    if (!adapted) return false;

    fs::create_directories(out_dir);
    const auto dst = out_dir / "state.tar";

    bool opened = false;
    try {
        spirula::BufferedOutputFile out(dst, std::ios::binary);
        opened = out.is_open();
        if (!out) throw std::runtime_error("cannot write " + dst.string());
        write_adaptation(out, *adapted);
        out.close();
        if (!out) throw std::runtime_error("failed to close " + dst.string());
    } catch (...) {
        if (opened) {
            std::error_code ec;
            fs::remove(dst, ec);
        }
        throw;
    }
    return true;
}

}  // namespace ckpt
