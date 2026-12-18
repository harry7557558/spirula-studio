#include "core/BufferedFile.h"
#include "core/FileLock.h"
#include "core/FileStamp.h"
#include "app/LidarDataset.h"

#include "app/AlignRecorder.h"
#include "app/DepthPng.h"
#include "app/E57Dataset.h"
#include "app/ScanDepth.h"
#include "core/CameraModel.h"
#include "core/HardwareThreads.h"
#include "data/CameraMath.h"
#include "data/DatasetParser.h"
#include "data/ImageDiscovery.h"
#include "data/ImageProbe.h"
#include "data/Json.h"
#include "data/JsonWrite.h"
#include "data/PointCloudFile.h"
#include "data/SparseEdit.h"
#include "external/stb_image.h"
#include "external/stb_image_write.h"
#include "i18n/Message.h"
#include "i18n/catalog/Lidar.h"
#ifdef SS_TOOL_SFM
#include "app/BagLidar.h"
#include "sfm/lidar/ShapeFit.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>

namespace fs = std::filesystem;
namespace lmsg = spirula::i18n::msg::lidar;
using spirula::i18n::format;
using sfm::Mat3;
using sfm::Vec3;

namespace app::lidar {
namespace {

constexpr double kPi = 3.14159265358979323846;
// Part of the signature: raised with a fix that changes the result, so a
// dataset aligned before it is done again rather than reused.
constexpr int kAlignVersion = 3;
constexpr const char* kUnalignedDir = "sparse_unaligned";

// The one draw of the scan everything else is taken from: the depth maps'
// cloud (15 bytes a point once bucketed; fewer leave holes in a 1600 px map),
// and random subsets of it for the alignment and the seed points.
constexpr int64_t kDrawCap = 40000000;
constexpr int64_t kAlignDraw = 8000000;
constexpr int64_t kAlignTarget = 2000000;
constexpr int64_t kShownDraw = 300000;   // of a scan put beside another, for the view
constexpr int kMapSide = 1600;
// A scan point is seen by an image when it lies on the depth that image's map
// holds there, to this much.
constexpr double kSeenRatio = 0.03;
constexpr double kSeenSlack = 0.05;   // metres
// ... and an image's own points lie on it, looser for triangulated ones. With
// under half of them on it, an image is misplaced: on the NavVis HGE session,
// 206 of the 253 a broken model put metres off, none of its 280 placed right.
constexpr double kOnRatio = 0.05;
constexpr double kOnSlack = 0.2;      // metres
constexpr int64_t kOnMinPoints = 20;
// The surface fit is refused when it leaves the anchors further than this,
// in the scene's own size (the anchors' spread).
constexpr double kAnchorDrift = 0.05;
// How closely the anchors must agree with the fit for the scanner's poses to
// stand in for the photographs the reconstruction did not place.
constexpr double kPlaceCentre = 0.05;   // metres, median
constexpr double kPlaceRot = 0.5;       // degrees, median

uint64_t splitmix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

uint64_t draw_threshold(int64_t cap, int64_t total) {
    if (total <= cap) return std::numeric_limits<uint64_t>::max();
    return (uint64_t)std::min(std::ldexp((double)cap / (double)total, 64),
                              18446744073709549568.0);
}

std::string fixed(double v, int places) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    return b;
}

// ================
// COLMAP binary, cameras passed through untouched
// ================

int colmap_num_params(int model) {
    static const int kParams[18] = {3, 4, 4, 5, 8, 8, 12, 5, 4, 5, 12, 16, 4, 5, 3, 4, 0, 2};
    if (model < 0 || model > 17 || (model == 16)) throw std::runtime_error(
        "COLMAP camera model " + std::to_string(model) + " is not one this reads");
    return kParams[model];
}

struct ColCamera {
    int32_t model = 0;
    uint64_t width = 0, height = 0;
    std::vector<double> params;
};
struct ColImage {
    double q[4] = {1, 0, 0, 0};   // world -> camera, w x y z
    double t[3] = {0, 0, 0};
    uint32_t camera = 0;
    std::string name;
    std::vector<double> xy;       // [2n]
    std::vector<uint64_t> point;  // [n]
};
struct ColPoint {
    double xyz[3];
    uint8_t rgb[3];
    double error = 0;
    std::vector<uint32_t> track;  // [2n]: image id, point2D index
};
struct ColModel {
    std::map<uint32_t, ColCamera> cameras;
    std::map<uint32_t, ColImage> images;
    std::map<uint64_t, ColPoint> points;
};

template <class T> T rd(std::ifstream& f) {
    T v{};
    f.read((char*)&v, sizeof v);
    if (!f) throw std::runtime_error("a COLMAP file ends early");
    return v;
}
template <class T> void wr(std::ofstream& f, T v) { f.write((const char*)&v, sizeof v); }

ColModel read_model(const fs::path& dir) {
    ColModel m;
    {
        spirula::BufferedInputFile f(dir / "cameras.bin", std::ios::binary);
        if (!f) throw std::runtime_error("cannot read " + (dir / "cameras.bin").string());
        const uint64_t n = rd<uint64_t>(f);
        for (uint64_t i = 0; i < n; i++) {
            const uint32_t id = rd<uint32_t>(f);
            ColCamera& c = m.cameras[id];
            c.model = rd<int32_t>(f);
            c.width = rd<uint64_t>(f);
            c.height = rd<uint64_t>(f);
            c.params.resize((size_t)colmap_num_params(c.model));
            for (double& p : c.params) p = rd<double>(f);
        }
    }
    {
        spirula::BufferedInputFile f(dir / "images.bin", std::ios::binary);
        if (!f) throw std::runtime_error("cannot read " + (dir / "images.bin").string());
        const uint64_t n = rd<uint64_t>(f);
        for (uint64_t i = 0; i < n; i++) {
            const uint32_t id = rd<uint32_t>(f);
            ColImage& im = m.images[id];
            for (double& v : im.q) v = rd<double>(f);
            for (double& v : im.t) v = rd<double>(f);
            im.camera = rd<uint32_t>(f);
            char ch;
            while (f.get(ch) && ch != '\0') im.name += ch;
            const uint64_t np = rd<uint64_t>(f);
            im.xy.resize(np * 2);
            im.point.resize(np);
            for (uint64_t k = 0; k < np; k++) {
                im.xy[k * 2] = rd<double>(f);
                im.xy[k * 2 + 1] = rd<double>(f);
                im.point[k] = rd<uint64_t>(f);
            }
        }
    }
    {
        spirula::BufferedInputFile f(dir / "points3D.bin", std::ios::binary);
        if (!f) return m;
        const uint64_t n = rd<uint64_t>(f);
        for (uint64_t i = 0; i < n; i++) {
            const uint64_t id = rd<uint64_t>(f);
            ColPoint& p = m.points[id];
            for (double& v : p.xyz) v = rd<double>(f);
            for (uint8_t& c : p.rgb) c = rd<uint8_t>(f);
            p.error = rd<double>(f);
            const uint64_t tl = rd<uint64_t>(f);
            p.track.resize(tl * 2);
            for (uint32_t& v : p.track) v = rd<uint32_t>(f);
        }
    }
    return m;
}

void write_model(const ColModel& m, const fs::path& dir) {
    fs::create_directories(dir);
    {
        spirula::BufferedOutputFile f(dir / "cameras.bin", std::ios::binary | std::ios::trunc);
        wr<uint64_t>(f, m.cameras.size());
        for (const auto& [id, c] : m.cameras) {
            wr<uint32_t>(f, id);
            wr<int32_t>(f, c.model);
            wr<uint64_t>(f, c.width);
            wr<uint64_t>(f, c.height);
            for (double p : c.params) wr<double>(f, p);
        }
        f.close();
        if (!f) throw std::runtime_error("cannot write " + (dir / "cameras.bin").string());
    }
    {
        spirula::BufferedOutputFile f(dir / "images.bin", std::ios::binary | std::ios::trunc);
        wr<uint64_t>(f, m.images.size());
        for (const auto& [id, im] : m.images) {
            wr<uint32_t>(f, id);
            for (double v : im.q) wr<double>(f, v);
            for (double v : im.t) wr<double>(f, v);
            wr<uint32_t>(f, im.camera);
            f.write(im.name.c_str(), (std::streamsize)im.name.size() + 1);
            wr<uint64_t>(f, im.point.size());
            for (size_t k = 0; k < im.point.size(); k++) {
                wr<double>(f, im.xy[k * 2]);
                wr<double>(f, im.xy[k * 2 + 1]);
                wr<uint64_t>(f, im.point[k]);
            }
        }
        f.close();
        if (!f) throw std::runtime_error("cannot write " + (dir / "images.bin").string());
    }
    {
        spirula::BufferedOutputFile f(dir / "points3D.bin", std::ios::binary | std::ios::trunc);
        wr<uint64_t>(f, m.points.size());
        for (const auto& [id, p] : m.points) {
            wr<uint64_t>(f, id);
            for (double v : p.xyz) wr<double>(f, v);
            f.write((const char*)p.rgb, 3);
            wr<double>(f, p.error);
            wr<uint64_t>(f, p.track.size() / 2);
            for (uint32_t v : p.track) wr<uint32_t>(f, v);
        }
        f.close();
        if (!f) throw std::runtime_error("cannot write " + (dir / "points3D.bin").string());
    }
}

Mat3 quat_to_R(const double q[4]) {
    const double w = q[0], x = q[1], y = q[2], z = q[3];
    return {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
            2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
            2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
}

void R_to_quat(const Mat3& R, double q[4]) {
    const double tr = R[0] + R[4] + R[8];
    if (tr > 0) {
        const double s = 0.5 / std::sqrt(tr + 1.0);
        q[0] = 0.25 / s;
        q[1] = (R[7] - R[5]) * s; q[2] = (R[2] - R[6]) * s; q[3] = (R[3] - R[1]) * s;
    } else if (R[0] > R[4] && R[0] > R[8]) {
        const double s = 2.0 * std::sqrt(1.0 + R[0] - R[4] - R[8]);
        q[0] = (R[7] - R[5]) / s; q[1] = 0.25 * s;
        q[2] = (R[1] + R[3]) / s; q[3] = (R[2] + R[6]) / s;
    } else if (R[4] > R[8]) {
        const double s = 2.0 * std::sqrt(1.0 + R[4] - R[0] - R[8]);
        q[0] = (R[2] - R[6]) / s; q[1] = (R[1] + R[3]) / s;
        q[2] = 0.25 * s; q[3] = (R[5] + R[7]) / s;
    } else {
        const double s = 2.0 * std::sqrt(1.0 + R[8] - R[0] - R[4]);
        q[0] = (R[3] - R[1]) / s; q[1] = (R[2] + R[6]) / s;
        q[2] = (R[5] + R[7]) / s; q[3] = 0.25 * s;
    }
    if (q[0] < 0) for (int k = 0; k < 4; k++) q[k] = -q[k];
}

ModelGeometry geometry_of(const ColModel& m) {
    ModelGeometry g;
    std::map<uint64_t, int> index;
    for (const auto& [id, p] : m.points) {
        index[id] = (int)g.points.size();
        g.points.push_back({p.xyz[0], p.xyz[1], p.xyz[2]});
        g.track.push_back((int)(p.track.size() / 2));
    }
    for (const auto& [id, im] : m.images) {
        ModelGeometry::View v;
        v.name = im.name;
        const Mat3 Rw2c = quat_to_R(im.q);
        v.R = sfm::transpose(Rw2c);
        v.centre = sfm::mul(v.R, Vec3{im.t[0], im.t[1], im.t[2]}) * -1.0;
        for (uint64_t pid : im.point) {
            const auto it = pid == ~0ull ? index.end() : index.find(pid);
            if (it != index.end()) v.seen.push_back(it->second);
        }
        g.views.push_back(v);
    }
    return g;
}

// x' = s R x + t on every pose and point.
void transform_model(ColModel& m, const sfm::Sim3& T) {
    for (auto& [id, im] : m.images) {
        sfm::Pose p{quat_to_R(im.q), {im.t[0], im.t[1], im.t[2]}};
        const sfm::Pose q = sfm::transformPose(T, p);
        R_to_quat(q.R, im.q);
        im.t[0] = q.t.x; im.t[1] = q.t.y; im.t[2] = q.t.z;
    }
    for (auto& [id, p] : m.points) {
        const Vec3 x = sfm::transformPoint(T, {p.xyz[0], p.xyz[1], p.xyz[2]});
        p.xyz[0] = x.x; p.xyz[1] = x.y; p.xyz[2] = x.z;
    }
}

// The models of a run: sparse/ itself, or its numbered subfolders in order.
std::vector<fs::path> model_dirs(const fs::path& root) {
    std::vector<fs::path> out;
    std::error_code ec;
    if (fs::exists(root / "cameras.bin", ec)) return {root};
    std::vector<std::pair<int, fs::path>> numbered;
    for (const auto& e : fs::directory_iterator(root, ec)) {
        const std::string n = e.path().filename().string();
        if (!e.is_directory(ec) || n.empty() ||
            !std::all_of(n.begin(), n.end(), [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        if (fs::exists(e.path() / "cameras.bin", ec) && fs::exists(e.path() / "images.bin", ec))
            numbered.push_back({std::stoi(n), e.path()});
    }
    std::sort(numbered.begin(), numbered.end());
    for (auto& [k, p] : numbered) out.push_back(p);
    return out;
}

// sparse/<k> subfolders that hold a binary model, in order.
std::vector<fs::path> numbered_models(const fs::path& root) {
    std::vector<std::pair<int, fs::path>> found;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(root, ec)) {
        const std::string n = e.path().filename().string();
        if (!e.is_directory(ec) || n.empty() ||
            !std::all_of(n.begin(), n.end(), [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        if (fs::exists(e.path() / "cameras.bin", ec) && fs::exists(e.path() / "images.bin", ec))
            found.push_back({std::stoi(n), e.path()});
    }
    std::sort(found.begin(), found.end());
    std::vector<fs::path> out;
    for (auto& [k, p] : found) out.push_back(p);
    return out;
}

// `name` under `root`, or the file beside it with the same stem; "" if none.
std::string resolve_image(const fs::path& root, const std::string& name) {
    std::error_code ec;
    if (fs::exists(root / name, ec)) return name;
    const fs::path rel(name);
    const fs::path dir = root / rel.parent_path();
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.is_regular_file(ec) && !image_discovery::is_hidden(e.path()) &&
            e.path().stem() == rel.stem())
            return (rel.parent_path() / e.path().filename()).generic_string();
    return "";
}

bool holds_files(const fs::path& dir) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; it != end && !ec; it.increment(ec)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (it->is_regular_file(ec)) return true;
    }
    return false;
}

std::string stem_of(const std::string& s) {
    const size_t dot = s.find_last_of('.'), slash = s.find_last_of('/');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return s;
    return s.substr(0, dot);
}

// Images whose name (by stem) is in `drop` taken out, with their observations;
// a point left with fewer than two goes too.
void remove_images(ColModel& m, const std::set<std::string>& drop) {
    for (auto it = m.images.begin(); it != m.images.end();) {
        if (!drop.count(stem_of(it->second.name))) { ++it; continue; }
        for (uint64_t pid : it->second.point) {
            auto p = m.points.find(pid);
            if (p == m.points.end()) continue;
            std::vector<uint32_t>& tr = p->second.track;
            for (size_t k = 0; k < tr.size();)
                if (tr[k] == it->first) tr.erase(tr.begin() + (long)k, tr.begin() + (long)k + 2);
                else k += 2;
        }
        it = m.images.erase(it);
    }
    for (auto it = m.points.begin(); it != m.points.end();) {
        if (it->second.track.size() >= 4) { ++it; continue; }
        for (size_t k = 0; k < it->second.track.size(); k += 2) {
            auto im = m.images.find(it->second.track[k]);
            if (im != m.images.end() && it->second.track[k + 1] < im->second.point.size())
                im->second.point[it->second.track[k + 1]] = ~0ull;
        }
        it = m.points.erase(it);
    }
}

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (char c : s) h = (h ^ (uint8_t)c) * 1099511628211ull;
    return h;
}

uint64_t file_hash(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    uint64_t h = 1469598103934665603ull;
    thread_local std::vector<char> buf(spirula::kFileBufferBytes);
    while (f) {
        f.read(buf.data(), (std::streamsize)buf.size());
        for (std::streamsize i = 0; i < f.gcount(); i++)
            h = (h ^ (uint8_t)buf[(size_t)i]) * 1099511628211ull;
    }
    if (!f.eof() || f.bad()) throw std::runtime_error("cannot hash " + p.string());
    return h;
}

std::string hex(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", (unsigned long long)v);
    return b;
}

// Identifies a model by content, not mtime; empty when a file is missing.
std::string model_hash(const fs::path& dir) {
    std::string h;
    for (const char* name : {"cameras.bin", "images.bin", "points3D.bin"}) {
        std::error_code ec;
        if (!fs::is_regular_file(dir / name, ec)) return {};
        h += hex(file_hash(dir / name));
    }
    return h;
}

// Everything the result depends on but the reconstruction: the clouds as
// files, the anchors, the options.
std::string signature(const DatasetOptions& opt, const std::string& anchors_path) {
    std::string s = "v" + std::to_string(kAlignVersion) + ";";
    std::error_code ec;
    for (const std::string& c : opt.clouds) {
        s += c + ":" + std::to_string(fs::file_size(c, ec)) + ":" +
             std::to_string((long long)fs::last_write_time(c, ec).time_since_epoch().count()) + ";";
        const auto anchors = cloud_anchors_path(c);
        if (fs::exists(anchors, ec)) {
            s += hex(file_hash(anchors));
#ifdef SS_TOOL_SFM
            s += spirula::size_time_stamp(lidar_poses_path(c));
#endif
        }
    }
    s += "anchors:" + (fs::exists(anchors_path, ec) ? hex(file_hash(anchors_path)) : "none") + ";";
    if (!opt.bag_settings.empty()) s += "bag_settings:" + opt.bag_settings + ";";
    s += "mode:" + std::to_string((int)opt.mode) + ";seeds:" + std::to_string(opt.seed_points) +
         (opt.all_points ? "all" : "") + ";depth:" + std::to_string(opt.depth_maps) +
         ";cap:" + std::to_string(opt.track_cap) + ";gaps:" + std::to_string(opt.sfm_points_in_gaps) +
         ";flip:" + std::to_string(opt.flip_masks) + ";images:" + opt.image_dir +
         ";masks:" + opt.mask_dir + ";frames:" + std::to_string((int)opt.frames) +
         ";scanner:" + std::to_string(opt.scanner_poses_only);
    return hex(fnv1a(s));
}

// One scan point's best `cap` observations, by a hash of (point, image) so the
// images kept are spread evenly and a rerun keeps the same ones.
struct Seen {
    uint32_t hash;
    uint32_t image;
    float x, y;
};

}  // namespace

// ================
// Anchors
// ================

std::vector<Anchor> read_anchors(const std::string& path) {
    std::vector<Anchor> out;
    const JsonValue j = json_parse_file(path);
    const JsonValue* list = j.find("anchors");
    if (!list || !list->is_array()) return out;
    for (const JsonValue& a : list->arr) {
        const JsonValue* c2w = a.find("c2w");
        const JsonValue* name = a.find("name");
        if (!c2w || !name || c2w->arr.size() != 3) continue;
        Anchor an;
        an.name = name->as_string();
        double t[3];
        bool whole = true;
        for (int r = 0; r < 3; r++) whole = whole && c2w->arr[(size_t)r].arr.size() == 4;
        if (!whole) continue;
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) an.R[r * 3 + c] = c2w->arr[(size_t)r].arr[(size_t)c].as_double();
            t[r] = c2w->arr[(size_t)r].arr[3].as_double();
        }
        an.R = sfm::nearestRotation(an.R);
        an.centre = {t[0], t[1], t[2]};
        if (const JsonValue* sc = a.find("scan")) an.scan = sc->as_string();
        if (const JsonValue* r = a.find("rendered")) an.rendered = r->as_bool();
        if (const JsonValue* r = a.find("rig")) {
            an.rig = r->as_string();
            an.time = a.get_double("time", 0.0);
            if (const JsonValue* p = a.find("posed")) an.posed = p->as_bool();
        }
        if (const JsonValue* c = a.find("camera")) {
            an.camera_model = (int)c->get_double("model", -1);
            an.width = (int64_t)c->get_double("width", 0);
            an.height = (int64_t)c->get_double("height", 0);
            if (const JsonValue* ps = c->find("params"))
                for (const JsonValue& v : ps->arr) an.params.push_back(v.as_double());
        }
        out.push_back(an);
    }
    return out;
}

