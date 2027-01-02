// SplatPly.cpp -- see SplatPly.h.

#include "checkpoint/SplatPly.h"

#include "checkpoint/SplatCodecs.h"
#include "checkpoint/SplatPlyMetadata.h"
#include "checkpoint/SplatTransform.h"
#include "checkpoint/SplatYUp.h"
#include "checkpoint/RegionCameras.h"
#include "checkpoint/Resume.h"
#include "core/AtomicFile.h"
#include "core/BufferedFile.h"
#include "core/HardwareThreads.h"
#include "core/SphericalBeta.h"
#include "i18n/catalog/Data.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace spirula {

namespace {

// ---------------------------------------------------------------------------
// Header
// ---------------------------------------------------------------------------

enum class PlyType { F32, F64, I8, U8, I16, U16, I32, U32 };

struct PlyProp {
    std::string name;
    PlyType type = PlyType::F32;
    size_t offset = 0;      // bytes into a binary row
};

struct PlyHeader {
    bool ok = false;
    bool binary_le = false;
    bool ascii = false;
    bool y_up = false;
    bool has_up = false;
    float up[3] = {0, 0, 1};
    int64_t num_vertex = 0;
    std::string primitive;
    std::string region_camera_hash;
    std::vector<PlyProp> props;
    size_t row_bytes = 0;
    std::streampos data_start = 0;
};

size_t type_size(PlyType t) {
    switch (t) {
        case PlyType::F64: return 8;
        case PlyType::I8: case PlyType::U8: return 1;
        case PlyType::I16: case PlyType::U16: return 2;
        default: return 4;
    }
}

bool parse_type(const std::string& s, PlyType& out) {
    if (s == "float"  || s == "float32") { out = PlyType::F32; return true; }
    if (s == "double" || s == "float64") { out = PlyType::F64; return true; }
    if (s == "char"   || s == "int8")    { out = PlyType::I8;  return true; }
    if (s == "uchar"  || s == "uint8")   { out = PlyType::U8;  return true; }
    if (s == "short"  || s == "int16")   { out = PlyType::I16; return true; }
    if (s == "ushort" || s == "uint16")  { out = PlyType::U16; return true; }
    if (s == "int"    || s == "int32")   { out = PlyType::I32; return true; }
    if (s == "uint"   || s == "uint32")  { out = PlyType::U32; return true; }
    return false;
}

// Reads the header only. A malformed file comes back with ok == false rather
// than throwing, because is_splat_ply() asks about arbitrary files the user
// dropped on the window.
PlyHeader read_header(std::istream& f) {
    PlyHeader h;
    std::string line;
    if (!std::getline(f, line)) return h;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.rfind("ply", 0) != 0) return h;

    bool in_vertex = false;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ss(line);
        std::string tok;
        ss >> tok;
        if (tok == "format") {
            ss >> tok;
            h.binary_le = tok == "binary_little_endian";
            h.ascii = tok == "ascii";
        } else if (tok == "comment") {
            std::string tag;
            ss >> tag;
            if (tag == "spirula_roi_cameras") {
                std::string hash, extra;
                ss >> hash >> extra;
                if (!h.region_camera_hash.empty() || hash.empty() || !extra.empty()) hash = "invalid";
                h.region_camera_hash = std::move(hash);
            }
            if (line == "comment spirula_coordinate_system supersplat_y_up") h.y_up = true;
            if (tag == "spirula_up") {
                float u[3];
                if (ss >> u[0] >> u[1] >> u[2]) {
                    const float n = std::sqrt(u[0]*u[0] + u[1]*u[1] + u[2]*u[2]);
                    if (n > 1e-6f && std::isfinite(n)) {
                        for (int k = 0; k < 3; k++) h.up[k] = u[k] / n;
                        h.has_up = true;
                    }
                }
            }
            if (const auto primitive = primitive_from_ply_comment(line))
                h.primitive = *primitive;
        } else if (tok == "element") {
            std::string name;
            int64_t count = 0;
            ss >> name >> count;
            in_vertex = name == "vertex";
            if (in_vertex) h.num_vertex = count;
        } else if (tok == "property") {
            std::string type, name;
            ss >> type;
            // A list property (faces) has no fixed width; a splat PLY has
            // none, and one on the vertex element makes the row unstridable.
            if (type == "list") {
                if (in_vertex) return h;
                continue;
            }
            ss >> name;
            if (!in_vertex) continue;
            PlyProp p;
            if (!parse_type(type, p.type)) return h;
            p.name = name;
            p.offset = h.row_bytes;
            h.row_bytes += type_size(p.type);
            h.props.push_back(p);
        } else if (tok == "end_header") {
            h.data_start = f.tellg();
            h.ok = h.num_vertex >= 0 && !h.props.empty() && (h.binary_le || h.ascii);
            return h;
        }
    }
    return h;
}

