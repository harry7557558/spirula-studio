// glTF binary with KHR_gaussian_splatting: one POINTS primitive whose
// attributes carry linear scale, opacity, an xyzw rotation and SH by degree
// and coefficient. Coordinates are the PLY's turned 180 degrees about Z, as
// splat-transform writes them; the reader turns them back.

#include "checkpoint/SplatCodecs.h"
#include "data/Json.h"
#include "data/JsonWrite.h"

#include <algorithm>
#include <cstring>
#include <istream>
#include <limits>
#include <map>
#include <tuple>

namespace spirula::codec {
namespace {

constexpr uint32_t kGlbMagic = 0x46546c67, kJsonChunk = 0x4e4f534a, kBinChunk = 0x004e4942;
constexpr int kFloat = 5126, kByte = 5120, kUnsignedByte = 5121, kShort = 5122, kUnsignedShort = 5123,
              kUnsignedInt = 5125;
constexpr const char* kExt = "KHR_gaussian_splatting";
constexpr const char* kYUpKey = "spirula_coordinate_system";

uint32_t le32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }

struct GaussianPrimitives {
    const JsonValue* primitive = nullptr;
    const JsonValue* extension = nullptr;
    int64_t mesh_index = -1;
    size_t count = 0;
};

GaussianPrimitives find_gaussian_primitives(const JsonValue& gltf) {
    GaussianPrimitives found;
    const JsonValue* meshes = gltf.find("meshes");
    if (!meshes) return found;
    static const std::string extension_name(kExt);
    for (size_t m = 0; m < meshes->arr.size(); ++m)
        if (const JsonValue* prims = meshes->arr[m].find("primitives"))
            for (const JsonValue& p : prims->arr)
                if (const JsonValue* exts = p.find("extensions"))
                    if (const JsonValue* ext = exts->find(extension_name))
                        found = {&p, ext, int64_t(m), found.count + 1};
    return found;
}

struct Accessor {
    const uint8_t* base = nullptr;
    size_t stride = 0;
    int type = kFloat, components = 1;
    bool normalized = false;

    // An unsigned integer component, exact above 2^24 where get() is not.
    uint32_t index(int64_t row) const {
        const uint8_t* p = base + size_t(row) * stride;
        if (type == kUnsignedByte) return p[0];
        if (type == kUnsignedShort) { uint16_t v; std::memcpy(&v, p, 2); return v; }
        uint32_t v;
        std::memcpy(&v, p, 4);
        return v;
    }

