// Trajectory.cpp -- see Trajectory.h.

#include "sfm/slam/Trajectory.h"

#include "sfm/core/Pose.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace sfm::slam {

bool poseAt(const Trajectory& tr, int64_t index, TrackedFrame& out, int64_t max_gap) {
    const std::vector<TrackedFrame>& f = tr.frames;
    size_t lo = 0, hi = f.size();
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (f[mid].index < index) lo = mid + 1;
        else hi = mid;
    }
    auto posed = [&](size_t i) { return i < f.size() && f[i].chunk >= 0; };
    if (posed(lo) && f[lo].index == index) {
        out = f[lo];
        return true;
    }
    const size_t a = lo - 1, b = lo;   // a wraps to SIZE_MAX at the front
    const bool has_a = lo > 0 && posed(a) && index - f[a].index <= max_gap;
    const bool has_b = posed(b) && f[b].index - index <= max_gap;
    if (has_a && has_b && f[a].chunk == f[b].chunk) {
        const double u = (double)(index - f[a].index) / (double)(f[b].index - f[a].index);
        out = f[a];
        out.index = index;
        out.t = f[a].t + u * (f[b].t - f[a].t);
        out.keyframe = false;
        out.R = mul(so3Exp(so3Log(mul(f[b].R, transpose(f[a].R))) * u), f[a].R);
        out.c = f[a].c + (f[b].c - f[a].c) * u;
        out.depth = (float)(f[a].depth + u * (f[b].depth - f[a].depth));
        out.near_depth = (float)(f[a].near_depth + u * (f[b].near_depth - f[a].near_depth));
        out.path = f[a].path + u * (f[b].path - f[a].path);
        return true;
    }
    // Past either end there is nothing to interpolate. The end's own pose is
    // not it: four frames before a chunk began one camera had turned 37 degrees.
    return false;
}

// Raised whenever a line gains or loses a field: a file of another layout is
// refused whole, not read as a track with no frames.
static const int kTrackVersion = 3;

bool writeTrajectory(const std::string& path, const Trajectory& tr) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "spirula-track %d\nvideo %.9g %d %d\n", kTrackVersion, tr.fps,
                 tr.full_sphere ? 1 : 0, tr.lens_from_file ? 1 : 0);
    for (size_t i = 0; i < tr.lenses.size(); i++) {
        const TrackedLens& l = tr.lenses[i];
        const Quat q = rotationToQuaternion(l.R);
        std::fprintf(f, "lens %zu %.12g %.12g %.12g %.12g %.9g %.9g %.9g\n", i, q[0], q[1], q[2],
                     q[3], l.t.x, l.t.y, l.t.z);
    }
    for (size_t i = 0; i < tr.lens_cameras.size(); i++) {
        const Camera& c = tr.lens_cameras[i];
        double d[12];
        packColmap(c, d);
        std::fprintf(f, "camera %zu %s %d %d", i, camInfo(c.model).cli_name, c.width, c.height);
        for (int k = 0; k < camInfo(c.model).colmap_params; k++) std::fprintf(f, " %.12g", d[k]);
        std::fprintf(f, "\n");
    }
    if (tr.imu_calibrated) {
        std::fprintf(f, "imu %.9g", tr.imu_time_offset);
        for (double v : tr.rig_from_imu) std::fprintf(f, " %.12g", v);
        std::fprintf(f, "\n");
    }
    for (size_t c = 0; c < tr.chunks.size(); c++) {
        const TrackedChunk& ch = tr.chunks[c];
        std::fprintf(f, "chunk %zu %d %d %.6g %d\n", c, ch.metric ? 1 : 0, ch.upright ? 1 : 0,
                     ch.scale_sigma, ch.keyframes);
    }
    for (const TrackedFrame& fr : tr.frames) {
        if (fr.chunk < 0) continue;
        const Quat q = rotationToQuaternion(fr.R);
        std::fprintf(f, "frame %lld %d %d %.6f %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.6g %.6g %d %.6g\n",
                     (long long)fr.index, fr.chunk, (int)fr.status, fr.t, q[0], q[1], q[2], q[3],
                     fr.c.x, fr.c.y, fr.c.z, fr.depth, fr.path, fr.tracked, fr.near_depth);
    }
    return std::fclose(f) == 0;
}