int find_prop(const PlyHeader& h, const std::string& name) {
    for (size_t i = 0; i < h.props.size(); i++)
        if (h.props[i].name == name) return (int)i;
    return -1;
}

bool has_props(const PlyHeader& h, std::initializer_list<const char*> names) {
    for (const char* n : names)
        if (find_prop(h, n) < 0) return false;
    return true;
}

float read_scalar(const uint8_t* row, const PlyProp& p) {
    const uint8_t* q = row + p.offset;
    switch (p.type) {
        case PlyType::F32: { float v;    std::memcpy(&v, q, 4); return v; }
        case PlyType::F64: { double v;   std::memcpy(&v, q, 8); return (float)v; }
        case PlyType::I8:  { int8_t v;   std::memcpy(&v, q, 1); return (float)v; }
        case PlyType::U8:  { uint8_t v;  std::memcpy(&v, q, 1); return (float)v; }
        case PlyType::I16: { int16_t v;  std::memcpy(&v, q, 2); return (float)v; }
        case PlyType::U16: { uint16_t v; std::memcpy(&v, q, 2); return (float)v; }
        case PlyType::I32: { int32_t v;  std::memcpy(&v, q, 4); return (float)v; }
        case PlyType::U32: { uint32_t v; std::memcpy(&v, q, 4); return (float)v; }
    }
    return 0.0f;
}

// The SH degree an f_rest count encodes: 3 * ((deg+1)^2 - 1), or one slot more
// per channel, the pad resumed runs wrote until issue #121. Any other count
// would render nonsense if read.
int sh_degree_from_rest(int n_rest, const std::string& path) {
    if (n_rest == 0) return 0;
    if (n_rest % 3 != 0)
        throw std::runtime_error(path + ": " + std::to_string(n_rest) +
                                 " f_rest properties is not a multiple of 3");
    const int per_channel = n_rest / 3;
    for (int deg = 1; deg <= 4; deg++)
        if (per_channel == (deg + 1) * (deg + 1) - 1 ||
            per_channel == (deg + 1) * (deg + 1)) return deg;
    throw std::runtime_error(path + ": " + std::to_string(per_channel) +
                             " SH coefficients per channel is not a whole degree");
}

// The lobe count an sb_params count encodes: six floats per lobe.
int sb_lobes_from_params(int n_params, const std::string& path) {
    if (n_params % 6 != 0)
        throw std::runtime_error(path + ": " + std::to_string(n_params) +
                                 " sb_params properties is not a whole number "
                                 "of spherical-beta lobes (6 each)");
    if (n_params / 6 > ColorBasis::kMaxSbLobes)
        throw std::runtime_error(path + ": " + std::to_string(n_params / 6) +
                                 " spherical-beta lobes; at most " +
                                 std::to_string(ColorBasis::kMaxSbLobes) +
                                 " are supported");
    return n_params / 6;
}

}  // namespace


