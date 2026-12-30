// Where a solved camera path leaps: consecutive pictures of one lens much
// farther apart than the rest of the walk, the sign of a stretch placed on a
// look-alike. Silence proves nothing: a place folded without a leap passes.
#pragma once

#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "sfm/core/Rig.h"
#include "sfm/core/Sequence.h"
#include "sfm/map/Merge.h"
#include "sfm/map/SensorGauge.h"

namespace sfm {

struct PathJump {
    uint32_t from = 0, to = 0;  // image ids
    double steps = 0;           // length over the walk's 90th-percentile step
};

// Over 29 reconstructions of 360-camera walks no step fell between 6.2 and
// 10.9 of these, and stretches known to be misplaced mostly leapt about 30.
constexpr double kPathJumpSteps = 10.0;
constexpr size_t kPathJumpMinSteps = 20;

// The walks are the sequences, and a rig's frames in name order where no
// sequence covers them; other photos have no known order and are not judged.
inline std::vector<PathJump> findPathJumps(const Reconstruction& rec, const SequenceTable& seqs,
                                           const RigTable& rigs) {
    using Walk = std::map<int, std::vector<std::pair<int, uint32_t>>>;  // member -> (position, image)
    std::vector<Walk> walks(seqs.length.size());
    auto placed = [&](uint32_t img) {
        const auto it = rec.images.find(img);
        return it != rec.images.end() && it->second.registered;
    };
    for (uint32_t i = 0; i < seqs.seq.size(); i++)
        if (seqs.has(i) && placed(i)) walks[(size_t)seqs.seq[i]][seqs.member[i]].emplace_back(seqs.pos[i], i);
    for (const RigSpec& r : rigs.rigs) {
        std::vector<std::tuple<std::string, int, std::string, size_t>> order;
        for (size_t f = 0; f < r.frames.size(); f++) {
            const std::string& key = r.frame_keys[f];
            order.emplace_back(sensor_detail::dirOf(key), sensor_detail::stemIndex(key), key, f);
        }
        std::sort(order.begin(), order.end());
        for (size_t k = 0; k < order.size(); k++) {
            if (k == 0 || std::get<0>(order[k]) != std::get<0>(order[k - 1])) walks.emplace_back();
            const std::vector<uint32_t>& frame = r.frames[std::get<3>(order[k])];
            for (size_t m = 0; m < frame.size(); m++)
                if (frame[m] != kNoImage && !seqs.has(frame[m]) && placed(frame[m]))
                    walks.back()[(int)m].emplace_back((int)k, frame[m]);
        }
    }
    std::vector<PathJump> out;
    for (Walk& w : walks) {
        std::map<int, std::pair<int, PathJump>> found;  // from position -> (to position, jump)
        for (auto& kv : w) {
            std::vector<std::pair<int, uint32_t>>& lens = kv.second;
            if (lens.size() <= kPathJumpMinSteps) continue;
            std::sort(lens.begin(), lens.end());
            std::vector<double> step;
            for (size_t k = 1; k < lens.size(); k++) {
                const Vec3 d = cameraCenter(rec.images.at(lens[k].second).pose) -
                               cameraCenter(rec.images.at(lens[k - 1].second).pose);
                step.push_back(d.norm() / std::max(1, lens[k].first - lens[k - 1].first));
            }
            std::vector<double> sorted = step;
            const size_t at = sorted.size() * 9 / 10;
            std::nth_element(sorted.begin(), sorted.begin() + (std::ptrdiff_t)at, sorted.end());
            const double usual = sorted[at];
            for (size_t k = 0; usual > 0 && k < step.size(); k++) {
                if (!(step[k] > kPathJumpSteps * usual)) continue;
                const int from = lens[k].first, to = lens[k + 1].first;
                // The other lens leaping with it is the same jump.
                if (std::none_of(found.begin(), found.end(), [&](const auto& f) {
                        return from < f.second.first && f.first < to;
                    }))
                    found[from] = {to, {lens[k].second, lens[k + 1].second, step[k] / usual}};
            }
        }
        for (const auto& f : found) out.push_back(f.second.second);
    }
    return out;
}

}  // namespace sfm
