// Reconstruction model + COLMAP binary IO (docs/notes/sfm-design.md D4).
//
// Cameras, images (poses + 2D points), and 3D points with tracks, written to
// and read from COLMAP's cameras.bin / images.bin / points3D.bin so the output
// drops into the dataset parser and can be diffed against COLMAP. Little-endian
// host assumed (as the rest of this repo does).
#pragma once

#include "core/BufferedFile.h"
#include "core/ColmapBinaryExtent.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "sfm/core/Camera.h"
#include "sfm/core/Pose.h"
#include "sfm/core/Rig.h"
#include "sfm/geometry/LinAlg.h"

namespace sfm {

static constexpr uint64_t kInvalidPoint3D = ~0ull;

struct TrackElement {
    uint32_t image_id = 0;
    uint32_t point2D_idx = 0;
};

struct Point3D {
    Vec3 xyz;
    uint8_t rgb[3] = {128, 128, 128};
    double error = -1;
    std::vector<TrackElement> track;
};

struct Image {
    uint32_t id = 0;
    uint32_t camera_id = 0;
    std::string name;
    Pose pose;                 // world -> camera
    bool registered = false;
    // The file's EXIF Orientation (sfm/core/Exif.h), 1 when it has none or the
    // pixels already carry it. Only the gauge fix reads it, and only a model
    // built from features has it -- one read back from disk does not.
    uint8_t exif_orientation = 1;
    std::vector<Vec2> points2D;              // keypoint coords (all features)
    std::vector<uint64_t> point3D_ids;       // parallel; kInvalidPoint3D if none

    uint32_t numPoint3D() const {
        uint32_t n = 0;
        for (uint64_t id : point3D_ids)
            if (id != kInvalidPoint3D) n++;
        return n;
    }

    // Every member but points2D, for an undo record of a model that never
    // rewrites its keypoints. Names every member.
    Image withoutPoints2D() const {
        Image c;
        c.id = id;
        c.camera_id = camera_id;
        c.name = name;
        c.pose = pose;
        c.registered = registered;
        c.exif_orientation = exif_orientation;
        c.point3D_ids = point3D_ids;
        return c;
    }
};

// COLMAP camera model ids come from sfm/core/Camera.h's kCamModelInfo table
// (camColmapId / camFromColmapId), so cameras.bin IO needs no local enum.

struct Reconstruction {
    std::map<uint32_t, Camera> cameras;
    std::map<uint32_t, Image> images;
    std::map<uint64_t, Point3D> points3D;
    uint64_t next_point3D_id = 1;
    // Per rig of the run's RigTable, the extrinsics this model has settled on;
    // empty until a rig's frames register. In this model's units (sfm/core/Rig.h).
    std::vector<RigCalib> rigs;
    // Images left outside their frame, with a pose of their own. The mapper
    // keeps frames whole and never fills it; the solvers and the merge honour it.
    std::set<uint32_t> rig_detached;

    uint32_t numRegistered() const {
        uint32_t n = 0;
        for (const auto& kv : images)
            if (kv.second.registered) n++;
        return n;
    }

    // A copy without the unregistered images, which never copies them: the
    // mapper's model holds every image of the capture. Names every member.
    Reconstruction registeredCopy() const {
        Reconstruction m;
        m.cameras = cameras;
        for (const auto& kv : images)
            if (kv.second.registered) m.images.emplace_hint(m.images.end(), kv);
        m.points3D = points3D;
        m.next_point3D_id = next_point3D_id;
        m.rigs = rigs;
        m.rig_detached = rig_detached;
        return m;
    }

    uint64_t addPoint3D(const Vec3& xyz, const std::vector<TrackElement>& track) {
        uint64_t id = next_point3D_id++;
        Point3D p;
        p.xyz = xyz;
        p.track = track;
        points3D[id] = p;
        for (const TrackElement& e : track) images[e.image_id].point3D_ids[e.point2D_idx] = id;
        return id;
    }