    float get(int64_t row, int c) const {
        const uint8_t* p = base + size_t(row) * stride;
        switch (type) {
        case kFloat: { float v; std::memcpy(&v, p + 4 * c, 4); return v; }
        case kByte: { const float v = float(int8_t(p[c])); return normalized ? std::fmax(v / 127, -1) : v; }
        case kUnsignedByte: { const float v = p[c]; return normalized ? v / 255 : v; }
        case kShort: { int16_t v; std::memcpy(&v, p + 2 * c, 2); return normalized ? std::fmax(v / 32767.0f, -1) : v; }
        case kUnsignedShort: { uint16_t v; std::memcpy(&v, p + 2 * c, 2); return normalized ? v / 65535.0f : v; }
        default: { uint32_t v; std::memcpy(&v, p + 4 * c, 4); return float(v); }
        }
    }
};

size_t component_bytes(int type) {
    switch (type) {
    case kByte: case kUnsignedByte: return 1;
    case kShort: case kUnsignedShort: return 2;
    case kFloat: case kUnsignedInt: return 4;
    default: return 0;
    }
}

int type_components(const std::string& t) {
    return t == "SCALAR" ? 1 : t == "VEC2" ? 2 : t == "VEC3" ? 3 : t == "VEC4" ? 4 : 0;
}

bool identity_node(const JsonValue& node) {
    auto all = [](const JsonValue* v, std::initializer_list<double> want) {
        if (!v) return true;
        if (!v->is_array() || v->arr.size() != want.size()) return false;
        size_t k = 0;
        for (double w : want)
            if (v->arr[k++].as_double(w + 1) != w) return false;
        return true;
    };
    return all(node.find("matrix"), {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}) &&
           all(node.find("translation"), {0, 0, 0}) && all(node.find("rotation"), {0, 0, 0, 1}) &&
           all(node.find("scale"), {1, 1, 1});
}

class GlbDecoder : public Decoder {
public:
    explicit GlbDecoder(const std::string& path) : _bytes(read_file(path)) {
        auto fail = [&](const std::string& why) { return std::runtime_error(path + ": " + why); };
        if (_bytes.size() < 20 || le32(_bytes.data()) != kGlbMagic) throw fail("not a GLB file");
        if (le32(_bytes.data() + 4) != 2) throw fail("only glTF 2 binaries are supported");
        const size_t length = std::min<size_t>(_bytes.size(), le32(_bytes.data() + 8));
        std::string json;
        size_t bin = 0, bin_size = 0;
        for (size_t at = 12; at + 8 <= length;) {
            const size_t size = le32(&_bytes[at]);
            const uint32_t type = le32(&_bytes[at + 4]);
            if (size > length - at - 8) throw fail("truncated GLB chunk");
            if (type == kJsonChunk && json.empty()) json.assign((const char*)&_bytes[at + 8], size);
            if (type == kBinChunk && !bin) { bin = at + 8; bin_size = size; }
            at += 8 + size;
        }
        if (json.empty()) throw fail("GLB has no JSON chunk");
        const JsonValue gltf = json_parse(json);

        const auto [primitive, extension, mesh_index, count_found] = find_gaussian_primitives(gltf);
        if (count_found != 1)
            throw fail("expected one " + std::string(kExt) + " primitive, found " + std::to_string(count_found));
        const JsonValue& ext = *extension;
        if (primitive->find("mode") && primitive->find("mode")->as_int(-1) != 0)
            throw fail("Gaussian primitive mode must be POINTS");
        const std::string kernel = ext.find("kernel") ? ext.find("kernel")->as_string() : "";
        const std::string space = ext.find("colorSpace") ? ext.find("colorSpace")->as_string() : "";
        const std::string projection = ext.find("projection") ? ext.find("projection")->as_string() : "perspective";
        const std::string sorting = ext.find("sortingMethod") ? ext.find("sortingMethod")->as_string() : "cameraDistance";
        if (kernel != "ellipse") throw fail("only the 'ellipse' Gaussian kernel is supported, not '" + kernel + "'");
        if (space != "srgb_rec709_display" && space != "lin_rec709_display")
            throw fail("unsupported Gaussian colour space '" + space + "'");
        if (projection != "perspective") throw fail("only perspective Gaussian projection is supported");
        if (sorting != "cameraDistance") throw fail("only camera-distance Gaussian sorting is supported");
        info.linear = space == "lin_rec709_display";

        if (const JsonValue* nodes = gltf.find("nodes")) {
            std::map<int64_t, int64_t> parent;
            for (size_t k = 0; k < nodes->arr.size(); ++k)
                if (const JsonValue* children = nodes->arr[k].find("children"))
                    for (const JsonValue& c : children->arr) parent[c.as_int(-1)] = int64_t(k);
            for (size_t k = 0; k < nodes->arr.size(); ++k) {
                const JsonValue* mesh = nodes->arr[k].find("mesh");
                if (!mesh || mesh->as_int(-1) != mesh_index) continue;
                if (nodes->arr[k].find("extensions") && nodes->arr[k].find("extensions")->find("EXT_mesh_gpu_instancing"))
                    throw fail("instanced Gaussian meshes are not supported");
                int64_t at = int64_t(k);
                for (size_t depth = 0; at >= 0 && depth <= nodes->arr.size(); ++depth) {
                    if (size_t(at) >= nodes->arr.size() || !identity_node(nodes->arr[size_t(at)]))
                        throw fail("Gaussian nodes with a transform are not supported");
                    const auto p = parent.find(at);
                    at = p == parent.end() ? -1 : p->second;
                }
            }
        }
        if (const JsonValue* asset = gltf.find("asset"))
            if (const JsonValue* extras = asset->find("extras"))
                if (const JsonValue* frame = extras->find(kYUpKey))
                    info.y_up = frame->as_string() == "supersplat_y_up";

        const JsonValue* attributes = primitive->find("attributes");
        if (!attributes) throw fail("Gaussian primitive has no attributes");
        auto accessor = [&](int64_t index, const std::string& name, const std::string& type) {
            const JsonValue* accessors = gltf.find("accessors");
            if (index < 0 || !accessors || size_t(index) >= accessors->arr.size())
                throw fail("missing accessor " + name);
            const JsonValue& a = accessors->arr[size_t(index)];
            if (a.find("sparse")) throw fail("sparse accessor " + name + " is not supported");
            Accessor out;
            out.type = int(a.find("componentType") ? a.find("componentType")->as_int() : 0);
            out.components = type_components(a.find("type") ? a.find("type")->as_string() : "");
            out.normalized = a.find("normalized") && a.find("normalized")->as_bool();
            const std::string have = a.find("type") ? a.find("type")->as_string() : "";
            if (have != type) throw fail(name + " must be " + type);
            const size_t element = component_bytes(out.type) * size_t(out.components);
            if (!element) throw fail(name + " has an unsupported component type");
            const int64_t count = a.find("count") ? a.find("count")->as_int(-1) : -1;
            const JsonValue* views = gltf.find("bufferViews");
            const int64_t view_index = a.find("bufferView") ? a.find("bufferView")->as_int(-1) : -1;
            if (count < 0 || !views || view_index < 0 || size_t(view_index) >= views->arr.size())
                throw fail(name + " has no buffer view");
            const JsonValue& view = views->arr[size_t(view_index)];
            if (view.find("buffer") && view.find("buffer")->as_int(-1) != 0) throw fail(name + " is not in the embedded buffer");
            // Each term is at most bin_size, so no sum below can wrap.
            auto bytes = [&](const JsonValue& o, const char* key, size_t def) {
                const double v = o.get_double(key, double(def));
                if (!(v >= 0 && v <= double(bin_size))) throw fail(name + " lies outside the buffer");
                return size_t(v);
            };
            const size_t view_offset = bytes(view, "byteOffset", 0);
            const size_t view_length = bytes(view, "byteLength", 0);
            const size_t offset = view_offset + bytes(a, "byteOffset", 0);
            out.stride = view.find("byteStride") ? bytes(view, "byteStride", 0) : element;
            if (out.stride < element) throw fail(name + " has an invalid byte stride");
            const size_t view_end = view_offset + view_length;
            if (view_end > bin_size || offset > view_end ||
                (count && (element > view_end - offset ||
                           uint64_t(count - 1) > (view_end - offset - element) / out.stride)))
                throw fail(name + " lies outside the buffer");
            out.base = _bytes.data() + bin + offset;
            return std::make_pair(out, count);
        };
        auto named = [&](const std::string& name, const std::string& type) {
            const JsonValue* index = attributes->find(name);
            if (!index) throw fail("missing attribute " + name);
            return accessor(index->as_int(-1), name, type);
        };
        auto check_types = [&](const Accessor& a, const std::string& name, std::initializer_list<int> types, bool normalized) {
            if (std::find(types.begin(), types.end(), a.type) == types.end())
                throw fail(name + " has an unsupported component type");
            if (a.type != kFloat && normalized && !a.normalized) throw fail(name + " must be normalized");
        };
        int64_t count = 0, c2 = 0;
        std::tie(_position, count) = named("POSITION", "VEC3");
        const std::string prefix = std::string(kExt) + ":";
        std::tie(_rotation, c2) = named(prefix + "ROTATION", "VEC4");
        if (c2 != count) throw fail("ROTATION count does not match POSITION");
        std::tie(_scale, c2) = named(prefix + "SCALE", "VEC3");
        if (c2 != count) throw fail("SCALE count does not match POSITION");
        std::tie(_opacity, c2) = named(prefix + "OPACITY", "SCALAR");
        if (c2 != count) throw fail("OPACITY count does not match POSITION");
        std::tie(_dc, c2) = named(prefix + "SH_DEGREE_0_COEF_0", "VEC3");
        if (c2 != count) throw fail("SH_DEGREE_0_COEF_0 count does not match POSITION");
        check_types(_position, "POSITION", {kFloat}, false);
        check_types(_rotation, "ROTATION", {kFloat, kByte, kShort}, true);
        check_types(_scale, "SCALE", {kFloat, kUnsignedByte, kUnsignedShort}, false);
        check_types(_opacity, "OPACITY", {kFloat, kUnsignedByte, kUnsignedShort}, true);
        check_types(_dc, "SH_DEGREE_0_COEF_0", {kFloat}, false);
        for (int degree = 1; degree <= 3; ++degree) {
            std::vector<Accessor> band;
            for (int k = 0; k <= 2 * degree; ++k) {
                const std::string name = prefix + "SH_DEGREE_" + std::to_string(degree) + "_COEF_" + std::to_string(k);
                if (!attributes->find(name)) break;
                band.push_back(named(name, "VEC3").first);
                check_types(band.back(), name, {kFloat}, false);
            }
            if (band.empty()) break;
            if (int(band.size()) != 2 * degree + 1) throw fail("incomplete SH degree " + std::to_string(degree));
            _sh.insert(_sh.end(), band.begin(), band.end());
            info.sh_degree = degree;
        }
        info.num = count;
        if (const JsonValue* indices = primitive->find("indices")) {
            std::tie(_indices, info.num) = accessor(indices->as_int(-1), "indices", "SCALAR");
            if (_indices.type == kFloat || _indices.type == kByte || _indices.type == kShort)
                throw fail("indices must be unsigned integers");
            _indexed = true;
            for (int64_t k = 0; k < info.num; ++k)
                if (_indices.index(k) >= uint64_t(count)) throw fail("GLB index out of range");
        }
        info.format = SplatFormat::Glb;
    }

