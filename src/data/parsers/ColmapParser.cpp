// ColmapParser.cpp -- COLMAP-format reader for DatasetParser.h: the .bin/.txt
// readers, frame assembly and pose conventions. Shared bake helpers live in
// DatasetCommon.cpp.

#include "core/BufferedFile.h"
#include "core/HardwareThreads.h"
#include "core/ColmapBinaryExtent.h"
#include "data/DatasetParser.h"
#include "i18n/catalog/Data.h"
#include "data/FastFloat.h"
#include "data/FileBytes.h"
#include "data/parsers/ColmapImageText.h"

#include "core/CameraModel.h"   // camera_model_from_name (CUDA-free)
#include "data/DistortionFit.h"
#include "data/ImageDiscovery.h"
#include "data/SourceCamera.h"
#include "data/parsers/DatasetPaths.h"
#include "sfm/core/Exif.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

constexpr double kPi = 3.14159265358979323846;   // MSVC has no M_PI by default


// ===========================================================================
// Little-endian binary readers
// ===========================================================================

namespace {

using namespace spirula::colmap_binary;

#ifdef _WIN32
using FileOffset = int64_t;
constexpr auto seek_file = _fseeki64;
constexpr auto tell_file = _ftelli64;
#else
using FileOffset = off_t;
constexpr auto seek_file = fseeko;
constexpr auto tell_file = ftello;
#endif

uint64_t binary_file_size(FILE* f, const std::string& path) {
    if (!f) throw std::runtime_error("ColmapParser: cannot open " + path);
    if (seek_file(f, 0, SEEK_END) == 0) {
        const auto size = tell_file(f);
        if (size >= 0 && seek_file(f, 0, SEEK_SET) == 0) return static_cast<uint64_t>(size);
    }
    throw std::runtime_error("ColmapParser: cannot size " + path);
}

// Its own buffer: a seek through stdio drops stdio's, and points3D.bin is a
// few small fields and a skip per point. Keep `buffer` small where the skips
// are long, or the reader reads what it skips.
struct BinReader {
    struct CloseFile {
        void operator()(FILE* file) const { std::fclose(file); }
    };

    std::unique_ptr<FILE, CloseFile> f;
    ByteBudget budget;
    std::vector<uint8_t> buf;
    size_t pos = 0, end = 0;

    explicit BinReader(const std::string& p, size_t buffer = spirula::kFileBufferBytes)
        : f(std::fopen(p.c_str(), "rb")), budget(p, binary_file_size(f.get(), p)),
          buf(buffer) {}

    void need(size_t n) {
        if (end - pos >= n) return;
        budget.require(n);
        std::memmove(buf.data(), buf.data() + pos, end - pos);
        end -= pos;
        pos = 0;
        const size_t refill = static_cast<size_t>(
            std::min<uint64_t>(buf.size() - end, budget.remaining() - end));
        if (std::fread(buf.data() + end, 1, refill, f.get()) != refill) budget.truncated();
        end += refill;
    }

    template <typename T>
    T read() {
        // COLMAP files are little-endian; so is every platform we target.
        need(sizeof(T));
        T v;
        std::memcpy(&v, buf.data() + pos, sizeof(T));
        pos += static_cast<size_t>(budget.take(sizeof(T)));
        return v;
    }
    void skip(uint64_t count, uint64_t width = 1, uint64_t tail = 0) {
        budget.skip(count, width, tail, [&](uint64_t bytes) {
            const size_t buffered = end - pos;
            if (bytes <= buffered) { pos += static_cast<size_t>(bytes); return; }
            if (seek_file(f.get(), static_cast<FileOffset>(bytes - buffered), SEEK_CUR) != 0)
                budget.truncated();
            pos = end = 0;
        });
    }
    std::string read_cstring(uint64_t tail) {
        std::string s;
        for (;;) {
            budget.require(1, 1, tail);
            need(1);
            const uint8_t* b = buf.data() + pos;
            const size_t available = static_cast<size_t>(
                std::min<uint64_t>(end - pos, budget.remaining() - tail));
            const auto* z = static_cast<const uint8_t*>(std::memchr(b, 0, available));
            const size_t n = z ? static_cast<size_t>(z - b) : available;
            pos += static_cast<size_t>(budget.take(n + (z != nullptr), 1, tail));
            s.append(reinterpret_cast<const char*>(b), n);
            if (z) return s;
        }
    }
};

// COLMAP model id -> (name, num_params). Matches colmap/src/colmap/sensor/models.h
// (CameraModelId + each model's params_info).
struct ColmapModelInfo { const char* name; int num_params; };
const std::map<int, ColmapModelInfo>& colmap_model_table() {
    static const std::map<int, ColmapModelInfo> t = {
        {0,  {"SIMPLE_PINHOLE", 3}},
        {1,  {"PINHOLE", 4}},
        {2,  {"SIMPLE_RADIAL", 4}},
        {3,  {"RADIAL", 5}},
        {4,  {"OPENCV", 8}},
        {5,  {"OPENCV_FISHEYE", 8}},
        {6,  {"FULL_OPENCV", 12}},
        {7,  {"FOV", 5}},
        {8,  {"SIMPLE_RADIAL_FISHEYE", 4}},
        {9,  {"RADIAL_FISHEYE", 5}},
        {10, {"THIN_PRISM_FISHEYE", 12}},
        {11, {"RAD_TAN_THIN_PRISM_FISHEYE", 16}},
        {12, {"SIMPLE_DIVISION", 4}},
        {13, {"DIVISION", 5}},
        {14, {"SIMPLE_FISHEYE", 3}},
        {15, {"FISHEYE", 4}},
        {16, {"EUCM", 6}},
        {17, {"EQUIRECTANGULAR", 2}},
    };
    return t;
}

int colmap_model_id(const std::string& name) {
    for (const auto& [id, info] : colmap_model_table())
        if (name == info.name) return id;
    return -1;
}

}  // namespace


// Whether an editor save has replaced any of the model's files.
static bool has_edit_originals(const std::string& recon_dir) {
    std::error_code ec;
    for (const char* name : {"images.bin", "images.txt", "points3D.bin",
                             "points3D.txt", "frames.bin"})
        if (spirula::stream_input::exists(fs::path(recon_dir) / (std::string(name) + ".orig"), ec))
            return true;
    return false;
}