std::string splat_ply_header(int64_t vertices, const ColorBasis& basis,
                             const std::string& primitive, bool y_up, const std::string& region_camera_hash,
                             bool refinement_score, const float* up) {
    std::ostringstream h;
    h << "ply\n";
    h << "format binary_little_endian 1.0\n";
    if (!region_camera_hash.empty()) {
        if (!valid_region_camera_hash(region_camera_hash)) throw std::runtime_error("invalid partition camera metadata reference");
        h << "comment spirula_roi_cameras " << region_camera_hash << "\n";
    }
    if (primitive == "mip" || primitive == "2dgs") h << "comment SplatRenderMode: " << primitive << "\n";
    if (y_up) h << "comment spirula_coordinate_system supersplat_y_up\n";
    // In the frame read_splat_ply returns, which a Y-up file is turned back to.
    if (up) h << "comment spirula_up " << up[0] << " " << up[1] << " " << up[2] << "\n";
    h << "element vertex " << std::setfill('0') << std::setw(20) << vertices << "\n";
    h << "property float x\nproperty float y\nproperty float z\n";
    h << "property float nx\nproperty float ny\nproperty float nz\n";
    h << "property float f_dc_0\nproperty float f_dc_1\nproperty float f_dc_2\n";
    for (int j = 0; j < 3 * basis.sh_coeffs(); j++)
        h << "property float f_rest_" << j << "\n";
    for (int j = 0; j < sb::kLobeFloats * basis.sb_lobes; j++)
        h << "property float sb_params_" << j << "\n";
    h << "property float opacity\n";
    h << "property float scale_0\nproperty float scale_1\nproperty float scale_2\n";
    h << "property float rot_0\nproperty float rot_1\nproperty float rot_2\nproperty float rot_3\n";
    if (refinement_score) h << "property float refinement_score\n";
    h << "end_header\n";
    return h.str();
}

int splat_ply_row_floats(const ColorBasis& basis) {
    return 3 + 3 + 3 + 3 * basis.coeffs() + 1 + 3 + 4;
}

void splat_ply_put_rest(const float* rest, const ColorBasis& basis, float* out) {
    const int K = basis.sh_coeffs(), L = basis.sb_lobes;
    for (int ch = 0; ch < 3; ch++)
        for (int j = 0; j < K; j++)
            *out++ = rest[j * 3 + ch];
    const float* lobes = rest + 3 * K;
    for (int f = 0; f < sb::kLobeFloats; f++)
        for (int l = 0; l < L; l++)
            *out++ = lobes[l * sb::kLobeFloats + f];
}


bool is_splat_ply(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    PlyHeader h = read_header(f);
    if (!h.ok) return false;
    return (find_prop(h, "opacity_linear") >= 0 || find_prop(h, "opacity") >= 0) &&
           has_props(h, {"x", "y", "z", "scale_0", "scale_1", "scale_2",
                         "rot_0", "rot_1", "rot_2", "rot_3",
                         "f_dc_0", "f_dc_1", "f_dc_2"});
}


bool splat_ply_y_up(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return f && read_header(f).y_up;
}

bool splat_ply_up(const std::string& path, float up[3]) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    const PlyHeader h = read_header(f);
    if (!h.has_up) return false;
    for (int k = 0; k < 3; k++) up[k] = h.up[k];
    return true;
}


