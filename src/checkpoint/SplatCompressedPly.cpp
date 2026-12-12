// PlayCanvas compressed PLY: chunks of 256 splats in Morton order, each with
// float bounds, and per splat four packed uints plus optional 8-bit SH.
// Bit layouts follow splat-transform's compressed-chunk.ts and decompress-ply.ts.

#include "checkpoint/SplatCodecs.h"
#include "checkpoint/SplatPlyMetadata.h"
#include "core/HardwareThreads.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <map>
#include <sstream>

namespace spirula::codec {
namespace {

constexpr int kChunk = 256;
const char* const kChunkProps[18] = {
    "min_x", "min_y", "min_z", "max_x", "max_y", "max_z",
    "min_scale_x", "min_scale_y", "min_scale_z", "max_scale_x", "max_scale_y", "max_scale_z",
    "min_r", "min_g", "min_b", "max_r", "max_g", "max_b"};
const char* const kVertexProps[4] = {"packed_position", "packed_rotation", "packed_scale", "packed_color"};

struct Element {
    std::string name;
    int64_t count = 0;
    size_t stride = 0, start = 0;
    std::map<std::string, std::pair<std::string, size_t>> props;  // name -> (type, offset)
};

size_t ply_type_size(const std::string& t) {
    if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
    if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
    if (t == "double" || t == "float64") return 8;
    return 4;
}

bool is_type(const std::string& t, const char* a, const char* b) { return t == a || t == b; }

float lerp(float a, float b, float t) { return a * (1 - t) + b * t; }
float unorm(uint32_t v, int bits) { return float(v & ((1u << bits) - 1)) / float((1u << bits) - 1); }

class CompressedPlyDecoder : public Decoder {
public:
    explicit CompressedPlyDecoder(const std::string& path) : _bytes(read_file(path)) {
        const std::string fail = path + ": not a compressed splat PLY";
        size_t end = 0;
        for (size_t at = 0; at + 11 <= _bytes.size() && at < (1u << 20); ++at)
            if (std::memcmp(&_bytes[at], "end_header\n", 11) == 0 && (at == 0 || _bytes[at - 1] == '\n')) {
                end = at + 11;
                break;
            }
        if (!end || _bytes.size() < 4 || std::memcmp(_bytes.data(), "ply\n", 4)) throw std::runtime_error(fail);
        std::istringstream header(std::string(_bytes.begin(), _bytes.begin() + long(end)));
        std::vector<Element> elements;
        bool binary = false;
        for (std::string line; std::getline(header, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::istringstream ss(line);
            std::string key;
            ss >> key;
            if (key == "format") {
                std::string f;
                ss >> f;
                binary = f == "binary_little_endian";
            } else if (key == "comment") {
                if (const auto p = primitive_from_ply_comment(line)) info.primitive = *p;
                if (line == "comment spirula_coordinate_system supersplat_y_up") info.y_up = true;
            } else if (key == "element") {
                Element e;
                ss >> e.name >> e.count;
                if (!ss || e.count < 0) throw std::runtime_error(fail);
                elements.push_back(e);
            } else if (key == "property") {
                std::string type, name;
                ss >> type >> name;
                if (elements.empty() || type == "list") throw std::runtime_error(fail);
                Element& e = elements.back();
                e.props[name] = {type, e.stride};
                e.stride += ply_type_size(type);
            }
        }
        if (!binary) throw std::runtime_error(path + ": compressed PLY must be binary little-endian");
        size_t at = end;
        for (Element& e : elements) {
            e.start = at;
            if (e.stride && uint64_t(e.count) > (_bytes.size() - std::min(at, _bytes.size())) / e.stride)
                throw std::runtime_error(path + ": truncated compressed PLY");
            at += size_t(e.count) * e.stride;
        }
        auto find = [&](const char* name) -> const Element* {
            for (const Element& e : elements) if (e.name == name) return &e;
            return nullptr;
        };
        const Element* chunk = find("chunk");
        const Element* vertex = find("vertex");
        const Element* sh = find("sh");
        if (!chunk || !vertex) throw std::runtime_error(fail);
        _chunk = *chunk;
        _vertex = *vertex;
        _colors = chunk->props.count("min_r") > 0;
        for (int k = 0; k < (_colors ? 18 : 12); ++k) {
            auto p = chunk->props.find(kChunkProps[k]);
            if (p == chunk->props.end() || !is_type(p->second.first, "float", "float32"))
                throw std::runtime_error(path + ": compressed PLY chunk lacks float " + kChunkProps[k]);
            _chunk_at[k] = p->second.second;
        }
        for (int k = 0; k < 4; ++k) {
            auto p = vertex->props.find(kVertexProps[k]);
            if (p == vertex->props.end() || !is_type(p->second.first, "uint", "uint32"))
                throw std::runtime_error(path + ": compressed PLY vertex lacks uint " + kVertexProps[k]);
            _vertex_at[k] = p->second.second;
        }
        if ((vertex->count + kChunk - 1) / kChunk != chunk->count)
            throw std::runtime_error(path + ": compressed PLY chunk count does not match its vertices");
        if (sh) {
            const int columns = int(sh->props.size());
            info.sh_degree = columns == 9 ? 1 : columns == 24 ? 2 : columns == 45 ? 3 : -1;
            if (info.sh_degree < 0 || sh->count != vertex->count)
                throw std::runtime_error(path + ": compressed PLY SH element is malformed");
            _sh = *sh;
            for (int k = 0; k < columns; ++k) {
                auto p = sh->props.find("f_rest_" + std::to_string(k));
                if (p == sh->props.end() || !is_type(p->second.first, "uchar", "uint8"))
                    throw std::runtime_error(path + ": compressed PLY SH element is malformed");
                _sh_at.push_back(p->second.second);
            }
        }
        info.format = SplatFormat::CompressedPly;
        info.num = vertex->count;
    }

    void read_row(int64_t i, SplatCloud& dst, int64_t at, bool want_sh) const override {
        float c[18];
        const uint8_t* crow = &_bytes[_chunk.start + size_t(i / kChunk) * _chunk.stride];
        for (int k = 0; k < (_colors ? 18 : 12); ++k) std::memcpy(&c[k], crow + _chunk_at[k], 4);
        uint32_t v[4];
        const uint8_t* vrow = &_bytes[_vertex.start + size_t(i) * _vertex.stride];
        for (int k = 0; k < 4; ++k) std::memcpy(&v[k], vrow + _vertex_at[k], 4);

        const float px = unorm(v[0] >> 21, 11), py = unorm(v[0] >> 11, 10), pz = unorm(v[0], 11);
        float* mean = &dst.means[size_t(at) * 3];
        mean[0] = lerp(c[0], c[3], px);
        mean[1] = lerp(c[1], c[4], py);
        mean[2] = lerp(c[2], c[5], pz);
        const float sx = unorm(v[2] >> 21, 11), sy = unorm(v[2] >> 11, 10), sz = unorm(v[2], 11);
        float* scale = &dst.scales[size_t(at) * 3];
        scale[0] = lerp(c[6], c[9], sx);
        scale[1] = lerp(c[7], c[10], sy);
        scale[2] = lerp(c[8], c[11], sz);

        const float norm = std::sqrt(2.0f);
        float rest[3];
        for (int k = 0; k < 3; ++k) rest[k] = (unorm(v[1] >> (20 - 10 * k), 10) - 0.5f) * norm;
        const float m = std::sqrt(std::max(0.0f, 1 - (rest[0] * rest[0] + rest[1] * rest[1] + rest[2] * rest[2])));
        const int largest = int(v[1] >> 30);
        float* q = &dst.quats[size_t(at) * 4];
        for (int k = 0, r = 0; k < 4; ++k) q[k] = k == largest ? m : rest[r++];

        float rgb[3];
        for (int k = 0; k < 3; ++k) {
            const float t = unorm(v[3] >> (24 - 8 * k), 8);
            rgb[k] = _colors ? lerp(c[12 + k], c[15 + k], t) : t;
            dst.features_dc[size_t(at) * 3 + k] = (rgb[k] - 0.5f) / kShC0;
        }
        dst.opacities[size_t(at)] = logit(unorm(v[3], 8));

        if (!want_sh || _sh_at.empty()) return;
        const int K = int(_sh_at.size()) / 3;
        const uint8_t* srow = &_bytes[_sh.start + size_t(i) * _sh.stride];
        float* out = &dst.features_sh[size_t(at) * K * 3];
        for (int ch = 0; ch < 3; ++ch)
            for (int j = 0; j < K; ++j) {
                const uint8_t b = srow[_sh_at[size_t(ch * K + j)]];
                const float n = b == 0 ? 0.0f : b == 255 ? 1.0f : (b + 0.5f) / 256.0f;
                out[j * 3 + ch] = (n - 0.5f) * 8.0f;
            }
    }

private:
    std::vector<uint8_t> _bytes;
    Element _chunk, _vertex, _sh;
    bool _colors = false;
    size_t _chunk_at[18] = {}, _vertex_at[4] = {};
    std::vector<size_t> _sh_at;
};

struct Range {
    float lo = std::numeric_limits<float>::infinity();
    float hi = -std::numeric_limits<float>::infinity();
    void add(float v) {
        if (!std::isfinite(v)) return;
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    void settle(float fallback) {
        if (!(lo <= hi)) lo = hi = fallback;
    }
    float normalize(float x) const {
        if (std::isnan(x) || x <= lo) return 0;
        if (x >= hi) return 1;
        return hi - lo < 1e-5f ? 0 : (x - lo) / (hi - lo);
    }
};

// NaN packs as 0, as a JS typed array stores it.
uint32_t pack_unorm(float v, int bits) {
    const float t = float((1u << bits) - 1), r = std::floor(v * t + 0.5f);
    return r >= 0 ? uint32_t(std::fmin(r, t)) : 0;
}

uint32_t pack_111011(float x, float y, float z) {
    return (pack_unorm(x, 11) << 21) | (pack_unorm(y, 10) << 11) | pack_unorm(z, 11);
}

// 2 bits for the largest component of (w, x, y, z), 10 for each other one.
uint32_t pack_rotation(const float* quat) {
    float a[4];
    normalize_quat(quat, a);
    int largest = 0;
    for (int k = 1; k < 4; ++k)
        if (std::fabs(a[k]) > std::fabs(a[largest])) largest = k;
    const float sign = a[largest] < 0 ? -1.0f : 1.0f;
    uint32_t result = uint32_t(largest);
    for (int k = 0; k < 4; ++k)
        if (k != largest)
            result = (result << 10) | pack_unorm(sign * a[k] * std::sqrt(0.5f) + 0.5f, 10);
    return result;
}

}  // namespace

std::unique_ptr<Decoder> open_compressed_ply(const std::string& path) {
    return std::make_unique<CompressedPlyDecoder>(path);
}

void write_compressed_ply(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o) {
    if (c.sh_degree > 3) throw std::runtime_error("compressed PLY stores at most 3 SH bands");
    const int64_t n = c.num, chunks = (n + kChunk - 1) / kChunk;
    const int K = int(c.dim_sh()) - 1, KC = int(c.coeffs());
    std::ostringstream h;
    h << "ply\nformat binary_little_endian 1.0\n";
    if (c.primitive == "mip" || c.primitive == "2dgs") h << "comment SplatRenderMode: " << c.primitive << "\n";
    if (o.y_up) h << "comment spirula_coordinate_system supersplat_y_up\n";
    h << "element chunk " << chunks << "\n";
    for (const char* p : kChunkProps) h << "property float " << p << "\n";
    h << "element vertex " << n << "\n";
    for (const char* p : kVertexProps) h << "property uint " << p << "\n";
    if (K) {
        h << "element sh " << n << "\n";
        for (int k = 0; k < 3 * K; ++k) h << "property uchar f_rest_" << k << "\n";
    }
    h << "end_header\n";
    const std::string header = h.str();

    const std::vector<uint32_t> order = morton_order(c.means.data(), n);
    report(o, 0.2);
    check_cancel(o);
    std::vector<uint8_t> out(header.size() + size_t(chunks) * 18 * 4 + size_t(n) * 16 + size_t(n) * 3 * K);
    std::memcpy(out.data(), header.data(), header.size());
    uint8_t* chunk_out = out.data() + header.size();
    uint8_t* vertex_out = chunk_out + size_t(chunks) * 18 * 4;
    uint8_t* sh_out = vertex_out + size_t(n) * 16;

#pragma omp parallel for schedule(dynamic, 64) num_threads(spirula::omp_threads())
    for (int64_t ci = 0; ci < chunks; ++ci) {
        const int64_t first = ci * kChunk, count = std::min<int64_t>(kChunk, n - first);
        Range pos[3], scale[3], color[3];
        float rgb[kChunk][3];
        for (int64_t j = 0; j < count; ++j) {
            const size_t i = order[size_t(first + j)];
            for (int a = 0; a < 3; ++a) {
                pos[a].add(c.means[i * 3 + a]);
                scale[a].add(std::clamp(c.scales[i * 3 + a], -20.0f, 20.0f));
                rgb[j][a] = c.features_dc[i * 3 + a] * kShC0 + 0.5f;
                color[a].add(rgb[j][a]);
            }
        }
        float bounds[18];
        for (int a = 0; a < 3; ++a) {
            pos[a].settle(0);
            scale[a].settle(-20);
            color[a].settle(0);
            bounds[a] = pos[a].lo; bounds[3 + a] = pos[a].hi;
            bounds[6 + a] = scale[a].lo; bounds[9 + a] = scale[a].hi;
            bounds[12 + a] = color[a].lo; bounds[15 + a] = color[a].hi;
        }
        std::memcpy(chunk_out + size_t(ci) * 72, bounds, 72);
        for (int64_t j = 0; j < count; ++j) {
            const size_t i = order[size_t(first + j)];
            const float* m = &c.means[i * 3];
            const float* s = &c.scales[i * 3];
            const bool valid = std::isfinite(m[0]) && std::isfinite(m[1]) && std::isfinite(m[2]);
            const uint32_t packed[4] = {
                pack_111011(pos[0].normalize(m[0]), pos[1].normalize(m[1]), pos[2].normalize(m[2])),
                pack_rotation(&c.quats[i * 4]),
                pack_111011(scale[0].normalize(std::clamp(s[0], -20.0f, 20.0f)),
                            scale[1].normalize(std::clamp(s[1], -20.0f, 20.0f)),
                            scale[2].normalize(std::clamp(s[2], -20.0f, 20.0f))),
                (pack_unorm(color[0].normalize(rgb[j][0]), 8) << 24) |
                    (pack_unorm(color[1].normalize(rgb[j][1]), 8) << 16) |
                    (pack_unorm(color[2].normalize(rgb[j][2]), 8) << 8) |
                    pack_unorm(valid ? sigmoid(c.opacities[i]) : 0.0f, 8)};
            std::memcpy(vertex_out + size_t(first + j) * 16, packed, 16);
            uint8_t* sh = sh_out + size_t(first + j) * 3 * K;
            for (int ch = 0; ch < 3; ++ch)
                for (int k = 0; k < K; ++k) {
                    const float v = c.features_sh[(i * KC + size_t(k)) * 3 + size_t(ch)] / 8 + 0.5f;
                    const float b = std::trunc(v * 256);
                    sh[ch * K + k] = b >= 0 ? uint8_t(std::fmin(b, 255.0f)) : 0;
                }
        }
    }
    report(o, 0.9);
    check_cancel(o);
    write_file(path, out);
}

}  // namespace spirula::codec