std::map<int32_t, ColmapCamera> read_cameras_binary(const std::string& recon_dir) {
    BinReader r(recon_dir + "/cameras.bin");
    std::map<int32_t, ColmapCamera> cameras;
    uint64_t n = r.read<uint64_t>();
    r.budget.require(n, kCameraMinBytes);
    for (uint64_t i = 0; i < n; i++) {
        ColmapCamera cam;
        cam.camera_id = r.read<int32_t>();
        int model_id  = r.read<int32_t>();
        cam.width     = r.read<uint64_t>();
        cam.height    = r.read<uint64_t>();
        auto it = colmap_model_table().find(model_id);
        if (it == colmap_model_table().end())
            throw std::runtime_error("ColmapParser: unknown camera model id " +
                                     std::to_string(model_id));
        r.budget.allocate(it->second.num_params, sizeof(double), (n - i - 1) * kCameraMinBytes,
                          [&](uint64_t count) { cam.params.resize(static_cast<size_t>(count)); });
        cam.model = it->second.name;
        for (auto& p : cam.params) p = r.read<double>();
        cameras[cam.camera_id] = std::move(cam);
    }
    return cameras;
}

std::map<int32_t, ColmapImage> read_images_binary(const std::string& recon_dir) {
    BinReader r(recon_dir + "/images.bin", 4096);   // skips 2D points
    std::map<int32_t, ColmapImage> images;
    uint64_t n = r.read<uint64_t>();
    r.budget.require(n, kImageMinBytes);
    for (uint64_t i = 0; i < n; i++) {
        ColmapImage im;
        im.image_id = r.read<int32_t>();
        for (auto& q : im.qvec) q = r.read<double>();
        for (auto& t : im.tvec) t = r.read<double>();
        im.camera_id = r.read<int32_t>();
        const uint64_t tail = (n - i - 1) * kImageMinBytes;
        im.name = r.read_cstring(tail + sizeof(uint64_t));
        uint64_t num_points2D = r.read<uint64_t>();
        r.skip(num_points2D, kObservationBytes, tail);
        images[im.image_id] = std::move(im);
    }
    return images;
}

ColmapPoints3D read_points3D_binary(const std::string& recon_dir) {
    BinReader r(recon_dir + "/points3D.bin");
    ColmapPoints3D pts;
    uint64_t n = r.read<uint64_t>();
    r.budget.allocate(n, kPointMinBytes, 0, [&](uint64_t count) {
        if (count > std::min(pts.xyz.max_size(), pts.rgb.max_size()) / 3)
            throw std::length_error("COLMAP point table exceeds vector capacity");
        const size_t values = static_cast<size_t>(count * 3);
        pts.xyz.reserve(values);
        pts.rgb.reserve(values);
    });
    for (uint64_t i = 0; i < n; i++) {
        r.skip(sizeof(uint64_t));                       // point3D_id
        for (int k = 0; k < 3; k++) pts.xyz.push_back(r.read<double>());
        for (int k = 0; k < 3; k++) pts.rgb.push_back(r.read<uint8_t>());
        r.skip(sizeof(double));                         // reprojection error
        uint64_t track_len = r.read<uint64_t>();
        r.skip(track_len, kTrackEntryBytes, (n - i - 1) * kPointMinBytes);
    }
    return pts;
}


// ===========================================================================
// Text-format readers
// ===========================================================================

namespace {

struct TextReader {
    std::string data;
    size_t pos = 0;

    explicit TextReader(const std::string& p)
        : data(spirula::read_file_bytes(p, "ColmapParser")) {}
    // next non-comment, non-empty line; false at EOF
    bool next_line(const char** s, const char** e, bool trim_end = true) {
        while (pos < data.size()) {
            size_t eol = data.find('\n', pos);
            if (eol == std::string::npos) eol = data.size();
            size_t b = pos, t = eol;
            pos = eol + 1;
            while (b < t && (data[b]==' '||data[b]=='\t'||data[b]=='\r')) b++;
            while (trim_end && t > b && (data[t-1]=='\r'||data[t-1]==' '||data[t-1]=='\t')) t--;
            if (b >= t || data[b] == '#') continue;
            *s = data.c_str() + b;
            *e = data.c_str() + t;
            return true;
        }
        return false;
    }
    // consume exactly one raw line (an empty POINTS2D line still counts)
    void skip_raw_line() {
        size_t eol = data.find('\n', pos);
        pos = (eol == std::string::npos) ? data.size() : eol + 1;
    }
};

}  // namespace

std::map<int32_t, ColmapCamera> read_cameras_text(const std::string& recon_dir) {
    TextReader r(recon_dir + "/cameras.txt");
    std::map<int32_t, ColmapCamera> cameras;
    const char *s, *e;
    while (r.next_line(&s, &e)) {
        ColmapCamera cam;
        char* p;
        cam.camera_id = (int32_t)std::strtol(s, &p, 10);
        while (p < e && std::isspace((unsigned char)*p)) p++;
        const char* m0 = p;
        while (p < e && !std::isspace((unsigned char)*p)) p++;
        cam.model.assign(m0, (size_t)(p - m0));
        cam.width  = std::strtoull(p, &p, 10);
        cam.height = std::strtoull(p, &p, 10);
        for (;;) {
            char* q;
            double v = fast_strtod(p, &q);
            if (q == p || q > e) break;      // no more params on this line
            cam.params.push_back(v);
            p = q;
        }
        if (cam.model.empty())
            throw std::runtime_error("ColmapParser: malformed cameras.txt line");
        cameras[cam.camera_id] = std::move(cam);
    }
    return cameras;
}

std::map<int32_t, ColmapImage> read_images_text(const std::string& recon_dir) {
    TextReader r(recon_dir + "/images.txt");
    std::map<int32_t, ColmapImage> images;
    const char *s, *e;
    while (r.next_line(&s, &e, /*trim_end=*/false)) {
        spirula::ColmapImageTextRow row;
        if (!spirula::parse_colmap_image_text_row(
                std::string_view(s, (size_t)(e - s)), row))
            throw std::runtime_error("ColmapParser: malformed images.txt line");
        r.skip_raw_line();                   // POINTS2D[] line (may be empty)
        images[row.image_id] = ColmapImage{row.image_id, row.qvec, row.tvec, row.camera_id,
                                           std::string(row.name)};
    }
    return images;
}

ColmapPoints3D read_points3D_text(const std::string& recon_dir) {
    TextReader r(recon_dir + "/points3D.txt");
    ColmapPoints3D pts;
    const char *s, *e;
    while (r.next_line(&s, &e)) {
        char* p;
        fast_strtol(s, &p);                  // point3D_id
        for (int k = 0; k < 3; k++) pts.xyz.push_back(fast_strtod(p, &p));
        for (int k = 0; k < 3; k++) pts.rgb.push_back((uint8_t)fast_strtol(p, &p));
        // reprojection error + track: rest of line, skipped
    }
    return pts;
}


// ===========================================================================
// COLMAP camera model -> (CameraModelType, CameraDistortionType, coefficients)
//
// The six with no exact tier are fitted onto one, and COLMAP's parameter ORDER
// is not ours -- it interleaves p1,p2 between k2 and k3 (models.h).
// ===========================================================================