    void read_row(int64_t i, SplatCloud& dst, int64_t at, bool want_sh) const override {
        if (_indexed) i = _indices.index(i);
        const size_t o = size_t(at);
        float* mean = &dst.means[o * 3];
        float* q = &dst.quats[o * 4];
        for (int a = 0; a < 3; ++a) {
            mean[a] = _position.get(i, a);
            dst.scales[o * 3 + size_t(a)] = std::log(_scale.get(i, a));
            dst.features_dc[o * 3 + size_t(a)] = _dc.get(i, a);
        }
        q[0] = _rotation.get(i, 3);
        for (int a = 0; a < 3; ++a) q[a + 1] = _rotation.get(i, a);
        dst.opacities[o] = logit(_opacity.get(i, 0));
        mean[0] = -mean[0];
        mean[1] = -mean[1];
        half_turn(q);
        if (!want_sh) return;
        const size_t K = _sh.size();
        for (size_t k = 0; k < K; ++k)
            for (int ch = 0; ch < 3; ++ch) {
                const float v = _sh[k].get(i, ch);
                dst.features_sh[(o * K + k) * 3 + size_t(ch)] = odd_m(int(k)) ? -v : v;
            }
    }

private:
    std::vector<uint8_t> _bytes;
    Accessor _position, _rotation, _scale, _opacity, _dc, _indices;
    std::vector<Accessor> _sh;
    bool _indexed = false;
};

}  // namespace

