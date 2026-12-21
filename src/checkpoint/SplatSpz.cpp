// Niantic SPZ. Versions 1-3 are one gzip stream behind a 16-byte header;
// version 4 is a 32-byte header, an extension zone, a table of contents and one
// zstd frame per attribute. Quantization follows load-spz.cc with
// splat-transform's options (SH band 1 at 5 bits, the rest at 4, no axis flip).

#include "checkpoint/SplatCodecs.h"
#include "checkpoint/SplatTransform.h"
#include "core/HardwareThreads.h"
#include "core/Similarity.h"
#include "external/miniz.h"
#include "external/zstd/zstd.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>

namespace spirula::codec {
namespace {

constexpr uint32_t kMagic = 0x5053474e;  // "NGSP"
constexpr uint8_t kFlagAntialiased = 0x1, kFlagExtensions = 0x2;
constexpr uint32_t kAdobeCoordinateSystem = 0xADBE0003u;
constexpr float kColorScale = 0.15f;
constexpr float kSqrt1_2 = 0.7071067811865476f;
constexpr int kFractionalBits = 12;

uint32_t le32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
uint64_t le64(const uint8_t* p) { uint64_t v; std::memcpy(&v, p, 8); return v; }

int sh_dim(int degree) { return (degree + 1) * (degree + 1) - 1; }

float half_to_float(uint16_t h) {
    const uint32_t sign = uint32_t(h & 0x8000) << 16;
    int exponent = (h >> 10) & 31;
    uint32_t mantissa = h & 1023u, bits;
    if (exponent == 31) {
        bits = sign | 0x7f800000u | (mantissa << 13);
    } else if (exponent == 0) {
        if (!mantissa) {
            bits = sign;
        } else {
            exponent = 1;
            while (!(mantissa & 1024u)) { mantissa <<= 1; --exponent; }
            bits = sign | uint32_t(exponent + 112) << 23 | (mantissa & 1023u) << 13;
        }
    } else {
        bits = sign | uint32_t(exponent + 112) << 23 | mantissa << 13;
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

// NaN goes to 0, which C++ leaves undefined.
uint8_t to_byte(float x) {
    const float r = std::round(x);
    return r >= 0 ? uint8_t(std::fmin(r, 255.0f)) : 0;
}

uint8_t quantize_sh(float x, int bucket) {
    if (!(x == x)) x = 0;
    const float r = std::clamp(std::round(x * 128.0f) + 128.0f, -1024.0f, 1024.0f);
    const int q = (int(r) + bucket / 2) / bucket * bucket;
    return uint8_t(std::clamp(q, 0, 255));
}

std::vector<uint8_t> gunzip(const uint8_t* data, size_t size, const std::string& path) {
    const std::string bad = path + ": damaged SPZ gzip stream";
    if (size < 18 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 8) throw std::runtime_error(bad);
    const uint8_t flags = data[3];
    size_t at = 10;
    if (flags & 4) {
        if (at + 2 > size) throw std::runtime_error(bad);
        at += 2 + size_t(data[at] | (data[at + 1] << 8));
    }
    for (int bit : {8, 16})
        if (flags & bit) {
            while (at < size && data[at]) ++at;
            ++at;
        }
    if (flags & 2) at += 2;
    if (at >= size) throw std::runtime_error(bad);
    size_t out_size = 0;
    void* out = tinfl_decompress_mem_to_heap(data + at, size - at, &out_size, 0);
    if (!out) throw std::runtime_error(bad);
    std::vector<uint8_t> bytes((uint8_t*)out, (uint8_t*)out + out_size);
    mz_free(out);
    return bytes;
}

std::vector<uint8_t> gzip(const std::vector<uint8_t>& raw) {
    size_t size = 0;
    const int flags = int(tdefl_create_comp_flags_from_zip_params(6, -15, MZ_DEFAULT_STRATEGY));
    void* deflated = tdefl_compress_mem_to_heap(raw.data(), raw.size(), &size, flags);
    if (!deflated && !raw.empty()) throw std::runtime_error("SPZ: gzip compression failed");
    std::vector<uint8_t> out = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff};
    out.insert(out.end(), (uint8_t*)deflated, (uint8_t*)deflated + size);
    mz_free(deflated);
    const uint32_t crc = uint32_t(mz_crc32(MZ_CRC32_INIT, raw.data(), raw.size()));
    const uint32_t isize = uint32_t(raw.size());
    for (uint32_t v : {crc, isize})
        for (int k = 0; k < 4; ++k) out.push_back(uint8_t(v >> (8 * k)));
    return out;
}

// The storing system's axes as directions in RDF (right, down, front), the
// frame splat-transform reads every SPZ in; nullopt for an unknown value.
std::optional<std::array<int, 9>> rdf_from(uint32_t system) {
    // Each name spells the x, y and z directions in that order.
    static const char* const names[16] = {"LDB", "RDB", "LUB", "RUB", "LDF", "RDF", "LUF", "RUF",
                                          "LFD", "RFD", "LFU", "RFU", "LBD", "RBD", "LBU", "RBU"};
    if (system < 1 || system > 16) return std::nullopt;
    std::array<int, 9> m{};  // row: RDF axis; column: stored axis
    for (int axis = 0; axis < 3; ++axis) {
        const char c = names[system - 1][axis];
        const int row = (c == 'R' || c == 'L') ? 0 : (c == 'D' || c == 'U') ? 1 : 2;
        m[size_t(row * 3 + axis)] = (c == 'R' || c == 'D' || c == 'F') ? 1 : -1;
    }
    return m;
}

class SpzDecoder : public Decoder {
public:
    explicit SpzDecoder(const std::string& path) {
        const std::vector<uint8_t> file = read_file(path);
        const std::string bad = path + ": not a valid SPZ file";
        if (file.size() >= 32 && le32(file.data()) == kMagic && le32(file.data() + 4) >= 4)
            read_v4(file, path);
        else if (file.size() >= 2 && file[0] == 0x1f && file[1] == 0x8b)
            read_legacy(gunzip(file.data(), file.size(), path), path);
        else
            throw std::runtime_error(bad);
        info.format = SplatFormat::Spz;
        info.primitive = (_flags & kFlagAntialiased) ? "mip" : "";
        if (_system && *_system != 6) frame_fix(path);
    }

    void read_row(int64_t i, SplatCloud& dst, int64_t at, bool want_sh) const override {
        const size_t r = size_t(i), o = size_t(at);
        float* mean = &dst.means[o * 3];
        if (_version == 1) {
            for (int a = 0; a < 3; ++a) {
                uint16_t h;
                std::memcpy(&h, &_positions[(r * 3 + size_t(a)) * 2], 2);
                mean[a] = half_to_float(h);
            }
        } else {
            const float scale = 1.0f / float(1 << _fractional_bits);
            for (int a = 0; a < 3; ++a) {
                const uint8_t* p = &_positions[(r * 3 + size_t(a)) * 3];
                int32_t v = int32_t(p[0] | (p[1] << 8) | (p[2] << 16));
                if (v & 0x800000) v |= int32_t(0xff000000u);
                mean[a] = float(v) * scale;
            }
        }
        for (int a = 0; a < 3; ++a) {
            dst.scales[o * 3 + size_t(a)] = _scales[r * 3 + size_t(a)] / 16.0f - 10.0f;
            dst.features_dc[o * 3 + size_t(a)] = (_colors[r * 3 + size_t(a)] / 255.0f - 0.5f) / kColorScale;
        }
        dst.opacities[o] = logit(_alphas[r] / 255.0f);

        float xyzw[4];
        if (_version >= 3) {
            uint32_t comp = le32(&_rotations[r * 4]);
            const int largest = int(comp >> 30);
            float sum = 0;
            for (int k = 3; k >= 0; --k) {
                if (k == largest) continue;
                const uint32_t mag = comp & 511u, negative = (comp >> 9) & 1u;
                comp >>= 10;
                xyzw[k] = kSqrt1_2 * float(mag) / 511.0f * (negative ? -1.0f : 1.0f);
                sum += xyzw[k] * xyzw[k];
            }
            xyzw[largest] = std::sqrt(std::max(0.0f, 1.0f - sum));
        } else {
            float sum = 0;
            for (int k = 0; k < 3; ++k) {
                xyzw[k] = _rotations[r * 3 + size_t(k)] / 127.5f - 1.0f;
                sum += xyzw[k] * xyzw[k];
            }
            xyzw[3] = std::sqrt(std::max(0.0f, 1.0f - sum));
        }
        float* q = &dst.quats[o * 4];
        q[0] = xyzw[3]; q[1] = xyzw[0]; q[2] = xyzw[1]; q[3] = xyzw[2];

        const int K = sh_dim(info.sh_degree);
        float* rest = want_sh && K ? &dst.features_sh[o * size_t(K) * 3] : nullptr;
        if (rest)
            for (int k = 0; k < 3 * K; ++k) rest[k] = (_sh[r * size_t(3 * K) + size_t(k)] - 128.0f) / 128.0f;
        if (_mirror) {
            mean[0] = -mean[0];
            q[2] = -q[2];
            q[3] = -q[3];
            if (rest)
                for (int k = 0; k < K; ++k)
                    if (_mirror_sh[size_t(k)])
                        for (int ch = 0; ch < 3; ++ch) rest[k * 3 + ch] = -rest[k * 3 + ch];
        }
        if (_turn) {
            float log_scale[3];  // turns leave scales alone
            std::copy(&dst.scales[o * 3], &dst.scales[o * 3] + 3, log_scale);
            (want_sh ? _turn : _turn_no_sh)->apply(mean, q, log_scale, rest);
        }
    }

private:
    void header(uint32_t version, uint32_t points, int degree, int bits, uint8_t flags,
                const std::string& path) {
        if (version < 1 || version > 4) throw std::runtime_error(path + ": SPZ version " + std::to_string(version) + " is not supported");
        if (degree < 0 || degree > 4) throw std::runtime_error(path + ": SPZ SH degree " + std::to_string(degree) + " is not supported");
        if (bits > 23) throw std::runtime_error(path + ": SPZ fractional bits out of range");
        if (points > 0x7fffffffu) throw std::runtime_error(path + ": SPZ point count out of range");
        _version = int(version);
        _fractional_bits = bits;
        _flags = flags;
        info.num = points;
        info.sh_degree = degree;
    }

    std::array<std::vector<uint8_t>*, 6> streams() {
        return {&_positions, &_alphas, &_colors, &_scales, &_rotations, &_sh};
    }

    std::array<size_t, 6> stream_sizes() const {
        const size_t n = size_t(info.num);
        return {n * (_version == 1 ? 6 : 9), n, n * 3, n * 3, n * (_version >= 3 ? 4 : 3),
                n * size_t(sh_dim(info.sh_degree)) * 3};
    }

    void extensions(const uint8_t* p, size_t size) {
        for (size_t at = 0; at + 8 <= size;) {
            const uint32_t type = le32(p + at), length = le32(p + at + 4);
            if (length > size - at - 8) break;
            if (type == kAdobeCoordinateSystem && length >= 4) _system = le32(p + at + 8);
            at += 8 + size_t(length);
        }
    }

    void read_legacy(const std::vector<uint8_t>& raw, const std::string& path) {
        if (raw.size() < 16 || le32(raw.data()) != kMagic) throw std::runtime_error(path + ": not a valid SPZ file");
        header(le32(raw.data() + 4), le32(raw.data() + 8), raw[12], raw[13], raw[14], path);
        size_t at = 16;
        const auto sizes = stream_sizes();
        auto out = streams();
        for (int s = 0; s < 6; ++s) {
            if (sizes[size_t(s)] > raw.size() - at) throw std::runtime_error(path + ": truncated SPZ data");
            out[size_t(s)]->assign(raw.begin() + long(at), raw.begin() + long(at + sizes[size_t(s)]));
            at += sizes[size_t(s)];
        }
        if (_flags & kFlagExtensions) extensions(raw.data() + at, raw.size() - at);
    }

    void read_v4(const std::vector<uint8_t>& f, const std::string& path) {
        header(le32(f.data() + 4), le32(f.data() + 8), f[12], f[13], f[14], path);
        const int count = f[15];
        const uint64_t toc = le32(f.data() + 16);
        if (toc < 32 || toc + uint64_t(count) * 16 > f.size()) throw std::runtime_error(path + ": bad SPZ table of contents");
        if (_flags & kFlagExtensions) extensions(f.data() + 32, size_t(toc - 32));
        const auto sizes = stream_sizes();
        auto out = streams();
        std::vector<int> present;
        for (int s = 0; s < 6; ++s) if (sizes[size_t(s)]) present.push_back(s);
        if (int(present.size()) != count && info.num > 0) throw std::runtime_error(path + ": SPZ stream count does not match its header");
        uint64_t at = toc + uint64_t(count) * 16;
        ZSTD_DCtx* z = ZSTD_createDCtx();
        try {
            for (int k = 0; k < count; ++k) {
                const uint64_t packed = le64(f.data() + toc + 16 * size_t(k));
                const uint64_t unpacked = le64(f.data() + toc + 16 * size_t(k) + 8);
                if (packed > f.size() - at || k >= int(present.size()) || unpacked != sizes[size_t(present[size_t(k)])])
                    throw std::runtime_error(path + ": SPZ stream sizes do not match its header");
                std::vector<uint8_t>& dst = *out[size_t(present[size_t(k)])];
                dst.resize(size_t(unpacked));
                const size_t got = ZSTD_decompressDCtx(z, dst.data(), dst.size(), f.data() + at, size_t(packed));
                if (ZSTD_isError(got) || got != dst.size())
                    throw std::runtime_error(path + ": damaged SPZ stream (" +
                                             (ZSTD_isError(got) ? ZSTD_getErrorName(got) : "short") + ")");
                at += packed;
            }
        } catch (...) {
            ZSTD_freeDCtx(z);
            throw;
        }
        ZSTD_freeDCtx(z);
        if (at != f.size()) throw std::runtime_error(path + ": SPZ streams do not fill the file");
    }

    // A coordinate-system extension other than RDF: mirror x if the axes are
    // left-handed against RDF, then turn.
    void frame_fix(const std::string& path) {
        auto m = rdf_from(*_system);
        if (!m) throw std::runtime_error(path + ": unknown SPZ coordinate system " + std::to_string(*_system));
        const int det = (*m)[0] * ((*m)[4] * (*m)[8] - (*m)[5] * (*m)[7]) -
                        (*m)[1] * ((*m)[3] * (*m)[8] - (*m)[5] * (*m)[6]) +
                        (*m)[2] * ((*m)[3] * (*m)[7] - (*m)[4] * (*m)[6]);
        _mirror = det < 0;
        if (_mirror)
            for (int r = 0; r < 3; ++r) (*m)[size_t(r * 3)] = -(*m)[size_t(r * 3)];
        const int K = sh_dim(info.sh_degree);
        _mirror_sh.assign(size_t(K), 0);
        for (int l = 1, at = 0; l <= info.sh_degree; ++l)
            for (int mm = -l; mm <= l; ++mm, ++at)
                _mirror_sh[size_t(at)] = (mm > 0 && mm % 2) || (mm < 0 && (-mm) % 2 == 0);
        Sim3 turn;
        turn.s = 1;
        for (int k = 0; k < 9; ++k) turn.R[k] = (*m)[size_t(k)];
        bool identity = true;
        for (int k = 0; k < 9; ++k) identity &= turn.R[k] == (k % 4 == 0 ? 1.0 : 0.0);
        if (identity) return;
        _turn = std::make_unique<SplatTransform>(turn, ColorBasis{info.sh_degree, 0});
        _turn_no_sh = std::make_unique<SplatTransform>(turn, ColorBasis{0, 0});
    }

    int _version = 0, _fractional_bits = 0;
    uint8_t _flags = 0;
    std::optional<uint32_t> _system;
    bool _mirror = false;
    std::vector<uint8_t> _mirror_sh;
    std::unique_ptr<SplatTransform> _turn, _turn_no_sh;
    std::vector<uint8_t> _positions, _alphas, _colors, _scales, _rotations, _sh;
};

}  // namespace

std::unique_ptr<Decoder> open_spz(const std::string& path) { return std::make_unique<SpzDecoder>(path); }

void write_spz(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o) {
    if (o.spz_version != 3 && o.spz_version != 4) throw std::runtime_error("SPZ version must be 3 or 4");
    if (c.sh_degree > 4) throw std::runtime_error("SPZ stores at most 4 SH bands");
    if (c.num > int64_t(0x7fffffff)) throw std::runtime_error("SPZ holds at most 2^31 - 1 splats");
    const size_t n = size_t(c.num);
    const int K = int(c.dim_sh()) - 1, KC = int(c.coeffs());
    std::vector<uint8_t> positions(n * 9), alphas(n), colors(n * 3), scales(n * 3), rotations(n * 4),
        sh(n * size_t(K) * 3);
    const float fixed = float(1 << kFractionalBits), limit = float(1 << 23);
    bool out_of_range = false;

#pragma omp parallel for schedule(static) reduction(|| : out_of_range) num_threads(spirula::omp_threads())
    for (int64_t s = 0; s < c.num; ++s) {
        const size_t i = size_t(s);
        for (int a = 0; a < 3; ++a) {
            float v = std::round(c.means[i * 3 + size_t(a)] * fixed);
            if (!(v == v)) v = 0;
            out_of_range = out_of_range || v >= limit || v < -limit;
            const int32_t q = int32_t(std::clamp(v, -limit, limit - 1));
            for (int b = 0; b < 3; ++b) positions[(i * 3 + size_t(a)) * 3 + size_t(b)] = uint8_t(q >> (8 * b));
            scales[i * 3 + size_t(a)] = to_byte((c.scales[i * 3 + size_t(a)] + 10.0f) * 16.0f);
            colors[i * 3 + size_t(a)] = to_byte(c.features_dc[i * 3 + size_t(a)] * (kColorScale * 255.0f) + 127.5f);
        }
        alphas[i] = to_byte(sigmoid(c.opacities[i]) * 255.0f);
        float wxyz[4];
        normalize_quat(&c.quats[i * 4], wxyz);
        const float q[4] = {wxyz[1], wxyz[2], wxyz[3], wxyz[0]};
        int largest = 0;
        for (int k = 1; k < 4; ++k)
            if (std::fabs(q[k]) > std::fabs(q[largest])) largest = k;
        const uint32_t negate = q[largest] < 0;
        uint32_t comp = uint32_t(largest);
        for (int k = 0; k < 4; ++k) {
            if (k == largest) continue;
            const uint32_t negative = uint32_t(q[k] < 0) ^ negate;
            const uint32_t mag = uint32_t(511.0f * (std::fabs(q[k]) / kSqrt1_2) + 0.5f);
            comp = (comp << 10) | (negative << 9) | std::min(mag, 511u);
        }
        std::memcpy(&rotations[i * 4], &comp, 4);
        for (int k = 0; k < K; ++k)
            for (int ch = 0; ch < 3; ++ch)
                sh[(i * size_t(K) + size_t(k)) * 3 + size_t(ch)] =
                    quantize_sh(c.features_sh[(i * size_t(KC) + size_t(k)) * 3 + size_t(ch)], k < 3 ? 8 : 16);
    }
    if (out_of_range)
        throw std::runtime_error("SPZ stores positions within 2048 units of the origin; this model reaches past that");
    report(o, 0.3);
    check_cancel(o);

    const uint8_t flags = c.primitive == "mip" ? kFlagAntialiased : 0;
    const std::vector<uint8_t>* blocks[6] = {&positions, &alphas, &colors, &scales, &rotations, &sh};
    std::vector<uint8_t> out;
    auto put32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) out.push_back(uint8_t(v >> (8 * k))); };
    if (o.spz_version == 3) {
        std::vector<uint8_t> raw;
        auto raw32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) raw.push_back(uint8_t(v >> (8 * k))); };
        raw32(kMagic);
        raw32(3);
        raw32(uint32_t(n));
        raw.insert(raw.end(), {uint8_t(c.sh_degree), uint8_t(kFractionalBits), flags, 0});
        for (const auto* b : blocks) raw.insert(raw.end(), b->begin(), b->end());
        out = gzip(raw);
    } else {
        std::vector<std::vector<uint8_t>> packed;
        ZSTD_CCtx* z = ZSTD_createCCtx();
        ZSTD_CCtx_setParameter(z, ZSTD_c_compressionLevel, 12);
        ZSTD_CCtx_setParameter(z, ZSTD_c_nbWorkers, int(std::clamp(spirula::hardware_threads(), 1u, 16u)));
        for (const auto* b : blocks) {
            if (b->empty()) continue;
            std::vector<uint8_t> dst(ZSTD_compressBound(b->size()));
            const size_t got = ZSTD_compress2(z, dst.data(), dst.size(), b->data(), b->size());
            if (ZSTD_isError(got)) {
                ZSTD_freeCCtx(z);
                throw std::runtime_error(std::string("SPZ: zstd compression failed: ") + ZSTD_getErrorName(got));
            }
            dst.resize(got);
            packed.push_back(std::move(dst));
            report(o, 0.3 + 0.6 * double(packed.size()) / 6);
            if (o.cancelled && o.cancelled()) break;
        }
        ZSTD_freeCCtx(z);
        check_cancel(o);
        put32(kMagic);
        put32(4);
        put32(uint32_t(n));
        out.insert(out.end(), {uint8_t(c.sh_degree), uint8_t(kFractionalBits), flags, uint8_t(packed.size())});
        put32(32);
        out.resize(32, 0);
        size_t k = 0;
        for (const auto* b : blocks) {
            if (b->empty()) continue;
            const uint64_t sizes[2] = {packed[k++].size(), b->size()};
            for (uint64_t v : sizes)
                for (int j = 0; j < 8; ++j) out.push_back(uint8_t(v >> (8 * j)));
        }
        for (const auto& p : packed) out.insert(out.end(), p.begin(), p.end());
    }
    write_file(path, out);
}

}  // namespace spirula::codec
