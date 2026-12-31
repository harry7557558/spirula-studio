// A camera track (sfm/slam/Trajectory.h) as a PriorSource: what following the
// camera through a video says about the frames kept from it. Within one
// chunk it knows every frame's pose, so it proposes the pairs the path makes
// neighbours, states the rotation and the place a verified pair must agree
// with, seeds a model from the poses, and holds consecutive frames together
// in bundle adjustment. It wraps the source that was there before it (the
// video's IMU and GPS, or EXIF GPS) and answers for both.
// docs/notes/slam-pass.md.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "sfm/core/PriorSource.h"
#include "sfm/map/Merge.h"
#include "sfm/map/SensorGauge.h"
#include "sfm/slam/Trajectory.h"

namespace sfm {

// One video's track and the image names it covers.
struct TrackFile {
    std::string prefix;      // image names under it; "" covers all
    slam::Trajectory track;
};

// The folders whose names give each lens; empty when the track states none.
inline std::vector<std::string> trackLensFolders(const TrackFile& tf) {
    std::vector<std::string> out;
    for (size_t l = 0; l < tf.track.lens_folders.size(); l++)
        out.push_back(slam::lensPrefix(tf.track, tf.prefix, l));
    return out;
}

// The lens image `name` was taken through, -1 when the track does not cover it.
// `assumed`: nothing in the name said so and it was taken as the first.
inline int trackLensOf(const TrackFile& tf, const std::vector<std::string>& folders,
                       const std::string& name, bool& assumed) {
    using namespace sensor_detail;
    assumed = false;
    for (size_t l = 0; l < folders.size(); l++)
        if (underPrefix(name, folders[l])) return l < tf.track.lenses.size() ? (int)l : -1;
    if (!folders.empty() || !underPrefix(name, tf.prefix)) return -1;
    // cam<N> right under the prefix names the lens.
    const size_t at = tf.prefix.empty() ? 0 : tf.prefix.size() + 1;
    int lens = 0;
    if (name.compare(at, 3, "cam") == 0 && name.size() > at + 3 && std::isdigit((unsigned char)name[at + 3]))
        lens = std::atoi(name.c_str() + at + 3);
    else
        assumed = true;
    return lens < (int)tf.track.lenses.size() ? lens : -1;
}

// The first track whose images sit in several folders that name no lens: all
// of them would take the first lens's poses. -1 when every track is clear.
inline int ambiguousTrack(const std::vector<TrackFile>& tracks, const std::vector<std::string>& names) {
    using namespace sensor_detail;
    std::vector<uint8_t> claimed(names.size(), 0);
    for (size_t t = 0; t < tracks.size(); t++) {
        const std::vector<std::string> folders = trackLensFolders(tracks[t]);
        std::set<std::string> dirs;
        std::set<int> frames;
        bool twice = false;
        for (size_t i = 0; i < names.size(); i++) {
            if (claimed[i]) continue;
            bool assumed = false;
            const int idx = stemIndex(names[i]);
            if (idx < 0 || trackLensOf(tracks[t], folders, names[i], assumed) < 0) continue;
            claimed[i] = 1;
            slam::TrackedFrame pose;
            if (!assumed || !slam::poseAt(tracks[t].track, idx, pose)) continue;
            dirs.insert(dirOf(names[i]));
            twice = !frames.insert(idx).second || twice;
        }
        // One lens's frames may be split over folders, but never shot twice.
        if (dirs.size() > 1 && (twice || tracks[t].track.lenses.size() > 1)) return (int)t;
    }
    return -1;
}

struct TrackPriorOptions {
    // How far a pose may have drifted from another's, per unit of path walked
    // between them: a track scaled by the accelerometer, and one that is not.
    double drift_metric = 0.02, drift_free = 0.06;
    // What a loop tie may ask of a firm chunk: its loops closed 0.6-0.9 m off
    // after 2.4 km. At 0.4 % and 3 % a step the gate let ties ask for 10 m,
    // look-alikes among them, and closing them moved floors onto each other.
    double loop_rate_metric = 0.0005;
    double loop_step_metric = 0.005;
    // An accelerometer-scaled track's height: 0.5 m RMS over 590 m and two
    // floors, a walk of 0.02 m per root metre; and, for scale, 2 % of the
    // height climbed between the two places -- not of the path, 2.4 km of it.
    double loop_up_step = 0.02, loop_up_rate = 0.02;
    double loop_turn_deg = 5.0;      // the most a loop tie may turn a firm chunk's image by
    double loop_step_rot = 0.0005;   // radians a firm chunk's step may be turned in closing a loop
    double place_floor = 0.05;       // of the scene's depth, the least a place is unsure by
    // What a verified pair is held to on a firm chunk: loops closed 0.7-0.9 m
    // off after 2.4 km (0.04 %), so half a per cent of the path is generous.
    double veto_path = 0.005;
    double rot_sigma_deg = 0.4;      // a relative rotation's floor
    double rot_drift_deg_s = 0.05;   // ... and its growth with the time between the frames
    // The same of a chunk followed by its pictures alone, inside one map: and
    // a share of the turn itself, a solved lens being a few per cent out.
    double free_rot_deg = 1.0, free_rot_deg_s = 0.15, free_rot_turn = 0.06;
    double step_sigma = 0.06;        // of a step's length, the odometry factor's sigma
    // What holds a model to the track's *shape*, across strides of 8, 64 and
    // 512 kept frames: steps alone, 0.4 deg each, let bundle adjustment turn
    // one floor 30 degrees against the next at a stairwell at no cost.
    double hold_rot_deg_s = 0.004;   // a turn's sigma grows this much per second apart
    double hold_path = 0.004;        // a displacement's, this share of the path between
    double hold_up_deg = 1.0;        // each frame's up against the model's, where gravity set it
    double hold_tilt_deg = 5.0;      // ... and the tilt past which a registration is refused
    // A path with no scale in metres: its unit wanders by a fiftieth a step,
    // and a place may be a quarter of the way between off.
    double free_step = 0.05, free_rate = 0.25, free_scale_step = 0.02;
    // Off the path by this share of the scene's depth, or turned this far
    // against it, an image is looked at again (offPath).
    double off_depth = 0.15, off_turn_deg = 5.0;
    int window = 6;                  // kept frames either side matched along the path
    int revisit_neighbours = 12;     // other passes' frames proposed per image
};

class TrackPriors : public PriorSource {
public:
    struct Placed {
        int chunk = -1;          // across all tracks; -1 = the track did not pose it
        int lens = 0;
        int64_t index = 0;       // source frame
        double t = 0;
        Pose pose;               // chunk world -> camera
        Vec3 c{0, 0, 0};
        double path = 0, depth = 0;
        bool metric = false;
        bool weak = false;       // interpolated or bridged, not posed on the map
        bool guessed = false;    // tracked through a lens the file did not calibrate
        int piece = -1;          // which of the chunk's maps posed it; -1 where the file does not say
        int video = -1;          // which track file's video it is a frame of
    };