namespace {

struct BakedIntrins {
    float fx, fy, cx, cy;
    CameraModelType      model      = CameraModelType::PINHOLE;
    CameraDistortionType distortion = CameraDistortionType::None;
    std::array<float, kCameraDistortionParams> dist{};
    RedistortSource      source;      // source_model < 0 unless fitted
};

BakedIntrins bake_colmap_intrins(const ColmapCamera& cam) {
    const auto& p = cam.params;
    auto P = [&](size_t i) { return (float)p[i]; };
    auto need = [&](size_t n) {
        if (p.size() < n)
            throw std::runtime_error(
                "ColmapParser: camera model " + cam.model + " needs " +
                std::to_string(n) + " parameters, got " +
                std::to_string(p.size()));
    };
    BakedIntrins o;

    // ---- one focal length, principal point, no distortion ----------------
    if (cam.model == "SIMPLE_PINHOLE") {
        need(3); o.fx = o.fy = P(0); o.cx = P(1); o.cy = P(2);
    } else if (cam.model == "PINHOLE") {
        need(4); o.fx = P(0); o.fy = P(1); o.cx = P(2); o.cy = P(3);
    } else if (cam.model == "SIMPLE_FISHEYE") {
        need(3); o.fx = o.fy = P(0); o.cx = P(1); o.cy = P(2);
        o.model = CameraModelType::FISHEYE;
    } else if (cam.model == "FISHEYE") {
        need(4); o.fx = P(0); o.fy = P(1); o.cx = P(2); o.cy = P(3);
        o.model = CameraModelType::FISHEYE;

    // ---- radial-only, one focal length -> OpenCV tier with zero p1,p2 ----
    } else if (cam.model == "SIMPLE_RADIAL" || cam.model == "RADIAL" ||
               cam.model == "SIMPLE_RADIAL_FISHEYE" || cam.model == "RADIAL_FISHEYE") {
        bool two = (cam.model == "RADIAL" || cam.model == "RADIAL_FISHEYE");
        need(two ? 5 : 4);
        o.fx = o.fy = P(0); o.cx = P(1); o.cy = P(2);
        o.distortion = CameraDistortionType::OpenCV;
        o.dist[0] = P(3);                       // k1
        if (two) o.dist[1] = P(4);              // k2
        if (cam.model == "SIMPLE_RADIAL_FISHEYE" || cam.model == "RADIAL_FISHEYE")
            o.model = CameraModelType::FISHEYE;

    // ---- fx, fy, cx, cy + k1 k2 p1 p2 ------------------------------------
    } else if (cam.model == "OPENCV") {
        need(8);
        o.fx = P(0); o.fy = P(1); o.cx = P(2); o.cy = P(3);
        o.distortion = CameraDistortionType::OpenCV;
        o.dist[0] = P(4); o.dist[1] = P(5);     // k1 k2
        o.dist[2] = P(6); o.dist[3] = P(7);     // p1 p2

    // ---- rational with no denominator: a plain polynomial ----------------
    // FULL_OPENCV's k4..k6 DIVIDE, which no tier carries, so a lens that uses
    // them is fitted below instead.
    } else if (cam.model == "FULL_OPENCV" && p.size() >= 12 &&
               p[9] == 0.0 && p[10] == 0.0 && p[11] == 0.0) {
        o.fx = P(0); o.fy = P(1); o.cx = P(2); o.cy = P(3);
        o.distortion = CameraDistortionType::ThinPrism;
        o.dist[0] = P(4); o.dist[1] = P(5);     // k1 k2
        o.dist[2] = P(8);                       // k3
        o.dist[4] = P(6); o.dist[5] = P(7);     // p1 p2

    // ---- fisheye radial in theta-space -----------------------------------
    } else if (cam.model == "OPENCV_FISHEYE") {
        need(8);
        o.fx = P(0); o.fy = P(1); o.cx = P(2); o.cy = P(3);
        o.model = CameraModelType::FISHEYE;
        o.distortion = CameraDistortionType::ThinPrism;
        o.dist[0] = P(4); o.dist[1] = P(5); o.dist[2] = P(6); o.dist[3] = P(7);

    } else if (cam.model == "THIN_PRISM_FISHEYE") {
        need(12);
        o.fx = P(0); o.fy = P(1); o.cx = P(2); o.cy = P(3);
        o.model = CameraModelType::FISHEYE;
        o.distortion = CameraDistortionType::ThinPrism;
        o.dist[0] = P(4);  o.dist[1] = P(5);    // k1 k2
        o.dist[2] = P(8);  o.dist[3] = P(9);    // k3 k4
        o.dist[4] = P(6);  o.dist[5] = P(7);    // p1 p2
        o.dist[6] = P(10); o.dist[7] = P(11);   // sx1 sy1

    } else if (cam.model == "EQUIRECTANGULAR") {
        need(2);
        o.fx = (float)(p[0] / (2.0 * kPi));
        o.fy = (float)(p[1] / kPi);
        o.cx = (float)(p[0] / 2.0);
        o.cy = (float)(p[1] / 2.0);
        o.model = CameraModelType::EQUIRECTANGULAR;

    // ---- no exact tier: fit and re-distort --------------------------------
    } else {
        int id = colmap_model_id(cam.model);
        if (id < 0)
            throw std::runtime_error("ColmapParser: unknown camera model " + cam.model);
        need((size_t)colmap_model_table().at(id).num_params);
        o.source.source_model = id;
        for (size_t i = 0; i < p.size() && i < 16; i++)
            o.source.params[i] = (float)p[i];
        // Camera model, intrinsics and coefficients all come from the fit
        // below. Which model suits depends on the parameters, not the name:
        // a FOV lens is perspective at omega 0.3 and a full fisheye at 0.87.
        return o;
    }

    // Drop to the cheapest tier the coefficients actually need.
    o.distortion = camera_distortion_demote(o.distortion, o.dist.data(), o.dist.data());
    return o;
}

}  // namespace

namespace {

// One line per distinct outcome rather than per camera record: an image
// collection run through COLMAP without --ImageReader.single_camera has one
// camera record per photo, and the same sentence a thousand times is noise.
struct FitReport {
    std::string          source;      // COLMAP model name
    CameraModelType      model;
    CameraDistortionType distortion;
    enum { Redistorted, Exact, Failed } kind;
    double max_px = 0.0;              // worst in the group
    int    count = 0;