bool readTrajectory(const std::string& path, Trajectory& tr, std::string& error) {
    tr = Trajectory();
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) {
        error = "cannot open " + path;
        return false;
    }
    char line[512];
    int version = 0;
    if (!std::fgets(line, sizeof line, f) || std::sscanf(line, "spirula-track %d", &version) != 1 ||
        version != kTrackVersion) {
        std::fclose(f);
        error = path + " is not a camera track this build reads";
        return false;
    }
    while (std::fgets(line, sizeof line, f)) {
        int a = 0, b = 0, c = 0, d = 0;
        long long idx = 0;
        double v[12];
        char word[64];
        int used = 0;
        if (std::sscanf(line, "camera %d %63s %d %d%n", &a, word, &b, &c, &used) == 4) {
            Camera cam;
            bool known = false;
            for (const CamModelInfo& info : kCamModelInfo)
                if (std::string(word) == info.cli_name) {
                    cam.model = info.model;
                    known = true;
                }
            if (!known) continue;
            cam.width = b;
            cam.height = c;
            double p[12] = {0};
            const char* at = line + used;
            for (int k = 0; k < camInfo(cam.model).colmap_params; k++) {
                int n = 0;
                if (std::sscanf(at, "%lf%n", &p[k], &n) != 1) break;
                at += n;
            }
            unpackColmap(cam, p);
            tr.lens_cameras.resize(std::max(tr.lens_cameras.size(), (size_t)a + 1));
            tr.lens_cameras[(size_t)a] = cam;
        } else if (std::sscanf(line, "video %lf %d %d", &v[0], &a, &b) == 3) {
            tr.fps = v[0];
            tr.full_sphere = a != 0;
            tr.lens_from_file = b != 0;
        } else if (std::sscanf(line, "lens %d %lf %lf %lf %lf %lf %lf %lf", &a, &v[0], &v[1],
                               &v[2], &v[3], &v[4], &v[5], &v[6]) == 8) {
            TrackedLens l;
            l.R = quaternionToRotation({v[0], v[1], v[2], v[3]});
            l.t = {v[4], v[5], v[6]};
            tr.lenses.push_back(l);
        } else if (std::sscanf(line, "imu %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf", &v[0], &v[1],
                               &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]) == 10) {
            tr.imu_calibrated = true;
            tr.imu_time_offset = v[0];
            for (int k = 0; k < 9; k++) tr.rig_from_imu[(size_t)k] = v[1 + k];
        } else if (std::sscanf(line, "chunk %d %d %d %lf %d", &a, &b, &c, &v[0], &d) == 5) {
            TrackedChunk ch;
            ch.metric = b != 0;
            ch.upright = c != 0;
            ch.scale_sigma = v[0];
            ch.keyframes = d;
            ch.first = SIZE_MAX;
            tr.chunks.resize(std::max(tr.chunks.size(), (size_t)a + 1));
            tr.chunks[(size_t)a] = ch;
        } else if (std::sscanf(line, "frame %lld %d %d %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %d %lf",
                               &idx, &a, &b, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
                               &v[8], &v[9], &c, &v[10]) == 15) {
            if (a < 0 || (size_t)a >= tr.chunks.size()) continue;
            TrackedFrame fr;
            fr.index = idx;
            fr.chunk = a;
            fr.status = (FrameStatus)b;
            fr.t = v[0];
            fr.R = quaternionToRotation({v[1], v[2], v[3], v[4]});
            fr.c = {v[5], v[6], v[7]};
            fr.depth = (float)v[8];
            fr.near_depth = (float)v[10];
            fr.path = v[9];
            fr.tracked = c;
            TrackedChunk& ch = tr.chunks[(size_t)a];
            if (ch.first == SIZE_MAX) ch.first = tr.frames.size();
            ch.last = tr.frames.size();
            tr.frames.push_back(fr);
        }
    }
    std::fclose(f);
    return true;
}