    TrackPriors(const std::vector<TrackFile>& tracks, const std::vector<std::string>& names,
                PriorSource* base, TrackPriorOptions opt = {})
        : base_(base), opt_(opt), placed_(names.size()) {
        using namespace sensor_detail;
        int chunk_base = 0;
        std::vector<uint8_t> claimed(names.size(), 0);
        for (const TrackFile& tf : tracks) {
            const slam::Trajectory& tr = tf.track;
            videos_.emplace_back();
            const std::vector<std::string> folders = trackLensFolders(tf);
            for (uint32_t i = 0; i < names.size(); i++) {
                if (claimed[i]) continue;
                bool assumed = false;
                const int lens = trackLensOf(tf, folders, names[i], assumed);
                const int idx = stemIndex(names[i]);
                if (lens < 0 || idx < 0) continue;
                claimed[i] = 1;
                placed_[i].lens = lens;
                placed_[i].index = idx;
                placed_[i].video = (int)videos_.size() - 1;
                videos_.back().push_back(i);
                slam::TrackedFrame fr;
                if (!slam::poseAt(tr, idx, fr)) continue;
                const slam::TrackedChunk& ch = tr.chunks[(size_t)fr.chunk];
                const slam::TrackedLens& l = tr.lenses[(size_t)lens];
                Placed& p = placed_[i];
                p.chunk = chunk_base + fr.chunk;
                p.lens = lens;
                p.index = idx;
                p.t = fr.t;
                p.metric = ch.metric;
                p.pose.R = mul(transpose(l.R), fr.R);
                // The lens's offset on the body is in metres: only a metric chunk has those.
                p.c = fr.c + (ch.metric ? mul(transpose(fr.R), l.t) : Vec3{0, 0, 0});
                p.pose.t = mul(p.pose.R, p.c) * -1.0;
                p.path = fr.path;
                p.depth = fr.depth;
                p.weak = fr.status != slam::FrameStatus::Tracked;
                p.guessed = !tr.lens_from_file && !tr.ranged;
                p.piece = tr.pieced ? fr.piece : -1;
            }
            chunk_base += (int)tr.chunks.size();
        }
        chunks_.assign((size_t)chunk_base, {});
        for (uint32_t i = 0; i < placed_.size(); i++)
            if (placed_[i].chunk >= 0) chunks_[(size_t)placed_[i].chunk].push_back(i);
        auto in_order = [&](uint32_t a, uint32_t b) {
            return placed_[a].index != placed_[b].index ? placed_[a].index < placed_[b].index : a < b;
        };
        for (std::vector<uint32_t>& c : chunks_) std::sort(c.begin(), c.end(), in_order);
        for (std::vector<uint32_t>& v : videos_) std::sort(v.begin(), v.end(), in_order);
        rank_.assign(placed_.size(), 0);
        next_.assign(placed_.size(), ~0u);
        for (const std::vector<uint32_t>& c : chunks_) {
            // The next image of the same lens: any of a firm chunk's, and
            // elsewhere where one map posed both.
            std::map<int, uint32_t> last;
            for (uint32_t k = 0; k < c.size(); k++) {
                rank_[c[k]] = k;
                const Placed& p = placed_[c[k]];
                auto it = last.find(p.lens);
                if (it != last.end()) {
                    const Placed& q = placed_[it->second];
                    if (firm(c[k]) || (!p.weak && !q.weak && p.piece == q.piece && p.piece >= 0))
                        next_[it->second] = c[k];
                }
                last[p.lens] = c[k];
            }
        }
    }

