// GlobalPaths -- the start a followed path gives the global position solve.
//
// The solve (sfm/map/GlobalPosition.h) starts from random places and finds
// the cameras by their rays alone. Where a camera track followed stretches of
// the path, those are a reconstruction already: each is turned onto the
// averaged rotations and laid as it was followed, the next ones set beside it
// on the points both see, and what no stretch holds is placed from the points
// around it. The solve then moves every camera as before; nothing is held.
// Before it, the averaged rotations are checked against the path's own turns.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "sfm/core/PriorSource.h"
#include "sfm/geometry/Essential.h"
#include "sfm/map/GlobalPosition.h"

namespace sfm {

struct GlobalPathStart {
    size_t units = 0;      // stretches (or their maps) laid
    size_t cameras = 0;    // problem cameras given a place, of those and the rest
    size_t points = 0;
    bool used = false;
};

namespace global_paths {

// What a ray leaves of a displacement: I - r r^T.
inline Mat3 across(const Vec3& r) {
    return {1 - r.x * r.x, -r.x * r.y, -r.x * r.z, -r.y * r.x, 1 - r.y * r.y, -r.y * r.z,
            -r.z * r.x, -r.z * r.y, 1 - r.z * r.z};
}

inline void add(Mat3& A, const Mat3& B) {
    for (int k = 0; k < 9; k++) A[(size_t)k] += B[(size_t)k];
}

// Solves the symmetric 4x4 system in place; false where it has no one answer.
inline bool solve4(double A[4][4], double b[4], double x[4]) {
    int order[4] = {0, 1, 2, 3};
    for (int c = 0; c < 4; c++) {
        int best = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(A[order[r]][c]) > std::fabs(A[order[best]][c])) best = r;
        std::swap(order[c], order[best]);
        const double pivot = A[order[c]][c];
        if (!(std::fabs(pivot) > 1e-12)) return false;
        for (int r = c + 1; r < 4; r++) {
            const double f = A[order[r]][c] / pivot;
            for (int k = c; k < 4; k++) A[order[r]][k] -= f * A[order[c]][k];
            b[order[r]] -= f * b[order[c]];
        }
    }
    for (int c = 3; c >= 0; c--) {
        double v = b[order[c]];
        for (int k = c + 1; k < 4; k++) v -= A[order[c]][k] * x[k];
        x[c] = v / A[order[c]][c];
    }
    return true;
}

inline double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
    return v[v.size() / 2];
}

}  // namespace global_paths

struct GlobalPathTurns {
    size_t maps = 0;                 // maps whose frames took the track's turns
    size_t frames = 0, of = 0;       // their frames, of all the frames maps hold
};

// Where the average turns the camera otherwise than the track does between
// frames a few apart on the path, over `agree` for a tenth of them, it is not
// believed there (look-alike pairs): that map's frames take the track's turns.
inline GlobalPathTurns turnOntoPaths(std::vector<Mat3>& rotations, const std::vector<uint8_t>& has,
                                     const std::vector<FollowedStretch>& stretches,
                                     double agree = 6.0 * M_PI / 180.0) {
    GlobalPathTurns turned;
    for (const FollowedStretch& s : stretches) {
        std::vector<int> ids;
        for (size_t k = 0; k < s.poses.size(); k++) {
            const int id = s.firm || k >= s.map.size() ? 0 : s.map[k];
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        }
        for (int id : ids) {
            std::vector<size_t> in;
            std::vector<Mat3> Q;
            for (size_t k = 0; k < s.poses.size(); k++) {
                const uint32_t img = s.poses[k].first;
                if ((!s.firm && k < s.map.size() && s.map[k] != id) || img >= rotations.size() || !has[img]) continue;
                in.push_back(k);
                Q.push_back(mul(transpose(rotations[img]), s.poses[k].second.R));
            }
            if (in.size() < 5) continue;
            turned.of += in.size();
            // Near neighbours: over the whole map a solved lens alone is out
            // by 6 % of the turn, which is not the average's fault.
            size_t pairs = 0, off = 0;
            for (size_t gap : {(size_t)1, (size_t)4})
                for (size_t a = 0; a + gap < in.size(); a++) {
                    pairs++;
                    off += so3Log(mul(transpose(Q[a]), Q[a + gap])).norm() > agree ? 1 : 0;
                }
            if (off * 10 < pairs) continue;
            // How the map lies in the average's world: the frame most others
            // lie near, then their mean.
            const double near_by = 15.0 * M_PI / 180.0;
            size_t best = 0, best_count = 0;
            const size_t step = std::max<size_t>(1, in.size() / 40);
            for (size_t a = 0; a < in.size(); a += step) {
                size_t count = 0;
                for (size_t b = 0; b < in.size(); b++) count += so3Log(mul(transpose(Q[a]), Q[b])).norm() <= near_by;
                if (count > best_count) best_count = count, best = a;
            }
            if (best_count < 3) continue;
            Mat3 sum{0, 0, 0, 0, 0, 0, 0, 0, 0};
            for (size_t b = 0; b < in.size(); b++)
                if (so3Log(mul(transpose(Q[best]), Q[b])).norm() <= near_by) global_paths::add(sum, Q[b]);
            const Mat3 vote = nearestRotation(sum);
            for (size_t k : in) rotations[s.poses[k].first] = mul(s.poses[k].second.R, transpose(vote));
            turned.maps++;
            turned.frames += in.size();
        }
    }
    return turned;
}