    void updatePointErrors();
    void writeBinary(const std::string& dir) const;
    static Reconstruction readBinary(const std::string& dir);
};

inline void Reconstruction::updatePointErrors() {
    using ImageCamera = std::pair<const Image*, const Camera*>;
    std::unordered_map<uint32_t, ImageCamera> image_cameras;
    image_cameras.reserve(images.size());
    for (const auto& kv : images) {
        if (!kv.second.registered) continue;
        auto camera = cameras.find(kv.second.camera_id);
        if (camera != cameras.end()) image_cameras.emplace(kv.first, ImageCamera{&kv.second, &camera->second});
    }
    for (auto& kv : points3D) {
        Point3D& point = kv.second;
        double sum = 0;
        size_t count = 0;
        for (const TrackElement& observation : point.track) {
            auto found = image_cameras.find(observation.image_id);
            if (found == image_cameras.end()) continue;
            const Image& image = *found->second.first;
            const Camera& camera = *found->second.second;
            if (observation.point2D_idx >= image.points2D.size()) continue;
            const Vec2& keypoint = image.points2D[observation.point2D_idx];
            if (!std::isfinite(keypoint.x) || !std::isfinite(keypoint.y)) continue;
            Vec3 p = mul(image.pose.R, point.xyz) + image.pose.t;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) continue;
            if (camera.wideFov()) {
                if (!(p.dot(camera.bearing(keypoint)) > 0)) continue;
            } else if (!(p.z >= 1e-8)) {
                continue;
            }
            Vec2 pixel = camera.project(p);
            double error = std::hypot(pixel.x - keypoint.x, pixel.y - keypoint.y);
            if (!std::isfinite(error)) continue;
            sum += error;
            count++;
        }
        point.error = count ? sum / count : -1;
    }
}

// A copy holding only `keep`, with the tracks trimmed to match: the operation
// every "this model is really two models" decision ends in (D45). Images not
// kept go back to the unregistered state the mapper starts them in, and points
// whose track falls below two observations go away entirely.
inline Reconstruction subsetModel(const Reconstruction& m, const std::set<uint32_t>& keep) {
    Reconstruction out = m;
    for (auto& kv : out.images) {
        if (keep.count(kv.first)) continue;
        kv.second.registered = false;
        kv.second.pose = {mat3Identity(), {0, 0, 0}};
        std::fill(kv.second.point3D_ids.begin(), kv.second.point3D_ids.end(), kInvalidPoint3D);
    }
    std::vector<uint64_t> dead;
    for (auto& kv : out.points3D) {
        std::vector<TrackElement> t;
        for (const TrackElement& e : kv.second.track)
            if (keep.count(e.image_id)) t.push_back(e);
        if (t.size() < 2) { dead.push_back(kv.first); continue; }
        kv.second.track = std::move(t);
    }
    for (uint64_t pid : dead) {
        for (const TrackElement& e : m.points3D.at(pid).track) {
            auto it = out.images.find(e.image_id);
            if (it != out.images.end() && e.point2D_idx < it->second.point3D_ids.size() &&
                it->second.point3D_ids[e.point2D_idx] == pid)
                it->second.point3D_ids[e.point2D_idx] = kInvalidPoint3D;
        }
        out.points3D.erase(pid);
    }
    return out;
}

// "Have these two images been matched to each other, with real support?" --
// supplied by whoever holds the correspondence graph (the mapper does; the
// merger does not). See findDuplicateStructure (D45).
using MatchedFn = std::function<bool(uint32_t, uint32_t)>;

// The 3D points an image observes, sorted (for cheap intersections).
inline std::vector<uint64_t> observedPoints(const Image& im) {
    std::vector<uint64_t> v;
    for (uint64_t p : im.point3D_ids)
        if (p != kInvalidPoint3D) v.push_back(p);
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

inline size_t sharedPoints(const std::vector<uint64_t>& a, const std::vector<uint64_t>& b) {
    size_t n = 0, i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i] < b[j]) i++;
        else if (b[j] < a[i]) j++;
        else { n++; i++; j++; }
    }
    return n;
}

// ---- little-endian binary helpers ----
namespace detail {
template <class T>
void wr(std::ostream& f, T v) {
    f.write((const char*)&v, sizeof(T));
}
template <class T>
T rd(std::istream& f, spirula::colmap_binary::ByteBudget& budget, uint64_t tail = 0) {
    budget.take(1, sizeof(T), tail);
    T v;
    if (!f.read(reinterpret_cast<char*>(&v), sizeof(T))) budget.truncated();
    return v;
}

struct BinaryModelReader {
    spirula::BufferedInputFile file;
    spirula::colmap_binary::ByteBudget budget;