    bool tracked(uint32_t img) const { return img < placed_.size() && placed_[img].chunk >= 0; }
    const Placed& placed(uint32_t img) const { return placed_[img]; }
    size_t trackedImages() const {
        size_t n = 0;
        for (const Placed& p : placed_) n += p.chunk >= 0 ? 1 : 0;
        return n;
    }
    // Per chunk, its images in path order.
    const std::vector<std::vector<uint32_t>>& chunks() const { return chunks_; }
    const TrackPriorOptions& options() const { return opt_; }
    // Followed through a lens the file calibrated and scaled by its
    // accelerometer. Anything less only proposes pairs: a camera-only path's
    // scale wanders 2-3x in minutes, and its vetoes cost a phone clip frames.
    bool firm(uint32_t img) const {
        return tracked(img) && !placed_[img].guessed && placed_[img].metric;
    }
    bool sameChunk(uint32_t i, uint32_t j) const {
        return tracked(i) && tracked(j) && placed_[i].chunk == placed_[j].chunk;
    }

    // How unsure the track is of where j is from i, in the chunk's unit.
    double placeSigma(uint32_t i, uint32_t j) const {
        const Placed& a = placed_[i];
        const Placed& b = placed_[j];
        const double drift = a.metric ? opt_.drift_metric : opt_.drift_free;
        const double sure = a.guessed ? 3.0 : 1.0;
        // Unscaled, the unit itself drifts: a minute apart, how far is unknown.
        const double unit = a.metric ? 0.0
                                     : (a.c - b.c).norm() * std::min(1.0, std::fabs(a.t - b.t) / 60.0);
        return sure * (opt_.place_floor * std::max(a.depth, b.depth) +
                       drift * std::fabs(a.path - b.path)) + unit;
    }