namespace {

// The vertex rows of a splat PLY, read front to back in runs: the one parser
// behind read_splat_ply and read_splat_ply_chunks.
class SplatRowReader {
public:
    SplatRowReader(const std::string& path, bool want_sh)
        : _path(path), _f(path, std::ios::binary) {
        if (!_f) throw std::runtime_error("cannot open " + path);
        _h = read_header(_f);
        if (!_h.ok) throw std::runtime_error(path + ": not a readable PLY");
        auto col = [&](const std::string& name) {
            int i = find_prop(_h, name);
            if (i < 0) throw std::runtime_error(path + ": missing property " + name +
                                                " (is this a 3D Gaussian Splatting PLY?)");
            return i;
        };
        _cx = col("x"); _cy = col("y"); _cz = col("z");
        for (int k = 0; k < 4; k++) _cq[k] = col("rot_" + std::to_string(k));
        for (int k = 0; k < 3; k++) _cs[k] = col("scale_" + std::to_string(k));
        _co = find_prop(_h, "opacity_linear");
        _linear_opacity = _co >= 0;
        if (!_linear_opacity) _co = col("opacity");
        for (int k = 0; k < 3; k++) _cd[k] = col("f_dc_" + std::to_string(k));

        // f_rest_<i>: red 0..K-1, then green, then blue (channel-major);
        // sb_params_<f * L + l>: field f of lobe l.
        if (want_sh) {
            for (int i = 0;; i++) {
                int c = find_prop(_h, "f_rest_" + std::to_string(i));
                if (c < 0) break;
                _crest.push_back(c);
            }
            for (int i = 0;; i++) {
                int c = find_prop(_h, "sb_params_" + std::to_string(i));
                if (c < 0) break;
                _csb.push_back(c);
            }
        }
        _shape.primitive = _h.primitive;
        _shape.region_camera_hash = _h.region_camera_hash;
        _shape.has_up = _h.has_up;
        for (int k = 0; k < 3; k++) _shape.up[k] = _h.up[k];
        _shape.sh_degree = sh_degree_from_rest((int)_crest.size(), path);
        _shape.sb_lobes = sb_lobes_from_params((int)_csb.size(), path);
        _shape.num = _h.num_vertex;
        _K_sh = _shape.dim_sh() - 1;        // SH coefficients past the DC
        _K = _shape.coeffs();
        _K_file = (int64_t)_crest.size() / 3;
        _vals.resize(_h.props.size());
        require_rows();
        _f.clear();
        _f.seekg(_h.data_start);
    }

    // The file's count, basis and primitive; no rows.
    const SplatCloud& shape() const { return _shape; }

    void read_sample(SplatCloud& dst, int64_t limit, const std::function<bool()>& cancelled) {
        if (cancelled && cancelled()) return;
        dst = shape();
        dst.num = std::min(dst.num, limit);
        size(dst, dst.num);
        // ASCII has no row offsets. Its preview uses the first rows.
        const int64_t block = dst.num == _h.num_vertex ? 4096 : std::clamp<int64_t>(dst.num / 1024, 32, 4096);
        for (int64_t i = 0; i < dst.num; i += block) {
            if (cancelled && cancelled()) { dst = {}; return; }
            if (_h.binary_le && dst.num < _h.num_vertex) {
                const int64_t row = (_h.num_vertex / dst.num) * i + (_h.num_vertex % dst.num) * i / dst.num;
                _f.seekg(_h.data_start + std::streamoff(row * _h.row_bytes));
            }
            read(dst, i, std::min(block, dst.num - i));
        }
    }

    // Sizes dst's arrays for n rows of this file's basis.
    void size(SplatCloud& dst, int64_t n) const {
        dst.means.resize((size_t)n * 3);
        dst.quats.resize((size_t)n * 4);
        dst.scales.resize((size_t)n * 3);
        dst.opacities.resize((size_t)n);
        dst.features_dc.resize((size_t)n * 3);
        dst.features_sh.resize(_K > 0 ? (size_t)(n * _K * 3) : 0);
    }

