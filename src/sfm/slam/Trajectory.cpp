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
        // Between two maps of one chunk a place is a guess, as a held one is.
        if (f[a].piece != f[b].piece) {
            out.piece = f[b].piece;
            out.status = FrameStatus::Interpolated;
        }
        return true;
    }
    // Past either end there is nothing to interpolate. The end's own pose is
    // not it: four frames before a chunk began one camera had turned 37 degrees.
    return false;
}

void dropChunk(Trajectory& tr, size_t c) {
    if (c >= tr.chunks.size() || tr.chunks[c].first == SIZE_MAX) return;
    for (size_t s = tr.chunks[c].first; s <= tr.chunks[c].last && s < tr.frames.size(); s++)
        if (tr.frames[s].chunk == (int)c) {
            tr.frames[s].chunk = -1;
            tr.frames[s].status = FrameStatus::Untracked;
            tr.frames[s].keyframe = false;
        }
}

std::string lensPrefix(const Trajectory& tr, const std::string& prefix, size_t lens) {
    if (lens >= tr.lens_folders.size()) return prefix;
    const size_t cut = prefix.find_last_of('/');
    return (cut == std::string::npos ? std::string() : prefix.substr(0, cut + 1)) + tr.lens_folders[lens];
}

void turnPictures(Trajectory& tr, int clockwise) {
    const int turn = ((clockwise % 360) + 360) % 360;
    if (turn % 90 != 0 || turn == 0) return;
    const double a = turn * M_PI / 180.0;
    // Followed camera <- turned camera: the picture went clockwise, y down.
    const Mat3 back = {std::cos(a), std::sin(a), 0, -std::sin(a), std::cos(a), 0, 0, 0, 1};
    for (TrackedLens& l : tr.lenses) l.R = mul(l.R, back);
    for (Camera& c : tr.lens_cameras) {
        // Pixel centres sit at integers: column x of a quarter turn is row x.
        const double w = c.width - 1, h = c.height - 1, cx = c.cx, cy = c.cy;
        if (turn != 180) {
            std::swap(c.width, c.height);
            std::swap(c.fx, c.fy);
        }
        c.cx = turn == 90 ? h - cy : turn == 180 ? w - cx : cy;
        c.cy = turn == 90 ? cx : turn == 180 ? h - cy : w - cx;
    }
}

// Raised whenever a line gains or loses a field: a file of another layout is
// refused whole, not read as a track with no frames. 3 had no pieces, and
// is still read: its chunks are each taken for one.
static const int kTrackVersion = 4;

bool writeTrajectory(const std::string& path, const Trajectory& tr) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    std::fprintf(f, "spirula-track %d\nvideo %.9g %d %d %d\n", kTrackVersion, tr.fps,
                 tr.full_sphere ? 1 : 0, tr.lens_from_file ? 1 : 0, tr.ranged ? 1 : 0);
    for (size_t i = 0; i < tr.lenses.size(); i++) {
        const TrackedLens& l = tr.lenses[i];
        const Quat q = rotationToQuaternion(l.R);
        std::fprintf(f, "lens %zu %.12g %.12g %.12g %.12g %.9g %.9g %.9g\n", i, q[0], q[1], q[2],
                     q[3], l.t.x, l.t.y, l.t.z);
    }
    for (size_t i = 0; i < tr.lens_folders.size(); i++)
        std::fprintf(f, "folder %zu %s\n", i, tr.lens_folders[i].c_str());
    for (size_t i = 0; i < tr.lens_cameras.size(); i++) {
        const Camera& c = tr.lens_cameras[i];
        if (c.width <= 0) continue;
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
        std::fprintf(f, "chunk %zu %d %d %.6g %d %d %d\n", c, ch.metric ? 1 : 0, ch.upright ? 1 : 0,
                     ch.scale_sigma, ch.keyframes, ch.joins, ch.slips);
    }
    for (const TrackedFrame& fr : tr.frames) {
        if (fr.chunk < 0) continue;
        const Quat q = rotationToQuaternion(fr.R);
        std::fprintf(f, "frame %lld %d %d %.6f %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.6g %.6g %d %.6g %d\n",
                     (long long)fr.index, fr.chunk, (int)fr.status, fr.t, q[0], q[1], q[2], q[3],
                     fr.c.x, fr.c.y, fr.c.z, fr.depth, fr.path, fr.tracked, fr.near_depth, fr.piece);
    }
    return std::fclose(f) == 0;
}