    std::string key() const {
        return source + "/" + camera_model_to_string(model) + "/" +
               camera_distortion_to_string(distortion) + "/" +
               std::to_string((int)kind);
    }
};

// Replace an unrepresentable camera with the nearest supported one. The images
// are resampled to match later (DataManager's re-distort pass); what is chosen
// here is only the target camera.
void fit_colmap_source(const ColmapCamera& cam, BakedIntrins& bi,
                       std::map<std::string, FitReport>& reports) {
    const RedistortSource src = bi.source;
    dsfit::SourceProject project =
        [&src](double x, double y, double z, double* u, double* v) {
            return srccam::project(src.source_model, src.params, x, y, z, u, v);
        };
    dsfit::FitResult fit = dsfit::fit_camera_auto(
        project, (int)cam.width, (int)cam.height);

    bi.model = fit.target.model;
    bi.fx = fit.target.fx; bi.fy = fit.target.fy;
    bi.cx = fit.target.cx; bi.cy = fit.target.cy;
    for (int i = 0; i < kCameraDistortionParams; i++)
        bi.dist[i] = fit.target.coeffs[i];
    bi.distortion = camera_distortion_demote(
        fit.target.distortion, bi.dist.data(), bi.dist.data());
    bi.source.fit_max_px = (float)fit.max_px;

    FitReport r;
    r.source = cam.model;
    r.model = bi.model;
    r.distortion = bi.distortion;
    r.max_px = fit.max_px;
    if (!fit.ok && fit.samples == 0) {
        // Only reachable when the source projected nothing anywhere -- a
        // camera record this reader cannot interpret at all. Loading a wrong
        // camera beats refusing to open a reconstruction that took hours.
        r.kind = FitReport::Failed;
        bi.source.source_model = -1;
    } else if (fit.max_px < dsfit::kExactFitPx) {
        // The fitted camera and the source agree to well under what bilinear
        // resampling can resolve, so re-distorting would only cost VRAM and
        // blur the images.
        r.kind = FitReport::Exact;
        bi.source.source_model = -1;
    } else {
        r.kind = FitReport::Redistorted;
    }

    auto [it, fresh] = reports.emplace(r.key(), r);
    it->second.count++;
    if (!fresh) it->second.max_px = std::max(it->second.max_px, r.max_px);
}

void print_fit_reports(const std::map<std::string, FitReport>& reports) {
    namespace dm = spirula::i18n::msg::data;
    for (const auto& [key, r] : reports) {
        (void)key;
        switch (r.kind) {
            case FitReport::Failed:
                std::printf("%s %s\n", dm::word_warning.get(),
                    spirula::i18n::format(dm::camera_model_fit_failed,
                        {r.source, r.count,
                         camera_model_to_string(r.model)}).c_str());
                break;
            case FitReport::Exact:
                std::printf("%s\n", spirula::i18n::format(
                    dm::camera_model_fitted_exact,
                    {r.source, r.count, camera_model_to_string(r.model),
                     camera_distortion_to_string(r.distortion),
                     dsfit::kExactFitPx}).c_str());
                break;
            case FitReport::Redistorted:
                std::printf("%s\n", spirula::i18n::format(
                    dm::camera_model_fitted,
                    {r.source, r.count, camera_model_to_string(r.model),
                     camera_distortion_to_string(r.distortion),
                     r.max_px}).c_str());
                break;
        }
    }
}

// colmap_utils.py qvec2rotmat (world->camera rotation from (w,x,y,z)).
void qvec2rotmat(const std::array<double, 4>& q, double R[3][3]) {
    double w = q[0], x = q[1], y = q[2], z = q[3];
    R[0][0] = 1 - 2*y*y - 2*z*z; R[0][1] = 2*x*y - 2*w*z;     R[0][2] = 2*x*z + 2*w*y;
    R[1][0] = 2*x*y + 2*w*z;     R[1][1] = 1 - 2*x*x - 2*z*z; R[1][2] = 2*y*z - 2*w*x;
    R[2][0] = 2*x*z - 2*w*y;     R[2][1] = 2*y*z + 2*w*x;     R[2][2] = 1 - 2*x*x - 2*y*y;
}

// COLMAP w2c -> nerfstudio/OpenGL c2w:
//   c2w[:3,:3] = R^T with columns 1, 2 negated (OpenCV -> OpenGL axis flip)
//   c2w[:3,3]  = -R^T @ t
void colmap_to_c2w(const ColmapImage& im, double* out12) {
    double R[3][3];
    qvec2rotmat(im.qvec, R);
    static const double flip[3] = {1.0, -1.0, -1.0};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++)
            out12[r*4 + c] = R[c][r] * flip[c];
        double t = 0.0;
        for (int c = 0; c < 3; c++) t -= R[c][r] * im.tvec[c];
        out12[r*4 + 3] = t;
    }
}

}  // namespace

bool colmap_preview_intrins(int model_id, int width, int height,
                            const std::vector<double>& params,
                            PreviewIntrins& out) {
    const auto& table = colmap_model_table();
    const auto it = table.find(model_id);
    if (it == table.end() || (int)params.size() != it->second.num_params)
        return false;
    ColmapCamera cam;
    cam.model = it->second.name;
    cam.width = (uint64_t)width;
    cam.height = (uint64_t)height;
    cam.params = params;
    BakedIntrins bi;
    try {
        bi = bake_colmap_intrins(cam);
        // A model with no exact tier is fitted the way the loader fits it, so
        // the frustum is the camera training will use. ~25 ms, so a caller
        // that draws many images caches on the camera record.
        if (bi.source.source_model >= 0) {
            std::map<std::string, FitReport> reports;
            fit_colmap_source(cam, bi, reports);
        }
    } catch (const std::exception&) {
        return false;
    }
    out.fx = bi.fx;
    out.fy = bi.fy;
    out.cx = bi.cx;
    out.cy = bi.cy;
    out.model = (int32_t)bi.model;
    out.distortion = (int32_t)bi.distortion;
    static_assert(kCameraDistortionParams == 8, "PreviewIntrins::dist width");
    std::copy(bi.dist.begin(), bi.dist.end(), out.dist.begin());
    return true;
}


// ===========================================================================
// parse_colmap_dataset
// ===========================================================================

// Registered-image count of a COLMAP model dir, without parsing the whole
// reconstruction: images.bin starts with a uint64 count; images.txt carries
// it in a header comment (else count non-comment lines / 2). -1 = no model.
static int64_t colmap_model_num_images(const fs::path& dir) {
    std::error_code ec;
    const auto binary = dir / "images.bin";
    const auto* input = spirula::stream_input::active();
    const bool has_binary = !input || input->type(binary) == fs::file_type::regular;
    if (input && has_binary) input->reference(dir, "images.bin");
    const auto bytes = has_binary ? fs::file_size(binary, ec) : 0;
    if (!ec && bytes >= sizeof(uint64_t)) {
        if (FILE* f = std::fopen(binary.string().c_str(), "rb")) {
            uint64_t n = 0;
            const bool ok = std::fread(&n, sizeof n, 1, f) == 1;
            std::fclose(f);
            if (ok && n <= (bytes - sizeof n) / kImageMinBytes)
                return static_cast<int64_t>(n);
        }
    }
    const auto text = dir / "images.txt";
    if (input ? input->type(text) != fs::file_type::regular : !fs::is_regular_file(text, ec))
        return -1;
    if (input) input->reference(dir, "images.txt");
    std::ifstream t(text);
    if (t) {
        std::string line;
        int64_t rows = 0;
        while (std::getline(t, line)) {
            if (!line.empty() && line[0] == '#') {
                size_t p = line.find("Number of images:");
                if (p != std::string::npos)
                    return std::atoll(line.c_str() + p + 17);
                continue;
            }
            if (!line.empty()) rows++;
        }
        return rows / 2;   // each image = header line + 2D-points line
    }
    return -1;
}