    // The next nr rows of the file into dst's rows [at, at + nr).
    void read(SplatCloud& dst, int64_t at, int64_t nr, int64_t ahead = 0) {
        if (_h.ascii) {
            for (int64_t i = 0; i < nr; i++) {
                for (size_t k = 0; k < _h.props.size(); k++)
                    if (!(_f >> _vals[k]))
                        throw std::runtime_error(_path + ": truncated vertex data");
                take(dst, at + i, _vals.data());
            }
            return;
        }
        // Row-blocked: one read() per vertex is most of a large model's load time.
        const int64_t kRows = std::max<int64_t>(1, std::min<int64_t>(nr, kFileBufferBytes / _h.row_bytes));
        const bool buffered = _pending.valid();
        if (buffered) _pending.get();
        _raw.resize((size_t)_h.row_bytes * kRows);
        _next.resize(_raw.size());
        auto read_next = [this](int64_t m) {
            _f.read((char*)_next.data(), (std::streamsize)(m * (int64_t)_h.row_bytes));
            if (!_f) throw std::runtime_error(_path + ": truncated vertex data");
        };
        if (!buffered) read_next(std::min(kRows, nr));
        for (int64_t done = 0; done < nr; done += kRows) {
            const int64_t m = std::min(kRows, nr - done);
            if (_pending.valid()) _pending.get();
            _raw.swap(_next);
            // Let the next run's first block arrive while the caller uploads this one.
            const int64_t next = done + m < nr ? nr - done - m : ahead;
            if (next > 0)
                _pending = std::async(std::launch::async, read_next, std::min(kRows, next));
#pragma omp parallel if(m >= 4096) num_threads(spirula::limit_threads(8))
            {
                std::vector<float> vals(_h.props.size());
#pragma omp for schedule(static)
                for (int64_t i = 0; i < m; i++) {
                    const uint8_t* r = _raw.data() + (size_t)i * _h.row_bytes;
                    for (size_t k = 0; k < _h.props.size(); k++)
                        vals[k] = read_scalar(r, _h.props[k]);
                    take(dst, at + done + i, vals.data());
                }
            }
        }
    }

private:
    // Before anything is sized by the header's count. An ascii value takes at least
    // 2 bytes with its separator; the last one may have none.
    void require_rows() {
        _f.clear();
        _f.seekg(0, std::ios::end);
        const int64_t body = std::streamoff(_f.tellg()) - std::streamoff(_h.data_start);
        const int64_t row = _h.ascii ? 2 * (int64_t)_h.props.size() : (int64_t)_h.row_bytes;
        const int64_t rows = std::max<int64_t>(0, body + (_h.ascii ? 1 : 0)) / row;
        if (_h.num_vertex > rows)
            throw std::runtime_error(i18n::format(i18n::msg::data::splat_file_cut_short,
                {_path, std::to_string(_h.num_vertex), std::to_string(rows)}));
    }

    void take(SplatCloud& out, int64_t i, const float* v) const {
        const int64_t K = _K, K_sh = _K_sh;
        const int L = _shape.sb_lobes;
        out.means[i*3+0] = v[_cx]; out.means[i*3+1] = v[_cy]; out.means[i*3+2] = v[_cz];
        for (int k = 0; k < 4; k++) out.quats[i*4+k] = v[_cq[k]];
        for (int k = 0; k < 3; k++) out.scales[i*3+k] = v[_cs[k]];
        out.opacities[i] = _linear_opacity ? codec::logit(v[_co]) : v[_co];
        for (int k = 0; k < 3; k++) out.features_dc[i*3+k] = v[_cd[k]];
        // Channel-major in the file, coefficient-major in the engine.
        for (int ch = 0; ch < 3 && K_sh > 0; ch++)
            for (int64_t j = 0; j < K_sh; j++)
                out.features_sh[(i * K + j) * 3 + ch] = v[_crest[(size_t)(ch * _K_file + j)]];
        float* lobes = L > 0 ? &out.features_sh[(size_t)((i * K + K_sh) * 3)] : nullptr;
        for (int f = 0; f < sb::kLobeFloats && L > 0; f++)
            for (int l = 0; l < L; l++)
                lobes[l * sb::kLobeFloats + f] = v[_csb[(size_t)(f * L + l)]];
        if (_h.y_up)
            _y_up.apply(&out.means[i*3], &out.quats[i*4],
                        K > 0 ? &out.features_sh[i*K*3] : nullptr, out.basis(), true);
    }

    SplatYUp _y_up;
    std::string _path;
    std::ifstream _f;
    PlyHeader _h;
    SplatCloud _shape;
    int _cx = 0, _cy = 0, _cz = 0, _cq[4] = {}, _cs[3] = {}, _co = 0, _cd[3] = {};
    bool _linear_opacity = false;
    std::vector<int> _crest, _csb;
    int64_t _K_sh = 0, _K = 0, _K_file = 0;
    std::vector<float> _vals;
    std::vector<uint8_t> _raw, _next;
    std::future<void> _pending;  // join before the buffers and stream on cancellation
};

}  // namespace

SplatCloud splat_ply_shape(const std::string& path) {
    return SplatRowReader(path, true).shape();
}

SplatCloud read_splat_ply(const std::string& path, bool want_sh) {
    SplatRowReader r(path, want_sh);
    SplatCloud out = r.shape();
    r.size(out, out.num);
    r.read(out, 0, out.num);
    return out;
}

