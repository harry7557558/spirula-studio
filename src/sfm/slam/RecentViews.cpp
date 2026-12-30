// RecentViews.cpp -- see RecentViews.h.

#include "sfm/slam/RecentViews.h"

#include <map>
#include <utility>

#include "sfm/core/Pose.h"

namespace sfm::slam {

void RecentViews::clear() {
    views_.clear();
    points_.clear();
    stale_ = true;
}

void RecentViews::keep(int kf, const std::vector<Pyramid>& pyr, const BundleFrame& pose, double depth,
                       bool full_sphere) {
    if (views_.size() >= 2) {
        const View& was = views_[views_.size() - 2];
        const double turn = full_sphere ? 0 : so3Log(mul(pose.R, transpose(was.pose.R))).norm();
        if ((pose.c - was.pose.c).norm() < 0.06 * depth && turn < 0.12) views_.pop_back();
    }
    if (views_.size() >= kViews) views_.erase(views_.begin());
    View v;
    v.kf = kf;
    v.pose = pose;
    v.depth = depth;
    for (const Pyramid& p : pyr) v.grey.push_back(p.level[0]);
    views_.push_back(std::move(v));
    stale_ = true;
}

void RecentViews::build(const TrackRig& rig, const KeySource& keys, double sigma) {
    points_.clear();
    stale_ = false;
    for (View& v : views_) {
        if (!v.keys.empty()) continue;
        v.keys.resize(rig.lens.size());
        for (size_t l = 0; l < rig.lens.size(); l++)
            if (!keys(v.grey[l].data(), rig.lens[l], v.keys[l])) return;
    }
    KeyMatchOptions mo;
    mo.sigma = sigma;
    auto view = [&](const View& v) { return KeyView{&v.keys, v.pose.R, v.pose.c, v.depth}; };
    // Each view's keypoints put in space by an older one, the widest apart kept;
    // one the next view has too is left to that.
    std::map<std::pair<int, int>, uint8_t> had;
    for (size_t i = views_.size(); i-- > 1;) {
        const View& a = views_[i];
        std::map<std::pair<int, int>, std::pair<Landmark, size_t>> best;
        std::map<std::pair<int, int>, uint8_t> older;
        for (size_t j = 0; j < i; j++)
            for (const Landmark& m : matchViews(rig, view(a), view(views_[j]), mo)) {
                if (j + 1 == i) older[{m.lens2, m.key2}] = 1;
                auto it = best.find({m.lens, m.key});
                if (it == best.end()) best.emplace(std::make_pair(m.lens, m.key), std::make_pair(m, j));
                else if (m.parallax > it->second.first.parallax) it->second = {m, j};
            }
        for (const auto& kv : best) {
            if (had.count(kv.first)) continue;
            const Landmark& m = kv.second.first;
            const View& b = views_[kv.second.second];
            Point p;
            p.at.X = m.X;
            p.at.key = a.keys[(size_t)m.lens].key(m.key);
            const Vec3 off = a.pose.c - m.X;
            p.at.range = off.norm();
            p.at.from = off.normalized();
            p.a = {a.kf, m.lens, a.keys[(size_t)m.lens].at[(size_t)m.key]};
            p.b = {b.kf, m.lens2, b.keys[(size_t)m.lens2].at[(size_t)m.key2]};
            points_.push_back(p);
        }
        had.swap(older);
    }
}

}  // namespace sfm::slam