void write_anchors(const std::string& path, const std::vector<Anchor>& anchors) {
    JsonWriter w;
    w.object();
    w.field("frame", "scan");
    w.key("anchors").array();
    for (const Anchor& a : anchors) {
        w.object();
        w.field("name", a.name);
        std::string m = "[";
        const double t[3] = {a.centre.x, a.centre.y, a.centre.z};
        for (int r = 0; r < 3; r++) {
            m += r ? ", [" : "[";
            for (int c = 0; c < 4; c++)
                m += (c ? ", " : "") + json_number_exact(c < 3 ? a.R[r * 3 + c] : t[r]);
            m += "]";
        }
        w.field_raw("c2w", m + "]");
        if (!a.scan.empty()) w.field("scan", a.scan);
        if (a.rendered) w.field("rendered", true);
        if (!a.rig.empty()) {
            w.field("rig", a.rig);
            w.field_raw("time", json_number_exact(a.time));
            if (a.posed) w.field("posed", true);
        }
        if (a.camera_model >= 0) {
            w.key("camera").object();
            w.field("model", a.camera_model);
            w.field("width", (long long)a.width);
            w.field("height", (long long)a.height);
            std::string ps = "[";
            for (size_t k = 0; k < a.params.size(); k++)
                ps += (k ? ", " : "") + json_number_exact(a.params[k]);
            w.field_raw("params", ps + "]");
            w.end();
        }
        w.end();
    }
    w.end();
    w.end();
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream f(path, std::ios::trunc);
    f << w.str();
    if (!f) throw std::runtime_error("cannot write " + path);
}

std::string cloud_anchors_path(const std::string& cloud) {
    fs::path p(cloud);
    p.replace_extension(".anchors.json");
    return p.string();
}

ExtractedPhotos extract_e57_anchors(const std::string& e57_path, const std::string& images_dir,
                                    const std::string& subdir, const std::string& anchors_path) {
    spirula::e57::Reader reader(e57_path);
    std::vector<Anchor> anchors;
    std::error_code ec;
    if (fs::exists(anchors_path, ec)) anchors = read_anchors(anchors_path);
    // A rerun replaces what this subfolder held.
    const std::string prefix = subdir + "/";
    anchors.erase(std::remove_if(anchors.begin(), anchors.end(),
                                 [&](const Anchor& a) { return a.name.rfind(prefix, 0) == 0; }),
                  anchors.end());
    const auto& images = reader.images();
    int64_t n_pin = 0, n_sph = 0;
    for (const auto& im : images) {
        E57Camera c;
        if (e57_camera(im, c) != E57Skip::None) continue;
        (std::strcmp(c.model, "PINHOLE") == 0 ? n_pin : n_sph)++;
    }
    // Pinhole faces and panoramas are different cameras to the reconstruction.
    const bool split = n_pin > 0 && n_sph > 0;
    ExtractedPhotos got;
    got.split = split;
    std::vector<double> focals, factors;
    for (size_t i = 0; i < images.size(); i++) {
        const auto& im = images[i];
        E57Camera c;
        if (e57_camera(im, c) != E57Skip::None) continue;
        const bool pin = std::strcmp(c.model, "PINHOLE") == 0;
        char stem[32];
        std::snprintf(stem, sizeof stem, "%05zu", i);
        std::string rel = subdir + "/";
        if (split) rel += pin ? "pinhole/" : "panorama/";
        rel += std::string(stem) + (im.png.empty() ? ".jpg" : ".png");
        const fs::path out = fs::path(images_dir) / rel;
        fs::create_directories(out.parent_path(), ec);
        const spirula::e57::Blob& blob = im.png.empty() ? im.jpeg : im.png;
        // An unchanged file is left alone, so a rerun does not look like new frames.
        if (fs::file_size(out, ec) != blob.length || ec) {
            const std::vector<uint8_t> bytes = reader.read_blob(blob);
            std::ofstream f(out, std::ios::binary | std::ios::trunc);
            f.write((const char*)bytes.data(), (std::streamsize)bytes.size());
            if (!f) throw std::runtime_error("cannot write " + out.string());
        }
        Anchor a;
        a.name = rel;
        a.scan = e57_path;
        // transforms.json's OpenGL axes -> OpenCV's.
        for (int r = 0; r < 3; r++) {
            a.R[r * 3] = c.c2w[r * 4];
            a.R[r * 3 + 1] = -c.c2w[r * 4 + 1];
            a.R[r * 3 + 2] = -c.c2w[r * 4 + 2];
        }
        a.centre = {c.c2w[3], c.c2w[7], c.c2w[11]};
        a.width = c.width;
        a.height = c.height;
        if (pin) {
            a.camera_model = 1;   // COLMAP PINHOLE
            a.params = {c.fx, c.fy, c.cx, c.cy};
            focals.push_back(0.5 * (c.fx + c.fy));
            factors.push_back(0.5 * (c.fx + c.fy) / (double)c.width);
        } else {
            a.camera_model = 17;  // EQUIRECTANGULAR, (w, h)
            a.params = {(double)c.width, (double)c.height};
        }
        anchors.push_back(a);
        (pin ? got.pinhole : got.panorama)++;
    }
    write_anchors(anchors_path, anchors);
    if (!focals.empty()) {
        std::nth_element(focals.begin(), focals.begin() + focals.size() / 2, focals.end());
        got.focal = focals[focals.size() / 2];
        std::nth_element(factors.begin(), factors.begin() + factors.size() / 2, factors.end());
        got.focal_factor = factors[factors.size() / 2];
    }
    return got;
}