static std::string join_files(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); i++)
        s += (i ? (i + 1 == v.size() ? " and " : ", ") : "") + v[i];
    return s;
}

// A partially converted model can mix encodings; binary wins per table.
static ColmapTableFile colmap_table_file(const fs::path& dir, const char* bin, const char* txt) {
    std::error_code ec;
    fs::path path = dir / bin;
    const auto* input = spirula::stream_input::active();
    auto regular = [&](const fs::path& p) {
        return input ? input->type(p) == fs::file_type::regular : fs::is_regular_file(p, ec);
    };
    if (regular(path)) return {std::move(path), false};
    path = dir / txt;
    if (regular(path)) return {std::move(path), true};
    return {};
}

static ColmapModelFiles colmap_model_files(const fs::path& dir) {
    return {colmap_table_file(dir, "cameras.bin", "cameras.txt"),
            colmap_table_file(dir, "images.bin", "images.txt"),
            colmap_table_file(dir, "points3D.bin", "points3D.txt")};
}

static const std::string& colmap_recon_override(const std::string& dataset_dir,
                                                const DatasetParserConfig& cfg) {
    std::error_code ec;
    if (!cfg.seed_pointcloud.empty() &&
        spirula::stream_input::is_directory(dsparse::paths::candidate(dataset_dir, cfg.seed_pointcloud), ec))
        return cfg.seed_pointcloud;
    return cfg.recon_dir;
}

// Locate the reconstruction; "" when there is none. `verbose` is off for
// parse_dataset's auto-detect probe; `near_miss` names the closest partial
// model, so the error says what is missing rather than "not a dataset".
static std::string find_colmap_recon(const std::string& dataset_dir,
                                     const DatasetParserConfig& cfg,
                                     ColmapModelFiles* files, bool verbose,
                                     std::string* near_miss = nullptr) {
    const auto has_recon = [](const ColmapModelFiles& f) {
        return !f.cameras.path.empty() && !f.images.path.empty();
    };
    std::vector<std::string> probe;
    if (files) *files = {};
    const auto& recon_override = colmap_recon_override(dataset_dir, cfg);
    if (!recon_override.empty()) {
        probe = {recon_override};
    } else {
        // COLMAP writes one model per subdirectory (sparse/0, sparse/1, ...)
        // and the largest is NOT necessarily sparse/0 -- enumerate them and
        // try the one with the most registered images first.
        struct Model { int64_t n; std::string rel; };
        std::vector<Model> models;
        std::error_code ec;
        for (const char* parent : {"sparse", "colmap/sparse"}) {
            fs::path p = fs::path(dataset_dir) / parent;
            if (!spirula::stream_input::is_directory(p, ec)) continue;
            auto add_model = [&](const fs::path& dir) {
                const auto n = colmap_model_num_images(dir);
                if (n >= 0)
                    models.push_back({n, (fs::path(parent) / dir.filename()).generic_string()});
            };
            if (const auto* input = spirula::stream_input::active()) {
                // list() returns files, not directories. Count each direct
                // child model once, even when it has both encodings.
                for (const auto& file : input->list(p, true)) {
                    const auto dir = file.parent_path();
                    if (dir.parent_path() != p) continue;
                    if (file.filename() == "images.bin" ||
                        (file.filename() == "images.txt" && !dsparse::paths::regular(dir / "images.bin")))
                        add_model(dir);
                }
            } else {
                for (fs::directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec))
                    if (it->is_directory(ec) && !image_discovery::is_hidden(it->path()))
                        add_model(it->path());
            }
        }
        std::sort(models.begin(), models.end(), [](const Model& a, const Model& b) {
            return a.n != b.n ? a.n > b.n : a.rel < b.rel;
        });
        for (const auto& model : models) {
            const fs::path dir = fs::path(dataset_dir) / model.rel;
            ColmapModelFiles found = colmap_model_files(dir);
            if (!has_recon(found)) {
                probe.push_back(model.rel);
                continue;
            }
            if (verbose && models.size() > 1)
                std::printf("%s\n",
                            spirula::i18n::format(
                                spirula::i18n::msg::data::colmap_models_found,
                                {(long long)models.size(), dataset_dir,
                                 model.rel, (long long)model.n})
                                .c_str());
            if (files) *files = std::move(found);
            return dir.string();
        }
        for (const char* rel : {"sparse/0", "colmap/sparse/0", "sparse", "colmap", ""})
            probe.push_back(rel);
    }

    // points3D is optional: without it the model is poses alone, which the
    // trainer seeds at random (--random-init) and the viewer draws as frustums.
    for (const auto& rel : probe) {
        fs::path d = dsparse::paths::candidate(dataset_dir, rel);
        ColmapModelFiles found = colmap_model_files(d);
        if (has_recon(found)) {
            if (files) *files = std::move(found);
            return d.string();
        }
    }

    // Nothing matched: report the first probed dir that holds *some* of the
    // files (a model that lost images.bin, say) rather than none.
    if (near_miss) {
        for (const auto& rel : probe) {
            const auto model = colmap_model_files(dsparse::paths::candidate(dataset_dir, rel));
            const std::pair<const char*, const ColmapTableFile&> tables[] = {
                {"cameras", model.cameras}, {"images", model.images}, {"points3D", model.points}};
            std::vector<std::string> present, missing;
            for (const auto& [base, table] : tables) {
                if (!table.path.empty()) present.push_back(table.path.filename().string());
                else if (&table != &model.points) missing.push_back(std::string(base) + ".bin or .txt");
            }
            if (present.empty() || missing.empty()) continue;
            *near_miss = (rel.empty() ? std::string("the dataset dir")
                                      : "'" + rel + "'") +
                         " has " + join_files(present) + " but no " +
                         join_files(missing);
            return {};
        }
    }
    return {};
}

