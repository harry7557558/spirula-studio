// The pictures of the last few keyframes, kept so that a map lost to fast
// motion can be found again by what it looked like. Nothing is read from them
// until then: their keypoints, and the points in space those agree on, are
// made when first asked for. docs/notes/slam-pass.md, "Descriptors".
#pragma once

#include <vector>

#include "sfm/slam/FrameKeys.h"
#include "sfm/slam/Klt.h"
#include "sfm/slam/LocalBundle.h"

namespace sfm::slam {

class RecentViews {
public:
    struct Sight {
        int kf = 0, lens = 0;
        Pt px;
    };
    struct Point {
        KnownPoint at;
        Sight a, b;      // the two keyframes it was made from
    };

    void clear();
    bool empty() const { return views_.empty(); }
    int newest() const { return views_.empty() ? -1 : views_.back().kf; }
    // The keyframe just taken. One close by the last but one takes the last's place.
    void keep(int kf, const std::vector<Pyramid>& pyr, const BundleFrame& pose, double depth, bool full_sphere);
    // What the views agree on, `pose(kf)` saying where each now stands.
    template <class PoseOf>
    const std::vector<Point>& points(const TrackRig& rig, const KeySource& keys, double sigma, PoseOf&& pose) {
        if (stale_) {
            for (View& v : views_) v.pose = pose(v.kf);
            build(rig, keys, sigma);
        }
        return points_;
    }

private:
    static constexpr size_t kViews = 6;
    struct View {
        int kf = 0;
        std::vector<std::vector<uint8_t>> grey;
        std::vector<FrameKeys> keys;
        BundleFrame pose;
        double depth = 0;
    };
    void build(const TrackRig& rig, const KeySource& keys, double sigma);
    std::vector<View> views_;
    std::vector<Point> points_;
    bool stale_ = true;
};

}  // namespace sfm::slam