namespace {

// Where to stand: the scanner's own stations, else a trajectory file beside the
// cloud thinned to one position every `step` metres.
std::vector<Vec3> view_positions(const std::vector<std::string>& clouds, bool& tripod) {
    std::vector<Vec3> out;
    tripod = false;
    for (const std::string& c : clouds) {
        spirula::cloud::Reader r(c);
        for (const auto& st : r.info().stations) out.push_back({st.origin[0], st.origin[1], st.origin[2]});
    }
    if (!out.empty()) { tripod = true; return out; }
    constexpr double kStep = 2.0;
    for (const std::string& c : clouds) {
        fs::path traj = fs::path(c);
        traj.replace_extension(".trajectory" + fs::path(c).extension().string());
        std::error_code ec;
        if (!fs::exists(traj, ec)) continue;
        spirula::cloud::Reader r(traj.string());
        r.read([&](const spirula::e57::Point* p, size_t n) {
            for (size_t i = 0; i < n; i++) {
                const Vec3 x{p[i].xyz[0], p[i].xyz[1], p[i].xyz[2]};
                if (out.empty() || (x - out.back()).norm() >= kStep) out.push_back(x);
            }
        });
    }
    return out;
}

// The views of `clouds` together, named `<subdir>/<prefix><station>_<pitch>_<yaw>`
// and, when they are one cloud's, saying so; -1 when cancelled.
int64_t render_views_of(const std::vector<std::string>& clouds,
                        const std::string& prefix, const std::string& images_dir,
                        const std::string& subdir, std::vector<Anchor>& anchors,
                        const std::function<void(const std::string&)>& log,
                        const std::atomic<bool>* cancel) {
    bool tripod = false;
    const std::vector<Vec3> where = view_positions(clouds, tripod);
    if (where.empty()) return 0;
    std::vector<double> xyz;
    std::vector<uint8_t> rgb;
    int64_t total = 0;
    for (const std::string& c : clouds) total += spirula::cloud::Reader(c).info().points;
    const uint64_t below = draw_threshold(kDrawCap, total);
    uint64_t serial = 0;
    for (const std::string& c : clouds) {
        log(format(lmsg::reading_cloud, {c}));
        spirula::cloud::Reader r(c);
        if (!r.read([&](const spirula::e57::Point* p, size_t n) {
                for (size_t i = 0; i < n; i++) {
                    if (splitmix64(serial++) > below) continue;
                    xyz.insert(xyz.end(), p[i].xyz, p[i].xyz + 3);
                    rgb.insert(rgb.end(), p[i].rgb, p[i].rgb + 3);
                }
            }, cancel))
            return -1;
    }
    const ScanCloud cloud = build_scan_cloud(xyz, rgb, 2.0);
    std::vector<double>().swap(xyz);
    std::vector<uint8_t>().swap(rgb);

    // Level views all round, and a ring tilted up for the facades above a
    // tripod; a walk's positions are many, so each gets fewer.
    const int yaws = tripod ? 8 : 4;
    const std::vector<double> pitches = tripod ? std::vector<double>{0.0, 30.0}
                                               : std::vector<double>{0.0};
    struct View { Vec3 c; Mat3 R; std::string name; };
    std::vector<View> views;
    for (size_t si = 0; si < where.size(); si++)
        for (double pitch : pitches)
            for (int yi = 0; yi < yaws; yi++) {
                const double yaw = 2 * kPi * yi / yaws, pt = pitch * kPi / 180.0;
                const Vec3 fw{std::cos(pt) * std::cos(yaw), std::cos(pt) * std::sin(yaw), std::sin(pt)};
                const Vec3 right = fw.cross({0, 0, 1}).normalized();
                const Vec3 down = fw.cross(right);
                View v;
                v.c = where[si];
                v.R = {right.x, down.x, fw.x, right.y, down.y, fw.y, right.z, down.z, fw.z};
                char name[64];
                std::snprintf(name, sizeof name, "%04zu_%02d_%03d.jpg", si, (int)pitch,
                              yi * 360 / yaws);
                v.name = subdir + "/" + prefix + name;
                views.push_back(v);
            }
    constexpr int kSide = 1024;
    int64_t written = 0;
    std::mutex mu;
#pragma omp parallel for schedule(dynamic, 1) num_threads(spirula::omp_threads())
    for (int k = 0; k < (int)views.size(); k++) {
        if (cancel && cancel->load()) continue;
        const View& v = views[(size_t)k];
        MapCamera m;
        m.model = (int)CameraModelType::PINHOLE;
        m.width = m.height = kSide;
        m.fx = m.fy = kSide / 2.0;
        m.cx = m.cy = kSide / 2.0;
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) m.c2w[r * 4 + c] = v.R[r * 3 + c];
            m.c2w[r * 4 + 3] = r == 0 ? v.c.x : r == 1 ? v.c.y : v.c.z;
        }
        std::vector<uint8_t> px;
        render_color(cloud, m, px);
        // A view mostly of nothing (into the sky, or inside a wall) is no anchor.
        int64_t lit = 0;
        for (size_t j = 0; j < px.size(); j += 3) lit += px[j] | px[j + 1] | px[j + 2];
        if (lit < (int64_t)kSide * kSide / 4) continue;
        const fs::path out = fs::path(images_dir) / v.name;
        if (!stbi_write_jpg(out.string().c_str(), kSide, kSide, 3, px.data(), 95)) continue;
        Anchor a;
        a.name = v.name;
        a.R = v.R;
        a.centre = v.c;
        a.scan = clouds.size() == 1 ? clouds[0] : "";
        a.rendered = true;
        std::lock_guard<std::mutex> lk(mu);
        anchors.push_back(a);
        written++;
    }
    return written;
}

}  // namespace

int64_t render_anchor_views(const std::vector<std::string>& clouds, bool each_scan,
                            const std::string& images_dir, const std::string& subdir,
                            const std::string& anchors_path,
                            const std::function<void(const std::string&)>& log,
                            const std::atomic<bool>* cancel) {
    std::vector<Anchor> anchors;
    std::error_code ec;
    if (fs::exists(anchors_path, ec)) anchors = read_anchors(anchors_path);
    const std::string prefix = subdir + "/";
    anchors.erase(std::remove_if(anchors.begin(), anchors.end(),
                                 [&](const Anchor& a) { return a.name.rfind(prefix, 0) == 0; }),
                  anchors.end());
    fs::remove_all(fs::path(images_dir) / subdir, ec);
    fs::create_directories(fs::path(images_dir) / subdir, ec);
    int64_t written = 0;
    if (each_scan) {
        for (size_t k = 0; k < clouds.size(); k++) {
            char head[32];
            std::snprintf(head, sizeof head, "%02zu_", k);
            const int64_t n = render_views_of({clouds[k]}, head, images_dir, subdir, anchors,
                                              log, cancel);
            if (n < 0) return 0;
            written += n;
        }
    } else {
        written = render_views_of(clouds, "", images_dir, subdir, anchors, log, cancel);
        if (written < 0) return 0;
    }
    std::sort(anchors.begin(), anchors.end(),
              [](const Anchor& a, const Anchor& b) { return a.name < b.name; });
    write_anchors(anchors_path, anchors);
    return written;
}

bool scans_share_frame(const std::vector<std::string>& clouds) {
    std::vector<std::vector<spirula::cloud::Station>> stations;
    for (const std::string& c : clouds) stations.push_back(spirula::cloud::Reader(c).info().stations);
    return scans_share_frame(stations);
}

namespace {

struct ModelFit {
    bool ok = false;
    bool shape_missed = false;        // had no anchor, and its shape placed it nowhere
    sfm::Sim3 T;                      // model -> scan frame
    AnchorFit anchors;                // when `mode` used them
    IcpStats icp;
};

// What a model's gauge.txt says of its unit: metres, and how surely.
struct ModelUnit {
    bool metric = false;
    double sigma = 0;
};

ModelUnit read_model_unit(const fs::path& dir) {
    ModelUnit u;
    std::ifstream f(dir / "gauge.txt");
    std::string key;
    while (f >> key) {
        if (key == "metric") {
            int v = 0;
            f >> v;
            u.metric = v != 0;
        } else if (key == "scale_sigma") {
            f >> u.sigma;
        } else {
            std::getline(f, key);
        }
    }
    return u;
}

// How a model no image anchors may still be placed: by its shape in `surface`,
// its unit within [lo, hi] of the scan's (zeros: unknown), or where `known` has it.
struct ShapeHelp {
    const std::vector<Vec3>* surface = nullptr;
    double lo = 0, hi = 0;
    const sfm::Sim3* known = nullptr;
};

ShapeHelp shape_help(const std::vector<Vec3>& surface, const ModelUnit& unit) {
    ShapeHelp h;
    h.surface = &surface;
    if (unit.metric) {
        const double slack = 1.0 + std::min(0.5, std::max(0.15, 4.0 * unit.sigma));
        h.lo = 1.0 / slack;
        h.hi = slack;
    }
    return h;
}

std::vector<Vec3> plain_points(const std::vector<double>& xyz, size_t most) {
    std::vector<Vec3> out;
    const size_t n = xyz.size() / 3, stride = std::max<size_t>(1, n / most);
    for (size_t i = 0; i < n; i += stride) out.push_back({xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]});
    return out;
}

// Of a fit that starts from the shape, what the search takes; and the steps a
// surface fit usually needs.
constexpr double kShapeShare = 0.85;
constexpr double kUsualIcpSteps = 40.0;

// A model no image anchors, placed by its shape (sfm/lidar/ShapeFit.h).
bool fit_by_shape(const ModelGeometry& g, const ShapeHelp& help, int64_t index,
                  const std::function<void(const std::string&)>& log, const AlignWatch& watch, sfm::Sim3& T) {
#ifdef SS_TOOL_SFM
    const std::vector<Vec3>& surface = *help.surface;
    std::vector<Vec3> points;
    for (size_t i = 0; i < g.points.size(); i++)
        if (g.track[i] >= 3) points.push_back(g.points[i]);
    if (surface.empty() || points.size() < 500) return false;
    log(format(lmsg::shape_try, {(long long)index}));
    sfm::lidar::ShapeOptions so;
    so.scale_lo = help.lo;
    so.scale_hi = help.hi;
    so.watch = [&](const sfm::lidar::ShapeStep& s) {
        watch({s.settling ? AlignStage::Settle : AlignStage::Search, s.T, s.attempt, s.attempts, s.iteration,
               kShapeShare * s.done});
    };
    const sfm::lidar::ShapeFit fit = sfm::lidar::fitShape(points, surface, so);
    if (spirula::env("LIDAR_SHAPE_LOG")) {
        std::fprintf(stderr, "shape fit: ok %d, %d hypotheses, by walls %d, tolerance %.3f m\n", (int)fit.ok,
                     fit.hypotheses, (int)fit.by_walls, fit.tolerance);
        for (const sfm::lidar::ShapePlacement& p : fit.tried)
            std::fprintf(stderr, "  score %.1f on surface %.1f%% tight %.1f%% median %.3f m scale %.4f t %.2f %.2f %.2f\n",
                         p.score, 100 * p.on_surface, 100 * p.tight, p.median, p.T.scale, p.T.t.x, p.T.t.y, p.T.t.z);
    }
    if (!fit.ok) {
        log(format(lmsg::shape_unsure, {(long long)index}));
        return false;
    }
    log(format(lmsg::shape_placed, {(long long)index, fixed(100.0 * fit.tried.front().on_surface, 1),
                                    fixed(fit.T.scale, 4)}));
    T = fit.T;
    return true;
#else
    (void)g; (void)help; (void)index; (void)log; (void)watch; (void)T;
    return false;
#endif
}