std::vector<int64_t> planByOverlap(const Trajectory& tr, double overlap, double fov,
                                   int64_t min_gap, int64_t fallback) {
    std::vector<int64_t> ends;
    const double budget = std::max(0.02, 1.0 - overlap);
    const std::vector<TrackedFrame>& f = tr.frames;
    // The scene's depth changes slowly; one frame's reading of it does not.
    std::vector<double> depth(f.size(), 0.0);
    {
        std::vector<double> win;
        for (size_t i = 0; i < f.size(); i++) {
            win.clear();
            for (size_t k = i >= 12 ? i - 12 : 0; k < f.size() && k <= i + 12; k++)
                if (f[k].chunk == f[i].chunk && f[k].near_depth > 0) win.push_back(f[k].near_depth);
            if (win.empty()) continue;
            std::nth_element(win.begin(), win.begin() + (std::ptrdiff_t)(win.size() / 2), win.end());
            depth[i] = win[win.size() / 2];
        }
    }
    const TrackedFrame* last = nullptr;
    int64_t last_index = INT64_MIN / 2;
    for (size_t i = 0; i < f.size(); i++) {
        const TrackedFrame& fr = f[i];
        const int64_t gap = fr.index - last_index;
        bool keep = false;
        if (fr.chunk < 0 || !last || last->chunk != fr.chunk) {
            // Untracked ground, or a chunk's first frame: time is all there is.
            keep = !last || last->chunk != fr.chunk || gap >= fallback;
        } else {
            double moved = depth[i] > 0 ? (fr.c - last->c).norm() / depth[i] : 0.0;
            if (!tr.full_sphere && fov > 0)
                moved = std::hypot(moved, so3Log(mul(fr.R, transpose(last->R))).norm() / fov);
            keep = moved >= budget;
        }
        if (!keep || gap < min_gap) continue;
        ends.push_back(fr.index);
        last = &fr;
        last_index = fr.index;
    }
    return ends;
}

bool writeTrajectoryPly(const std::string& path, const Trajectory& tr,
                        const std::vector<std::vector<Vec3>>& chunk_points) {
    struct Vertex {
        float x, y, z;
        uint8_t r, g, b;
    };
    std::vector<Vertex> v;
    // Chunks are laid side by side along x: their frames are unrelated.
    double shift = 0;
    for (size_t c = 0; c < tr.chunks.size(); c++) {
        const TrackedChunk& ch = tr.chunks[c];
        double lo = 1e300, hi = -1e300;
        for (size_t s = ch.first; s <= ch.last && s < tr.frames.size(); s++) {
            const TrackedFrame& f = tr.frames[s];
            if (f.chunk != (int)c) continue;
            lo = std::min(lo, f.c.x);
            hi = std::max(hi, f.c.x);
        }
        if (lo > hi) continue;
        const double dx = shift - lo;
        const uint8_t hue[3] = {(uint8_t)(80 + 53 * c % 176), (uint8_t)(80 + 97 * c % 176),
                                (uint8_t)(80 + 151 * c % 176)};
        for (size_t s = ch.first; s <= ch.last && s < tr.frames.size(); s++) {
            const TrackedFrame& f = tr.frames[s];
            if (f.chunk != (int)c) continue;
            const bool held = f.status != FrameStatus::Tracked;
            v.push_back({(float)(f.c.x + dx), (float)f.c.y, (float)f.c.z,
                         held ? (uint8_t)255 : hue[0], held ? (uint8_t)0 : hue[1],
                         held ? (uint8_t)0 : hue[2]});
        }
        if (c < chunk_points.size())
            for (const Vec3& p : chunk_points[c])
                v.push_back({(float)(p.x + dx), (float)p.y, (float)p.z, 150, 150, 150});
        shift += (hi - lo) * 1.2 + 1.0;
    }
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f,
                 "ply\nformat binary_little_endian 1.0\nelement vertex %zu\n"
                 "property float x\nproperty float y\nproperty float z\n"
                 "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n",
                 v.size());
    for (const Vertex& p : v) {
        uint8_t rec[15];
        std::memcpy(rec, &p.x, 12);
        rec[12] = p.r;
        rec[13] = p.g;
        rec[14] = p.b;
        std::fwrite(rec, 1, sizeof rec, f);
    }
    return std::fclose(f) == 0;
}

}  // namespace sfm::slam