SplatCloud read_splat_ply_sample(const std::string& path, int limit, bool want_sh,
                                 const std::function<bool()>& cancelled) {
    SplatRowReader reader(path, want_sh);
    SplatCloud sample;
    reader.read_sample(sample, std::max(0, limit), cancelled);
    return sample;
}

void read_splat_ply_chunks(
    const std::string& path, int64_t chunk_rows,
    const std::function<void(const SplatCloud&, int64_t, int64_t)>& fn, bool want_sh) {
    if (chunk_rows <= 0) throw std::runtime_error("read_splat_ply_chunks: chunk_rows <= 0");
    SplatRowReader r(path, want_sh);
    const int64_t total = r.shape().num;
    SplatCloud c = r.shape();
    for (int64_t first = 0; first < total; first += chunk_rows) {
        c.num = std::min(chunk_rows, total - first);
        r.size(c, c.num);
        r.read(c, 0, c.num, c.num >= 4096 ? total - first - c.num : 0);
        fn(c, first, total);
    }
}


void write_splat_ply_rows(const SplatCloud& c, std::ostream& ply, std::vector<float>& buf,
                              const uint8_t* keep, const SplatTransform* moved) {
    const ColorBasis basis = c.basis();
    const int64_t K = c.coeffs();
    const int row_floats = splat_ply_row_floats(basis);
    const int kRowsPerFlush = (int)std::max<size_t>(1, kFileBufferBytes / (row_floats * sizeof(float)));
    buf.resize((size_t)row_floats * kRowsPerFlush);
    int rows = 0;
    auto flush = [&] {
        if (!rows) return;
        ply.write(reinterpret_cast<const char*>(buf.data()),
                  (std::streamsize)rows * row_floats * sizeof(float));
        rows = 0;
    };
    const bool move = moved && !moved->is_identity();
    std::vector<float> sh((size_t)std::max<int64_t>(K, 1) * 3);
    for (int64_t i = 0; i < c.num; i++) {
        if (keep && !keep[i]) continue;
        float mean[3], quat[4], scale[3];
        for (int a = 0; a < 3; a++) mean[a] = c.means[(size_t)i * 3 + a];
        for (int a = 0; a < 3; a++) scale[a] = c.scales[(size_t)i * 3 + a];
        for (int a = 0; a < 4; a++) quat[a] = c.quats[(size_t)i * 4 + a];
        const float* rest = K > 0 ? &c.features_sh[(size_t)i * K * 3] : nullptr;
        if (move) {
            if (K > 0) std::copy(rest, rest + K * 3, sh.begin());
            moved->apply(mean, quat, scale, K > 0 ? sh.data() : nullptr);
            rest = sh.data();
        }
        float* row = buf.data() + (size_t)rows * row_floats;
        int p = 0;
        for (int a = 0; a < 3; a++) row[p++] = mean[a];
        row[p++] = 0.0f; row[p++] = 0.0f; row[p++] = 0.0f;   // nx ny nz
        for (int a = 0; a < 3; a++) row[p++] = c.features_dc[(size_t)i * 3 + a];
        if (K > 0) splat_ply_put_rest(rest, basis, row + p);
        p += 3 * (int)K;
        row[p++] = c.opacities[(size_t)i];
        for (int a = 0; a < 3; a++) row[p++] = scale[a];
        for (int a = 0; a < 4; a++) row[p++] = quat[a];
        if (++rows == kRowsPerFlush) flush();
    }
    flush();
    if (!ply) throw std::runtime_error("failed to write splat PLY rows");
}

void write_splat_ply(const SplatCloud& c, const std::string& path,
                     const uint8_t* keep, const SplatTransform* moved) {
    int64_t kept = c.num;
    if (keep) {
        kept = 0;
        for (int64_t i = 0; i < c.num; i++) kept += keep[i] ? 1 : 0;
    }
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    float up[3] = {c.up[0], c.up[1], c.up[2]};
    if (moved) moved->turn(up);
    AtomicOutputFile ply(resolve_output_symlink(path));
    ply.stream() << splat_ply_header(kept, c.basis(), c.primitive, false, "", false,
                                     c.has_up ? up : nullptr);
    std::vector<float> buffer;
    write_splat_ply_rows(c, ply.stream(), buffer, keep, moved);
    ply.close_checked();
    ply.commit();
}