// One model into the anchors' frame: by the anchors, then the surface (Auto);
// the surface alone from where it is (Refine); or as it is (Keep). `probe` is
// the scan the size comes from when the anchors stand in one place.
ModelFit fit_model(const ModelGeometry& g, const std::vector<Anchor>& anchors,
                   const AlignCloud& cloud, const ScanCloud& probe, AlignMode mode,
                   int64_t index, const std::function<void(const std::string&)>& log,
                   const AlignWatch& watch, const ShapeHelp* help = nullptr) {
    ModelFit f;
    double from = 0;
    const IcpWatch surface = [&](int step, const sfm::Sim3& T) {
        watch({AlignStage::Surface, T, 0, 0, step, from + (1.0 - from) * std::min(1.0, step / kUsualIcpSteps)});
    };
    if (mode == AlignMode::Refine) {
        watch({AlignStage::Kept, f.T});
        f.T = refine_icp(g, cloud, f.T, &f.icp, surface);
        if (f.icp.iterations > 0)
            log(format(lmsg::model_icp, {fixed(f.icp.median_m, 3),
                                         fixed(100.0 * f.icp.inlier_frac, 1)}));
        f.ok = true;
        return f;
    }
    if (mode == AlignMode::Keep) {
        watch({AlignStage::Kept, f.T});
        const std::vector<float> d = scan_distances(g, cloud, f.T, 1.0);
        std::vector<float> v;
        for (float x : d) if (x == x) v.push_back(x);
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        log(format(lmsg::model_kept, {(long long)index, fixed(v.empty() ? 0.0 : v[v.size() / 2], 3)}));
        f.ok = true;
        return f;
    }
    f.anchors = fit_anchors(g, anchors);
    if (!f.anchors.ok) {
        // Nothing shared with the scan but the place itself.
        bool by_shape = false;
        if (mode == AlignMode::Auto && help && help->known) {
            f.T = *help->known;
            by_shape = true;
        } else if (mode == AlignMode::Auto && help && help->surface) {
            by_shape = fit_by_shape(g, *help, index, log, watch, f.T);
            f.shape_missed = !by_shape;
            from = kShapeShare;
        }
        if (by_shape) {
            f.ok = true;
            const sfm::Sim3 Ti = refine_icp(g, cloud, f.T, &f.icp, surface);
            if (f.icp.iterations > 0 && Ti.scale > 0) {
                f.T = Ti;
                log(format(lmsg::model_icp, {fixed(f.icp.median_m, 3), fixed(100.0 * f.icp.inlier_frac, 1)}));
            }
            return f;
        }
        log(format(lmsg::model_dropped, {(long long)index}));
        return f;
    }
    // ICP from a guessed size of 1 lands anywhere, and nothing could tell.
    if (!f.anchors.scale_known) {
        int64_t n = 0;
        const double s = scale_from_depth(g, anchors, f.anchors, probe, &n);
        if (s > 0) {
            f.anchors = fit_anchors(g, anchors, s);
            log(format(lmsg::scale_from_depth, {fixed(s, 6), (long long)n}));
        }
    }
    log(format(lmsg::model_anchors, {(long long)f.anchors.registered, (long long)f.anchors.inliers,
                                     fixed(f.anchors.rot_err_deg, 2),
                                     fixed(f.anchors.centre_err_m, 3)}));
    f.T = f.anchors.T;
    f.ok = true;
    watch({AlignStage::Anchors, f.T});
    if (mode != AlignMode::Auto) return f;
    const sfm::Sim3 Ti = refine_icp(g, cloud, f.T, &f.icp, surface);
    // The fit to the surface should keep the anchors where they were.
    double spread = 0, drift = 0;
    int n = 0;
    for (const Anchor& a : anchors) {
        const int v = find_view(g, a.name);
        if (v < 0) continue;
        const Vec3 c0 = sfm::transformPoint(f.T, g.views[(size_t)v].centre);
        const Vec3 c1 = sfm::transformPoint(Ti, g.views[(size_t)v].centre);
        drift += (c1 - c0).norm();
        n++;
        for (const Anchor& b : anchors) spread = std::max(spread, (a.centre - b.centre).norm());
    }
    drift = n ? drift / n : 0;
    if (f.icp.iterations == 0) {
        // Too few points to fit a surface to: the anchors' fit stands.
    } else if (!(Ti.scale > 0) ||
               (f.anchors.scale_known && drift > std::max(0.1, kAnchorDrift * spread) &&
                drift > 5 * std::max(f.anchors.centre_err_m, 0.02))) {
        log(format(lmsg::model_icp_rejected, {fixed(drift, 3)}));
        watch({AlignStage::Reverted, f.T, 0, 0, 0, 1.0});
    } else {
        f.T = Ti;
        log(format(lmsg::model_icp, {fixed(f.icp.median_m, 3),
                                     fixed(100.0 * f.icp.inlier_frac, 1)}));
    }
    return f;
}

}  // namespace

// ================
// The dataset
// ================

namespace {

// Anchors that hold the scanner's pose at a picture's time (a bag's cameras)
// become the camera's own, by where the reconstruction put those pictures.
void resolve_rig_anchors(std::vector<Anchor>& anchors, [[maybe_unused]] const std::vector<ModelGeometry>& geoms,
                         [[maybe_unused]] const fs::path& beside, const std::function<void(const std::string&)>& log) {
    std::map<std::pair<std::string, std::string>, std::vector<size_t>> rigs;
    for (size_t i = 0; i < anchors.size(); i++)
        if (!anchors[i].rig.empty()) rigs[{anchors[i].scan, anchors[i].rig}].push_back(i);
    if (rigs.empty()) return;
    std::vector<char> drop(anchors.size(), 0);
    for (const auto& [key, list] : rigs) {
        bool placed = false;
#ifdef SS_TOOL_SFM
        // A dataset that moved keeps its cloud beside its anchors.
        std::error_code ec;
        std::string poses_path = app::lidar_poses_path(key.first);
        if (!fs::exists(poses_path, ec))
            poses_path = app::lidar_poses_path((beside / fs::path(key.first).filename()).string());
        app::LidarPoses poses;
        std::string error;
        if (app::read_lidar_poses(poses_path, poses, error)) {
            const sfm::lidar::PoseAt at = [&](double t, Mat3& R, Vec3& p) { return poses.at(t, R, p); };
            std::vector<sfm::lidar::RigView> views;
            for (size_t i : list)
                for (size_t mi = 0; mi < geoms.size(); mi++) {
                    const int v = find_view(geoms[mi], anchors[i].name);
                    if (v < 0) continue;
                    const ModelGeometry::View& view = geoms[mi].views[(size_t)v];
                    views.push_back({anchors[i].time, view.R, view.centre, (int)mi});
                }
            const sfm::lidar::RigFit fit = sfm::lidar::fitRig(at, views);
            app::say_rig_fit(key.second.c_str(), fit, views.size());
            if (fit.ok) {
                placed = true;
                for (size_t i : list)
                    if (!sfm::lidar::rigCameraAt(at, fit, anchors[i].time, anchors[i].R, anchors[i].centre))
                        drop[i] = 1;
                log(format(lmsg::rig_placed, {key.second, (long long)fit.inliers, fixed(fit.turn_err_deg, 2),
                                              fixed(fit.place_err_m, 3), fixed(fit.lag * 1e3, 1)}));
            }
        }
#endif
        if (placed) continue;
        bool any = false;
        for (size_t i : list) {
            if (anchors[i].posed) any = true;
            else drop[i] = 1;
        }
        log(format(any ? lmsg::rig_kept : lmsg::rig_lost, {key.second}));
    }
    size_t w = 0;
    for (size_t i = 0; i < anchors.size(); i++) {
        if (drop[i]) continue;
        anchors[i].rig.clear();
        anchors[w++] = anchors[i];
    }
    anchors.resize(w);
}

}  // namespace