ParsedDataset parse_colmap_dataset(const std::string& dataset_dir,
                                    const DatasetParserConfig& cfg) {
    ColmapModelFiles files;
    std::string near_miss;
    std::error_code ec;
    std::string recon_dir = find_colmap_recon(dataset_dir, cfg, &files,
                                              /*verbose=*/true, &near_miss);
    if (recon_dir.empty())
        throw std::runtime_error(
            "ColmapParser: no COLMAP reconstruction (cameras and images"
            " .bin or .txt) found under " + dataset_dir +
            (near_miss.empty() ? "" : " -- " + near_miss));

    const auto* input = spirula::stream_input::active();
    if (input) {
        for (const auto* table : {&files.cameras, &files.images, &files.points})
            if (!table->path.empty()) input->reference(recon_dir, table->path.filename().generic_u8string());
    }
    auto cameras = files.cameras.text ? read_cameras_text(recon_dir)
                                      : read_cameras_binary(recon_dir);
    auto images = files.images.text ? read_images_text(recon_dir)
                                    : read_images_binary(recon_dir);

    // EQUIRECTANGULAR sanity, once per camera rather than once per frame.
    for (const auto& [id, cam] : cameras) {
        if (cam.model != "EQUIRECTANGULAR") continue;
        if (cam.params.size() != 2)
            throw std::runtime_error("ColmapParser: EQUIRECTANGULAR camera " +
                                     std::to_string(id) + " has " +
                                     std::to_string(cam.params.size()) +
                                     " params, expected 2 (w, h)");
        // COLMAP stores (w, h) as *metadata* params, so a mismatch means a
        // corrupt or hand-edited model. Half a pixel of slack: v2026.9.24's
        // SfM wrote 2*pi*(w/2pi), which is off by an ulp.
        if (std::abs(cam.params[0] - (double)cam.width) > 0.5 ||
            std::abs(cam.params[1] - (double)cam.height) > 0.5)
            throw std::runtime_error(
                "ColmapParser: EQUIRECTANGULAR camera " + std::to_string(id) +
                " params (" + std::to_string((int64_t)cam.params[0]) + ", " +
                std::to_string((int64_t)cam.params[1]) + ") disagree with its "
                "resolution (" + std::to_string(cam.width) + ", " +
                std::to_string(cam.height) + ")");
        // The engine's canonical panorama intrinsics use fy = w/(2*pi), which
        // equals COLMAP's h/pi only on a 2:1 panorama (see bake_post_split).
        // Anything else is trained with the wrong vertical angular scale.
        if (cam.height * 2 != cam.width)
            std::printf("%s %s\n", spirula::i18n::msg::data::word_warning.get(),
                        spirula::i18n::format(
                            spirula::i18n::msg::data::equirect_not_2to1,
                            {(int)id, (unsigned long long)cam.width,
                             (unsigned long long)cam.height})
                            .c_str());
    }

    // ---- Frames sorted by image path. Names are relative to image_dir, or to
    // the dataset ("images/x.png") where the file is; folded lexically, so an
    // "x/../" through a missing directory still resolves. -------------------
    const std::string image_dir =
        dsparse::paths::candidate(dataset_dir, cfg.image_dir).lexically_normal().string();
    struct Frame { const ColmapImage* im; std::string path, sort_key, aux_name; };
    std::vector<Frame> frames;
    std::vector<const ColmapImage*> listed;
    listed.reserve(cfg.image_names.empty() ? images.size() : cfg.image_names.size());
    for (const auto& [id, im] : images) {
        if (!cfg.image_names.empty() && !cfg.image_names.count(im.name)) continue;
        listed.push_back(&im);
    }
    if (listed.empty() && !cfg.image_names.empty())
        throw std::runtime_error("ColmapParser: no selected images in the reconstruction");
    frames.reserve(listed.size());
    std::vector<fs::path> paths(listed.size());
    const int64_t n_listed = (int64_t)listed.size();
    std::vector<char> found;
    if (input) {
        // Validate the original name (including '..') before normalizing it.
        // Manifest lookups need no parallel disk probes and can throw.
        for (size_t k = 0; k < listed.size(); ++k) {
            const auto& name = listed[k]->name;
            const auto candidate = dsparse::paths::candidate(image_dir, name);
            const auto& base = dsparse::paths::regular(candidate) ? image_dir : dataset_dir;
            paths[k] = input->reference(base, name);
        }
    } else {
        found.resize(listed.size());
#pragma omp parallel for schedule(dynamic, 64) num_threads(spirula::omp_threads())
        for (int64_t k = 0; k < n_listed; k++) {
            std::error_code ec;
            paths[k] = (fs::path(image_dir) / listed[k]->name).lexically_normal();
            found[k] = fs::is_regular_file(paths[k], ec);
            if (found[k] || !cfg.image_names.empty()) continue;
            const fs::path in_dataset = (fs::path(dataset_dir) / listed[k]->name).lexically_normal();
            if (fs::is_regular_file(in_dataset, ec)) {
                paths[k] = in_dataset;
                found[k] = 1;
            }
        }
    }
    std::vector<std::string> missing;
    for (int64_t k = 0; k < n_listed; k++) {
        const fs::path& path = paths[k];
        if (cfg.require_image_files && !input && !found[k]) {
            missing.push_back(path.string());
            continue;
        }
        std::string aux_name = dsparse::relative_under(path.string(), image_dir);
        if (aux_name.empty())
            aux_name = dsparse::relative_under(path.string(), dataset_dir);
        frames.push_back({listed[k], path.string(), path.generic_string(), std::move(aux_name)});
    }
    // Exporters list images they did not write (RealityScan leaves the ones
    // it failed to align, with NaN observations), so skip those. None found
    // is a wrong image dir, not a partial export.
    if (frames.empty() && !missing.empty())
        throw std::runtime_error("ColmapParser: " + missing.front() +
                                 " does not exist (set --image-dir if needed)");
    std::sort(missing.begin(), missing.end());
    for (const std::string& m : missing)
        std::printf("%s %s\n", spirula::i18n::msg::data::word_warning.get(),
                    spirula::i18n::format(spirula::i18n::msg::data::image_missing,
                                          {m}).c_str());
    std::sort(frames.begin(), frames.end(),
              [](const Frame& a, const Frame& b) { return a.sort_key < b.sort_key; });

    // ---- All-frame c2w (needed for outlier filter + train_frame_scale) ----
    int64_t n_all = (int64_t)frames.size();
    std::vector<double> c2w_all(n_all * 12);
    std::vector<double> positions(n_all * 3);
    for (int64_t i = 0; i < n_all; i++) {
        colmap_to_c2w(*frames[i].im, &c2w_all[i*12]);
        for (int r = 0; r < 3; r++) positions[i*3 + r] = c2w_all[i*12 + r*4 + 3];
    }

    // ---- Outlier rejection ---------------------------------------------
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

    ColmapPoints3D points;
    if (!cfg.seed_pointcloud.empty())
        points = dsparse::read_seed_pointcloud(dataset_dir, cfg.seed_pointcloud);
    else if (!files.points.path.empty())
        points = files.points.text ? read_points3D_text(recon_dir)
                                   : read_points3D_binary(recon_dir);

    // ---- Centering, over ALL post-outlier frames and every point, while
    // both are still double --------------------------------------------------
    const auto [center_mode, center] =
        dsparse::parse_center(cfg, c2w_all.data(), n_all, points);
    for (int64_t i = 0; i < n_all; i++)
        for (int r = 0; r < 3; r++) c2w_all[i*12 + r*4 + 3] -= center[r];
    for (int64_t i = 0; i < points.num(); i++)
        for (int r = 0; r < 3; r++) points.xyz[i*3 + r] -= center[r];

    // ---- train_frame_scale + viewer remap transform over ALL post-outlier
    // frames (train + eval, matching the Python dataparser, which splits
    // after normalization). No applied_transform on the COLMAP path, so
    // train_to_normalized = inv(T_n_from_camera). -----------------------------
    // Read before the split, like everything else the whole set decides.
    std::vector<std::string> all_paths(n_all);
    for (int64_t i = 0; i < n_all; i++) all_paths[i] = frames[i].path;
    const std::vector<uint8_t> exif_o =
        dsparse::read_exif_orientations(cfg.exif_orientation, all_paths);
    // `apply` turns the pixels, so the levelling has nothing left to correct.
    const bool exif_level = cfg.exif_orientation == "orient" && !exif_o.empty();
    const bool exif_turn = cfg.exif_orientation == "apply" && !exif_o.empty();

    double T_n[16], T_inv[16], R_align[9];
    bool gsplat_fell_back = false;
    double scale_factor = dsparse::compute_normalized_transform(
        c2w_all.data(), n_all, T_n, R_align, exif_level ? exif_o.data() : nullptr,
        cfg.orientation_method, cfg.center_method, cfg.auto_scale_poses,
        points.xyz.data(), points.num(), &gsplat_fell_back);
    dsparse::invert_affine4x4(T_n, T_inv);
    float train_frame_scale = (float)(scale_factor != 0.0 ? 1.0 / scale_factor : 1.0);

    // ---- eval_mode train subset --------------------------------------------
    std::vector<int64_t> subset = dsparse::train_subset(n_all, all_paths, cfg);

    ParsedDataset ds;
    const int64_t N = (int64_t)subset.size();
    ds.num_cameras = N;
    ds.train_frame_scale = train_frame_scale;
    ds.pose_normalization_fell_back = gsplat_fell_back;
    for (int k = 0; k < 16; k++) ds.train_to_normalized[k] = (float)T_inv[k];
    for (int k = 0; k < 9; k++) ds.normalized_rotation[k] = (float)R_align[k];
    ds.center = center;
    ds.center_mode = dsparse::kCenterModeNames[(int)center_mode];
    ds.points = std::move(points);
    dsparse::read_gauge(recon_dir, ds);
    ds.edited_in_place = has_edit_originals(recon_dir);
    ds.camera_models.reserve(N);
    ds.camera_distortions.reserve(N);
    ds.image_filenames.reserve(N);
    ds.widths.reserve(N);
    ds.heights.reserve(N);
    ds.c2w.resize(N * 12);
    ds.intrins.resize(N * 4);
    ds.dist_coeffs.resize(N * kCameraDistortionParams);
    if (exif_turn) ds.exif_quarter_turns.assign(N, 0);

    // One bake per COLMAP camera record, not per frame: a record is one
    // physical camera, and a fitted one costs a least-squares solve.
    std::map<int32_t, BakedIntrins> baked;
    std::map<std::string, FitReport> fit_reports;
    bool any_redistort = false;
    for (const auto& [id, cam] : cameras) {
        BakedIntrins bi = bake_colmap_intrins(cam);
        if (bi.source.source_model >= 0) {
            // May clear source_model again when the fit turned out exact.
            fit_colmap_source(cam, bi, fit_reports);
            any_redistort |= (bi.source.source_model >= 0);
        }
        baked.emplace(id, bi);
    }
    print_fit_reports(fit_reports);
    if (any_redistort) ds.redistort.resize(N);

    // The per-image file lookups first, in parallel; the loop below is serial
    // for its warnings' order.
    std::vector<std::string> paths_n(N), names_n(N);
    for (int64_t j = 0; j < N; j++) {
        paths_n[j] = frames[subset[j]].path;
        names_n[j] = frames[subset[j]].aux_name;
    }
    const std::vector<dsparse::ImageSize> sizes = dsparse::probe_image_sizes(cfg, paths_n);
    auto aux = [&](const std::string& dir, const char* tag) {
        return dsparse::find_aux_files(dsparse::paths::candidate(dataset_dir, dir).string(), names_n, tag);
    };
    std::vector<std::string> mask_files = aux(cfg.mask_dir, "mask");
    std::vector<std::string> depth_files = aux(cfg.depth_dir, "depth");
    std::vector<std::string> normal_files = aux(cfg.normal_dir, "normal");
    auto any_of = [](const std::vector<std::string>& v) {
        return std::any_of(v.begin(), v.end(), [](const std::string& f) { return !f.empty(); });
    };
    const bool any_mask = any_of(mask_files), any_depth = any_of(depth_files),
               any_normal = any_of(normal_files);

    for (int64_t j = 0; j < N; j++) {
        const int64_t i = subset[j];
        const ColmapImage& im = *frames[i].im;
        auto cam_it = cameras.find(im.camera_id);
        if (cam_it == cameras.end())
            throw std::runtime_error("ColmapParser: image " + im.name +
                                     " references missing camera id " +
                                     std::to_string(im.camera_id));
        const ColmapCamera& cam = cam_it->second;

        ds.image_filenames.push_back(frames[i].path);

        const int turns =
            exif_turn ? sfm::exifTransform(exif_o[i]).turns_cw : 0;
        if (exif_turn) ds.exif_quarter_turns[j] = (uint8_t)turns;

        BakedIntrins bi = baked.at(im.camera_id);
        double W = (double)cam.width, H = (double)cam.height;
        double fx = bi.fx, fy = bi.fy, cx = bi.cx, cy = bi.cy;
        dsparse::fit_camera_resolution(cfg, ds.image_filenames.back(), sizes[j],
                                       W, H, fx, fy, cx, cy, &bi.source, turns);
        ds.widths.push_back((int32_t)W);
        ds.heights.push_back((int32_t)H);
        ds.intrins[j*4 + 0] = (float)fx;
        ds.intrins[j*4 + 1] = (float)fy;
        ds.intrins[j*4 + 2] = (float)cx;
        ds.intrins[j*4 + 3] = (float)cy;
        std::copy(bi.dist.begin(), bi.dist.end(),
                  ds.dist_coeffs.begin() + j*kCameraDistortionParams);

        ds.camera_models.push_back((int32_t)bi.model);
        ds.camera_distortions.push_back((int32_t)bi.distortion);
        if (any_redistort) ds.redistort[j] = bi.source;

        for (int k = 0; k < 12; k++) ds.c2w[j*12 + k] = (float)c2w_all[i*12 + k];
    }
    if (any_mask)   ds.mask_filenames   = std::move(mask_files);
    if (any_depth)  ds.depth_filenames  = std::move(depth_files);
    if (any_normal) ds.normal_filenames = std::move(normal_files);

    // validation_fraction holds out part of the TRAIN set; the eval split is
    // already a held-out set, so it is all "train" from the DataManager's
    // point of view.
    dsparse::assign_val_split(
        ds, cfg.split == "eval" ? 0.0f : cfg.validation_fraction);
    return ds;
}