    explicit BinaryModelReader(const std::string& path)
        : file(path, std::ios::binary), budget(path, file_size(file, path)) {}

    template <class T> T read(uint64_t tail = 0) { return rd<T>(file, budget, tail); }

private:
    static uint64_t file_size(std::istream& f, const std::string& path) {
        if (!f) throw std::runtime_error("cannot read " + path);
        f.seekg(0, std::ios::end);
        const auto size = static_cast<std::streamoff>(f.tellg());
        if (size < 0 || !f.seekg(0, std::ios::beg)) throw std::runtime_error("cannot size " + path);
        return static_cast<uint64_t>(size);
    }
};
}  // namespace detail

inline void Reconstruction::writeBinary(const std::string& dir) const {
    using namespace detail;
    {
        spirula::BufferedOutputFile f(dir + "/cameras.bin", std::ios::binary);
        if (!f) throw std::runtime_error("cannot write cameras.bin in " + dir);
        wr<uint64_t>(f, cameras.size());
        for (const auto& kv : cameras) {
            const Camera& c = kv.second;
            wr<uint32_t>(f, c.id);
            wr<int32_t>(f, camColmapId(c.model));
            wr<uint64_t>(f, c.width);
            wr<uint64_t>(f, c.height);
            double ps[12];
            packColmap(c, ps);
            for (int i = 0; i < camColmapParams(c.model); i++) wr<double>(f, ps[i]);
        }
        f.close();
        if (!f) throw std::runtime_error("cannot finish COLMAP model in " + dir);
    }
    {
        spirula::BufferedOutputFile f(dir + "/images.bin", std::ios::binary);
        if (!f) throw std::runtime_error("cannot write images.bin in " + dir);
        uint64_t nreg = numRegistered();
        wr<uint64_t>(f, nreg);
        for (const auto& kv : images) {
            const Image& im = kv.second;
            if (!im.registered) continue;
            Quat q = rotationToQuaternion(im.pose.R);
            wr<uint32_t>(f, im.id);
            for (double v : {q[0], q[1], q[2], q[3]}) wr<double>(f, v);
            for (double v : {im.pose.t.x, im.pose.t.y, im.pose.t.z}) wr<double>(f, v);
            wr<uint32_t>(f, im.camera_id);
            f.write(im.name.c_str(), im.name.size() + 1);  // NUL-terminated
            wr<uint64_t>(f, im.points2D.size());
            for (size_t i = 0; i < im.points2D.size(); i++) {
                wr<double>(f, im.points2D[i].x);
                wr<double>(f, im.points2D[i].y);
                wr<uint64_t>(f, im.point3D_ids[i]);
            }
        }
        f.close();
        if (!f) throw std::runtime_error("cannot finish COLMAP model in " + dir);
    }
    {
        spirula::BufferedOutputFile f(dir + "/points3D.bin", std::ios::binary);
        if (!f) throw std::runtime_error("cannot write points3D.bin in " + dir);
        wr<uint64_t>(f, points3D.size());
        for (const auto& kv : points3D) {
            const Point3D& p = kv.second;
            wr<uint64_t>(f, kv.first);
            for (double v : {p.xyz.x, p.xyz.y, p.xyz.z}) wr<double>(f, v);
            f.write((const char*)p.rgb, 3);
            wr<double>(f, p.error);
            wr<uint64_t>(f, p.track.size());
            for (const TrackElement& e : p.track) {
                wr<uint32_t>(f, e.image_id);
                wr<uint32_t>(f, e.point2D_idx);
            }
        }
        f.close();
        if (!f) throw std::runtime_error("cannot finish COLMAP model in " + dir);
    }
}