DatasetResult write_lidar_dataset(const DatasetOptions& opt,
                                  const std::function<void(const std::string&)>& log,
                                  const std::atomic<bool>* cancel, const DatasetProgress& progress,
                                  app::AlignLive* live) {
    DatasetResult res;
    auto cancelled = [&] { return cancel && cancel->load(); };
    auto at = [&](DatasetPhase phase, double f) {
        if (progress) progress(phase, std::min(1.0, std::max(0.0, f)));
    };
    const fs::path ds(opt.dataset);
    std::error_code ec;

    const std::string anchors_path =
        opt.anchors.empty() ? (ds / "lidar" / "anchors.json").string() : opt.anchors;
    std::vector<Anchor> anchors;
    if (fs::exists(anchors_path, ec)) anchors = read_anchors(anchors_path);
    for (const std::string& c : opt.clouds) {
        const std::string own = cloud_anchors_path(c);
        if (!fs::exists(own, ec)) continue;
        const std::vector<Anchor> more = read_anchors(own);
        anchors.insert(anchors.end(), more.begin(), more.end());
    }
    if (!anchors.empty()) log(format(lmsg::anchors_read, {(long long)anchors.size()}));
    bool placeable = false;
    for (const Anchor& a : anchors) placeable = placeable || (a.camera_model >= 0 && !a.rendered);

    // Only scanner poses can make a run write into a folder that does not exist yet.
    if (placeable) fs::create_directories(ds);
    else if (!fs::is_directory(ds, ec))
        throw std::runtime_error(format(lmsg::err_no_model, {ds.string()}));

    // Held to the end: two runs on one dataset would delete each other's staging.
    const spirula::FileLock run_lock(ds / "sparse.lidar_lock");

    // sparse/0 is ours while its model files still have the bytes this step wrote.
    const fs::path sparse = ds / "sparse", kept = ds / kUnalignedDir;
    const fs::path marker = sparse / "0" / kAlignedMarker;
    JsonValue last;
    if (fs::exists(marker, ec)) {
        try {
            last = json_parse_file(marker.string());
        } catch (const std::exception&) {
        }
    }
    const fs::path images_bin = sparse / "0" / "images.bin";
    bool ours = fs::exists(marker, ec);
    if (const JsonValue* last_model = last.find("model")) {
        ours = last_model->as_string() == model_hash(sparse / "0");
    } else if (const JsonValue* last_hash = last.find("images_bin")) {
        ours = fs::is_regular_file(images_bin, ec) &&
               last_hash->as_string() == hex(file_hash(images_bin));
    } else if (const JsonValue* last_stamp = last.find("images_bin_stamp")) {
        // A stamp with an equal size but another mtime cannot settle ownership.
        const std::string written = last_stamp->as_string();
        const std::string current = spirula::size_time_stamp(images_bin);
        ours = written == current;
        const size_t sep = written.find(':');
        if (!ours && sep != std::string::npos && current.compare(0, sep + 1, written, 0, sep + 1) == 0)
            throw std::runtime_error("cannot tell whether " + (sparse / "0").string() +
                                     " is this step's result; delete lidar_alignment.json if it is a "
                                     "new reconstruction, or delete sparse/0 to align sparse_unaligned/ again");
    }
    // An export's model written flat into sparse/ is read where it is and
    // never moved; numbered models not yet aligned are set aside at the end.
    const bool flat = fs::exists(sparse / "cameras.bin", ec);
    std::vector<fs::path> fresh = numbered_models(sparse);
    if (ours) fresh.erase(std::remove(fresh.begin(), fresh.end(), sparse / "0"), fresh.end());
    std::vector<fs::path> sources;
    if (!fresh.empty()) sources = fresh;
    else if (fs::exists(kept, ec)) sources = model_dirs(kept);
    else if (flat) sources = {sparse};
    else if (!ours && fs::exists(sparse, ec) && holds_files(sparse))
        throw std::runtime_error(format(lmsg::err_unreadable_model, {sparse.string()}));
    if (opt.scanner_poses_only) sources.clear();
    const std::string sig = signature(opt, anchors_path);
    if (ours && fresh.empty() && !opt.overwrite) {
        const JsonValue* last_sig = last.find("signature");
        if (last_sig && last_sig->as_string() == sig) {
            log(format(lmsg::reused, {(sparse / "0").string()}));
            res.images = (int64_t)read_model(sparse / "0").images.size();
            return res;
        }
    }
    std::vector<ColModel> models;
    std::vector<ModelUnit> units;
    for (const fs::path& d : sources) {
        models.push_back(read_model(d));
        units.push_back(read_model_unit(d));
    }
    if (models.empty() && !placeable)
        throw std::runtime_error(format(lmsg::err_no_model, {ds.string()}));
    res.models = (int)models.size();
    std::vector<ModelGeometry> geoms;
    for (const ColModel& m : models) geoms.push_back(geometry_of(m));
    resolve_rig_anchors(anchors, geoms, fs::path(anchors_path).parent_path(), log);

    // ---- which frame each cloud is in ----
    // An anchor that names no cloud of this run leaves no way to tell, and
    // keeps them all in one.
    const size_t n_clouds = opt.clouds.size();
    std::vector<int> scan_of(anchors.size(), -1);
    {
        std::vector<fs::path> canon;
        for (const std::string& c : opt.clouds) canon.push_back(fs::weakly_canonical(c, ec));
        for (size_t i = 0; i < anchors.size(); i++) {
            if (anchors[i].scan.empty()) continue;
            const fs::path a = fs::weakly_canonical(anchors[i].scan, ec);
            for (size_t k = 0; k < n_clouds && scan_of[i] < 0; k++)
                if (a == canon[k]) scan_of[i] = (int)k;
        }
    }
    const bool nameless = std::find(scan_of.begin(), scan_of.end(), -1) != scan_of.end();
    bool one_frame = n_clouds <= 1 || opt.frames == ScanFrameMode::Shared ||
                     opt.mode == AlignMode::Keep || opt.mode == AlignMode::Refine || nameless;
    if (!one_frame && opt.frames == ScanFrameMode::Auto) one_frame = scans_share_frame(opt.clouds);
    // A bag's cloud starts where its own recording did: with no image of a
    // model in it, it shares no frame with any other.
    std::vector<char> apart(n_clouds, 0);
    bool any_apart = false;
#ifdef SS_TOOL_SFM
    if (n_clouds > 1 && opt.mode == AlignMode::Auto && opt.frames != ScanFrameMode::Shared && !nameless) {
        std::vector<char> seen(n_clouds, 0);
        for (size_t i = 0; i < anchors.size(); i++)
            for (size_t mi = 0; mi < geoms.size() && !seen[(size_t)scan_of[i]]; mi++)
                seen[(size_t)scan_of[i]] = find_view(geoms[mi], anchors[i].name) >= 0;
        for (size_t k = 0; k < n_clouds; k++) {
            apart[k] = !seen[k] && fs::exists(::app::lidar_poses_path(opt.clouds[k]), ec);
            any_apart = any_apart || apart[k];
        }
    }
#endif
    if (any_apart) one_frame = false;
    ScanFrames groups;
    groups.frame.assign(n_clouds, 0);
    groups.count = 1;
    std::vector<std::optional<sfm::Sim3>> scan_placement(n_clouds, sfm::Sim3{});
    if (!one_frame) {
        groups = group_scan_frames(geoms, anchors, scan_of, (int)n_clouds);
        if (groups.count == 1 && !any_apart) log(lmsg::frames_agree.get());
        // The first of them is the reference when nothing else is.
        bool base = false;
        for (size_t k = 0; k < n_clouds; k++) base = base || (groups.frame[k] == 0 && !apart[k]);
        for (size_t k = 0; k < n_clouds; k++) {
            if (!apart[k]) continue;
            groups.frame[k] = base ? groups.count++ : 0;
            base = true;
        }
    }
    // Models the frames step already placed by their shape, in frame 0.
    std::vector<std::optional<sfm::Sim3>> shaped(models.size());
    std::vector<char> unshaped(models.size(), 0);

    // ---- one pass over the clouds ----
    // One reader open at a time: each keeps its file open (Windows allows 512
    // streams), and an E57 one a 16 MiB buffer.
    int64_t total = 0;
    bool any_color = false;
    for (size_t k = 0; k < n_clouds; k++) {
        if (groups.frame[k] < 0) continue;
        const spirula::cloud::Reader r(opt.clouds[k]);
        total += r.info().points;
        any_color = any_color || r.info().has_color;
    }
    const uint64_t draw_below = draw_threshold(kDrawCap, total);
    std::vector<double> draw_xyz, all_xyz;
    std::vector<uint8_t> draw_rgb, all_rgb;
    // Where each cloud's points end in the draw (and in all_xyz).
    std::vector<size_t> draw_end(n_clouds, 0), all_end(n_clouds, 0);
    uint64_t serial = 0;
    for (size_t k = 0; k < n_clouds; k++) {
        if (groups.frame[k] >= 0) {
            log(format(lmsg::reading_cloud, {opt.clouds[k]}));
            spirula::cloud::Reader r(opt.clouds[k]);
            const bool whole = r.read([&](const spirula::e57::Point* p, size_t n) {
                for (size_t i = 0; i < n; i++) {
                    if (opt.all_points) {
                        all_xyz.insert(all_xyz.end(), p[i].xyz, p[i].xyz + 3);
                        all_rgb.insert(all_rgb.end(), p[i].rgb, p[i].rgb + 3);
                    }
                    if (splitmix64(serial++) > draw_below) continue;
                    draw_xyz.insert(draw_xyz.end(), p[i].xyz, p[i].xyz + 3);
                    draw_rgb.insert(draw_rgb.end(), p[i].rgb, p[i].rgb + 3);
                }
                at(DatasetPhase::Reading, (double)serial / (double)std::max<int64_t>(1, total));
            }, cancel);
            if (!whole) { res.cancelled = true; return res; }
        }
        draw_end[k] = draw_xyz.size() / 3;
        all_end[k] = all_xyz.size() / 3;
    }

    // Random subsets of the draw (of the clouds `only` marks): every k-th by
    // a hash, so they are repeatable.
    auto subset = [&](int64_t want, std::vector<double>& xyz, std::vector<uint8_t>& rgb,
                      uint64_t salt, const std::vector<char>* only = nullptr) {
        int64_t n = 0;
        for (size_t k = 0, begin = 0; k < n_clouds; begin = draw_end[k++])
            if (!only || (*only)[k]) n += (int64_t)(draw_end[k] - begin);
        const uint64_t below = draw_threshold(want, n);
        for (size_t k = 0, begin = 0; k < n_clouds; begin = draw_end[k++]) {
            if (only && !(*only)[k]) continue;
            for (size_t i = begin; i < draw_end[k]; i++) {
                if (splitmix64(i ^ salt) > below) continue;
                xyz.insert(xyz.end(), &draw_xyz[i * 3], &draw_xyz[i * 3] + 3);
                rgb.insert(rgb.end(), &draw_rgb[i * 3], &draw_rgb[i * 3] + 3);
            }
        }
    };

    // ---- every frame moved into the first's ----
    // The models fitted to frame 0 alone place each other frame, rigidly,
    // through its anchors in them; a frame none of them sees is left out.
    at(DatasetPhase::Placing, 0.0);
    // Half of placing is the scans against each other, where there are several.
    const double scans_share = groups.count > 1 ? 0.5 : 0.0;
    // Each step of it as a viewer sees it, now or from the file it is left in.
    app::AlignLive own_live;
    if (!live) live = &own_live;
    live->reset();
    AlignRecorder recorder(*live, (size_t)groups.count, models.size());
    std::vector<int> model_body(models.size(), -1);
    auto add_models = [&] {
        for (size_t mi = 0; mi < models.size(); mi++)
            if (model_body[mi] < 0 && !geoms[mi].views.empty()) model_body[mi] = recorder.add_model((int)mi, geoms[mi]);
    };
    // A frame by its first scan's name, and how many more are in it.
    auto frame_name = [&](int f) {
        std::string name;
        int more = 0;
        for (size_t k = 0; k < n_clouds; k++) {
            if (groups.frame[k] != f) continue;
            if (name.empty()) name = fs::path(opt.clouds[k]).filename().u8string();
            else more++;
        }
        return more ? name + " +" + std::to_string(more) : name;
    };
    if (groups.count > 1) {
        std::vector<char> first(n_clouds, 0);
        for (size_t k = 0; k < n_clouds; k++) first[k] = groups.frame[k] == 0;
        std::vector<double> f_xyz;
        std::vector<uint8_t> f_rgb;
        subset(kAlignDraw, f_xyz, f_rgb, 0x51ED270B, &first);
        const std::vector<Vec3> surface0 = plain_points(f_xyz, 600000);
        const ScanCloud probe0 = build_scan_cloud(f_xyz, f_rgb, 2.0);
        const AlignCloud cloud0 = make_align_cloud(f_xyz, f_rgb, kAlignTarget);
        std::vector<int> frame_body((size_t)groups.count, -1);
        frame_body[0] = recorder.add_scan(frame_name(0), cloud0);
        for (int f = 1; f < groups.count; f++) {
            std::vector<char> own(n_clouds, 0);
            for (size_t k = 0; k < n_clouds; k++) own[k] = groups.frame[k] == f;
            std::vector<double> o_xyz;
            std::vector<uint8_t> o_rgb;
            subset(kShownDraw, o_xyz, o_rgb, 0x5A0B1E55, &own);
            frame_body[(size_t)f] = recorder.add_scan(frame_name(f), o_xyz, o_rgb);
        }
        add_models();
        // The models against the first frame, then each other frame.
        const double parts = (double)models.size() + groups.count - 1;
        auto part_at = [&](double part, double done) { at(DatasetPhase::Placing, scans_share * (part + done) / parts); };
        std::vector<Anchor> anchors0;
        for (size_t i = 0; i < anchors.size(); i++)
            if (groups.frame[(size_t)scan_of[i]] == 0) anchors0.push_back(anchors[i]);
        std::vector<std::optional<sfm::Sim3>> fits(models.size());
        const auto quiet = [](const std::string&) {};
        for (size_t mi = 0; mi < models.size(); mi++) {
            if (cancelled()) { res.cancelled = true; return res; }
            part_at((double)mi, 0.0);
            const AlignWatch watch = [&](const AlignMove& m) {
                recorder.step(model_body[mi], m, cloud0);
                part_at((double)mi, m.done);
            };
            ModelFit f =
                fit_model(geoms[mi], anchors0, cloud0, probe0, opt.mode, (int64_t)mi, quiet, watch);
            if (!f.ok && any_apart && !geoms[mi].views.empty()) {
                const ShapeHelp help = shape_help(surface0, units[mi]);
                f = fit_model(geoms[mi], anchors0, cloud0, probe0, opt.mode, (int64_t)mi, log, watch, &help);
                if (f.ok) shaped[mi] = f.T;
                unshaped[mi] = f.shape_missed;
            }
            if (f.ok) fits[mi] = f.T;
        }
        std::vector<FramePlacement> placed = place_frames(geoms, fits, anchors, scan_of, groups);
        // A frame no image reaches: by the shape a placed model shares with it,
        // else by the shape it shares with frame 0.
        std::vector<int> by_shape((size_t)groups.count, 0);
        for (int f = 1; f < groups.count && any_apart; f++) {
            if (placed[(size_t)f].placed) continue;
            if (cancelled()) { res.cancelled = true; return res; }
            const double part_no = (double)models.size() + f - 1;
            part_at(part_no, 0.0);
            std::vector<char> own(n_clouds, 0);
            for (size_t k = 0; k < n_clouds; k++) own[k] = groups.frame[k] == f;
            std::vector<double> o_xyz;
            std::vector<uint8_t> o_rgb;
            subset(kAlignDraw, o_xyz, o_rgb, 0x51ED270B, &own);
            const std::vector<Vec3> part = plain_points(o_xyz, 600000);
            const AlignCloud ac = make_align_cloud(o_xyz, o_rgb, kAlignTarget);
            for (size_t mi = 0; mi < models.size() && !placed[(size_t)f].placed; mi++) {
                if (!fits[mi]) continue;
                ShapeHelp help;
                help.surface = &part;
                help.lo = fits[mi]->scale / 1.03;
                help.hi = fits[mi]->scale * 1.03;
                sfm::Sim3 Tm;
                // The model stands still in frame 0, and this frame comes to it.
                const AlignWatch watch = [&](const AlignMove& m) {
                    recorder.step(frame_body[(size_t)f], sfm::composeSim3(*fits[mi], sfm::invertSim3(m.T)),
                                  model_body[mi], m, ac);
                    part_at(part_no, m.done);
                };
                if (!fit_by_shape(geoms[mi], help, (int64_t)mi, log, watch, Tm)) continue;
                const sfm::Sim3 Ti = refine_icp(geoms[mi], ac, Tm, nullptr, [&](int step, const sfm::Sim3& T) {
                    watch({AlignStage::Surface, T, 0, 0, step, kShapeShare});
                });
                if (Ti.scale > 0) Tm = Ti;
                // Rigid, and exact where the model lies on this frame's cloud.
                const std::vector<float> d = scan_distances(geoms[mi], ac, Tm, 0.25);
                Vec3 c{0, 0, 0};
                double n = 0;
                for (size_t i = 0; i < d.size(); i++)
                    if (d[i] == d[i]) { c = c + geoms[mi].points[i]; n += 1; }
                if (n < 100) continue;
                c = c * (1.0 / n);
                FramePlacement& p = placed[(size_t)f];
                p.T.scale = 1.0;
                p.T.R = sfm::mul(fits[mi]->R, sfm::transpose(Tm.R));
                p.T.t = sfm::transformPoint(*fits[mi], c) - sfm::mul(p.T.R, sfm::transformPoint(Tm, c));
                p.placed = true;
                p.model = (int)mi;
                by_shape[(size_t)f] = 1;
            }
#ifdef SS_TOOL_SFM
            if (!placed[(size_t)f].placed) {
                sfm::lidar::ShapeOptions so;
                so.scale_lo = so.scale_hi = 1.0;
                so.cancel = cancel;
                so.watch = [&](const sfm::lidar::ShapeStep& s) {
                    recorder.step(frame_body[(size_t)f], {s.settling ? AlignStage::Settle : AlignStage::Search, s.T,
                                                          s.attempt, s.attempts, s.iteration}, cloud0);
                    part_at(part_no, kShapeShare * s.done);
                };
                const sfm::lidar::ShapeFit fit = sfm::lidar::fitShape(part, surface0, so);
                if (fit.ok) {
                    placed[(size_t)f].T = fit.T;
                    placed[(size_t)f].T.scale = 1.0;
                    placed[(size_t)f].placed = true;
                    by_shape[(size_t)f] = 2;
                }
            }
            // Where the two clouds overlap, their own surfaces say it best.
            if (placed[(size_t)f].placed)
                sfm::lidar::settleRigid(part, surface0, 0.3, 0.15, placed[(size_t)f].T,
                                        [&](int step, const sfm::Sim3& T) {
                    recorder.step(frame_body[(size_t)f], {AlignStage::Surface, T, 0, 0, step}, cloud0);
                });
#endif
        }
        // The rest in one step each: where their pictures put them, or nowhere.
        for (int f = 1; f < groups.count; f++) {
            const FramePlacement& p = placed[(size_t)f];
            if (p.placed && by_shape[(size_t)f]) continue;
            recorder.step(frame_body[(size_t)f], {p.placed ? AlignStage::Anchors : AlignStage::Dropped, p.T}, cloud0);
        }
        auto kept = [&](int f) { return f >= 0 && placed[(size_t)f].placed; };
        for (size_t k = 0; k < n_clouds; k++) {
            const int f = groups.frame[k];
            const std::string name = fs::path(opt.clouds[k]).filename().string();
            if (spirula::env("LIDAR_SHAPE_LOG") && kept(f)) {
                const sfm::Sim3& T = placed[(size_t)f].T;
                std::fprintf(stderr, "frame %s %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
                             name.c_str(), T.R[0], T.R[1], T.R[2], T.R[3], T.R[4], T.R[5], T.R[6], T.R[7],
                             T.R[8], T.t.x, T.t.y, T.t.z);
            }
            if (f == 0) {
                log(format(lmsg::frame_reference, {name}));
            } else if (!kept(f)) {
                log(format(lmsg::frame_left_out, {name}));
            } else {
                const sfm::Sim3& T = placed[(size_t)f].T;
                const double ang = std::acos(std::clamp((T.R[0] + T.R[4] + T.R[8] - 1.0) / 2.0, -1.0, 1.0));
                if (by_shape[(size_t)f] == 1)
                    log(format(lmsg::frame_placed_model, {name, (long long)placed[(size_t)f].model,
                                                          fixed(ang * 180.0 / kPi, 2), fixed(T.t.norm(), 3)}));
                else if (by_shape[(size_t)f] == 2)
                    log(format(lmsg::frame_placed_cloud, {name, fixed(ang * 180.0 / kPi, 2), fixed(T.t.norm(), 3)}));
                else
                    log(format(lmsg::frame_placed, {name, (long long)placed[(size_t)f].anchors,
                                                    fixed(ang * 180.0 / kPi, 2), fixed(T.t.norm(), 3)}));
            }
        }
        // In place: a cloud's points only ever move down the arrays.
        auto move = [&](std::vector<double>& xyz, std::vector<uint8_t>& rgb,
                        std::vector<size_t>& end) {
            size_t w = 0;
            for (size_t k = 0, begin = 0; k < n_clouds; k++) {
                const int f = groups.frame[k];
                const size_t stop = end[k];
                for (size_t i = begin; i < stop && kept(f); i++, w++) {
                    const Vec3 x = sfm::transformPoint(placed[(size_t)f].T,
                                                       {xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]});
                    xyz[w * 3] = x.x; xyz[w * 3 + 1] = x.y; xyz[w * 3 + 2] = x.z;
                    for (int c = 0; c < 3; c++) rgb[w * 3 + c] = rgb[i * 3 + c];
                }
                begin = stop;
                end[k] = w;
            }
            xyz.resize(w * 3);
            rgb.resize(w * 3);
        };
        move(draw_xyz, draw_rgb, draw_end);
        if (opt.all_points) move(all_xyz, all_rgb, all_end);
        std::vector<Anchor> moved;
        for (size_t i = 0; i < anchors.size(); i++) {
            const int f = groups.frame[(size_t)scan_of[i]];
            if (!kept(f)) continue;
            Anchor a = anchors[i];
            const sfm::Sim3& T = placed[(size_t)f].T;
            a.R = sfm::mul(T.R, a.R);
            a.centre = sfm::transformPoint(T, a.centre);
            moved.push_back(a);
        }
        anchors.swap(moved);
        scan_placement.assign(n_clouds, std::nullopt);
        for (size_t k = 0; k < n_clouds; k++)
            if (kept(groups.frame[k])) scan_placement[k] = placed[(size_t)groups.frame[k]].T;
    }
    if (draw_xyz.empty()) throw std::runtime_error(lmsg::err_no_points.get());

    std::vector<double> a_xyz;
    std::vector<uint8_t> a_rgb;
    subset(kAlignDraw, a_xyz, a_rgb, 0x51ED270B);
    // The scan as plain points, for a model that has to be placed by its shape.
    const std::vector<Vec3> surface = plain_points(a_xyz, 600000);
    const ScanCloud probe = build_scan_cloud(a_xyz, a_rgb, 2.0);
    const AlignCloud cloud = make_align_cloud(a_xyz, a_rgb, kAlignTarget);
    log(format(lmsg::cloud_read, {(long long)serial, (long long)cloud.size(),
                                  fixed(cloud.voxel, 3)}));
    if (groups.count <= 1) recorder.add_scan(frame_name(0), cloud);
    add_models();

    // ---- align each model ----
    std::vector<int> aligned;
    std::vector<sfm::Sim3> transforms(models.size());
    double worst_centre = 0, worst_rot = 0;
    double best_residual = 0;
    size_t largest = 0;
    bool shape_missed = false;
    for (size_t mi = 0; mi < models.size(); mi++) {
        if (cancelled()) { res.cancelled = true; return res; }
        const auto model_at = [&](double done) {
            at(DatasetPhase::Placing, scans_share + (1.0 - scans_share) * ((double)mi + done) / (double)models.size());
        };
        model_at(0.0);
        const ModelGeometry& g = geoms[mi];
        if (g.views.empty()) continue;
        log(format(lmsg::model_head, {(long long)mi, (long long)g.views.size(),
                                      (long long)g.points.size()}));
        ShapeHelp help = shape_help(surface, units[mi]);
        if (shaped[mi]) help.known = &*shaped[mi];
        // A shape that fitted the first frame nowhere is not tried again.
        if (unshaped[mi]) help.surface = nullptr;
        const AlignWatch watch = [&](const AlignMove& m) {
            recorder.step(model_body[mi], m, cloud);
            model_at(m.done);
        };
        const ModelFit f = fit_model(g, anchors, cloud, probe, opt.mode, (int64_t)mi, log, watch, &help);
        shape_missed = shape_missed || f.shape_missed || unshaped[mi];
        if (!f.ok) {
            watch({AlignStage::Dropped, f.T, 0, 0, 0, 1.0});
            continue;
        }
        if (f.anchors.ok) {
            worst_centre = std::max(worst_centre, f.anchors.centre_err_m);
            worst_rot = std::max(worst_rot, f.anchors.rot_err_deg);
        }
        const sfm::Sim3& T = f.T;
        const double ang = std::acos(std::clamp((T.R[0] + T.R[4] + T.R[8] - 1.0) / 2.0, -1.0, 1.0));
        log(format(lmsg::model_transform, {fixed(T.scale, 6), fixed(ang * 180.0 / kPi, 3),
                                           fixed(T.t.x, 3), fixed(T.t.y, 3), fixed(T.t.z, 3)}));
        transforms[mi] = T;
        if (aligned.empty() || g.views.size() > models[largest].images.size()) {
            largest = mi;
            best_residual = f.icp.median_m;
        }
        aligned.push_back((int)mi);
    }
    geoms.clear();
    live->finish();
    res.aligned = (int)aligned.size();
    if (aligned.empty() && !placeable)
        throw std::runtime_error(shape_missed && anchors.empty() ? lmsg::err_none_shaped.get()
                                                                  : lmsg::err_none_aligned.get());

    // ---- one model in the scan's frame ----
    ColModel out;
    uint32_t next_cam = 1, next_img = 1;
    uint64_t next_pt = 1;
    std::set<std::string> merged_names;
    for (int mi : aligned) {
        ColModel& m = models[(size_t)mi];
        // Models may share images; the larger one, earlier, keeps them.
        std::set<std::string> dup;
        for (const auto& [id, im] : m.images)
            if (merged_names.count(stem_of(im.name))) dup.insert(stem_of(im.name));
        remove_images(m, dup);
        for (const auto& [id, im] : m.images) merged_names.insert(stem_of(im.name));
        transform_model(m, transforms[(size_t)mi]);
        std::map<uint32_t, uint32_t> cam_id, img_id;
        for (auto& [id, c] : m.cameras) { cam_id[id] = next_cam; out.cameras[next_cam++] = c; }
        for (auto& [id, im] : m.images) img_id[id] = next_img++;
        std::map<uint64_t, uint64_t> pt_id;
        for (auto& [id, p] : m.points) pt_id[id] = next_pt++;
        for (auto& [id, im] : m.images) {
            ColImage n = im;
            n.camera = cam_id[im.camera];
            for (uint64_t& p : n.point)
                if (p != ~0ull) {
                    auto it = pt_id.find(p);
                    p = it == pt_id.end() ? ~0ull : it->second;
                }
            out.images[img_id[id]] = std::move(n);
        }
        for (auto& [id, p] : m.points) {
            ColPoint n = p;
            for (size_t k = 0; k < n.track.size(); k += 2) n.track[k] = img_id[n.track[k]];
            out.points[pt_id[id]] = std::move(n);
        }
    }
    models.clear();
    // The scan's own renders anchored the fit; they are not photographs.
    std::set<std::string> rendered;
    for (const Anchor& a : anchors)
        if (a.rendered) rendered.insert(stem_of(a.name));
    remove_images(out, rendered);
    // Photographs the reconstruction did not place go where the scanner says,
    // unless the anchors disagree with the fit (Oxford: faces of one station
    // 0.5 m apart in the SfM) and they would not line up with it.
    const fs::path image_root = fs::path(opt.image_dir).is_absolute()
                                    ? fs::path(opt.image_dir) : ds / opt.image_dir;
    {
        std::set<std::string> have;
        for (const auto& [id, im] : out.images) have.insert(stem_of(im.name));
        std::map<std::vector<double>, uint32_t> cams;
        int64_t placed = 0, skipped = 0;
        for (const Anchor& a : anchors) {
            if (a.rendered || a.camera_model < 0 || have.count(stem_of(a.name))) continue;
            if (!aligned.empty() && (worst_centre > kPlaceCentre || worst_rot > kPlaceRot)) {
                skipped++;
                continue;
            }
            // The import may have re-encoded it (a PNG becomes a JPEG).
            const std::string file = resolve_image(image_root, a.name);
            if (file.empty()) {
                skipped++;
                continue;
            }
            std::vector<double> key = a.params;
            key.push_back(a.camera_model);
            key.push_back((double)a.width);
            key.push_back((double)a.height);
            auto it = cams.find(key);
            if (it == cams.end()) {
                ColCamera c;
                c.model = a.camera_model;
                c.width = (uint64_t)a.width;
                c.height = (uint64_t)a.height;
                c.params = a.params;
                out.cameras[next_cam] = c;
                it = cams.emplace(key, next_cam++).first;
            }
            ColImage im;
            im.camera = it->second;
            im.name = file;
            const Mat3 Rw2c = sfm::transpose(a.R);
            R_to_quat(Rw2c, im.q);
            const Vec3 t = sfm::mul(Rw2c, a.centre) * -1.0;
            im.t[0] = t.x; im.t[1] = t.y; im.t[2] = t.z;
            out.images[next_img++] = std::move(im);
            placed++;
        }
        if (placed) log(format(lmsg::placed_by_scanner, {(long long)placed}));
        if (skipped)
            log(format(lmsg::not_placed, {(long long)skipped, fixed(worst_centre, 3)}));
    }
    res.images = (int64_t)out.images.size();
    log(format(lmsg::aligned_summary, {(long long)res.aligned, (long long)res.models,
                                       (long long)res.images}));
    res.residual_m = best_residual;
    const fs::path tmp = ds / "sparse.lidar_tmp";
    const fs::path model_dir = tmp / "0", old = tmp / "old";
    if (fs::exists(old))
        throw std::runtime_error("restore or move aside the previous model at " + old.string());
    fs::remove_all(tmp, ec);
    write_model(out, model_dir);

    // ---- the cameras as the trainer reads them ----
    DatasetParserConfig pc;
    pc.recon_dir = "sparse.lidar_tmp/0";
    pc.image_dir = opt.image_dir;
    pc.mask_dir = opt.mask_dir;
    pc.probe_image_size = probe_image_size;
    const ParsedDataset pd = parse_colmap_dataset(ds.string(), pc);
    const fs::path image_canon = fs::weakly_canonical(image_root, ec);
    std::map<std::string, uint32_t> by_stem;
    for (const auto& [id, im] : out.images) by_stem[stem_of(im.name)] = id;
    struct Frame {
        uint32_t image;
        size_t parsed;
        std::string rel;
    };
    std::vector<Frame> frames;
    for (size_t i = 0; i < pd.image_filenames.size(); i++) {
        std::string rel = fs::weakly_canonical(pd.image_filenames[i], ec)
                              .lexically_relative(image_canon).generic_string();
        auto it = by_stem.find(stem_of(rel));
        if (it != by_stem.end()) frames.push_back({it->second, i, rel});
    }
    int64_t n_ray = 0;
    for (const Frame& f : frames)
        n_ray += camhost::splits_to_pinhole_faces(pd.camera_models[f.parsed], pd.widths[f.parsed],
                                                  pd.heights[f.parsed], pd.intrins[f.parsed * 4],
                                                  pd.intrins[f.parsed * 4 + 1]);
    const bool ray = n_ray * 2 > (int64_t)frames.size();

    // ---- the seed points ----
    std::vector<double> seed_xyz;
    std::vector<uint8_t> seed_rgb;
    double voxel = 0;
    if (opt.all_points) {
        seed_xyz.swap(all_xyz);
        seed_rgb.swap(all_rgb);
    } else if (opt.seed_points > 0) {
        subset(std::clamp<int64_t>(8 * opt.seed_points, 8000000, kDrawCap), seed_xyz, seed_rgb,
               0x5EED5EED);
        voxel = thin_to_voxels(seed_xyz, seed_rgb, opt.seed_points);
    }
    const size_t n_seed = seed_xyz.size() / 3;
    const ScanCloud depth_cloud = build_scan_cloud(draw_xyz, draw_rgb, 2.0);
    std::vector<double>().swap(draw_xyz);
    std::vector<uint8_t>().swap(draw_rgb);
    if (!any_color && n_seed) log(lmsg::colorizing.get());
    MapRenderer maps(depth_cloud, (size_t)kMapSide * kMapSide);
    if (!maps.device().empty()) log(format(lmsg::maps_on_device, {maps.device()}));
    else if (!maps.why_host().empty()) log(format(lmsg::maps_on_host, {maps.why_host()}));

    // ---- per image: depth and normals, who sees which scan point, and
    // whether the scan has anything where the model's own points are ----
    // Every point of a big scan with full tracks would not fit in memory.
    const int cap = (int)std::clamp<int64_t>(
        std::min<int64_t>(opt.track_cap, (int64_t)(2e9 / 16) / std::max<int64_t>(1, (int64_t)n_seed)),
        1, 64);
    std::vector<Seen> seen(n_seed * (size_t)cap, Seen{UINT32_MAX, 0, 0, 0});
    std::vector<uint8_t> seen_n(n_seed, 0);
    std::vector<uint32_t> color_sum(any_color ? 0 : n_seed * 4, 0);
    constexpr size_t kStripes = 4096;
    std::vector<std::mutex> stripes(kStripes);
    std::map<uint64_t, std::pair<int, int>> gap_votes;   // point -> (no scan, scan)
    std::set<uint32_t> off_scan;                          // images their points disown
    std::mutex mu;
    std::exception_ptr failure;
    int64_t done = 0;
    if (opt.depth_maps) {
        fs::create_directories(ds / "depths", ec);
        fs::create_directories(ds / "normals", ec);
    }
    const int nf = (int)frames.size();