// ===========================================================================
// Format dispatch / auto-detect. Probe order: nerfstudio first, then COLMAP,
// then Metashape.
//
// Auto-detect *identifies* the format from its marker files before parsing,
// rather than trying each parser and reporting whichever failed last -- a
// directory that is not a dataset at all used to surface as a Metashape
// complaint, which told the user nothing about what was actually wrong.
// ===========================================================================

// An export is <document><chunk>..., a .psx <document path="..."/>. Sniffed,
// because a plain "*.xml is present" test makes any folder with a stray .xml
// look like a Metashape dataset.
static bool looks_like_metashape(const fs::path& p, bool project) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    char buf[8192];
    f.read(buf, sizeof buf);
    std::string head(buf, (size_t)f.gcount());
    return head.find("<document") != std::string::npos &&
           head.find(project ? "path=" : "<chunk") != std::string::npos;
}

// Does the dataset dir hold a Metashape camera export or project? An
// explicitly configured one counts unconditionally -- the user named it, so
// any problem with it belongs in the Metashape parser's own error message.
static bool metashape_here(const std::string& dataset_dir,
                           const DatasetParserConfig& cfg) {
    if (!cfg.metashape_xml.empty() || !cfg.metashape_psx.empty()) return true;
    const auto* input = spirula::stream_input::active();
    auto matches = [&](const fs::path& path) {
        std::string ext = path.extension().string();
        for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext != ".xml" && ext != ".psx") return false;
        if (input) input->reference(dataset_dir, path.filename().generic_u8string());
        return looks_like_metashape(path, ext == ".psx");
    };
    if (input) {
        for (const auto& path : input->list(dataset_dir, false))
            if (matches(path)) return true;
    } else {
        std::error_code ec;
        for (fs::directory_iterator it(dataset_dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec) && !image_discovery::is_hidden(it->path()) && matches(it->path()))
                return true;
    }
    return false;
}