void transform_splat_ply(const std::string& source, const std::string& destination,
                          const Sim3& transform) {
    std::error_code ec;
    if (fs::equivalent(source, destination, ec))
        throw std::runtime_error("splat PLY transform requires a separate output");
    SplatRowReader reader(source, true);
    SplatCloud chunk = reader.shape();
    const int64_t total = chunk.num;
    const int64_t chunk_rows = 65536;
    const SplatTransform moved(transform, chunk.basis());
    BufferedOutputFile ply(destination, std::ios::binary);
    std::vector<float> buffer;
    if (!ply) throw std::runtime_error("cannot open for writing: " + destination);
    float up[3] = {chunk.up[0], chunk.up[1], chunk.up[2]};
    moved.turn(up);
    ply << splat_ply_header(total, chunk.basis(), chunk.primitive, false, "", false,
                            chunk.has_up ? up : nullptr);
    for (int64_t first = 0; first < total; first += chunk_rows) {
        chunk.num = std::min(chunk_rows, total - first);
        reader.size(chunk, chunk.num);
        reader.read(chunk, 0, chunk.num);
        write_splat_ply_rows(chunk, ply, buffer, nullptr, &moved);
    }
    ply.close();
    if (!ply) throw std::runtime_error("write failed: " + destination);
}


std::pair<std::string, std::string> find_splat_ply(const std::string& path) {
    const fs::path p(path);
    std::error_code ec;
    if (fs::is_regular_file(p, ec) && p.extension() == ".ply") {
        const fs::path parent = p.parent_path();
        return {p.string(), parent.extension() == ".ckpt"
                                ? parent.parent_path().string() : parent.string()};
    }
    auto ply_in = [&](const fs::path& dir) -> fs::path {
        if (fs::is_regular_file(dir / "splat.ply", ec)) return dir / "splat.ply";
        fs::path candidate;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec) && it->path().extension() == ".ply" &&
                is_splat_ply(it->path().string())) {
                if (!candidate.empty()) return {};
                candidate = it->path();
            }
        }
        return ec ? fs::path{} : candidate;
    };
    if (p.extension() == ".tar" || fs::is_directory(p, ec)) {
        try {
            const auto checkpoint = ckpt::resolve_checkpoint(p);
            fs::path ply = checkpoint.tar_path;
            ply.replace_extension(".ply");
            if (!fs::is_regular_file(ply, ec)) ply = checkpoint.ckpt_dir / "splat.ply";
            if (fs::is_regular_file(ply, ec)) return {ply.string(), checkpoint.run_dir.string()};
        } catch (const std::exception&) {}
    }
    if (fs::is_regular_file(p / "splat.ply", ec))
        return {(p / "splat.ply").string(), p.extension() == ".ckpt"
                                                ? p.parent_path().string() : p.string()};
    if (fs::is_directory(p, ec)) {
        // A run directory: the newest checkpoint under it that has one.
        std::vector<fs::path> ckpts;
        for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string b = it->path().filename().string();
            if (it->is_directory(ec) &&
                (b.rfind("step-", 0) == 0 || b.find(".ckpt") != std::string::npos))
                ckpts.push_back(it->path());
        }
        std::sort(ckpts.begin(), ckpts.end());
        for (auto it = ckpts.rbegin(); it != ckpts.rend(); ++it)
            if (const fs::path ply = ply_in(*it); !ply.empty())
                return {ply.string(), p.string()};
        const fs::path named = p / (p.filename().string() + ".ply");
        if (fs::is_regular_file(named, ec) && is_splat_ply(named.string()))
            return {named.string(), p.string()};
        if (const fs::path ply = ply_in(p); !ply.empty())
            return {ply.string(), p.extension() == ".ckpt"
                                      ? p.parent_path().string() : p.string()};
    }
    throw std::runtime_error("no splat.ply found under " + path);
}

}  // namespace spirula