#pragma omp parallel for schedule(dynamic, 1) num_threads(spirula::omp_threads())
    for (int fi = 0; fi < nf; fi++) {
        if (cancelled()) continue;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (failure) continue;
        }
        try {
            const Frame& f = frames[(size_t)fi];
            const ColImage& im = out.images.at(f.image);
            const size_t pi = f.parsed;
            const int W = pd.widths[pi], H = pd.heights[pi];
            const double scale = std::min(1.0, (double)kMapSide / (double)std::max(W, H));
            MapCamera m;
            m.model = pd.camera_models[pi];
            m.tier = pd.camera_distortions[pi];
            for (int k = 0; k < 8; k++) m.dist[k] = pd.dist_coeffs[pi * 8 + k];
            m.width = std::max(1, (int)std::lround(W * scale));
            m.height = std::max(1, (int)std::lround(H * scale));
            const double sx = (double)m.width / W, sy = (double)m.height / H;
            m.fx = pd.intrins[pi * 4] * sx;
            m.fy = pd.intrins[pi * 4 + 1] * sy;
            m.cx = pd.intrins[pi * 4 + 2] * sx;
            m.cy = pd.intrins[pi * 4 + 3] * sy;
            const Mat3 Rw2c = quat_to_R(im.q);
            const Mat3 Rc2w = sfm::transpose(Rw2c);
            const Vec3 C = sfm::mul(Rc2w, Vec3{im.t[0], im.t[1], im.t[2]}) * -1.0;
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++) m.c2w[r * 4 + c] = Rc2w[r * 3 + c];
                m.c2w[r * 4 + 3] = r == 0 ? C.x : r == 1 ? C.y : C.z;
            }
            std::vector<float> depth;
            std::vector<uint8_t> normal;
            maps.render(m, ray, depth, normal);
            // What the mask takes out (a passer-by in front of a wall) the scan
            // cannot speak for: blank in the maps and seen by nothing, to the
            // edge of every map pixel it touches.
            std::vector<uint8_t> keep, hidden;
            int mw = 0, mh = 0;
            if (!pd.mask_filenames.empty() && !pd.mask_filenames[pi].empty()) {
                int mc = 0;
                if (unsigned char* mk = stbi_load(pd.mask_filenames[pi].c_str(), &mw, &mh, &mc, 1)) {
                    keep.resize((size_t)mw * mh);
                    for (size_t j = 0; j < keep.size(); j++) keep[j] = (mk[j] >= 128) != opt.flip_masks;
                    stbi_image_free(mk);
                }
            }
            if (!keep.empty()) {
                hidden.assign(depth.size(), 0);
                const double kx = (double)m.width / mw, ky = (double)m.height / mh;
                for (int y = 0; y < mh; y++)
                    for (int x = 0; x < mw; x++) {
                        if (keep[(size_t)y * mw + x]) continue;
                        const int x1 = std::min(m.width, std::max((int)(x * kx) + 1, (int)std::ceil((x + 1) * kx)));
                        const int y1 = std::min(m.height, std::max((int)(y * ky) + 1, (int)std::ceil((y + 1) * ky)));
                        for (int v = (int)(y * ky); v < y1; v++)
                            for (int u = (int)(x * kx); u < x1; u++) hidden[(size_t)v * m.width + u] = 1;
                    }
                for (size_t j = 0; j < hidden.size(); j++) {
                    if (!hidden[j]) continue;
                    depth[j] = 0;
                    normal[j * 3] = normal[j * 3 + 1] = normal[j * 3 + 2] = 0;
                }
            }
            auto depth_at = [&](double px, double py) {
                const int x = (int)px, y = (int)py;
                if (x < 0 || y < 0 || x >= m.width || y >= m.height) return -1.0f;
                const size_t j = (size_t)y * m.width + x;
                return !hidden.empty() && hidden[j] ? -1.0f : depth[j];
            };
            // The model's points this image sees: does the scan have a surface
            // there, and are they on it? Mostly off it, the image is not where
            // the model put it, and it gives the dataset nothing.
            std::vector<std::pair<uint64_t, bool>> votes;
            int64_t measured = 0, on = 0;
            for (size_t k = 0; k < im.point.size(); k++) {
                if (im.point[k] == ~0ull) continue;
                const float d = depth_at(im.xy[k * 2] * sx, im.xy[k * 2 + 1] * sy);
                if (d < 0) continue;
                votes.push_back({im.point[k], d > 0});
                if (!(d > 0)) continue;
                const double* x = out.points.at(im.point[k]).xyz;
                const Vec3 p = sfm::mul(Rw2c, Vec3{x[0], x[1], x[2]} - C);
                measured++;
                on += std::fabs((ray ? p.norm() : p.z) - d) <= kOnRatio * d + kOnSlack;
            }
            if (measured >= kOnMinPoints && 2 * on < measured) {
                std::lock_guard<std::mutex> lk(mu);
                off_scan.insert(f.image);
                log(format(lmsg::progress_maps, {(long long)++done, (long long)nf}));
                at(DatasetPhase::Maps, (double)done / (double)nf);
                continue;
            }
            const std::string stem = stem_of(f.rel);
            if (opt.depth_maps) {
                const fs::path dp = ds / "depths" / (stem + ".png");
                const fs::path np = ds / "normals" / (stem + ".png");
                fs::create_directories(dp.parent_path());
                fs::create_directories(np.parent_path());
                if (!save_scan_maps(dp.string(), np.string(), depth, normal, m.width, m.height))
                    throw std::runtime_error("cannot write " + dp.string() + " or " + np.string());
            }
            // The scan points this image sees.
            unsigned char* rgb = nullptr;
            int iw = 0, ih = 0, ic = 0;
            if (!any_color && n_seed) rgb = stbi_load(pd.image_filenames[pi].c_str(), &iw, &ih, &ic, 3);
            const std::shared_ptr<const MapLens> lens = maps.lens(m);
            for (size_t s = 0; s < n_seed; s++) {
                const Vec3 X{seed_xyz[s * 3], seed_xyz[s * 3 + 1], seed_xyz[s * 3 + 2]};
                const Vec3 p = sfm::mul(Rw2c, X - C);
                const double pr[3] = {p.x, p.y, p.z};
                double px[2];
                if (!map_pixel(*lens, pr, px)) continue;
                const float d = depth_at(px[0], px[1]);
                if (!(d > 0)) continue;
                const double want = ray ? p.norm() : p.z;
                if (std::fabs(want - d) > kSeenRatio * d + kSeenSlack) continue;
                const float ox = (float)(px[0] / sx), oy = (float)(px[1] / sy);
                const uint32_t h = (uint32_t)splitmix64(((uint64_t)s << 24) ^ f.image);
                std::lock_guard<std::mutex> lk(stripes[s % kStripes]);
                Seen* slot = &seen[s * (size_t)cap];
                uint8_t& cnt = seen_n[s];
                if (cnt < 255) cnt++;
                int worst = 0;
                for (int k = 1; k < cap; k++)
                    if (slot[k].hash > slot[worst].hash) worst = k;
                if (h < slot[worst].hash) slot[worst] = Seen{h, f.image, ox, oy};
                if (rgb) {
                    const int x = std::clamp((int)ox, 0, iw - 1), y = std::clamp((int)oy, 0, ih - 1);
                    if (keep.empty() || keep[(size_t)std::min(mh - 1, y * mh / ih) * mw +
                                             std::min(mw - 1, x * mw / iw)]) {
                        const unsigned char* c = rgb + ((size_t)y * iw + x) * 3;
                        uint32_t* acc = &color_sum[s * 4];
                        acc[0] += c[0]; acc[1] += c[1]; acc[2] += c[2]; acc[3]++;
                    }
                }
            }
            if (rgb) stbi_image_free(rgb);
            std::lock_guard<std::mutex> lk(mu);
            for (auto& [id, has] : votes) (has ? gap_votes[id].second : gap_votes[id].first)++;
            res.depth_maps += opt.depth_maps;
            log(format(lmsg::progress_maps, {(long long)++done, (long long)nf}));
            at(DatasetPhase::Maps, (double)done / (double)nf);
        } catch (...) {
            std::lock_guard<std::mutex> lk(mu);
            if (!failure) failure = std::current_exception();
        }
    }
    if (failure) std::rethrow_exception(failure);
    if (cancelled()) { res.cancelled = true; return res; }
    if (!off_scan.empty()) {
        std::set<std::string> stems;
        for (uint32_t id : off_scan) stems.insert(stem_of(out.images.at(id).name));
        remove_images(out, stems);
        res.images = (int64_t)out.images.size();
        log(format(lmsg::images_off_scan, {(long long)off_scan.size()}));
    }

    // The reconstruction's points as they are before the scan's replace them.
    const fs::path sfm_points = ds / kSfmPoints;
    fs::remove(sfm_points, ec);
    if (n_seed > 0 && !out.points.empty()) {
        fs::create_directories(sfm_points.parent_path(), ec);
        spirula::PointCloudWriter w(sfm_points.string(), spirula::PlyCoordinates::Float64);
        for (const auto& [id, p] : out.points) w.append(p.xyz, p.rgb);
        w.finish();
    }

    // ---- the final model: the reconstruction's points where the scan has
    // none, then the scan's points with their tracks ----
    if (n_seed > 0 || !opt.sfm_points_in_gaps) {
        for (auto it = out.points.begin(); it != out.points.end();) {
            const auto v = gap_votes.find(it->first);
            const bool gap = v != gap_votes.end() && v->second.first > v->second.second;
            if (opt.sfm_points_in_gaps && gap) { ++it; continue; }
            for (size_t k = 0; k < it->second.track.size(); k += 2) {
                auto im = out.images.find(it->second.track[k]);
                if (im != out.images.end() && it->second.track[k + 1] < im->second.point.size())
                    im->second.point[it->second.track[k + 1]] = ~0ull;
            }
            it = out.points.erase(it);
        }
    }
    res.sfm_points = (int64_t)out.points.size();
    int64_t observed = 0, observations = 0;
    for (size_t s = 0; s < n_seed; s++) {
        ColPoint p;
        for (int a = 0; a < 3; a++) p.xyz[a] = seed_xyz[s * 3 + a];
        if (any_color) {
            for (int a = 0; a < 3; a++) p.rgb[a] = seed_rgb[s * 3 + a];
        } else {
            const uint32_t* acc = &color_sum[s * 4];
            for (int a = 0; a < 3; a++)
                p.rgb[a] = acc[3] ? (uint8_t)(acc[a] / acc[3]) : seed_rgb[s * 3 + a];
        }
        const uint64_t id = next_pt++;
        const Seen* slot = &seen[s * (size_t)cap];
        for (int k = 0; k < cap; k++) {
            if (slot[k].hash == UINT32_MAX || off_scan.count(slot[k].image)) continue;
            ColImage& im = out.images[slot[k].image];
            p.track.push_back(slot[k].image);
            p.track.push_back((uint32_t)im.point.size());
            im.xy.push_back(slot[k].x);
            im.xy.push_back(slot[k].y);
            im.point.push_back(id);
            observations++;
        }
        observed += !p.track.empty();
        out.points[id] = std::move(p);
    }
    res.seed_points = (int64_t)n_seed;
    log(format(lmsg::seed_summary, {(long long)n_seed, fixed(voxel, 3), (long long)res.sfm_points}));
    if (n_seed)
        log(format(lmsg::tracks_summary, {fixed(100.0 * observed / (double)n_seed, 1),
                                          (long long)observations}));
    write_model(out, model_dir);

    {
        std::ofstream f(model_dir / "gauge.txt", std::ios::trunc);
        f << "# The frame of the laser scan this model was aligned to.\n"
             "oriented 1\nmetric 1\nup scan\nscale scan\n";
    }
    {
        JsonWriter w;
        w.object();
        w.key("clouds").array();
        for (const std::string& c : opt.clouds) w.value(c);
        w.end();
        w.field("mode", align_mode_name(opt.mode));
        if (!opt.bag_settings.empty()) w.field("bag_settings", opt.bag_settings);
        w.key("scans").array();
        for (size_t k = 0; k < n_clouds; k++) {
            w.object();
            w.field("cloud", opt.clouds[k]);
            w.field("placed", scan_placement[k].has_value());
            if (const std::optional<sfm::Sim3>& T = scan_placement[k]) {
                std::string r = "[";
                for (int j = 0; j < 9; j++) r += (j ? ", " : "") + json_number_exact(T->R[j]);
                w.field_raw("rotation", r + "]");
                w.field_raw("translation", "[" + json_number_exact(T->t.x) + ", " +
                                               json_number_exact(T->t.y) + ", " +
                                               json_number_exact(T->t.z) + "]");
            }
            w.end();
        }
        w.end();
        w.key("models").array();
        for (int mi : aligned) {
            const sfm::Sim3& T = transforms[(size_t)mi];
            w.object();
            w.field("index", mi);
            w.field_raw("scale", json_number_exact(T.scale));
            std::string r = "[";
            for (int k = 0; k < 9; k++) r += (k ? ", " : "") + json_number_exact(T.R[k]);
            w.field_raw("rotation", r + "]");
            w.field_raw("translation", "[" + json_number_exact(T.t.x) + ", " +
                                           json_number_exact(T.t.y) + ", " +
                                           json_number_exact(T.t.z) + "]");
            w.end();
        }
        w.end();
        w.field("residual_m", res.residual_m);
        w.field("signature", sig);
        w.field("model", model_hash(model_dir));
        w.end();
        std::ofstream f(model_dir / kAlignedMarker, std::ios::trunc);
        f << w.str();
        f.close();
        if (!f) throw std::runtime_error("cannot write " + (model_dir / kAlignedMarker).string());
    }
    fs::path archive;
    size_t moved = 0;
    bool created_kept = false, set_aside = false;
    const auto restore = [&] {
        if (set_aside) fs::rename(old, sparse / "0");
        while (moved) {
            const fs::path& d = fresh[--moved];
            fs::rename(kept / d.filename(), d);
        }
        if (created_kept) fs::remove(kept);
        if (!archive.empty()) fs::rename(archive, kept);
    };
    try {
        if (!fresh.empty()) {
            if (fs::exists(fs::symlink_status(kept))) {
                fs::path next;
                for (size_t n = 1; ; n++) {
                    next = ds / (std::string(kUnalignedDir) + "." + std::to_string(n));
                    if (!fs::exists(fs::symlink_status(next))) break;
                }
                fs::rename(kept, next);
                archive = next;
            }
            created_kept = fs::create_directory(kept);
            for (const fs::path& d : fresh) {
                fs::rename(d, kept / d.filename());
                ++moved;
            }
        }
        if (ours) {
            fs::rename(sparse / "0", old);
            set_aside = true;
        }
    } catch (const fs::filesystem_error&) {
        restore();
        throw;
    }
    fs::create_directories(sparse, ec);
    fs::rename(model_dir, sparse / "0", ec);
    if (ec) restore();
    if (ec) throw std::runtime_error("cannot write " + (sparse / "0").string() + ": " + ec.message());
    fs::remove_all(tmp, ec);
    // Only a view of it: the alignment is as good without.
    const std::string steps = (ds / kAlignSteps).string();
    if (!write_align_steps(steps, sig, *live)) fs::remove(steps, ec);
    log(format(lmsg::done, {ds.string(), (long long)res.images,
                            (long long)out.points.size()}));
    return res;
}