bool trackClockOffset(const std::string& path, double& seconds) {
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    char line[512];
    bool found = false;
    while (!found && std::fgets(line, sizeof line, f)) {
        if (!std::strncmp(line, "chunk ", 6) || !std::strncmp(line, "frame ", 6)) break;
        found = std::sscanf(line, "imu %lf", &seconds) == 1;
    }
    std::fclose(f);
    return found;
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
        (version != kTrackVersion && version != 3)) {
        std::fclose(f);
        error = path + " is not a camera track this build reads";
        return false;
    }
    tr.pieced = version >= 4;
    while (std::fgets(line, sizeof line, f)) {
        int a = 0, b = 0, c = 0, d = 0, piece = 0;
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
        } else if (std::sscanf(line, "folder %d %n", &a, &used) == 1 && used > 0 && a >= 0) {
            std::string name(line + used);
            while (!name.empty() && (name.back() == '\n' || name.back() == '\r')) name.pop_back();
            tr.lens_folders.resize(std::max(tr.lens_folders.size(), (size_t)a + 1));
            tr.lens_folders[(size_t)a] = name;
        } else if (std::sscanf(line, "video %lf %d %d %d", &v[0], &a, &b, &c) >= 3) {
            tr.fps = v[0];
            tr.full_sphere = a != 0;
            tr.lens_from_file = b != 0;
            tr.ranged = c != 0;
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
        } else if (int joins = -1, slips = -1;
                   std::sscanf(line, "chunk %d %d %d %lf %d %d %d", &a, &b, &c, &v[0], &d, &joins, &slips) >= 5) {
            TrackedChunk ch;
            ch.metric = b != 0;
            ch.upright = c != 0;
            ch.scale_sigma = v[0];
            ch.keyframes = d;
            ch.joins = joins;
            ch.slips = slips;
            ch.first = SIZE_MAX;
            tr.chunks.resize(std::max(tr.chunks.size(), (size_t)a + 1));
            tr.chunks[(size_t)a] = ch;
        } else if (std::sscanf(line, "frame %lld %d %d %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %d %lf %d",
                               &idx, &a, &b, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
                               &v[8], &v[9], &c, &v[10], &piece) >= 15) {
            if (a < 0 || (size_t)a >= tr.chunks.size()) continue;
            TrackedFrame fr;
            fr.piece = piece;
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
    for (size_t c = 0; c < tr.chunks.size(); c++) {
        TrackedChunk& ch = tr.chunks[c];
        if (ch.joins >= 0 && ch.slips >= 0) continue;
        int top = 0;
        for (size_t s = ch.first; ch.first != SIZE_MAX && s <= ch.last; s++)
            if (tr.frames[s].chunk == (int)c) top = std::max(top, tr.frames[s].piece);
        ch.joins = tr.pieced ? top : 0;
        ch.slips = 0;
    }
    return true;
}

namespace {

double angleOf(const Vec3& a, const Vec3& b) { return std::atan2(a.cross(b).norm(), a.dot(b)); }

// Per frame, the median of `value` over the frames within twelve of it in
// its chunk that have one: the scene's depth changes slowly, one frame's
// reading of it does not.
std::vector<double> smoothed(const std::vector<TrackedFrame>& f, float TrackedFrame::*value) {
    std::vector<double> out(f.size(), 0.0), win;
    for (size_t i = 0; i < f.size(); i++) {
        win.clear();
        for (size_t k = i >= 12 ? i - 12 : 0; k < f.size() && k <= i + 12; k++)
            if (f[k].chunk == f[i].chunk && f[k].*value > 0) win.push_back(f[k].*value);
        if (win.empty()) continue;
        std::nth_element(win.begin(), win.begin() + (std::ptrdiff_t)(win.size() / 2), win.end());
        out[i] = win[win.size() / 2];
    }
    return out;
}

}  // namespace