inline Reconstruction Reconstruction::readBinary(const std::string& dir) {
    using namespace detail;
    using namespace spirula::colmap_binary;
    Reconstruction r;
    {
        BinaryModelReader f(dir + "/cameras.bin");
        const uint64_t n = f.read<uint64_t>();
        f.budget.require(n, kCameraMinBytes);
        for (uint64_t i = 0; i < n; i++) {
            Camera c;
            c.id = f.read<uint32_t>();
            int32_t model = f.read<int32_t>();
            c.width = (int)f.read<uint64_t>();
            c.height = (int)f.read<uint64_t>();
            c.model = camFromColmapId(model);
            const int params = camColmapParams(c.model);
            f.budget.require(params, sizeof(double), (n - i - 1) * kCameraMinBytes);
            double ps[12];
            for (int k = 0; k < params; k++) ps[k] = f.read<double>();
            unpackColmap(c, ps);
            r.cameras[c.id] = c;
        }
    }
    {
        BinaryModelReader f(dir + "/images.bin");
        const uint64_t n = f.read<uint64_t>();
        f.budget.require(n, kImageMinBytes);
        for (uint64_t i = 0; i < n; i++) {
            Image im;
            im.registered = true;
            im.id = f.read<uint32_t>();
            Quat q = {f.read<double>(), f.read<double>(), f.read<double>(), f.read<double>()};
            im.pose.R = quaternionToRotation(q);
            im.pose.t = {f.read<double>(), f.read<double>(), f.read<double>()};
            im.camera_id = f.read<uint32_t>();
            const uint64_t tail = (n - i - 1) * kImageMinBytes;
            for (char ch; (ch = f.read<char>(tail + sizeof(uint64_t))) != '\0';) im.name += ch;
            const uint64_t np = f.read<uint64_t>();
            f.budget.allocate(np, kObservationBytes, tail, [&](uint64_t count) {
                if (count > std::min(im.points2D.max_size(), im.point3D_ids.max_size()))
                    throw std::length_error("COLMAP observation table exceeds vector capacity");
                im.points2D.resize(static_cast<size_t>(count));
                im.point3D_ids.resize(static_cast<size_t>(count));
            });
            for (uint64_t k = 0; k < np; k++) {
                im.points2D[k] = {f.read<double>(), f.read<double>()};
                im.point3D_ids[k] = f.read<uint64_t>();
            }
            r.images[im.id] = std::move(im);
        }
    }
    {
        BinaryModelReader f(dir + "/points3D.bin");
        const uint64_t n = f.read<uint64_t>();
        f.budget.require(n, kPointMinBytes);
        for (uint64_t i = 0; i < n; i++) {
            uint64_t id = f.read<uint64_t>();
            Point3D p;
            p.xyz = {f.read<double>(), f.read<double>(), f.read<double>()};
            p.rgb[0] = f.read<uint8_t>(); p.rgb[1] = f.read<uint8_t>(); p.rgb[2] = f.read<uint8_t>();
            p.error = f.read<double>();
            const uint64_t tl = f.read<uint64_t>();
            f.budget.allocate(tl, kTrackEntryBytes, (n - i - 1) * kPointMinBytes, [&](uint64_t count) {
                if (count > p.track.max_size()) throw std::length_error("COLMAP track exceeds vector capacity");
                p.track.resize(static_cast<size_t>(count));
            });
            for (uint64_t k = 0; k < tl; k++) {
                p.track[k].image_id = f.read<uint32_t>();
                p.track[k].point2D_idx = f.read<uint32_t>();
            }
            r.points3D[id] = std::move(p);
            r.next_point3D_id = std::max(r.next_point3D_id, id + 1);
        }
    }
    // Some exporters drop untriangulated keypoints from images.bin and leave
    // the tracks indexing the old lists (Hierarchical 3DGS "campus": 26.6 M of
    // 29.7 M entries out of range), so a disagreeing model is re-tracked from images.
    auto agrees = [&](uint64_t id, const TrackElement& e) {
        auto it = r.images.find(e.image_id);
        return it != r.images.end() && e.point2D_idx < it->second.point3D_ids.size() &&
               it->second.point3D_ids[e.point2D_idx] == id;
    };
    bool consistent = true;
    for (const auto& kv : r.points3D)
        for (const TrackElement& e : kv.second.track) consistent = consistent && agrees(kv.first, e);
    if (!consistent) {
        std::fprintf(stderr, "[model] %s: tracks disagree with images.bin; rebuilt from the images\n",
                     dir.c_str());
        for (auto& kv : r.points3D) kv.second.track.clear();
        for (auto& kv : r.images)
            for (uint32_t k = 0; k < kv.second.point3D_ids.size(); k++) {
                uint64_t& id = kv.second.point3D_ids[k];
                if (id == kInvalidPoint3D) continue;
                auto it = r.points3D.find(id);
                if (it == r.points3D.end()) id = kInvalidPoint3D;
                else it->second.track.push_back({kv.first, k});
            }
    }
    return r;
}

}  // namespace sfm