// `rotations` are world -> camera per image, `local` the problem camera each
// image belongs to (UINT32_MAX: not in this problem), `offsets` the image's
// centre from that camera's, in the world. False leaves `p` as it was.
inline GlobalPathStart startFromPaths(GlobalPositionProblem& p, const std::vector<FollowedStretch>& stretches,
                                      const std::vector<Mat3>& rotations, const std::vector<uint32_t>& local,
                                      const std::vector<Vec3>& offsets) {
    using namespace global_paths;
    GlobalPathStart out;
    const size_t nc = p.cameras.size(), np = p.points.size();
    if (nc < 2 || np == 0 || stretches.empty()) return out;
    // A stretch that is not firm is as many units as it has maps: nothing
    // measured says how one lies against the next, and set down in place as
    // the tracker guessed them a clip of close work lost a tenth of its images.
    struct Unit {
        std::vector<uint32_t> camera;   // problem cameras
        std::vector<Vec3> at;           // each one's centre, turned into the world
    };
    std::vector<Unit> units;
    const double together = 15.0 * M_PI / 180.0;
    for (const FollowedStretch& s : stretches) {
        std::vector<int> ids;
        for (size_t k = 0; k < s.poses.size(); k++) {
            const int id = s.firm || k >= s.map.size() ? 0 : s.map[k];
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        }
        for (int id : ids) {
            std::vector<size_t> in;
            std::vector<Mat3> Q;   // per frame, the stretch's world in this one
            for (size_t k = 0; k < s.poses.size(); k++) {
                const uint32_t img = s.poses[k].first;
                if ((!s.firm && k < s.map.size() && s.map[k] != id) || img >= local.size() ||
                    local[img] == UINT32_MAX)
                    continue;
                in.push_back(k);
                Q.push_back(mul(transpose(rotations[img]), s.poses[k].second.R));
            }
            if (in.size() < 3) continue;
            // The frame most of them turn with, then their mean; a map half
            // of whose frames turn otherwise is not laid.
            size_t best = 0, best_count = 0;
            const size_t step = std::max<size_t>(1, in.size() / 40);
            for (size_t a = 0; a < in.size(); a += step) {
                size_t count = 0;
                for (size_t b = 0; b < in.size(); b++) count += so3Log(mul(transpose(Q[a]), Q[b])).norm() <= together;
                if (count > best_count) best_count = count, best = a;
            }
            if (best_count * 2 < in.size()) continue;
            Mat3 sum{0, 0, 0, 0, 0, 0, 0, 0, 0};
            for (size_t b = 0; b < in.size(); b++)
                if (so3Log(mul(transpose(Q[best]), Q[b])).norm() <= together) add(sum, Q[b]);
            const Mat3 turn = nearestRotation(sum);
            Unit u;
            for (size_t k : in) {
                const uint32_t img = s.poses[k].first;
                const Pose& pose = s.poses[k].second;
                const Vec3 centre = mul(transpose(pose.R), pose.t) * -1.0;
                u.camera.push_back(local[img]);
                u.at.push_back(mul(turn, centre) - offsets[img]);
            }
            units.push_back(std::move(u));
        }
    }
    if (units.empty()) return out;
    std::sort(units.begin(), units.end(), [](const Unit& a, const Unit& b) { return a.camera.size() > b.camera.size(); });

    // Observations by point and by camera.
    std::vector<std::vector<uint32_t>> of_point(np), of_camera(nc);
    for (uint32_t i = 0; i < p.observations.size(); i++) {
        of_point[p.observations[i].point].push_back(i);
        of_camera[p.observations[i].camera].push_back(i);
    }
    std::vector<Vec3> cam = p.cameras, pt = p.points;
    std::vector<uint8_t> cam_set(nc, 0), pt_set(np, 0);
    auto centre = [&](const GlobalPositionObservation& o) { return cam[o.camera] + o.camera_offset; };
    // Every point two placed cameras see across an angle, where their rays meet.
    auto triangulate = [&]() {
        size_t made = 0;
        for (size_t q = 0; q < np; q++) {
            if (pt_set[q]) continue;
            Mat3 A{0, 0, 0, 0, 0, 0, 0, 0, 0};
            Vec3 b{0, 0, 0};
            std::vector<uint32_t> seen;
            for (uint32_t i : of_point[q]) {
                const GlobalPositionObservation& o = p.observations[i];
                if (!cam_set[o.camera]) continue;
                const Mat3 P = across(o.ray);
                add(A, P);
                b = b + mul(P, centre(o));
                seen.push_back(i);
            }
            if (seen.size() < 2) continue;
            double widest = 1;
            for (size_t a = 0; a < seen.size(); a++)
                for (size_t c = a + 1; c < seen.size(); c++)
                    widest = std::min(widest, p.observations[seen[a]].ray.dot(p.observations[seen[c]].ray));
            if (widest > std::cos(1.5 * M_PI / 180.0)) continue;
            bool ok = false;
            const Vec3 X = mul(inverse3(A, &ok), b);
            if (!ok) continue;
            size_t front = 0;
            for (uint32_t i : seen) front += (X - centre(p.observations[i])).dot(p.observations[i].ray) > 0 ? 1 : 0;
            if (front * 2 <= seen.size()) continue;
            pt[q] = X;
            pt_set[q] = 1;
            made++;
        }
        return made;
    };
    auto lay = [&](const Unit& u, double scale, const Vec3& shift) {
        std::vector<Vec3> sum(nc, Vec3{0, 0, 0});
        std::vector<int> count(nc, 0);
        for (size_t k = 0; k < u.camera.size(); k++) {
            sum[u.camera[k]] = sum[u.camera[k]] + u.at[k] * scale + shift;
            count[u.camera[k]]++;
        }
        for (size_t c = 0; c < nc; c++)
            if (count[c] && !cam_set[c]) {
                cam[c] = sum[c] * (1.0 / count[c]);
                cam_set[c] = 1;
            }
    };
    std::vector<uint8_t> laid(units.size(), 0);
    lay(units[0], 1.0, {0, 0, 0});
    laid[0] = 1;
    out.units = 1;
    triangulate();
    // The rest, largest first, each where the points already placed have its
    // cameras: one scale and one shift, by their rays.
    for (bool again = true; again;) {
        again = false;
        for (size_t n = 1; n < units.size(); n++) {
            if (laid[n]) continue;
            const Unit& u = units[n];
            // One scale and one shift, three rounds: a ray a tenth of its
            // point's distance off the last fit counts for half.
            double x[4] = {1, 0, 0, 0};
            size_t rows = 0;
            bool solved = false;
            for (int round = 0; round < 3; round++) {
                double A[4][4] = {}, b[4] = {};
                rows = 0;
                for (size_t k = 0; k < u.camera.size(); k++) {
                    if (cam_set[u.camera[k]]) continue;
                    for (uint32_t i : of_camera[u.camera[k]]) {
                        const GlobalPositionObservation& o = p.observations[i];
                        if (!pt_set[o.point]) continue;
                        const Mat3 P = across(o.ray);
                        const Vec3 a = mul(P, u.at[k] + o.camera_offset), want = mul(P, pt[o.point] - o.camera_offset);
                        double w = 1;
                        if (round > 0) {
                            const Vec3 c = (u.at[k] + o.camera_offset) * x[0] + Vec3{x[1], x[2], x[3]};
                            const Vec3 d = pt[o.point] - c;
                            const double off = mul(P, d).norm() / std::max(1e-12, 0.1 * d.norm());
                            w = 1.0 / (1.0 + off * off);
                        }
                        // P (s at + T) = P X: columns [P at | P], right side P X.
                        const double col[4][3] = {{a.x, a.y, a.z}, {P[0], P[3], P[6]}, {P[1], P[4], P[7]}, {P[2], P[5], P[8]}};
                        const double rhs[3] = {want.x, want.y, want.z};
                        for (int r = 0; r < 4; r++) {
                            for (int c2 = 0; c2 < 4; c2++)
                                for (int d2 = 0; d2 < 3; d2++) A[r][c2] += w * col[r][d2] * col[c2][d2];
                            for (int d2 = 0; d2 < 3; d2++) b[r] += w * col[r][d2] * rhs[d2];
                        }
                        rows++;
                    }
                }
                solved = rows >= 30 && solve4(A, b, x) && x[0] > 1e-6 && std::isfinite(x[0]);
                if (!solved) break;
            }
            if (!solved) continue;
            lay(u, x[0], {x[1], x[2], x[3]});
            laid[n] = 1;
            out.units++;
            triangulate();
            again = true;
        }
    }
    // A camera no stretch holds, where the placed points it sees have it.
    for (int round = 0; round < 4; round++) {
        size_t placed = 0;
        for (size_t c = 0; c < nc; c++) {
            if (cam_set[c]) continue;
            Mat3 A{0, 0, 0, 0, 0, 0, 0, 0, 0};
            Vec3 b{0, 0, 0};
            size_t rows = 0;
            for (uint32_t i : of_camera[c]) {
                const GlobalPositionObservation& o = p.observations[i];
                if (!pt_set[o.point]) continue;
                const Mat3 P = across(o.ray);
                add(A, P);
                b = b + mul(P, pt[o.point] - o.camera_offset);
                rows++;
            }
            bool ok = false;
            if (rows < 8) continue;
            const Vec3 at = mul(inverse3(A, &ok), b);
            if (!ok || !std::isfinite(at.x + at.y + at.z)) continue;
            cam[c] = at;
            cam_set[c] = 1;
            placed++;
        }
        if (!placed) break;
        triangulate();
    }
    for (size_t c = 0; c < nc; c++) out.cameras += cam_set[c];
    for (size_t q = 0; q < np; q++) out.points += pt_set[q];
    // Worth it only where it is most of the problem: a start half random is
    // one the solve must undo.
    if (out.cameras * 2 < nc || out.points * 3 < np) return out;
    // What is left goes among the placed, at the usual distance of a point.
    Vec3 mid{0, 0, 0};
    for (size_t c = 0; c < nc; c++)
        if (cam_set[c]) mid = mid + cam[c];
    mid = mid * (1.0 / (double)out.cameras);
    std::vector<double> reach, depth;
    for (size_t c = 0; c < nc; c++)
        if (cam_set[c]) reach.push_back((cam[c] - mid).norm());
    for (uint32_t i = 0; i < p.observations.size(); i += 7) {
        const GlobalPositionObservation& o = p.observations[i];
        if (cam_set[o.camera] && pt_set[o.point]) depth.push_back((pt[o.point] - centre(o)).norm());
    }
    const double radius = std::max(median(reach), 1e-9), usual_depth = depth.empty() ? radius : median(depth);
    for (size_t c = 0; c < nc; c++)
        if (!cam_set[c]) cam[c] = mid + p.cameras[c] * radius;
    for (size_t q = 0; q < np; q++) {
        if (pt_set[q]) continue;
        pt[q] = mid + p.points[q] * radius;
        for (uint32_t i : of_point[q])
            if (cam_set[p.observations[i].camera]) {
                pt[q] = centre(p.observations[i]) + p.observations[i].ray * usual_depth;
                break;
            }
    }
    // Without metres the solve wants the scene about one unit across, as its
    // own start is -- its points, which a camera turning under far walls is
    // a thirtieth of; with them (a rig's baseline) the stretches are in metres.
    std::vector<double> spread;
    for (size_t q = 0; q < np; q += 5)
        if (pt_set[q]) spread.push_back((pt[q] - mid).norm());
    const double unit = p.metric_scale ? 1.0 : 1.0 / std::max(median(spread), radius);
    const Vec3 origin = p.metric_scale ? Vec3{0, 0, 0} : mid;
    for (size_t c = 0; c < nc; c++) p.cameras[c] = (cam[c] - origin) * unit;
    for (size_t q = 0; q < np; q++) p.points[q] = (pt[q] - origin) * unit;
    p.log_scales.assign(p.observations.size(), 0);
    for (uint32_t i = 0; i < p.observations.size(); i++) {
        const GlobalPositionObservation& o = p.observations[i];
        const double d = (p.points[o.point] - p.cameras[o.camera] - o.camera_offset).norm();
        if (d > 1e-9) p.log_scales[i] = -std::log(d);
    }
    out.used = true;
    return out;
}

}  // namespace sfm