MergeResult merge_scans(const MergeOptions& opt, const std::function<void(const std::string&)>& log,
                        const std::function<void(double)>& progress, const std::atomic<bool>* cancel) {
    MergeResult res;
    auto told = [&](double share) {
        if (progress) progress(share);
    };
    const size_t n = opt.clouds.size();
    if (n == 0) throw std::runtime_error(lmsg::err_no_points.get());
    std::error_code ec;
    const fs::path out(opt.out), note = fs::path(opt.out).replace_extension(".json");
    std::string sig = "merge 1 " + std::to_string((int)opt.frames);
    for (const std::string& c : opt.clouds) sig += "\n" + c + " " + spirula::size_time_stamp(c);
    if (!opt.overwrite && fs::exists(out, ec) && fs::exists(note, ec)) {
        try {
            const JsonValue last = json_parse_file(note.string());
            const JsonValue* was = last.find("signature");
            if (was && was->as_string() == sig) {
                res.reused = true;
                if (const JsonValue* v = last.find("points")) res.points = v->as_int();
                if (const JsonValue* v = last.find("placed")) res.placed = (int)v->as_int();
                res.left_out = (int)n - res.placed;
                log(format(lmsg::merge_reused, {out.string()}));
                return res;
            }
        } catch (const std::exception&) {
        }
    }

    // ---- a draw of each, to place them by ----
    constexpr int64_t kSample = 400000;
    std::vector<std::vector<Vec3>> sample(n);
    std::vector<int64_t> count(n, 0);
    int64_t total = 0, seen = 0;
    double reach = 0;
    for (size_t k = 0; k < n; k++) {
        count[k] = spirula::cloud::Reader(opt.clouds[k]).info().points;
        total += count[k];
    }
    for (size_t k = 0; k < n; k++) {
        log(format(lmsg::reading_cloud, {opt.clouds[k]}));
        spirula::cloud::Reader r(opt.clouds[k]);
        const uint64_t below = draw_threshold(kSample, count[k]);
        uint64_t serial = 0;
        const bool whole = r.read([&](const spirula::e57::Point* p, size_t m) {
            for (size_t i = 0; i < m; i++) {
                if (splitmix64(serial++) > below) continue;
                sample[k].push_back({p[i].xyz[0], p[i].xyz[1], p[i].xyz[2]});
                for (int c = 0; c < 3; c++) reach = std::max(reach, std::fabs(p[i].xyz[c]));
            }
            seen += (int64_t)m;
            told(0.4 * (double)seen / (double)std::max<int64_t>(1, total));
        }, cancel);
        if (!whole) { res.cancelled = true; return res; }
    }

    // ---- each put in the first's frame ----
    const bool shared = n <= 1 || opt.frames == ScanFrameMode::Shared ||
                        (opt.frames == ScanFrameMode::Auto && scans_share_frame(opt.clouds));
    std::vector<std::optional<sfm::Sim3>> placed(n);
    placed[0] = sfm::Sim3{};
    std::vector<Vec3> surface = sample[0];
    const std::string first = fs::path(opt.clouds[0]).filename().string();
    if (n > 1) log(format(lmsg::frame_reference, {first}));
    for (size_t k = 1; k < n && shared; k++) placed[k] = sfm::Sim3{};
#ifdef SS_TOOL_SFM
    // One that shares nothing with the first may still share with another
    // already placed: round again while that places any.
    for (bool more = !shared; more;) {
        more = false;
        for (size_t k = 1; k < n; k++) {
            if (placed[k] || sample[k].empty()) continue;
            if (cancel && cancel->load()) { res.cancelled = true; return res; }
            sfm::lidar::ShapeOptions so;
            so.scale_lo = so.scale_hi = 1.0;
            so.cancel = cancel;
            const sfm::lidar::ShapeFit fit = sfm::lidar::fitShape(sample[k], surface, so);
            if (!fit.ok) continue;
            sfm::Sim3 T = fit.T;
            T.scale = 1.0;
            sfm::lidar::settleRigid(sample[k], surface, 0.3, 0.15, T);
            placed[k] = T;
            more = true;
            for (const Vec3& x : sample[k]) surface.push_back(sfm::transformPoint(T, x));
            const double ang = std::acos(std::clamp((T.R[0] + T.R[4] + T.R[8] - 1.0) / 2.0, -1.0, 1.0));
            log(format(lmsg::frame_placed_cloud, {fs::path(opt.clouds[k]).filename().string(),
                                                  fixed(ang * 180.0 / kPi, 2), fixed(T.t.norm(), 3)}));
            told(0.4 + 0.2 * (double)k / (double)n);
        }
    }
#endif
    for (size_t k = 0; k < n; k++) {
        if (placed[k]) {
            res.placed++;
            continue;
        }
        res.left_out++;
        log(format(lmsg::merge_left_out, {fs::path(opt.clouds[k]).filename().string()}));
    }

    // ---- every point of the placed ones, written ----
    fs::create_directories(out.parent_path(), ec);
    const fs::path part = fs::path(opt.out + ".part");
    {
        // Survey coordinates do not fit a float.
        spirula::PointCloudWriter w(part.string(), reach > 5000.0 ? spirula::PlyCoordinates::Float64
                                                                  : spirula::PlyCoordinates::Float32);
        int64_t done = 0, of = 0;
        for (size_t k = 0; k < n; k++) of += placed[k] ? count[k] : 0;
        for (size_t k = 0; k < n; k++) {
            if (!placed[k]) continue;
            const sfm::Sim3 T = *placed[k];
            spirula::cloud::Reader r(opt.clouds[k]);
            const bool whole = r.read([&](const spirula::e57::Point* p, size_t m) {
                for (size_t i = 0; i < m; i++) {
                    const Vec3 x = sfm::transformPoint(T, {p[i].xyz[0], p[i].xyz[1], p[i].xyz[2]});
                    const double xyz[3] = {x.x, x.y, x.z};
                    w.append(xyz, p[i].rgb);
                }
                done += (int64_t)m;
                told(0.6 + 0.4 * (double)done / (double)std::max<int64_t>(1, of));
            }, cancel);
            if (!whole) {
                res.cancelled = true;
                break;
            }
        }
        w.finish();
        res.points = (int64_t)w.count();
    }
    if (res.cancelled) {
        fs::remove(part, ec);
        return res;
    }
    fs::rename(part, out, ec);
    if (ec) throw std::runtime_error("cannot write " + out.string() + ": " + ec.message());
    JsonWriter w;
    w.object();
    w.field("signature", sig);
    w.field("points", (long long)res.points);
    w.field("placed", res.placed);
    w.key("scans").array();
    for (size_t k = 0; k < n; k++) {
        w.object();
        w.field("path", opt.clouds[k]);
        w.field("placed", (bool)placed[k]);
        if (placed[k]) {
            w.key("R").array();
            for (double v : placed[k]->R) w.value(v);
            w.end();
            w.key("t").array();
            for (double v : {placed[k]->t.x, placed[k]->t.y, placed[k]->t.z}) w.value(v);
            w.end();
        }
        w.end();
    }
    w.end();
    w.end();
    std::ofstream f(note, std::ios::trunc);
    f << w.str();
    log(format(lmsg::merge_wrote, {out.string(), (long long)res.placed, (long long)res.points}));
    return res;
}

}  // namespace app::lidar