std::vector<int64_t> planByOverlap(const Trajectory& tr, double overlap, double fov,
                                   int64_t min_gap, int64_t fallback) {
    const double budget = std::max(0.02, 1.0 - overlap);
    const std::vector<TrackedFrame>& f = tr.frames;
    const std::vector<double> nearby = smoothed(f, &TrackedFrame::near_depth);
    const std::vector<double> mid = smoothed(f, &TrackedFrame::depth);
    const Vec3 axis = tr.lenses.empty() ? Vec3{0, 0, 1} : mul(tr.lenses[0].R, Vec3{0, 0, 1});
    std::vector<double> allowed(f.size(), budget);   // what a frame may move, in near depths

    // How much of what it may a frame has spent since the last one kept: 1 is due.
    auto spent = [&](const TrackedFrame& last, size_t li, size_t i) {
        const TrackedFrame& fr = f[i];
        const double moved = nearby[i] > 0 ? (fr.c - last.c).norm() / (nearby[i] * allowed[i]) : 0.0;
        if (tr.full_sphere || !(fov > 0)) return moved;
        double turned = so3Log(mul(fr.R, transpose(last.R))).norm();
        const double depth = mid[li] > 0 ? mid[li] : nearby[li];
        if (depth > 0) {
            // Only what takes the subject out of view counts: where the last
            // frame's lies off this one's axis, less what moving alone put there.
            // Circling a thing turns the camera right round it for nothing.
            const Vec3 to = last.c + mul(transpose(last.R), axis) * depth - fr.c;
            turned = std::max(0.0, angleOf(mul(fr.R, to), axis) - angleOf(mul(last.R, to), axis));
        }
        return std::hypot(moved, turned / (fov * budget));
    };
    auto blur = [&](size_t i) { return f[i].flow >= 0 ? (double)f[i].flow : 1e9; };

    // Grey pixels a frame past which a picture is smeared enough to look
    // further afield for a better one.
    constexpr double kSmeared = 6.0;
    // Frames [lo, hi) planned as if nothing came before them.
    auto plan = [&](size_t lo, size_t hi, std::vector<int64_t>* out) {
        size_t count = 0, last_at = 0;
        const TrackedFrame* last = nullptr;
        int64_t last_index = INT64_MIN / 2;
        auto keep = [&](size_t i) {
            if (out) out->push_back(f[i].index);
            count++;
            last = &f[i];
            last_at = i;
            last_index = f[i].index;
        };
        for (size_t i = lo; i < hi; i++) {
            const TrackedFrame& fr = f[i];
            if (fr.index - last_index < min_gap) continue;
            if (fr.chunk < 0 || !last || last->chunk != fr.chunk) {
                // Untracked ground, or a chunk's first frame: time is all there is.
                if (last && last->chunk == fr.chunk && fr.index - last_index < fallback) continue;
                keep(i);
                continue;
            }
            if (spent(*last, last_at, i) < 0.6) continue;
            // Any frame from 0.85 of the way to 1.15 serves, for half a second:
            // the one that is due, unless the picture moved clearly less in
            // another. From 0.6 to 1.4 where even that one is smeared.
            size_t due = hi, best = hi, wide = i;
            for (size_t j = i; j < hi && f[j].chunk == fr.chunk && f[j].t - fr.t <= 0.5; j++) {
                const double sp = spent(*last, last_at, j);
                if (sp > 1.4) break;
                if (due == hi && sp >= 1.0) due = j;
                if (blur(j) < blur(wide)) wide = j;
                if (sp >= 0.85 && sp <= 1.15 && (best == hi || blur(j) < blur(best))) best = j;
            }
            if (due == hi) {
                // Not there within the half second: wait, unless it came all at once.
                if (i + 1 < hi && f[i + 1].chunk == fr.chunk && spent(*last, last_at, i + 1) <= 1.4) continue;
                best = i;
            } else {
                if (best == hi || !(blur(best) < 0.8 * blur(due))) best = due;
                if (blur(best) > kSmeared && blur(best) < 1e8 && blur(wide) < 0.7 * blur(best)) best = wide;
            }
            keep(best);
            i = best;
        }
        return count;
    };

    // A chunk that stays about one place, six depths across, is cut finer
    // until it gives its share of 12 / budget frames -- sixty at 0.8 -- or a
    // frame every fortieth of the depth. Past twelve across, not at all.
    constexpr double kAcross = 6.0, kLeast = 0.025;
    std::vector<double> depths;
    for (size_t lo = 0, hi = 0; lo < f.size(); lo = hi) {
        for (hi = lo; hi < f.size() && f[hi].chunk == f[lo].chunk;) hi++;
        if (f[lo].chunk < 0 || hi - lo < 8) continue;
        Vec3 low = f[lo].c, high = f[lo].c;
        depths.clear();
        for (size_t i = lo; i < hi; i++) {
            const Vec3& c = f[i].c;
            low = {std::min(low.x, c.x), std::min(low.y, c.y), std::min(low.z, c.z)};
            high = {std::max(high.x, c.x), std::max(high.y, c.y), std::max(high.z, c.z)};
            if (mid[i] > 0) depths.push_back(mid[i]);
        }
        if (depths.empty()) continue;
        std::nth_element(depths.begin(), depths.begin() + (std::ptrdiff_t)(depths.size() / 2), depths.end());
        const double u = (high - low).norm() / (depths[depths.size() / 2] * kAcross) - 1.0;
        const double want = 12.0 / budget * (double)(hi - lo) / (double)f.size();
        if (u >= 1.0 || (double)plan(lo, hi, nullptr) >= want) continue;
        double tight = kLeast, loose = budget;
        for (int it = 0; it < 7; it++) {
            const double at = it == 0 ? tight : std::sqrt(tight * loose);
            std::fill(allowed.begin() + (std::ptrdiff_t)lo, allowed.begin() + (std::ptrdiff_t)hi, at);
            if ((double)plan(lo, hi, nullptr) >= want) tight = at;
            else if (it == 0) break;
            else loose = at;
        }
        std::fill(allowed.begin() + (std::ptrdiff_t)lo, allowed.begin() + (std::ptrdiff_t)hi,
                  tight + (budget - tight) * std::max(0.0, u));
    }
    std::vector<int64_t> kept;
    plan(0, f.size(), &kept);
    return kept;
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