std::string find_colmap_model(const std::string& dataset_dir,
                              const std::string& recon_dir_hint,
                              ColmapModelFiles* files) {
    DatasetParserConfig cfg;
    cfg.recon_dir = recon_dir_hint;
    ColmapModelFiles local;
    if (!files) files = &local;
    const std::string dir = find_colmap_recon(dataset_dir, cfg, files, false);
    if (files->points.path.empty()) {
        *files = {};
        return {};
    }
    return dir;
}


ParsedDataset parse_dataset(const std::string& dataset_dir,
                            const DatasetParserConfig& cfg,
                            const std::string& format) {
    std::error_code ec;
    const auto* input = spirula::stream_input::active();
    const auto type = input ? input->type(dataset_dir) : std::nullopt;
    if (input ? !type || *type == fs::file_type::not_found : !fs::exists(fs::path(dataset_dir), ec))
        throw std::runtime_error("dataset path does not exist: " + dataset_dir);
    if (input ? *type != fs::file_type::directory : !fs::is_directory(fs::path(dataset_dir), ec))
        throw std::runtime_error("dataset path is not a directory: " + dataset_dir +
                                 " (--data must point at the dataset folder)");

    if (format == "colmap")     return parse_colmap_dataset(dataset_dir, cfg);
    if (format == "nerfstudio") return parse_nerfstudio_dataset(dataset_dir, cfg);
    if (format == "metashape")  return parse_metashape_dataset(dataset_dir, cfg);
    if (!format.empty())
        throw std::runtime_error("unsupported data format: '" + format +
                                 "' (expected colmap, nerfstudio or metashape)");

    // ---- Auto-detect: probe for each format's marker files ----------------
    const auto transforms = fs::path(dataset_dir) / "transforms.json";
    if (input ? dsparse::paths::regular(transforms) : fs::exists(transforms))
        return parse_nerfstudio_dataset(dataset_dir, cfg);

    std::string colmap_near_miss;
    bool has_colmap = !find_colmap_recon(dataset_dir, cfg, nullptr,
                                         /*verbose=*/false,
                                         &colmap_near_miss).empty();
    bool has_metashape = metashape_here(dataset_dir, cfg);

    if (has_colmap) {
        // Never turn a refused manifest reference into a different remote job.
        if (input || !has_metashape || !cfg.image_names.empty())
            return parse_colmap_dataset(dataset_dir, cfg);
        // Both markers present: COLMAP still wins, but a failure there is
        // worth retrying as Metashape rather than aborting the run.
        try {
            return parse_colmap_dataset(dataset_dir, cfg);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s\n",
                         spirula::i18n::format(
                             spirula::i18n::msg::data::colmap_parse_failed,
                             {e.what()})
                             .c_str());
            std::fprintf(stderr, "%s\n",
                         spirula::i18n::msg::data::trying_metashape.get());
        }
    }
    if (has_metashape) return parse_metashape_dataset(dataset_dir, cfg);

    namespace dmsg = spirula::i18n::msg::data;
    std::string colmap_search;
    const auto& recon_override = colmap_recon_override(dataset_dir, cfg);
    if (recon_override.empty()) {
        for (const auto& line : spirula::i18n::wrap(
                 spirula::i18n::format(dmsg::colmap_search_auto,
                        {"sparse", "colmap/sparse", "sparse/0, colmap/sparse/0, sparse, colmap, ."}),
                 64))
            colmap_search += "              " + line + "\n";
    } else {
        colmap_search = "              " +
            spirula::i18n::format(dmsg::colmap_search_override, {recon_override}) + "\n";
    }

    throw std::runtime_error(
        dataset_dir + " does not look like a supported dataset.\n"
        "Looked for:\n"
        "  nerfstudio  transforms.json in the dataset dir\n"
        "  COLMAP      cameras and images, points3D if any (.bin or .txt)\n" +
        colmap_search +
        "  Metashape   a camera-export .xml or a .psx project in the dataset dir\n" +
        (colmap_near_miss.empty() ? std::string()
                                  : "Closest match: " + colmap_near_miss + ".\n") +
        "Point --data at the dataset folder that contains one of these, or use\n"
        "--data-format and the per-format path options to name the inputs.");
}