    // Each kept frame against the next `window` of its video, and against other
    // passes' frames the track puts within sight of it, drift allowed for,
    // nearest first. Two lenses pair when they face within 100 degrees.
    std::vector<std::pair<uint32_t, uint32_t>> pairs() const {
        std::vector<std::pair<uint32_t, uint32_t>> out;
        auto facing = [&](uint32_t a, uint32_t b) {
            // Third rows of world -> camera: the optical axes in the world.
            const Mat3& Ra = placed_[a].pose.R;
            const Mat3& Rb = placed_[b].pose.R;
            return Ra[6] * Rb[6] + Ra[7] * Rb[7] + Ra[8] * Rb[8] > std::cos(100.0 * M_PI / 180.0);
        };
        auto add = [&](uint32_t a, uint32_t b) {
            if (a != b && facing(a, b)) out.emplace_back(std::min(a, b), std::max(a, b));
        };
        // Frames: runs of images sharing a source index.
        auto frames_of = [&](const std::vector<uint32_t>& c) {
            std::vector<size_t> start;
            for (size_t k = 0; k < c.size(); k++)
                if (k == 0 || placed_[c[k]].index != placed_[c[k - 1]].index) start.push_back(k);
            start.push_back(c.size());
            return start;
        };
        // A video's frames are in order whether or not the track followed them:
        // across a break the same lens pairs, and the other for two frames on.
        for (const std::vector<uint32_t>& v : videos_) {
            const std::vector<size_t> start = frames_of(v);
            const size_t nf = start.size() - 1;
            for (size_t f = 0; f < nf; f++)
                for (size_t g = f + 1; g < nf && g <= f + (size_t)opt_.window; g++)
                    for (size_t a = start[f]; a < start[f + 1]; a++)
                        for (size_t b = start[g]; b < start[g + 1]; b++) {
                            if (sameChunk(v[a], v[b])) add(v[a], v[b]);
                            else if (placed_[v[a]].lens == placed_[v[b]].lens || g <= f + 2)
                                out.emplace_back(std::min(v[a], v[b]), std::max(v[a], v[b]));
                        }
        }
        for (const std::vector<uint32_t>& c : chunks_) {
            const std::vector<size_t> start = frames_of(c);
            const size_t nf = start.size() - 1;
            // Revisits: a grid over the frames' places, cells one sight wide.
            std::vector<double> depths;
            for (size_t f = 0; f < nf; f++) depths.push_back(placed_[c[start[f]]].depth);
            if (depths.empty()) continue;
            std::nth_element(depths.begin(), depths.begin() + (std::ptrdiff_t)(depths.size() / 2),
                             depths.end());
            const double cell = std::max(1e-6, 2.0 * depths[depths.size() / 2]);
            auto key = [&](const Vec3& p, int dx, int dy, int dz) {
                const int64_t x = (int64_t)std::floor(p.x / cell) + dx;
                const int64_t y = (int64_t)std::floor(p.y / cell) + dy;
                const int64_t z = (int64_t)std::floor(p.z / cell) + dz;
                return (uint64_t)((x * 73856093) ^ (y * 19349663) ^ (z * 83492791));
            };
            std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
            for (size_t f = 0; f < nf; f++) grid[key(placed_[c[start[f]]].c, 0, 0, 0)].push_back((uint32_t)f);
            for (size_t f = 0; f < nf; f++) {
                const Placed& pf = placed_[c[start[f]]];
                std::vector<std::pair<double, uint32_t>> close_by;
                // Drift widens the search by whole cells, up to three either way.
                for (int dx = -3; dx <= 3; dx++)
                    for (int dy = -3; dy <= 3; dy++)
                        for (int dz = -3; dz <= 3; dz++) {
                            auto it = grid.find(key(pf.c, dx, dy, dz));
                            if (it == grid.end()) continue;
                            for (uint32_t g : it->second) {
                                if (g <= f + (uint32_t)opt_.window) continue;
                                const Placed& pg = placed_[c[start[g]]];
                                const double d = (pg.c - pf.c).norm();
                                const double reach = std::max(pf.depth, pg.depth) +
                                                     2.0 * placeSigma(c[start[f]], c[start[g]]);
                                if (d <= reach) close_by.push_back({d / std::max(reach, 1e-9), g});
                            }
                        }
                std::sort(close_by.begin(), close_by.end());
                close_by.erase(std::unique(close_by.begin(), close_by.end()), close_by.end());
                if ((int)close_by.size() > opt_.revisit_neighbours) close_by.resize((size_t)opt_.revisit_neighbours);
                for (const auto& ng : close_by)
                    for (size_t a = start[f]; a < start[f + 1]; a++)
                        for (size_t b = start[ng.second]; b < start[ng.second + 1]; b++)
                            add(c[a], c[b]);
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    // ---- PriorSource ----

    bool has(uint32_t img) const override { return tracked(img) || (base_ && base_->has(img)); }

    bool relativeRotation(uint32_t i, uint32_t j, Mat3& R_ji, double& sigma) const override {
        // A gyro's word over a few seconds is finer than the track's.
        if (base_ && base_->relativeRotation(i, j, R_ji, sigma)) return true;
        if (!sameChunk(i, j) || !firm(i)) return false;
        R_ji = mul(placed_[j].pose.R, transpose(placed_[i].pose.R));
        const double dt = std::fabs(placed_[j].t - placed_[i].t);
        sigma = std::hypot(opt_.rot_sigma_deg, opt_.rot_drift_deg_s * dt) * M_PI / 180.0;
        return true;
    }

    // A chunk that is not firm still says how the camera turned inside one
    // of its maps: drift, and a share of the turn for a lens that was solved.
    bool pairRotation(uint32_t i, uint32_t j, Mat3& R_ji, double& sigma, bool& fit) const override {
        fit = true;
        if (relativeRotation(i, j, R_ji, sigma)) return true;
        if (!sameChunk(i, j)) return false;
        const Placed& a = placed_[i];
        const Placed& b = placed_[j];
        if (a.weak || b.weak || a.piece < 0 || a.piece != b.piece) return false;
        fit = false;
        R_ji = mul(b.pose.R, transpose(a.pose.R));
        const double turn = so3Log(R_ji).norm() * 180.0 / M_PI, dt = std::fabs(b.t - a.t);
        sigma = std::sqrt(opt_.free_rot_deg * opt_.free_rot_deg + std::pow(opt_.free_rot_deg_s * dt, 2) +
                          std::pow(opt_.free_rot_turn * turn, 2)) * M_PI / 180.0;
        return true;
    }

    // A firm chunk's own accuracy, not the search radius of placeSigma: level,
    // a share of the path between; in height, the walk gravity leaves it. The
    // sigma is the one along the displacement, so a floor apart is sure.
    bool relativePlace(uint32_t i, uint32_t j, RelativePlace& out) const override {
        if (!sameChunk(i, j) || !firm(i)) return base_ && base_->relativePlace(i, j, out);
        const Placed& a = placed_[i];
        const Placed& b = placed_[j];
        const Vec3 d = b.c - a.c;
        const double path = std::fabs(a.path - b.path), depth = std::max(a.depth, b.depth);
        const double level = opt_.place_floor * depth + opt_.veto_path * path;
        const double height = opt_.place_floor * depth + opt_.loop_up_step * std::sqrt(path) +
                              opt_.loop_up_rate * std::fabs(d.z);
        const double n = d.norm();
        out.t = mul(a.pose.R, d);
        out.sigma = n > 1e-9 ? std::sqrt(level * level * (d.x * d.x + d.y * d.y) +
                                         height * height * d.z * d.z) / n
                             : level;
        out.depth = depth;
        return true;
    }

    std::vector<uint32_t> neighbours(uint32_t img) const override {
        std::vector<uint32_t> out;
        if (tracked(img)) {
            const std::vector<uint32_t>& c = chunks_[(size_t)placed_[img].chunk];
            const uint32_t at = rank_[img];
            for (uint32_t step = 1; step <= 8 && out.size() < 8; step++) {
                if (at >= step) out.push_back(c[at - step]);
                if (at + step < c.size()) out.push_back(c[at + step]);
            }
        }
        if (base_)
            for (uint32_t n : base_->neighbours(img))
                if (std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
        return out;
    }

    // One stretch a chunk; of one that is not firm, the frames a map posed.
    std::vector<FollowedStretch> stretches() const override {
        std::vector<FollowedStretch> out = base_ ? base_->stretches() : std::vector<FollowedStretch>();
        for (const std::vector<uint32_t>& chunk : chunks_) {
            if (chunk.empty()) continue;
            FollowedStretch s;
            s.firm = firm(chunk.front());
            s.path = placed_[chunk.front()].video;
            s.drift.step = s.firm ? opt_.loop_step_metric : opt_.free_step;
            s.drift.rate = s.firm ? opt_.loop_rate_metric : opt_.free_rate;
            if (s.firm) {
                s.drift.up_step = opt_.loop_up_step;
                s.drift.up_rate = opt_.loop_up_rate;
                s.drift.turn_deg = opt_.loop_turn_deg;
                s.drift.step_rot = opt_.loop_step_rot;
            } else {
                s.drift.scale_step = opt_.free_scale_step;
            }
            std::vector<double> depths;
            for (uint32_t img : chunk) {
                const Placed& p = placed_[img];
                if (!s.firm && (p.weak || p.piece < 0)) continue;
                s.poses.push_back({img, p.pose});
                s.map.push_back(s.firm ? 0 : p.piece);
                if (p.depth > 0) depths.push_back(p.depth);
            }
            if (s.poses.empty()) continue;
            if (!depths.empty()) {
                std::nth_element(depths.begin(), depths.begin() + (std::ptrdiff_t)(depths.size() / 2), depths.end());
                s.depth = depths[depths.size() / 2];
            }
            out.push_back(std::move(s));
        }
        return out;
    }

    bool holds(uint32_t img) const override { return firm(img) || (base_ && base_->holds(img)); }
    uint32_t nextOnPath(uint32_t img) const override { return img < next_.size() ? next_[img] : ~0u; }

    // Every image of a lens the file calibrated, scaled or not, against the six
    // posed ones either side of it: a camera-only path's unit wanders, but not
    // within a few seconds. Medians throughout, so one that is off has no say.
    std::vector<uint32_t> offPath(const std::vector<PosedImage>& imgs) const override {
        std::vector<uint32_t> out = base_ ? base_->offPath(imgs) : std::vector<uint32_t>();
        std::unordered_map<uint32_t, const PosedImage*> at;
        for (const PosedImage& p : imgs) at[p.image] = &p;
        for (const std::vector<uint32_t>& c : chunks_) {
            std::map<int, std::vector<uint32_t>> lanes;
            for (uint32_t img : c)
                if (at.count(img) && !placed_[img].guessed) lanes[placed_[img].lens].push_back(img);
            for (const auto& lane : lanes) {
                const std::vector<uint32_t>& l = lane.second;
                for (size_t i = 0; i < l.size(); i++) {
                    if (placed_[l[i]].weak || !strays(l, i, at)) continue;
                    for (size_t k = i > 0 ? i - 1 : 0; k <= i + 1 && k < l.size(); k++) out.push_back(l[k]);
                }
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    // Each firm chunk fitted onto the model's cameras says how many metres a
    // model unit is and which way is up; the chunks are weighed by their frames.
    bool measuredFrame(const std::vector<PosedImage>& imgs, MeasuredFrame& out) const override {
        std::unordered_map<uint32_t, const PosedImage*> at;
        for (const PosedImage& p : imgs) at[p.image] = &p;
        struct Fit {
            double scale;
            Vec3 up;
            int n;
        };
        std::vector<Fit> fits;
        int total = 0;
        for (const std::vector<uint32_t>& c : chunks_) {
            if (c.empty() || !firm(c.front())) continue;
            std::vector<Vec3> src, dst;
            for (uint32_t img : c) {
                auto it = at.find(img);
                if (it == at.end()) continue;
                src.push_back(placed_[img].c);
                dst.push_back(cameraCenter(it->second->pose));
            }
            Sim3 T;   // model <- chunk
            if (src.size() < 16 || !estimateSim3(src, dst, T) || !(T.scale > 0)) continue;
            fits.push_back({1.0 / T.scale, mul(T.R, Vec3{0, 0, 1}), (int)src.size()});
            total += (int)src.size();
        }
        if (total < 30) return base_ && base_->measuredFrame(imgs, out);
        std::sort(fits.begin(), fits.end(), [](const Fit& a, const Fit& b) { return a.scale < b.scale; });
        int seen = 0;
        out = MeasuredFrame();
        for (const Fit& f : fits) {
            seen += f.n;
            if (!(out.scale > 0) && 2 * seen >= total) out.scale = f.scale;
        }
        Vec3 up{0, 0, 0};
        for (const Fit& f : fits) {
            up = up + f.up * (double)f.n;
            out.spread = std::max(out.spread, std::fabs(f.scale / out.scale - 1.0) * f.n / total);
        }
        out.up = up.normalized();
        out.frames = total;
        return true;
    }

    // The base's factors, then one displacement per consecutive posed pair of a
    // lens: the step as the track's camera saw it, turned by the model's own
    // rotation and scaled to the model. Rotations too where no gyro states them.
    PosePriors factors(const std::vector<PosedImage>& imgs) override {
        PosePriors out;
        if (base_) out = base_->factors(imgs);
        // A firm chunk is in metres from every frame's accelerometer. The same
        // sensor read between kept frames, seconds apart, fits another scale,
        // and its triples moved a seeded model 0.3 % a solve, every solve.
        out.centres.erase(std::remove_if(out.centres.begin(), out.centres.end(),
                                         [&](const PriorCentre& f) {
                                             return f.n == 3 && firm(f.img[0]) && firm(f.img[1]) &&
                                                    firm(f.img[2]);
                                         }),
                          out.centres.end());
        std::unordered_map<uint32_t, const PosedImage*> at;
        for (const PosedImage& p : imgs) at[p.image] = &p;
        last_steps_ = 0;
        // The model's up, as its firm frames have it: far ties are tighter in
        // height than on the level, in a frame whose third axis is that up.
        Vec3 up_votes{0, 0, 0};
        for (const PosedImage& p : imgs)
            if (firm(p.image) && !placed_[p.image].weak)
                up_votes = up_votes + mul(transpose(p.pose.R), mul(placed_[p.image].pose.R, Vec3{0, 0, 1}));
        const bool levelled = up_votes.norm() > 1e-9;
        const Mat3 U = levelled ? rotationUpToZ(up_votes.normalized()) : mat3Identity();
        for (const std::vector<uint32_t>& c : chunks_) {
            if (c.empty() || !firm(c.front())) continue;
            // Consecutive posed images of one lens.
            std::map<int, uint32_t> prev;
            std::vector<std::pair<uint32_t, uint32_t>> steps;
            for (uint32_t img : c) {
                if (!at.count(img)) continue;
                auto it = prev.find(placed_[img].lens);
                if (it != prev.end()) steps.emplace_back(it->second, img);
                prev[placed_[img].lens] = img;
            }
            if (steps.size() < 4) continue;
            std::vector<double> ratio;
            for (const auto& s : steps) {
                const double d = (placed_[s.second].c - placed_[s.first].c).norm();
                if (d > 1e-9)
                    ratio.push_back((cameraCenter(at[s.second]->pose) - cameraCenter(at[s.first]->pose)).norm() / d);
            }
            if (ratio.size() < 4) continue;
            std::nth_element(ratio.begin(), ratio.begin() + (std::ptrdiff_t)(ratio.size() / 2), ratio.end());
            if (!(ratio[ratio.size() / 2] > 0)) continue;
            // Stated in the track's own unit first; `ties` are scaled together below.
            const double scale = 1.0;
            const size_t first_tie = out.centres.size();
            for (const auto& s : steps) {
                const Placed& a = placed_[s.first];
                const Placed& b = placed_[s.second];
                const Vec3 step_cam = mul(a.pose.R, b.c - a.c);
                PriorCentre f;
                f.n = 2;
                f.img[0] = s.first;
                f.img[1] = s.second;
                f.A[0] = {-1, 0, 0, 0, -1, 0, 0, 0, -1};
                f.b = mul(transpose(at[s.first]->pose.R), step_cam) * scale;
                const double weak = a.weak || b.weak ? 5.0 : 1.0;
                const double sg = scale * weak *
                                  std::max(opt_.step_sigma * step_cam.norm(), 0.01 * std::max(a.depth, b.depth));
                f.sigma = {sg, sg, sg};
                out.centres.push_back(f);
                last_steps_++;
                Mat3 R;
                double rs = 0;
                if (base_ && base_->relativeRotation(s.first, s.second, R, rs)) continue;
                PriorRotation r;
                r.i = s.first;
                r.j = s.second;
                r.R_ji = mul(b.pose.R, transpose(a.pose.R));
                r.sigma = weak * opt_.rot_sigma_deg * M_PI / 180.0;
                out.rotations.push_back(r);
            }
            // The same between frames far apart along one lens, every half stride.
            std::map<int, std::vector<uint32_t>> lane;
            for (uint32_t img : c)
                if (at.count(img) && !placed_[img].weak) lane[placed_[img].lens].push_back(img);
            for (const auto& kv : lane) {
                const std::vector<uint32_t>& l = kv.second;
                for (size_t stride : {(size_t)8, (size_t)64, (size_t)512})
                    for (size_t k = 0; k + stride < l.size(); k += stride / 2) {
                        const Placed& a = placed_[l[k]];
                        const Placed& b = placed_[l[k + stride]];
                        const double dt = std::fabs(b.t - a.t);
                        PriorRotation r;
                        r.i = l[k];
                        r.j = l[k + stride];
                        r.R_ji = mul(b.pose.R, transpose(a.pose.R));
                        r.sigma = std::hypot(opt_.rot_sigma_deg, opt_.hold_rot_deg_s * dt) * M_PI / 180.0;
                        out.rotations.push_back(r);
                        PriorCentre f;
                        f.n = 2;
                        f.img[0] = l[k];
                        f.img[1] = l[k + stride];
                        f.A[0] = mat3Scale(U, -1.0);
                        f.A[1] = U;
                        f.b = mul(U, mul(transpose(at[l[k]]->pose.R), mul(a.pose.R, b.c - a.c))) * scale;
                        const double floor = opt_.place_floor * std::max(a.depth, b.depth);
                        const double path = std::fabs(b.path - a.path);
                        const double sg = scale * (floor + opt_.hold_path * path);
                        // Gravity holds height to a walk of its own, far under the level's.
                        const double sv = !levelled ? sg
                                          : scale * (floor + opt_.loop_up_step * std::sqrt(path) +
                                                     opt_.loop_up_rate * std::fabs(b.c.z - a.c.z));
                        f.sigma = {sg, sg, std::min(sg, sv)};
                        out.centres.push_back(f);
                    }
            }
            const double fitted = tieScale(out.centres, first_tie, at, ratio[ratio.size() / 2]);
            for (size_t k = first_tie; k < out.centres.size(); k++) {
                out.centres[k].b = out.centres[k].b * fitted;
                out.centres[k].sigma = out.centres[k].sigma * fitted;
            }
        }
        holdUp(at, out);
        return out;
    }
    int lastSteps() const { return last_steps_; }

private:
    static double middle(std::vector<double> v) {
        std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)(v.size() / 2), v.end());
        return v[v.size() / 2];
    }
    // Whether posed image `l[i]` is away from where its neighbours along `l` put it.
    bool strays(const std::vector<uint32_t>& l, size_t i,
                const std::unordered_map<uint32_t, const PosedImage*>& at) const {
        const Placed& me = placed_[l[i]];
        std::vector<uint32_t> by;
        for (int way : {-1, 1})
            for (size_t k = i, n = 0; n < 6; n++) {
                if ((way < 0 && k == 0) || (way > 0 && k + 1 >= l.size())) break;
                k = (size_t)((std::ptrdiff_t)k + way);
                const Placed& p = placed_[l[k]];
                if (!p.weak && (me.metric || p.piece == me.piece)) by.push_back(l[k]);
            }
        if (by.size() < 5) return false;
        // model <- track: the turn the others agree on best, then size and place.
        std::vector<Mat3> turns;
        for (uint32_t b : by) turns.push_back(mul(transpose(at.at(b)->pose.R), placed_[b].pose.R));
        auto apart = [](const Mat3& A, const Mat3& B) { return so3Log(mul(transpose(A), B)).norm() * 180.0 / M_PI; };
        size_t best = 0;
        double least = 1e300;
        for (size_t a = 0; a < turns.size(); a++) {
            double sum = 0;
            for (const Mat3& T : turns) sum += std::min(20.0, apart(turns[a], T));
            if (sum < least) least = sum, best = a;
        }
        const Mat3& Q = turns[best];
        std::vector<double> ratio, depth, off[3];
        std::vector<Vec3> there;
        for (size_t a = 0; a < by.size(); a++) {
            there.push_back(cameraCenter(at.at(by[a])->pose));
            if (placed_[by[a]].depth > 0) depth.push_back(placed_[by[a]].depth);
            for (size_t b = 0; b < a; b++) {
                const double d = (placed_[by[a]].c - placed_[by[b]].c).norm();
                if (d > 1e-9) ratio.push_back((there[a] - there[b]).norm() / d);
            }
        }
        if (ratio.empty() || depth.empty()) return false;
        const double s = middle(ratio);
        for (size_t a = 0; a < by.size(); a++) {
            const Vec3 e = there[a] - mul(Q, placed_[by[a]].c) * s;
            off[0].push_back(e.x), off[1].push_back(e.y), off[2].push_back(e.z);
        }
        const Vec3 t{middle(off[0]), middle(off[1]), middle(off[2])};
        const Pose& pose = at.at(l[i])->pose;
        return (cameraCenter(pose) - mul(Q, me.c) * s - t).norm() > opt_.off_depth * s * middle(depth) ||
               apart(Q, mul(transpose(pose.R), me.pose.R)) > opt_.off_turn_deg;
    }

public:

    // The scale at which the ties from `first` on pull the model neither way:
    // its displacements squared over their products with the ties'. At the
    // ratio of lengths a step 8 degrees off its tie is pulled 1 % shorter.
    static double tieScale(const std::vector<PriorCentre>& ties, size_t first,
                           const std::unordered_map<uint32_t, const PosedImage*>& at, double start) {
        double s = start;
        for (int round = 0; round < 3; round++) {
            double num = 0, den = 0;
            for (size_t k = first; k < ties.size(); k++) {
                const PriorCentre& f = ties[k];
                const Vec3 m = mul(f.A[0], cameraCenter(at.at(f.img[0])->pose)) +
                               mul(f.A[1], cameraCenter(at.at(f.img[1])->pose));
                // Huber at the solver's knee, in sigmas at the scale so far.
                const Vec3 r = m - f.b * s;
                const double e = std::sqrt(r.x * r.x / (f.sigma.x * f.sigma.x) + r.y * r.y / (f.sigma.y * f.sigma.y) +
                                           r.z * r.z / (f.sigma.z * f.sigma.z)) / s;
                const double w = e <= 1.345 ? 1.0 : 1.345 / e;
                for (int a = 0; a < 3; a++) {
                    const double sg = (&f.sigma.x)[a];
                    num += w * (&m.x)[a] * (&m.x)[a] / (sg * sg);
                    den += w * (&m.x)[a] * (&f.b.x)[a] / (sg * sg);
                }
            }
            if (!(den > 0) || !(num > 0)) return start;
            s = num / den;
        }
        return s;
    }

private:
    // Gravity set a firm chunk's up, frame by frame; the model's is what those
    // frames agree on, and each is held to it. A source that already states
    // an up for an image keeps its word there.
    void holdUp(const std::unordered_map<uint32_t, const PosedImage*>& at, PosePriors& out) const {
        std::vector<uint8_t> stated(placed_.size(), 0);
        for (const PriorUp& u : out.ups)
            if (u.i < stated.size()) stated[u.i] = 1;
        const bool base_up = !out.ups.empty();
        Vec3 up{0, 0, 0};
        std::vector<uint32_t> held;
        int votes = 0;
        for (const auto& kv : at) {
            const uint32_t img = kv.first;
            if (!firm(img) || placed_[img].weak) continue;
            up = up + mul(transpose(kv.second->pose.R), mul(placed_[img].pose.R, Vec3{0, 0, 1}));
            votes++;
            if (!stated[img]) held.push_back(img);
        }
        if (votes < 8 || !(up.norm() > 1e-9)) return;
        if (!base_up) out.up_w = up.normalized();
        if (!out.level.ok) out.level = {true, out.up_w, opt_.hold_tilt_deg, true};
        std::sort(held.begin(), held.end());
        for (uint32_t img : held) {
            PriorUp u;
            u.i = img;
            u.u = mul(placed_[img].pose.R, Vec3{0, 0, 1});
            u.sigma = opt_.hold_up_deg * M_PI / 180.0;
            out.ups.push_back(u);
        }
    }

public:

    bool position(uint32_t img, Vec3& p) const override { return base_ && base_->position(img, p); }
    GeoOrigin origin() const override { return base_ ? base_->origin() : GeoOrigin{}; }
    bool positionError(uint32_t img, const Pose& pose, const GpsFrame& f, double& metres) const override {
        return base_ && base_->positionError(img, pose, f, metres);
    }
    // A firm frame's up in its own camera: a registration tilted against it
    // is one onto something that only looks like where it was (holdUp).
    bool declaredUp(uint32_t img, Vec3& u) const override {
        if (base_ && base_->declaredUp(img, u)) return true;
        if (!firm(img) || placed_[img].weak) return false;
        u = mul(placed_[img].pose.R, Vec3{0, 0, 1});
        return true;
    }
    bool gravityUp(uint32_t img, Vec3& u) const override {
        return base_ && base_->gravityUp(img, u);
    }
    void disableLevel() override {
        if (base_) base_->disableLevel();
    }

private:
    PriorSource* base_ = nullptr;
    TrackPriorOptions opt_;
    std::vector<Placed> placed_;
    std::vector<std::vector<uint32_t>> chunks_;
    std::vector<std::vector<uint32_t>> videos_;   // per track file, its images in frame order
    std::vector<uint32_t> rank_, next_;
    int last_steps_ = 0;
};

}  // namespace sfm
