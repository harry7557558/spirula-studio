#pragma once
// Which points of a finished model lie on something that stays put. A person
// yields points too while they hold still, but not over a long stretch of the
// sequence; a wall, a statue or a painted figure does.

#include "sfm/core/Model.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sfm {

// Seen in this many images ...
inline constexpr size_t kStaticMinTrack = 4;
// ... that lie this many places apart in one sequence. Measured on two indoor
// scans with a crew (855 figures): at 8 places 5 people pass, at 12 none.
inline constexpr int kStaticMinSpan = 20;

// "cam0/clip_000123.jpg" -> {"cam0/clip_", 123}; without a number, {name, 0}.
inline std::pair<std::string, uint64_t> sequence_place(const std::string& name) {
    const size_t slash = name.find_last_of("/\\");
    const size_t dot = name.find_last_of('.');
    const bool has_ext = dot != std::string::npos && (slash == std::string::npos || dot > slash);
    const size_t end = has_ext ? dot : name.size();
    size_t begin = end;
    while (begin > 0 && end - begin < 18 && std::isdigit((unsigned char)name[begin - 1])) --begin;
    if (begin == end) return {name.substr(0, end), 0};
    return {name.substr(0, begin), std::stoull(name.substr(begin, end - begin))};
}

// Per image name its static points, as x / width and y / height of its camera.
inline std::map<std::string, std::vector<Vec2>> static_points(const Reconstruction& model) {
    // Each image's place among the registered ones of its own sequence.
    std::map<std::string, std::vector<std::pair<uint64_t, uint32_t>>> sequences;
    for (const auto& [id, image] : model.images) {
        const auto place = sequence_place(image.name);
        sequences[place.first].push_back({place.second, id});
    }
    std::unordered_map<uint32_t, std::pair<int, int>> place_of;   // sequence, rank
    int sequence = 0;
    for (auto& entry : sequences) {
        auto& members = entry.second;
        std::sort(members.begin(), members.end());
        for (size_t rank = 0; rank < members.size(); ++rank)
            place_of[members[rank].second] = {sequence, (int)rank};
        ++sequence;
    }

    std::unordered_set<uint64_t> fixed;
    for (const auto& [id, point] : model.points3D) {
        std::map<int, std::pair<int, int>> range;   // sequence -> first, last rank
        std::unordered_set<uint32_t> seen;
        for (const TrackElement& e : point.track) {
            const auto it = place_of.find(e.image_id);
            if (it == place_of.end() || !seen.insert(e.image_id).second) continue;
            auto& r = range.emplace(it->second.first, std::make_pair(INT_MAX, INT_MIN)).first->second;
            r.first = std::min(r.first, it->second.second);
            r.second = std::max(r.second, it->second.second);
        }
        if (seen.size() < kStaticMinTrack) continue;
        for (const auto& [sequence_id, r] : range) {
            if (r.second - r.first < kStaticMinSpan) continue;
            fixed.insert(id);
            break;
        }
    }

    std::map<std::string, std::vector<Vec2>> out;
    for (const auto& [id, image] : model.images) {
        auto& points = out[image.name];
        const auto camera = model.cameras.find(image.camera_id);
        if (camera == model.cameras.end() || camera->second.width <= 0 || camera->second.height <= 0)
            continue;
        for (size_t k = 0; k < image.points2D.size(); ++k)
            if (fixed.count(image.point3D_ids[k]))
                points.push_back({image.points2D[k].x / camera->second.width,
                                  image.points2D[k].y / camera->second.height});
    }
    return out;
}

}  // namespace sfm
