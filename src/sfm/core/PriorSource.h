// What a sensor tells the reconstruction about its images, behind one seam:
// a relative rotation between two images, which images were taken next to
// each other, a position in a metric frame, and the factors a bundle
// adjustment may add for a set of posed images. The mapper and the verifier
// see only this; the video's IMU and GPS implement it (map/SensorPriors.h),
// and a LiDAR or wheel odometry would implement it the same way.
// docs/notes/sensor-priors.md.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "sfm/ba/Priors.h"
#include "sfm/core/Geodetic.h"
#include "sfm/core/Pose.h"

namespace sfm {

// One registered image as a source sees it: its id, its camera group and its
// pose (world -> camera) in the model's own gauge.
// Metres per model unit, and the model direction that is up.
struct MeasuredFrame {
    double scale = 0;
    Vec3 up{0, 0, 1};
    double spread = 0;   // relative, between the stretches that measured it
    int frames = 0;
};

struct PosedImage {
    uint32_t image = 0;
    uint32_t camera = 0;
    Pose pose;
};

// Where image j's camera sits as image i's camera sees it, when a source
// knows both in one frame: `t` in i's camera frame, `sigma` its 1-sigma per
// axis in the same unit. A camera track states it (map/TrackPriors.h).
struct RelativePlace {
    Vec3 t{0, 0, 0};
    double sigma = 0;
    double depth = 0;   // how far what the two cameras look at is; 0 unknown
};

// How far a followed path's poses may be off: each step a random walk of
// `step` of its length, plus `rate` of the path between two places; the
// rest as Mapper::SeedDrift has them. scale_step > 0: its unit wanders.
struct PathDrift {
    double step = 0.03, rate = 0.004;
    double up_step = 0, up_rate = 0, turn_deg = 0, step_rot = 0;
    double scale_step = 0;
};

// A stretch of a path a source followed without losing it for long: its
// images in order, each posed in the stretch's own frame, a similarity from
// any model's. `map` changes where it went on by a guess (free in scale).
struct FollowedStretch {
    std::vector<std::pair<uint32_t, Pose>> poses;   // world -> camera
    std::vector<int> map;   // per pose: which of the stretch's maps posed it
    int path = -1;          // the video it is a stretch of
    bool firm = false;      // in metres, upright, and held through every solve
    double depth = 0;       // how far what it looks at usually is, in its unit
    PathDrift drift;
};

class PriorSource {
public:
    virtual ~PriorSource() = default;
    // The stretches of path the source followed, in the order it walked them.
    virtual std::vector<FollowedStretch> stretches() const { return {}; }
    // Whether the source has anything at all to say about an image.
    virtual bool has(uint32_t img) const = 0;
    // R_j <- R_i between two images' camera frames (world -> camera
    // rotations: R_j ~ R_ji R_i), with its 1-sigma in radians.
    virtual bool relativeRotation(uint32_t i, uint32_t j, Mat3& R_ji, double& sigma) const = 0;
    // The same for judging a pair's own geometry by. `fit` false: a camera
    // followed by its pictures alone turns truly enough to refuse a pair that
    // faces elsewhere (the far side of a symmetric subject), not to fit one.
    virtual bool pairRotation(uint32_t i, uint32_t j, Mat3& R_ji, double& sigma, bool& fit) const {
        fit = true;
        return relativeRotation(i, j, R_ji, sigma);
    }
    // Images the source relates to `img` directly, nearest first.
    virtual std::vector<uint32_t> neighbours(uint32_t img) const = 0;
    virtual bool relativePlace(uint32_t i, uint32_t j, RelativePlace& out) const {
        (void)i;
        (void)j;
        (void)out;
        return false;
    }
    // The next image along a path the source followed without a break, or
    // ~0u: where no pair says how two stretches lie, the path does.
    virtual uint32_t nextOnPath(uint32_t img) const {
        (void)img;
        return ~0u;
    }
    // The images that stand away from the path they were followed along, as
    // those around them have it, and the ones beside each: any of them may be
    // what is wrong, the path included. For the pictures to settle.
    virtual std::vector<uint32_t> offPath(const std::vector<PosedImage>& imgs) const {
        (void)imgs;
        return {};
    }
    // An image whose pose the source's factors hold by themselves, so a model
    // need not see a point through it to keep it.
    virtual bool holds(uint32_t img) const {
        (void)img;
        return false;
    }
    // The metres and the up a source measured itself for these posed images,
    // rather than fits from them: a camera track's. False where it has none.
    virtual bool measuredFrame(const std::vector<PosedImage>& imgs, MeasuredFrame& out) const {
        (void)imgs;
        (void)out;
        return false;
    }
    // Everything the source can state about these images, in their own
    // gauge: the source fits whatever it needs for that (an up axis, a scale,
    // a metric frame) from the poses it is handed. Image ids as given.
    virtual PosePriors factors(const std::vector<PosedImage>& imgs) = 0;
    // A position in the source's metric frame (GPS in east-north-up), for
    // pairing images by where they were taken.
    virtual bool position(uint32_t img, Vec3& p) const {
        (void)img;
        (void)p;
        return false;
    }
    // Where position()'s east-north-up frame is centred; !ok without one.
    virtual GeoOrigin origin() const { return {}; }
    // Metres between a pose's centre and the image's position through a frame
    // a factors() call returned for THIS model: a source serves several
    // models, so it cannot hold the frame itself. False without either.
    virtual bool positionError(uint32_t img, const Pose& pose, const GpsFrame& f,
                               double& metres) const {
        Vec3 p;
        if (!f.ok || !position(img, p)) return false;
        Vec3 r = mul(f.A, cameraCenter(pose)) + f.t - p;
        if (f.flat) r.z = 0;
        metres = r.norm();
        return true;
    }
    // The up the image states in its own camera frame (a horizon-levelled
    // equirect: camera -Y), whatever the model's gauge.
    virtual bool declaredUp(uint32_t img, Vec3& u) const {
        (void)img;
        (void)u;
        return false;
    }
    // Coarser per-frame IMU up (camera frame) for robust consumers such as
    // rotation averaging; never read by Mapper::levelCheck.
    virtual bool gravityUp(uint32_t img, Vec3& u) const {
        (void)img;
        (void)u;
        return false;
    }
    // The mapper found the level declaration wrong for this capture: state no
    // up factors and no level frame from here on.
    virtual void disableLevel() {}
};

// A source over a database seen through a renumbering (map/Atoms.h): local
// ids in, local ids out, the wrapped source only ever sees global ones.
class RemappedPriorSource : public PriorSource {
public:
    RemappedPriorSource(PriorSource& inner, std::vector<uint32_t> to_global)
        : inner_(inner), to_global_(std::move(to_global)) {
        for (uint32_t i = 0; i < to_global_.size(); i++) to_local_.emplace(to_global_[i], i);
    }
    bool has(uint32_t img) const override {
        return img < to_global_.size() && inner_.has(to_global_[img]);
    }
    bool relativeRotation(uint32_t i, uint32_t j, Mat3& R, double& sigma) const override {
        if (i >= to_global_.size() || j >= to_global_.size()) return false;
        return inner_.relativeRotation(to_global_[i], to_global_[j], R, sigma);
    }
    bool pairRotation(uint32_t i, uint32_t j, Mat3& R, double& sigma, bool& fit) const override {
        if (i >= to_global_.size() || j >= to_global_.size()) return false;
        return inner_.pairRotation(to_global_[i], to_global_[j], R, sigma, fit);
    }
    std::vector<uint32_t> neighbours(uint32_t img) const override {
        std::vector<uint32_t> out;
        if (img >= to_global_.size()) return out;
        for (uint32_t g : inner_.neighbours(to_global_[img])) {
            auto it = to_local_.find(g);
            if (it != to_local_.end()) out.push_back(it->second);
        }
        return out;
    }
    bool relativePlace(uint32_t i, uint32_t j, RelativePlace& out) const override {
        if (i >= to_global_.size() || j >= to_global_.size()) return false;
        return inner_.relativePlace(to_global_[i], to_global_[j], out);
    }
    bool holds(uint32_t img) const override {
        return img < to_global_.size() && inner_.holds(to_global_[img]);
    }
    std::vector<uint32_t> offPath(const std::vector<PosedImage>& imgs) const override {
        std::vector<PosedImage> there = imgs;
        for (PosedImage& p : there) p.image = to_global_.at(p.image);
        std::vector<uint32_t> out;
        for (uint32_t g : inner_.offPath(there)) {
            auto it = to_local_.find(g);
            if (it != to_local_.end()) out.push_back(it->second);
        }
        return out;
    }
    uint32_t nextOnPath(uint32_t img) const override {
        if (img >= to_global_.size()) return ~0u;
        // The next the renumbering holds: a path goes on past what it left out.
        for (uint32_t g = inner_.nextOnPath(to_global_[img]); g != ~0u; g = inner_.nextOnPath(g)) {
            auto it = to_local_.find(g);
            if (it != to_local_.end()) return it->second;
        }
        return ~0u;
    }
    // A stretch is the renumbering's only whole: part of one is loose images.
    std::vector<FollowedStretch> stretches() const override {
        std::vector<FollowedStretch> out;
        for (FollowedStretch& s : inner_.stretches()) {
            bool whole = !s.poses.empty();
            for (auto& p : s.poses) {
                auto it = to_local_.find(p.first);
                whole = whole && it != to_local_.end();
                if (whole) p.first = it->second;
            }
            if (whole) out.push_back(std::move(s));
        }
        return out;
    }
    bool measuredFrame(const std::vector<PosedImage>& imgs, MeasuredFrame& out) const override {
        std::vector<PosedImage> g = imgs;
        for (PosedImage& p : g) p.image = p.image < to_global_.size() ? to_global_[p.image] : ~0u;
        return inner_.measuredFrame(g, out);
    }
    PosePriors factors(const std::vector<PosedImage>& imgs) override {
        std::vector<PosedImage> g = imgs;
        for (PosedImage& p : g) p.image = p.image < to_global_.size() ? to_global_[p.image] : ~0u;
        PosePriors pr = inner_.factors(g);
        auto local = [&](uint32_t& id) {
            auto it = to_local_.find(id);
            if (it == to_local_.end()) return false;
            id = it->second;
            return true;
        };
        PosePriors out;
        out.up_w = pr.up_w;
        out.huber = pr.huber;
        out.gps = pr.gps;
        out.level = pr.level;
        for (PriorRotation r : pr.rotations)
            if (local(r.i) && local(r.j)) out.rotations.push_back(r);
        for (PriorUp u : pr.ups)
            if (local(u.i)) out.ups.push_back(u);
        for (PriorCentre c : pr.centres) {
            bool ok = true;
            for (int k = 0; k < c.n; k++) ok = ok && local(c.img[k]);
            if (ok) out.centres.push_back(c);
        }
        return out;
    }
    bool position(uint32_t img, Vec3& p) const override {
        return img < to_global_.size() && inner_.position(to_global_[img], p);
    }
    GeoOrigin origin() const override { return inner_.origin(); }
    bool positionError(uint32_t img, const Pose& pose, const GpsFrame& f,
                       double& metres) const override {
        return img < to_global_.size() && inner_.positionError(to_global_[img], pose, f, metres);
    }
    bool declaredUp(uint32_t img, Vec3& u) const override {
        return img < to_global_.size() && inner_.declaredUp(to_global_[img], u);
    }
    bool gravityUp(uint32_t img, Vec3& u) const override {
        return img < to_global_.size() && inner_.gravityUp(to_global_[img], u);
    }
    void disableLevel() override { inner_.disableLevel(); }

private:
    PriorSource& inner_;
    std::vector<uint32_t> to_global_;
    std::unordered_map<uint32_t, uint32_t> to_local_;
};

}  // namespace sfm
