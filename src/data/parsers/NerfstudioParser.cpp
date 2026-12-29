// NerfstudioParser.cpp -- transforms.json dataset reader for DatasetParser.h,
// with a self-contained PLY point-cloud reader. JSON via app/Json.h; no
// external dependencies.

#include "data/DatasetParser.h"
#include "i18n/catalog/Data.h"
#include "data/FastFloat.h"
#include "data/FileBytes.h"
#include "data/Json.h"
#include "data/parsers/DatasetPaths.h"

#include "core/CameraModel.h"   // camera_model_from_name (CUDA-free)
#include "data/DistortionFit.h"
#include "data/SourceCamera.h"
#include "sfm/core/Exif.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <new>
#include <stdexcept>
#include <string>

namespace dmsg = spirula::i18n::msg::data;

namespace fs = std::filesystem;

constexpr double kPi = 3.14159265358979323846;   // MSVC has no M_PI by default


// ===========================================================================
// PLY reader (ascii + binary_little_endian). Reads x/y/z (+ red/green/blue)
// from the "vertex" element; fixed-size properties only.
// ===========================================================================

namespace {

enum class PlyType { I8, U8, I16, U16, I32, U32, F32, F64 };

struct PlyProp { std::string name; PlyType type; };

size_t ply_type_size(PlyType t) {
    switch (t) {
        case PlyType::I8: case PlyType::U8: return 1;
        case PlyType::I16: case PlyType::U16: return 2;
        case PlyType::I32: case PlyType::U32: case PlyType::F32: return 4;
        case PlyType::F64: return 8;
    }
    return 0;
}

PlyType ply_type_from_name(const std::string& s) {
    if (s == "char"   || s == "int8")    return PlyType::I8;
    if (s == "uchar"  || s == "uint8")   return PlyType::U8;
    if (s == "short"  || s == "int16")   return PlyType::I16;
    if (s == "ushort" || s == "uint16")  return PlyType::U16;
    if (s == "int"    || s == "int32")   return PlyType::I32;
    if (s == "uint"   || s == "uint32")  return PlyType::U32;
    if (s == "float"  || s == "float32") return PlyType::F32;
    if (s == "double" || s == "float64") return PlyType::F64;
    throw std::runtime_error("PLY: unknown property type " + s);
}

double ply_read_scalar(const uint8_t* p, PlyType t) {
    switch (t) {
        case PlyType::I8:  return *(const int8_t*)p;
        case PlyType::U8:  return *(const uint8_t*)p;
        case PlyType::I16: { int16_t v; std::memcpy(&v, p, 2); return v; }
        case PlyType::U16: { uint16_t v; std::memcpy(&v, p, 2); return v; }
        case PlyType::I32: { int32_t v; std::memcpy(&v, p, 4); return v; }
        case PlyType::U32: { uint32_t v; std::memcpy(&v, p, 4); return v; }
        case PlyType::F32: { float v; std::memcpy(&v, p, 4); return v; }
        case PlyType::F64: { double v; std::memcpy(&v, p, 8); return v; }
    }
    return 0.0;
}

struct PlyElement {
    std::string name;
    int64_t count = 0;
    std::vector<PlyProp> props;
    bool has_list = false;
    size_t stride() const {
        size_t s = 0;
        for (const auto& p : props) s += ply_type_size(p.type);
        return s;
    }
};

// A whole, non-negative row count ("100", "+100", "100.0"), or -1.
int64_t ply_row_count(const std::string& s) {
    int64_t n = -1;
    const char* last = s.data() + s.size();
    auto [p, ec] = std::from_chars(s.data() + (s[0] == '+'), last, n);
    if (ec != std::errc()) return -1;
    if (p != last && *p == '.') p = std::find_if(p + 1, last, [](char c) { return c != '0'; });
    return p == last && n >= 0 ? n : -1;
}

std::vector<std::string> split_ws(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\t') j++;
        if (j > i) out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

}  // namespace


PlyVertexReader::PlyVertexReader(std::string bytes, std::string what)
    : bytes_(std::move(bytes)), what_(std::move(what)) {
    size_t pos = 0;
    auto header_line = [&]() {
        size_t nl = bytes_.find('\n', pos);
        if (nl == std::string::npos)
            throw std::runtime_error("PLY: truncated header in " + what_);
        std::string line = bytes_.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        pos = nl + 1;
        return line;
    };

    // ---- Header ------------------------------------------------------------
    if (header_line() != "ply")
        throw std::runtime_error("PLY: missing magic in " + what_);
    bool binary = false;
    std::vector<PlyElement> elements;
    for (;;) {
        auto tok = split_ws(header_line());
        if (tok.empty()) continue;
        if (tok[0] == "comment" || tok[0] == "obj_info") continue;
        if (tok[0] == "format") {
            if (tok.size() < 2) throw std::runtime_error("PLY: bad format line");
            if (tok[1] == "ascii") binary = false;
            else if (tok[1] == "binary_little_endian") binary = true;
            else throw std::runtime_error("PLY: unsupported format " + tok[1] +
                                          " (big-endian not supported)");
        } else if (tok[0] == "element") {
            if (tok.size() < 3) throw std::runtime_error("PLY: bad element line in " + what_);
            PlyElement e;
            e.name = tok[1];
            e.count = ply_row_count(tok[2]);
            elements.push_back(std::move(e));
        } else if (tok[0] == "property") {
            if (elements.empty()) throw std::runtime_error("PLY: property before element");
            const bool list = tok.size() > 1 && tok[1] == "list";
            if (tok.size() < (list ? 5u : 3u))
                throw std::runtime_error("PLY: bad property line");
            if (list) { elements.back().has_list = true; continue; }
            elements.back().props.push_back({tok[2], ply_type_from_name(tok[1])});
        } else if (tok[0] == "end_header") {
            break;
        }
    }

    // ---- Locate the vertex element ------------------------------------------
    const char* p = bytes_.data() + pos;
    const char* end = bytes_.data() + bytes_.size();
    // Rows the rest of the file can hold; n ascii values take at least 2n - 1 bytes.
    auto require_rows = [&](const PlyElement& el) {
        if (el.count < 0) throw std::runtime_error("PLY: bad element count in " + what_);
        const size_t left = (size_t)(end - p) + (binary ? 0 : 1);
        const size_t row = binary ? el.stride() : 2 * el.props.size();
        if ((uint64_t)el.count > left / std::max<size_t>(row, 1))
            throw std::runtime_error("PLY: truncated " + what_);
    };
    for (const auto& el : elements) {
        if (el.name != "vertex") {
            // Skip a preceding element; only possible with fixed-size props.
            if (el.has_list)
                throw std::runtime_error(
                    "PLY: list property before vertex element not supported in " + what_);
            require_rows(el);
            if (binary) {
                p += el.count * el.stride();
            } else {
                for (int64_t i = 0; i < el.count; i++) {
                    const char* nl = (const char*)std::memchr(p, '\n', end - p);
                    if (!nl) throw std::runtime_error("PLY: truncated " + what_);
                    p = nl + 1;
                }
            }
            continue;
        }
        if (el.has_list)
            throw std::runtime_error("PLY: list property in vertex element of " + what_);
        require_rows(el);
        binary_ = binary;
        count_ = el.count;
        data_ = (size_t)(p - bytes_.data());
        for (const PlyProp& prop : el.props) {
            names_.push_back(prop.name);
            types_.push_back((uint8_t)prop.type);
        }
        return;
    }
    throw std::runtime_error("PLY: no vertex element in " + what_);
}

int PlyVertexReader::column(const char* name) const {
    for (size_t i = 0; i < names_.size(); i++)
        if (names_[i] == name) return (int)i;
    return -1;
}

bool PlyVertexReader::is_float(int column) const {
    const PlyType t = (PlyType)types_.at(column);
    return t == PlyType::F32 || t == PlyType::F64;
}

void PlyVertexReader::each(const std::vector<int>& cols,
                           const std::function<void(const double*)>& row) const {
    const size_t nprops = names_.size();
    std::vector<size_t> offsets(nprops);
    size_t stride = 0;
    for (size_t i = 0; i < nprops; i++) {
        offsets[i] = stride;
        stride += ply_type_size((PlyType)types_[i]);
    }
    std::vector<double> v(cols.size());
    const char* p = bytes_.data() + data_;
    if (binary_) {
        for (int64_t i = 0; i < count_; i++) {
            const uint8_t* r = (const uint8_t*)p + (size_t)i * stride;
            for (size_t k = 0; k < cols.size(); k++)
                v[k] = ply_read_scalar(r + offsets[cols[k]], (PlyType)types_[cols[k]]);
            row(v.data());
        }
        return;
    }
    // strtod-walk: no per-row line/token allocations. strtod skips leading
    // whitespace (including newlines), so rows self-delimit.
    std::vector<double> vals(nprops);
    for (int64_t i = 0; i < count_; i++) {
        for (size_t k = 0; k < nprops; k++) {
            char* q;
            vals[k] = fast_strtod(p, &q);
            if (q == p) throw std::runtime_error("PLY: short ascii row in " + what_);
            p = q;
        }
        for (size_t k = 0; k < cols.size(); k++) v[k] = vals[cols[k]];
        row(v.data());
    }
}


ColmapPoints3D read_ply_points(const std::string& path) {
    // One read of the whole file: per-row stdio (worse still under
    // Emscripten's virtual FS) made large ascii clouds take tens of seconds.
    PlyVertexReader ply(spirula::read_file_bytes(path, "PLY"), path);

    int ix = ply.column("x"), iy = ply.column("y"), iz = ply.column("z");
    int ir = ply.column("red"), ig = ply.column("green"), ib = ply.column("blue");
    if (ix < 0 || iy < 0 || iz < 0)
        throw std::runtime_error("PLY: vertex element missing x/y/z in " + path);
    if (ir < 0 || ig < 0 || ib < 0)
        throw std::runtime_error("PLY: vertex element missing red/green/blue in " + path);

    // Colors stored as float/double are 0..1; integer types pass through.
    const double rgb_scale[3] = {ply.is_float(ir) ? 255.0 : 1.0,
                                 ply.is_float(ig) ? 255.0 : 1.0,
                                 ply.is_float(ib) ? 255.0 : 1.0};
    ColmapPoints3D pts;
    try {
        pts.xyz.resize(ply.count() * 3);
        pts.rgb.resize(ply.count() * 3);
    } catch (const std::bad_alloc&) {
        throw spirula::file_out_of_memory(
            path, (std::uintmax_t)ply.count() * 3 * (sizeof(double) + sizeof(uint8_t)));
    }
    int64_t i = 0;
    ply.each({ix, iy, iz, ir, ig, ib}, [&](const double* v) {
        for (int k = 0; k < 3; k++) {
            pts.xyz[i*3 + k] = v[k];
            pts.rgb[i*3 + k] =
                (uint8_t)std::min(std::max(v[3 + k] * rgb_scale[k], 0.0), 255.0);
        }
        i++;
    });
    return pts;
}


// ===========================================================================
// parse_nerfstudio_dataset
// ===========================================================================

namespace {

// transforms.json distortion keys. k4..k6 mean different things either side of
// the fisheye divide: on a perspective camera they are OpenCV's rational
// denominator, on a fisheye they are further theta-space radial terms.
struct RawDistortion {
    double k1, k2, k3, k4, k5, k6, p1, p2, sx1, sy1, b1, b2;
};

// frame-then-meta numeric lookup; throws when required and absent in both.
double frame_or_meta(const JsonValue& frame, const JsonValue& meta,
                     const char* key, bool required, double def = 0.0) {
    if (const JsonValue* v = frame.find(key)) return v->as_double(def);
    if (const JsonValue* v = meta.find(key))  return v->as_double(def);
    if (required)
        throw std::runtime_error(std::string("NerfstudioParser: missing '") +
                                 key + "' in frame and file header");
    return def;
}

// The two things no tier carries: a Metashape sensor skew (b2, off-diagonal
// where every tier's pixel map is diagonal) and OpenCV's rational radial. Both
// are fitted onto a tier and the images resampled -- unless the fit is exact.
struct LensFit {
    CameraModelType      model;
    CameraDistortionType tier;
    double fx, fy, cx, cy;
    float  coeffs[kCameraDistortionParams];
    RedistortSource source;   // source_model < 0 when the fit was exact
    // The one report line this fit earns, printed after the frame loop.
    std::string label;
    double skew_px = 0.0, max_px = 0.0;
    int    count = 0;
};

// Keyed on everything the fit depends on: a transforms.json repeats the same
// intrinsics on every frame and each fit is a least-squares solve.
using LensFitCache = std::map<std::string, LensFit>;

LensFit& fit_unsupported_lens(LensFitCache& cache, CameraModelType model,
                           bool rational,
                           double fx, double fy, double cx, double cy,
                           double skew_px, const float* coeffs,
                           double W, double H, const std::string& label) {
    RedistortSource src;
    src.source_model = srccam::kSkewed;
    src.params[0] = (float)fx; src.params[1] = (float)fy;
    src.params[2] = (float)cx; src.params[3] = (float)cy;
    src.params[4] = (float)skew_px;
    for (int k = 0; k < kCameraDistortionParams; k++)
        src.params[5 + k] = coeffs[k];
    src.params[13] = model == CameraModelType::FISHEYE   ? srccam::kSkewBaseFisheye
                   : model == CameraModelType::EQUISOLID ? srccam::kSkewBaseEquisolid
                                                         : srccam::kSkewBasePerspective;
    src.params[14] = rational ? srccam::kSkewRadialRational
                             : srccam::kSkewRadialPolynomial;

    std::string key((const char*)src.params, sizeof(src.params));
    key += std::string((const char*)&W, sizeof(W));
    key += std::string((const char*)&H, sizeof(H));
    auto it = cache.find(key);
    if (it != cache.end()) {
        it->second.count++;
        return it->second;
    }

    dsfit::SourceProject project =
        [&src](double x, double y, double z, double* u, double* v) {
            return srccam::project(src.source_model, src.params, x, y, z, u, v);
        };
    // A skew leaves the field of view alone, so the declared camera model is
    // still the right target. A rational denominator does not, so there the
    // model comes from what the fitter measures, as it does in ColmapParser.
    dsfit::FitResult fit = rational
        ? dsfit::fit_camera_auto(project, (int)W, (int)H)
        : dsfit::fit_camera(project, (int)W, (int)H, model);
    if (!fit.invertible || fit.samples == 0)
        fit = dsfit::fit_camera_auto(project, (int)W, (int)H);

    LensFit f{};
    f.model = fit.target.model;
    f.tier  = fit.target.distortion;
    f.fx = fit.target.fx; f.fy = fit.target.fy;
    f.cx = fit.target.cx; f.cy = fit.target.cy;
    for (int k = 0; k < kCameraDistortionParams; k++) f.coeffs[k] = fit.target.coeffs[k];
    f.label = label;
    f.skew_px = skew_px;
    f.max_px = fit.max_px;
    f.count = 1;
    if (fit.max_px >= dsfit::kExactFitPx) {
        f.source = src;
        f.source.fit_max_px = (float)fit.max_px;
    }
    return cache.emplace(std::move(key), f).first->second;
}

// One line per distinct fit rather than per frame; the counted form matches
// what ColmapParser reports for the same situation.
void print_lens_fits(const LensFitCache& cache) {
    for (const auto& [key, f] : cache) {
        (void)key;
        const char* mdl = camera_model_to_string(f.model);
        const char* dst = camera_distortion_to_string(f.tier);
        const bool redistorted = f.source.source_model >= 0;
        if (f.skew_px != 0.0) {
            if (redistorted)
                std::printf("%s\n", spirula::i18n::format(dmsg::camera_sensor_skew,
                    {f.label, f.skew_px, mdl, dst, f.max_px}).c_str());
        } else if (redistorted) {
            std::printf("%s\n", spirula::i18n::format(dmsg::camera_model_fitted,
                {std::string("FULL_OPENCV"), f.count, mdl, dst, f.max_px}).c_str());
        } else {
            std::printf("%s\n", spirula::i18n::format(dmsg::camera_model_fitted_exact,
                {std::string("FULL_OPENCV"), f.count, mdl, dst,
                 dsfit::kExactFitPx}).c_str());
        }
    }
}

// 3x3 inverse (adjugate); used for applied_transform^-1.
void invert3x3d(const double m[3][3], double out[3][3]) {
    double a = m[0][0], b = m[0][1], c = m[0][2],
           d = m[1][0], e = m[1][1], g = m[1][2],
           h = m[2][0], i = m[2][1], j = m[2][2];
    double det = a*(e*j - g*i) - b*(d*j - g*h) + c*(d*i - e*h);
    if (std::abs(det) < 1e-20)
        throw std::runtime_error("NerfstudioParser: singular applied_transform");
    double inv = 1.0 / det;
    out[0][0] = (e*j - g*i)*inv; out[0][1] = (c*i - b*j)*inv; out[0][2] = (b*g - c*e)*inv;
    out[1][0] = (g*h - d*j)*inv; out[1][1] = (a*j - c*h)*inv; out[1][2] = (c*d - a*g)*inv;
    out[2][0] = (d*i - e*h)*inv; out[2][1] = (b*h - a*i)*inv; out[2][2] = (a*e - b*d)*inv;
}

}  // namespace


std::string dsparse::nerfstudio_ply_path(const JsonValue& meta, const fs::path& root) {
    if (const JsonValue* v = meta.find("ply_file_path")) return v->as_string();
    for (const char* name : {"sparse_pc.ply", "pointcloud.ply"})
        if (spirula::stream_input::active() ? paths::regular(root / name) : fs::exists(root / name))
            return name;
    return {};
}

ParsedDataset parse_nerfstudio_dataset(const std::string& dataset_dir,
                                       const DatasetParserConfig& cfg) {
    const auto transforms_path = dsparse::paths::reference(dataset_dir, "transforms.json");
    if (!spirula::stream_input::active() && !fs::exists(transforms_path))
        throw std::runtime_error("NerfstudioParser: " + transforms_path.string() +
                                 " does not exist");
    JsonValue meta = json_parse_file(transforms_path.string());
    ParsedDataset ds = parse_nerfstudio_meta(meta, dataset_dir, cfg);
    dsparse::read_gauge(dataset_dir, ds);
    std::error_code ec;
    ds.edited_in_place = spirula::stream_input::exists(transforms_path.string() + ".orig", ec);
    return ds;
}

// Shared back-end: consumes an already-built transforms.json-shaped meta.
// The Metashape parser feeds this directly, mirroring Python's
// _parser_metashape_data -> _parse_nerfstudio_data(transforms[0]).
ParsedDataset parse_nerfstudio_meta(const JsonValue& meta,
                                    const std::string& dataset_dir,
                                    const DatasetParserConfig& cfg,
                                    const ColmapPoints3D* given_points) {
    fs::path root(dataset_dir);
    const auto* input = spirula::stream_input::active();
    if (input && (!cfg.seed_pointcloud.empty() || given_points))
        if (const auto* ply = meta.find("ply_file_path")) input->reference(root, ply->as_string());
    const JsonValue* jframes = meta.find("frames");
    if (!jframes || !jframes->is_array() || jframes->arr.empty())
        throw std::runtime_error("NerfstudioParser: no frames in transforms.json");

    // ---- Collect frames -------------------------------------------------
    struct Frame {
        const JsonValue* j;
        std::string file_path, abs, sort_key;
    };
    std::vector<Frame> frames;
    const auto image_dir = dsparse::paths::candidate(root, cfg.image_dir).string();
    for (const JsonValue& fr : jframes->arr) {
        const JsonValue* fp = fr.find("file_path");
        if (!fp && !input) continue;
        std::string file_path = fp ? fp->as_string() : std::string{};
        if (!cfg.image_names.empty()) {
            const auto candidate = dsparse::paths::candidate(root, file_path);
            if (!cfg.image_names.count(dsparse::relative_under(candidate.string(), image_dir))) continue;
        }
        if (input)
            for (const char* key : {"mask_path", "depth_file_path", "normal_file_path"})
                if (const JsonValue* v = fr.find(key)) input->reference(root, v->as_string());
        if (!fp) continue;
        const auto abs = dsparse::paths::reference(root, file_path).lexically_normal();
        if (cfg.require_image_files && fs::path(file_path).extension() == ".webp") {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         spirula::i18n::format(dmsg::image_format_unsupported,
                                               {file_path}).c_str());
            continue;
        }
        if (cfg.require_image_files && !input && !fs::is_regular_file(abs)) {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         spirula::i18n::format(dmsg::image_missing,
                                               {file_path}).c_str());
            continue;
        }
        frames.push_back({&fr, file_path, abs.string(), abs.generic_string()});
    }
    if (frames.empty())
        throw std::runtime_error("NerfstudioParser: no usable frames");
    std::sort(frames.begin(), frames.end(),
              [](const Frame& a, const Frame& b) { return a.sort_key < b.sort_key; });

    // ---- All-frame c2w -------------------------------------------------------
    auto read_c2w = [](const JsonValue& fr, double* out12) {
        const JsonValue* tm = fr.find("transform_matrix");
        if (!tm || !tm->is_array() || tm->arr.size() < 3)
            throw std::runtime_error("NerfstudioParser: bad transform_matrix");
        for (int r = 0; r < 3; r++) {
            const JsonValue& row = tm->arr[r];
            if (!row.is_array() || row.arr.size() < 4)
                throw std::runtime_error("NerfstudioParser: bad transform_matrix row");
            for (int c = 0; c < 4; c++) out12[r*4 + c] = row.arr[c].as_double();
        }
    };
    int64_t n_all = (int64_t)frames.size();
    std::vector<double> c2w_all(n_all * 12);
    std::vector<double> positions(n_all * 3);
    for (int64_t i = 0; i < n_all; i++) {
        read_c2w(*frames[i].j, &c2w_all[i*12]);
        for (int r = 0; r < 3; r++) positions[i*3 + r] = c2w_all[i*12 + r*4 + 3];
    }

    // ---- Outlier rejection ----------------------------------------------
    {
        std::vector<char> keep = dsparse::outlier_keep_mask(
            positions, n_all, cfg.outlier_threshold);
        std::vector<Frame> kept;
        std::vector<double> kept_c2w;
        for (int64_t i = 0; i < n_all; i++) {
            if (!keep[i]) continue;
            kept.push_back(frames[i]);
            kept_c2w.insert(kept_c2w.end(), &c2w_all[i*12], &c2w_all[i*12] + 12);
        }
        frames = std::move(kept);
        c2w_all = std::move(kept_c2w);
        n_all = (int64_t)frames.size();
    }

    // ---- Seed points ------------------------------------------------------
    ColmapPoints3D points;
    if (!cfg.seed_pointcloud.empty()) {
        points = dsparse::read_seed_pointcloud(dataset_dir, cfg.seed_pointcloud);
    } else if (given_points) {
        points = *given_points;
    } else {
        const std::string ply_rel = dsparse::nerfstudio_ply_path(meta, root);
        if (!ply_rel.empty() || (input && meta.find("ply_file_path"))) {
            const auto ply = dsparse::paths::reference(root, ply_rel);
            if (input || (cfg.require_image_files && !cfg.allow_missing_seed_pointcloud) ||
                fs::exists(ply))
                points = read_ply_points(ply.string());
        }
    }

    // Scene centering is measured in the frame before applied_transform.
    double A[3][3] = {{1,0,0},{0,1,0},{0,0,1}}, b[3] = {0, 0, 0};
    bool applied = false;
    if (const JsonValue* at = meta.find("applied_transform")) {
        for (int r = 0; r < 3; r++) {
            const JsonValue& row = at->arr.at(r);
            for (int c = 0; c < 3; c++) A[r][c] = row.arr.at(c).as_double();
            b[r] = row.arr.at(3).as_double();
        }
        for (int r = 0; r < 3 && !applied; r++)
            for (int c = 0; c < 3; c++)
                if (A[r][c] != (r == c ? 1.0 : 0.0) || b[r] != 0.0) { applied = true; break; }
    }
    std::vector<double> c2w_world = c2w_all;
    if (applied) {
        double Ai[3][3];
        invert3x3d(A, Ai);
        double bi[3];
        for (int r = 0; r < 3; r++)
            bi[r] = -(Ai[r][0]*b[0] + Ai[r][1]*b[1] + Ai[r][2]*b[2]);
        // c2w' = inv(T) @ c2w  (c2w has implicit bottom row 0 0 0 1)
        for (int64_t i = 0; i < n_all; i++) {
            const double* m = &c2w_all[i*12];
            double* out = &c2w_world[i*12];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++)
                    out[r*4 + c] = Ai[r][0]*m[0*4+c] + Ai[r][1]*m[1*4+c]
                                 + Ai[r][2]*m[2*4+c] + (c == 3 ? bi[r] : 0.0);
        }
        for (int64_t i = 0; i < points.num(); i++) {
            double* p = &points.xyz[i*3];
            double x = Ai[0][0]*p[0] + Ai[0][1]*p[1] + Ai[0][2]*p[2] + bi[0];
            double y = Ai[1][0]*p[0] + Ai[1][1]*p[1] + Ai[1][2]*p[2] + bi[1];
            double z = Ai[2][0]*p[0] + Ai[2][1]*p[1] + Ai[2][2]*p[2] + bi[2];
            p[0] = x; p[1] = y; p[2] = z;
        }
    }

    // ---- Centering, over ALL post-outlier frames and every point, still in
    // double. The same shift is A @ center + b in the transforms.json frame,
    // after which the map between the two frames is A alone. ----------------
    const auto [center_mode, center] =
        dsparse::parse_center(cfg, c2w_world.data(), n_all, points);
    double center_json[3];
    for (int r = 0; r < 3; r++)
        center_json[r] = A[r][0]*center[0] + A[r][1]*center[1] + A[r][2]*center[2] + b[r];
    for (int64_t i = 0; i < n_all; i++)
        for (int r = 0; r < 3; r++) {
            c2w_world[i*12 + r*4 + 3] -= center[r];
            c2w_all[i*12 + r*4 + 3]   -= center_json[r];
        }
    for (int64_t i = 0; i < points.num(); i++)
        for (int r = 0; r < 3; r++) points.xyz[i*3 + r] -= center[r];

    // ---- train_frame_scale + normalized-frame similarity (all post-outlier
    // frames, pre-split), in the transforms.json frame so the levelling
    // rotation stays relative to the file's own axes. -----------------------
    std::vector<std::string> all_paths(n_all);
    for (int64_t i = 0; i < n_all; i++) all_paths[i] = frames[i].abs;
    const std::vector<uint8_t> exif_o =
        dsparse::read_exif_orientations(cfg.exif_orientation, all_paths);
    // `apply` turns the pixels, so the levelling has nothing left to correct.
    const bool exif_level = cfg.exif_orientation == "orient" && !exif_o.empty();
    const bool exif_turn = cfg.exif_orientation == "apply" && !exif_o.empty();

    // gsplat's normalization reads the seed points, which are in the world
    // frame while c2w_all is in the file's: p_file = A p_world once the centre
    // is off (the translation b went with it above).
    const bool wants_points =
        cfg.orientation_method == "gsplat" || cfg.center_method == "gsplat";
    std::vector<double> points_file;
    if (wants_points) {
        points_file.resize((size_t)points.num() * 3);
        for (int64_t i = 0; i < points.num(); i++) {
            const double* p = &points.xyz[i*3];
            for (int r = 0; r < 3; r++)
                points_file[i*3 + r] = A[r][0]*p[0] + A[r][1]*p[1] + A[r][2]*p[2];
        }
    }

    double T_n_from_camera[16], R_align[9];
    bool gsplat_fell_back = false;
    double scale_factor = dsparse::compute_normalized_transform(
        c2w_all.data(), n_all, T_n_from_camera, R_align,
        exif_level ? exif_o.data() : nullptr,
        cfg.orientation_method, cfg.center_method, cfg.auto_scale_poses,
        points_file.data(), points.num(), &gsplat_fell_back);
    // train_to_normalized = inv(T_n_from_camera @ [A | 0])
    double T_n_from_train[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            double v = 0.0;
            for (int m = 0; m < 3; m++)
                v += T_n_from_camera[r*4 + m] * (c < 3 ? A[m][c] : 0.0);
            if (c == 3) v += T_n_from_camera[r*4 + 3];
            T_n_from_train[r*4 + c] = v;
        }

    // ---- eval_mode train subset ----------------------------------------------
    std::vector<std::string> names(n_all);
    for (int64_t i = 0; i < n_all; i++) names[i] = frames[i].file_path;
    std::vector<int64_t> subset = dsparse::train_subset(n_all, names, cfg);

    ParsedDataset ds;
    const int64_t N = (int64_t)subset.size();
    ds.num_cameras = N;
    ds.train_frame_scale = (float)(scale_factor != 0.0 ? 1.0 / scale_factor : 1.0);
    ds.pose_normalization_fell_back = gsplat_fell_back;
    ds.center = center;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) ds.raw_to_file[r * 4 + c] = A[r][c];
        ds.raw_to_file[r * 4 + 3] = b[r];
    }
    ds.center_mode = dsparse::kCenterModeNames[(int)center_mode];
    ds.points = std::move(points);
    ds.c2w.resize(N * 12);
    ds.intrins.resize(N * 4);
    ds.dist_coeffs.resize(N * kCameraDistortionParams);
    ds.camera_models.reserve(N);
    ds.camera_distortions.reserve(N);
    ds.image_filenames.reserve(N);
    ds.widths.reserve(N);
    ds.heights.reserve(N);

    // The per-image file lookups first, in parallel. A frame naming its own
    // auxiliary file gets "" here, which find_aux_files skips.
    std::vector<std::string> paths_n(N), mask_rel(N), depth_rel(N), normal_rel(N);
    for (int64_t j = 0; j < N; j++) {
        const Frame& F = frames[subset[j]];
        paths_n[j] = F.abs;
        std::string rel = dsparse::relative_under(F.abs, image_dir);
        if (rel.empty()) rel = dsparse::relative_under(F.abs, root.string());
        if (!F.j->find("mask_path")) mask_rel[j] = rel;
        if (!F.j->find("depth_file_path")) depth_rel[j] = rel;
        if (!F.j->find("normal_file_path")) normal_rel[j] = rel;
    }
    const std::vector<dsparse::ImageSize> sizes = dsparse::probe_image_sizes(cfg, paths_n);
    std::vector<std::string> mask_files =
        dsparse::find_aux_files(dsparse::paths::candidate(root, cfg.mask_dir).string(), mask_rel, "mask");
    std::vector<std::string> depth_files =
        dsparse::find_aux_files(dsparse::paths::candidate(root, cfg.depth_dir).string(), depth_rel, "depth");
    std::vector<std::string> normal_files =
        dsparse::find_aux_files(dsparse::paths::candidate(root, cfg.normal_dir).string(), normal_rel, "normal");
    bool any_mask = false, any_depth = false, any_normal = false;
    const int EQUIRECT_V = (int)camera_model_from_name("EQUIRECTANGULAR");
    const int PINHOLE_V  = (int)camera_model_from_name("PINHOLE");
    LensFitCache lens_fits;

    for (int64_t j = 0; j < N; j++) {
        const Frame& F = frames[subset[j]];
        const JsonValue& fr = *F.j;

        double fx = frame_or_meta(fr, meta, "fl_x", true);
        double fy = frame_or_meta(fr, meta, "fl_y", true);
        double cx = frame_or_meta(fr, meta, "cx", true);
        double cy = frame_or_meta(fr, meta, "cy", true);
        double W  = frame_or_meta(fr, meta, "w", true);
        double H  = frame_or_meta(fr, meta, "h", true);

        std::string model_name = "OPENCV";
        if (const JsonValue* v = fr.find("camera_model"))        model_name = v->as_string();
        else if (const JsonValue* v2 = meta.find("camera_model")) model_name = v2->as_string();
        // camera_model_from_name accepts exactly the COLMAP camera models.
        CameraModelType model = camera_model_from_name(model_name);
        if ((int)model < 0)
            throw std::runtime_error("NerfstudioParser: unsupported camera model " +
                                     model_name);

        RawDistortion rd{};
        auto get = [&](const char* key) {
            return frame_or_meta(fr, meta, key, false, 0.0);
        };
        rd.k1 = get("k1"); rd.k2 = get("k2"); rd.k3 = get("k3");
        rd.k4 = get("k4"); rd.k5 = get("k5"); rd.k6 = get("k6");
        rd.p1 = get("p1"); rd.p2 = get("p2");
        rd.sx1 = get("sx1"); rd.sy1 = get("sy1");
        rd.b1 = get("b1"); rd.b2 = get("b2");

        // b1/b2 arrive already converted, NOT as Metashape writes them:
        // metashape_utils.py (and MetashapeParser, which mirrors it) divides
        // both by fl_x, and swaps p1/p2 into OpenCV order on the way. So here
        // they are affinity and skew relative to fl_x. The affinity is an fx
        // correction and folds in exactly; the skew is off-diagonal, so it is
        // handled after the tier is known, below.
        const double skew_px = rd.b2 * fx;
        if (rd.b1 != 0.0) fx *= 1.0 + rd.b1;

        // An explicit "camera_distortion" resolves what k4 means; without one,
        // a perspective camera follows OpenCV (k4..k6 are the rational
        // denominator) and a fisheye follows Kannala-Brandt (k4 is radial).
        // MetashapeParser always writes the key, because its 4th radial term
        // would otherwise be read as a denominator.
        std::string hint;
        if (const JsonValue* v = fr.find("camera_distortion"))
            hint = v->as_string();
        else if (const JsonValue* v2 = meta.find("camera_distortion"))
            hint = v2->as_string();
        const bool hint_rational = hint == "RATIONAL";
        const bool hint_known =
            hint_rational || (int)camera_distortion_from_name(hint) >= 0;

        // b1/b2 are Metashape's affinity and skew and sx1/sy1 are thin-prism
        // terms; a rational camera has none of them, so their mere PRESENCE
        // resolves what k4 means for a file that omits "camera_distortion" --
        // which is what a transforms.json converted from Metashape looks like.
        // k5/k6 exist only in the rational model and decide on their own.
        auto has = [&](const char* key) {
            return fr.find(key) != nullptr || meta.find(key) != nullptr;
        };
        bool thin_prism_shaped =
            has("b1") || has("b2") || has("sx1") || has("sy1");

        bool fisheye = ((int)model != PINHOLE_V);
        // 1/(1 + 0) == 1, so an all-zero denominator is the k1..k3 polynomial
        // and needs no fit.
        bool rational = (hint_rational ||
                         (!hint_known && !fisheye &&
                          (rd.k5 != 0.0 || rd.k6 != 0.0 ||
                           (rd.k4 != 0.0 && !thin_prism_shaped)))) &&
                        (rd.k4 != 0.0 || rd.k5 != 0.0 || rd.k6 != 0.0);

        float raw[kCameraDistortionParams];
        if (rational) {
            raw[0] = (float)rd.k1; raw[1] = (float)rd.k2; raw[2] = (float)rd.k3;
            raw[3] = (float)rd.k4; raw[4] = (float)rd.k5; raw[5] = (float)rd.k6;
            raw[6] = (float)rd.p1; raw[7] = (float)rd.p2;
        } else {
            raw[0] = (float)rd.k1;  raw[1] = (float)rd.k2;
            raw[2] = (float)rd.k3;  raw[3] = (float)rd.k4;
            raw[4] = (float)rd.p1;  raw[5] = (float)rd.p2;
            raw[6] = (float)rd.sx1; raw[7] = (float)rd.sy1;
        }

        float* dst = &ds.dist_coeffs[j*kCameraDistortionParams];
        CameraDistortionType tier = CameraDistortionType::ThinPrism;
        if ((int)model == EQUIRECT_V) {
            // A panorama has no lens, so it has no skew either; b2 on one is
            // meaningless and ignored along with the rest of the coefficients.
            tier = CameraDistortionType::None;
            for (int k = 0; k < kCameraDistortionParams; k++) dst[k] = 0.0f;
        } else if (skew_px != 0.0 || rational) {
            const LensFit& f = fit_unsupported_lens(lens_fits, model, rational, fx, fy,
                                                 cx, cy, skew_px, raw, W, H, F.abs);
            model = f.model;
            tier  = f.tier;
            fx = f.fx; fy = f.fy; cx = f.cx; cy = f.cy;
            std::copy(f.coeffs, f.coeffs + kCameraDistortionParams, dst);
            if (f.source.source_model >= 0) {
                if (ds.redistort.empty()) ds.redistort.resize(N);
                ds.redistort[j] = f.source;
            }
        } else {
            std::copy(raw, raw + kCameraDistortionParams, dst);
        }
        ds.camera_distortions.push_back(
            (int32_t)camera_distortion_demote(tier, dst, dst));

        const int turns =
            exif_turn ? sfm::exifTransform(exif_o[subset[j]]).turns_cw : 0;
        if (exif_turn) {
            if (ds.exif_quarter_turns.empty()) ds.exif_quarter_turns.assign(N, 0);
            ds.exif_quarter_turns[j] = (uint8_t)turns;
        }
        dsparse::fit_camera_resolution(
            cfg, F.abs, sizes[j], W, H, fx, fy, cx, cy,
            ds.redistort.empty() ? nullptr : &ds.redistort[j], turns);

        // Equirectangular: canonical panorama intrinsics.
        if ((int)model == EQUIRECT_V) {
            fx = fy = W / (2.0 * kPi);
            cx = W / 2.0;
            cy = H / 2.0;
        }

        ds.camera_models.push_back((int32_t)model);
        ds.image_filenames.push_back(F.abs);
        ds.widths.push_back((int32_t)W);
        ds.heights.push_back((int32_t)H);
        ds.intrins[j*4 + 0] = (float)fx;
        ds.intrins[j*4 + 1] = (float)fy;
        ds.intrins[j*4 + 2] = (float)cx;
        ds.intrins[j*4 + 3] = (float)cy;
        for (int k = 0; k < 12; k++) ds.c2w[j*12 + k] = (float)c2w_world[subset[j]*12 + k];

        // Explicit frame paths win over the convention found above. Unlike the
        // Python parser's all-or-none, per-image absence is allowed ("" = none).
        if (const JsonValue* v = fr.find("mask_path"))
            mask_files[j] = dsparse::paths::candidate(root, v->as_string()).lexically_normal().string();
        if (const JsonValue* v = fr.find("depth_file_path"))
            depth_files[j] = dsparse::paths::candidate(root, v->as_string()).lexically_normal().string();
        if (const JsonValue* v = fr.find("normal_file_path"))
            normal_files[j] = dsparse::paths::candidate(root, v->as_string()).lexically_normal().string();
        any_mask   |= !mask_files[j].empty();
        any_depth  |= !depth_files[j].empty();
        any_normal |= !normal_files[j].empty();
    }
    if (any_mask)   ds.mask_filenames   = std::move(mask_files);
    if (any_depth)  ds.depth_filenames  = std::move(depth_files);
    if (any_normal) ds.normal_filenames = std::move(normal_files);
    print_lens_fits(lens_fits);

    double T_remap[16];
    dsparse::invert_affine4x4(T_n_from_train, T_remap);
    for (int k = 0; k < 16; k++) ds.train_to_normalized[k] = (float)T_remap[k];
    for (int k = 0; k < 9; k++) ds.normalized_rotation[k] = (float)R_align[k];

    // validation_fraction holds out part of the TRAIN set; the eval split is
    // already a held-out set, so it is all "train" from the DataManager's
    // point of view.
    dsparse::assign_val_split(
        ds, cfg.split == "eval" ? 0.0f : cfg.validation_fraction);
    return ds;
}