bool glb_has_gaussian_primitive(std::istream& file) {
    uint8_t header[20];
    if (!file.read(reinterpret_cast<char*>(header), sizeof header) || le32(header) != kGlbMagic ||
        le32(header + 4) != 2 || le32(header + 16) != kJsonChunk)
        return false;
    const uint32_t size = le32(header + 12);
    const std::streamoff json_end = std::streamoff(sizeof header) + size;
    const uint32_t length = le32(header + 8);
    if (json_end > length) return false;
    file.seekg(0, std::ios::end);
    if (file.tellg() < length) return false;
    file.seekg(sizeof header);
    std::string json(size, '\0');
    if (!file.read(json.data(), size)) return false;
    if (json.find(kExt) == std::string::npos && json.find("\\u") == std::string::npos)
        return false;
    return find_gaussian_primitives(json_parse(json)).count != 0;
}

std::unique_ptr<Decoder> open_glb(const std::string& path) { return std::make_unique<GlbDecoder>(path); }

void write_glb(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o) {
    if (c.sh_degree > 3) throw std::runtime_error("GLB stores at most 3 SH bands");
    if (c.num <= 0) throw std::runtime_error("a GLB cannot hold zero splats");
    const size_t n = size_t(c.num);
    const int K = int(c.dim_sh()) - 1, KC = int(c.coeffs());
    struct Segment {
        std::string name, type;
        int component;
        size_t offset, bytes;
        bool normalized;
    };
    std::vector<Segment> segments;
    size_t total = 0;
    auto add = [&](const std::string& name, const char* type, int component, size_t element, bool normalized = false) {
        segments.push_back({name, type, component, total, element * n, normalized});
        total += (element * n + 3) & ~size_t(3);
    };
    const std::string p = std::string(kExt) + ":";
    add("POSITION", "VEC3", kFloat, 12);
    add("COLOR_0", "VEC4", kUnsignedByte, 4, true);
    add(p + "ROTATION", "VEC4", kFloat, 16);
    add(p + "SCALE", "VEC3", kFloat, 12);
    add(p + "OPACITY", "SCALAR", kFloat, 4);
    add(p + "SH_DEGREE_0_COEF_0", "VEC3", kFloat, 12);
    for (int l = 1, k = 0; l <= c.sh_degree; ++l)
        for (int m = 0; m <= 2 * l; ++m, ++k)
            add(p + "SH_DEGREE_" + std::to_string(l) + "_COEF_" + std::to_string(m), "VEC3", kFloat, 12);
    if (total > size_t(std::numeric_limits<uint32_t>::max()) - (1u << 20))
        throw std::runtime_error("a GLB holds at most 4 GiB; this model needs more");
    std::vector<uint8_t> bin(total, 0);
    auto at = [&](int s, size_t row, size_t element) { return &bin[segments[size_t(s)].offset + row * element]; };

    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    bool any = false;
    for (size_t i = 0; i < n; ++i) {
        float mean[3] = {c.means[i * 3], c.means[i * 3 + 1], c.means[i * 3 + 2]}, q[4];
        normalize_quat(&c.quats[i * 4], q);
        mean[0] = -mean[0];
        mean[1] = -mean[1];
        half_turn(q);
        if (std::isfinite(mean[0]) && std::isfinite(mean[1]) && std::isfinite(mean[2])) {
            for (int a = 0; a < 3; ++a) {
                lo[a] = any ? std::min(lo[a], mean[a]) : mean[a];
                hi[a] = any ? std::max(hi[a], mean[a]) : mean[a];
            }
            any = true;
        }
        std::memcpy(at(0, i, 12), mean, 12);
        uint8_t* rgba = at(1, i, 4);
        for (int a = 0; a < 3; ++a) {
            const float v = std::round((c.features_dc[i * 3 + size_t(a)] * kShC0 + 0.5f) * 255);
            rgba[a] = v >= 0 ? uint8_t(std::fmin(v, 255.0f)) : 0;
        }
        const float alpha = sigmoid(c.opacities[i]);
        const float a8 = std::round(alpha * 255);
        rgba[3] = a8 >= 0 ? uint8_t(std::fmin(a8, 255.0f)) : 0;
        const float xyzw[4] = {q[1], q[2], q[3], q[0]};
        std::memcpy(at(2, i, 16), xyzw, 16);
        float scale[3];
        for (int a = 0; a < 3; ++a) scale[a] = std::exp(c.scales[i * 3 + size_t(a)]);
        std::memcpy(at(3, i, 12), scale, 12);
        std::memcpy(at(4, i, 4), &alpha, 4);
        std::memcpy(at(5, i, 12), &c.features_dc[i * 3], 12);
        for (int k = 0; k < K; ++k) {
            float v[3];
            for (int ch = 0; ch < 3; ++ch) {
                const float x = c.features_sh[(i * size_t(KC) + size_t(k)) * 3 + size_t(ch)];
                v[ch] = odd_m(k) ? -x : x;
            }
            std::memcpy(at(6 + k, i, 12), v, 12);
        }
        if ((i & 0xfffff) == 0) {
            report(o, 0.8 * double(i) / double(n));
            check_cancel(o);
        }
    }

    std::string js = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Spirula Studio\"";
    if (o.y_up) js += std::string(",\"extras\":{\"") + kYUpKey + "\":\"supersplat_y_up\"}";
    js += "},\"extensionsUsed\":[\"" + std::string(kExt) + "\"],\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
          "\"nodes\":[{\"mesh\":0}],\"buffers\":[{\"byteLength\":" + std::to_string(total) + "}],\"bufferViews\":[";
    for (size_t s = 0; s < segments.size(); ++s)
        js += std::string(s ? "," : "") + "{\"buffer\":0,\"byteOffset\":" + std::to_string(segments[s].offset) +
              ",\"byteLength\":" + std::to_string(segments[s].bytes) + ",\"target\":34962}";
    js += "],\"accessors\":[";
    for (size_t s = 0; s < segments.size(); ++s) {
        js += std::string(s ? "," : "") + "{\"bufferView\":" + std::to_string(s) + ",\"byteOffset\":0,\"componentType\":" +
              std::to_string(segments[s].component) + ",\"count\":" + std::to_string(n) + ",\"type\":\"" +
              segments[s].type + "\"";
        if (segments[s].normalized) js += ",\"normalized\":true";
        if (s == 0) {
            js += ",\"min\":[";
            for (int a = 0; a < 3; ++a) js += (a ? "," : "") + json_number_exact(lo[a]);
            js += "],\"max\":[";
            for (int a = 0; a < 3; ++a) js += (a ? "," : "") + json_number_exact(hi[a]);
            js += "]";
        }
        js += "}";
    }
    js += "],\"meshes\":[{\"primitives\":[{\"attributes\":{";
    for (size_t s = 0; s < segments.size(); ++s)
        js += std::string(s ? "," : "") + json_quote(segments[s].name) + ":" + std::to_string(s);
    js += std::string("},\"mode\":0,\"extensions\":{\"") + kExt + "\":{\"kernel\":\"ellipse\",\"colorSpace\":\"" +
          (o.linear ? "lin_rec709_display" : "srgb_rec709_display") +
          "\",\"sortingMethod\":\"cameraDistance\",\"projection\":\"perspective\"}}}]}]}";
    while (js.size() % 4) js += ' ';

    std::vector<uint8_t> out;
    out.reserve(28 + js.size() + bin.size());
    auto put32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) out.push_back(uint8_t(v >> (8 * k))); };
    put32(kGlbMagic);
    put32(2);
    put32(uint32_t(28 + js.size() + bin.size()));
    put32(uint32_t(js.size()));
    put32(kJsonChunk);
    out.insert(out.end(), js.begin(), js.end());
    put32(uint32_t(bin.size()));
    put32(kBinChunk);
    out.insert(out.end(), bin.begin(), bin.end());
    write_file(path, out);
}

}  // namespace spirula::codec
