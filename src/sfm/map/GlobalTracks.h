// Tracks from the inliers of accepted relative-view edges.
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>
#include <vector>

#include "sfm/core/Model.h"
#include "sfm/map/RelativeViewGraph.h"

namespace sfm {

struct GlobalTracks {
    std::vector<TrackElement> observations;
    std::vector<size_t> offsets{0};
    size_t conflicting = 0;
    size_t too_short = 0;

    size_t size() const { return offsets.size() - 1; }
};

inline GlobalTracks buildGlobalTracks(const MatchesDatabase& db,
                                      const std::vector<FeatureSet>& features,
                                      const std::vector<RelativeViewEdge>& edges,
                                      size_t min_views = 2,
                                      const std::vector<uint8_t>* accepted = nullptr) {
    if (features.size() != db.images.size() || edges.size() != db.pairs.size() ||
        (accepted && accepted->size() != edges.size()))
        throw std::invalid_argument("global tracks: input counts differ");
    std::vector<size_t> offsets(features.size() + 1, 0);
    for (size_t i = 0; i < features.size(); i++) {
        offsets[i + 1] = offsets[i] + features[i].keypoints.size();
        if (offsets[i + 1] >= std::numeric_limits<uint32_t>::max())
            throw std::length_error("global tracks: too many features");
    }
    std::vector<uint32_t> vertices;
    for (size_t p = 0; p < db.pairs.size(); p++) {
        cancel::check();
        const RelativeViewEdge& edge = edges[p];
        if (edge.status != RelativeViewStatus::Accepted || (accepted && !(*accepted)[p])) continue;
        const TwoViewMatches& pair = db.pairs[p];
        if (pair.image1 >= features.size() || pair.image2 >= features.size() ||
            pair.image1 == pair.image2)
            throw std::invalid_argument("global tracks: invalid accepted pair");
        for (size_t k = 0; k < pair.matches.size(); k++) {
            if (!edge.isInlier(k)) continue;
            const FeatureMatch& m = pair.matches[k];
            if (m.idx1 >= features[pair.image1].keypoints.size() ||
                m.idx2 >= features[pair.image2].keypoints.size())
                throw std::invalid_argument("global tracks: invalid feature index");
            vertices.push_back((uint32_t)(offsets[pair.image1] + m.idx1));
            vertices.push_back((uint32_t)(offsets[pair.image2] + m.idx2));
        }
    }
    if (vertices.empty()) return {};
    std::sort(vertices.begin(), vertices.end());
    vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
    auto index = [&](uint32_t vertex) {
        return (uint32_t)(std::lower_bound(vertices.begin(), vertices.end(), vertex) - vertices.begin());
    };
    struct Link { uint32_t a, b, quality; };
    std::vector<uint32_t> parent(vertices.size()), support(vertices.size(), 0);
    std::vector<uint8_t> rank(vertices.size(), 0);
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&](uint32_t v) {
        uint32_t r = v;
        while (parent[r] != r) r = parent[r];
        while (parent[v] != v) {
            const uint32_t next = parent[v];
            parent[v] = r;
            v = next;
        }
        return r;
    };
    for (size_t p = 0; p < db.pairs.size(); p++) {
        cancel::check();
        const RelativeViewEdge& edge = edges[p];
        if (edge.status != RelativeViewStatus::Accepted || (accepted && !(*accepted)[p])) continue;
        const TwoViewMatches& pair = db.pairs[p];
        for (size_t k = 0; k < pair.matches.size(); k++) {
            if (!edge.isInlier(k)) continue;
            const FeatureMatch& m = pair.matches[k];
            uint32_t a = index((uint32_t)(offsets[pair.image1] + m.idx1));
            uint32_t b = index((uint32_t)(offsets[pair.image2] + m.idx2));
            support[a]++;
            support[b]++;
            a = root(a);
            b = root(b);
            if (a == b) continue;
            if (rank[a] < rank[b]) std::swap(a, b);
            parent[b] = a;
            if (rank[a] == rank[b]) rank[a]++;
        }
    }
    std::vector<uint8_t>().swap(rank);
    struct Item { uint32_t root, image, feature, vertex; };
    std::vector<Item> items;
    items.reserve(vertices.size());
    for (uint32_t vertex = 0; vertex < vertices.size(); vertex++) {
        const size_t global = vertices[vertex];
        const uint32_t image = (uint32_t)(std::upper_bound(offsets.begin(), offsets.end(), global) -
                                          offsets.begin() - 1);
        items.push_back({root(vertex), image, (uint32_t)(global - offsets[image]), vertex});
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.root != b.root) return a.root < b.root;
        if (a.image != b.image) return a.image < b.image;
        return a.feature < b.feature;
    });

    // `parent` becomes the compact conflict ID; tracks keep component order, which seeds positioning.
    const size_t min_len = std::max<size_t>(2, min_views);
    struct ConflictComp { size_t begin, end; };
    std::vector<ConflictComp> conflicts;
    GlobalTracks out;
    for (size_t begin = 0; begin < items.size();) {
        size_t end = begin + 1;
        bool has_dup = false;
        while (end < items.size() && items[end].root == items[begin].root) {
            has_dup = has_dup || items[end].image == items[end - 1].image;
            end++;
        }
        if (!has_dup) {
            for (size_t i = begin; i < end; i++) parent[items[i].vertex] = UINT32_MAX;
        } else {
            const uint32_t cid = (uint32_t)conflicts.size();
            conflicts.push_back({begin, end});
            for (size_t i = begin; i < end; i++) parent[items[i].vertex] = cid;
        }
        begin = end;
    }
    const auto emit_clean = [&](size_t begin, size_t stop) {
        while (begin < stop) {
            size_t end = begin + 1;
            while (end < stop && items[end].root == items[begin].root) end++;
            if (end - begin < min_len) {
                out.too_short++;
            } else {
                for (size_t i = begin; i < end; i++)
                    out.observations.push_back({items[i].image, items[i].feature});
                out.offsets.push_back(out.observations.size());
            }
            begin = end;
        }
    };
    if (conflicts.empty()) {
        emit_clean(0, items.size());
        return out;
    }

    // Collect links only for conflicting components, then bucket in-place via CSR.
    const uint32_t num_conflicts = (uint32_t)conflicts.size();
    std::vector<Link> links;
    std::vector<size_t> link_offsets(num_conflicts + 1, 0);
    for (size_t p = 0; p < db.pairs.size(); p++) {
        cancel::check();
        const RelativeViewEdge& edge = edges[p];
        if (edge.status != RelativeViewStatus::Accepted || (accepted && !(*accepted)[p])) continue;
        const TwoViewMatches& pair = db.pairs[p];
        const uint32_t quality = std::max<uint32_t>(1, edge.inliers);
        for (size_t k = 0; k < pair.matches.size(); k++) {
            if (!edge.isInlier(k)) continue;
            const FeatureMatch& m = pair.matches[k];
            const uint32_t a = index((uint32_t)(offsets[pair.image1] + m.idx1));
            const uint32_t cid = parent[a];
            if (cid == UINT32_MAX) continue;
            const uint32_t b = index((uint32_t)(offsets[pair.image2] + m.idx2));
            links.push_back({a, b, quality});
            link_offsets[cid + 1]++;
        }
    }
    std::vector<uint32_t>().swap(vertices);
    std::partial_sum(link_offsets.begin(), link_offsets.end(), link_offsets.begin());
    std::vector<size_t> cursor(link_offsets.begin(), link_offsets.end() - 1);
    for (uint32_t c = 0; c < num_conflicts; c++) {
        const size_t end = link_offsets[c + 1];
        while (cursor[c] < end) {
            Link& cur = links[cursor[c]];
            const uint32_t dest = parent[cur.a];
            if (dest == c) cursor[c]++;
            else std::swap(cur, links[cursor[dest]++]);
        }
    }
    std::vector<size_t>().swap(cursor);
    std::vector<uint32_t>().swap(parent);

    // Reusable per-component scratch with intrusive sorted representative lists.
    struct WeightedLink { uint32_t a, b, quality, weight; };
    std::vector<std::pair<uint32_t, uint32_t>> local_by_vertex;
    std::vector<WeightedLink> local_links;
    std::vector<uint32_t> local_parent, rep_head, rep_next;
    std::vector<uint8_t> local_rank;
    for (uint32_t c = 0; c < num_conflicts; c++) {
        cancel::check();
        const size_t begin = conflicts[c].begin, end = conflicts[c].end;
        emit_clean(c ? conflicts[c - 1].end : 0, begin);
        const size_t count = end - begin;
        const size_t link_begin = link_offsets[c], link_end = link_offsets[c + 1];
        local_by_vertex.resize(count);
        for (uint32_t i = 0; i < count; i++) local_by_vertex[i] = {items[begin + i].vertex, i};
        std::sort(local_by_vertex.begin(), local_by_vertex.end());
        const auto local = [&](uint32_t vertex) {
            return std::lower_bound(local_by_vertex.begin(), local_by_vertex.end(),
                                    std::make_pair(vertex, uint32_t{0}))->second;
        };
        local_links.resize(link_end - link_begin);
        for (size_t i = link_begin; i < link_end; i++) {
            const Link& link = links[i];
            local_links[i - link_begin] = {local(link.a), local(link.b), link.quality,
                                           std::min(support[link.a], support[link.b])};
        }
        std::sort(local_links.begin(), local_links.end(), [](const WeightedLink& a, const WeightedLink& b) {
            if (a.quality != b.quality) return a.quality > b.quality;
            if (a.weight != b.weight) return a.weight > b.weight;
            if (a.a != b.a) return a.a < b.a;
            return a.b < b.b;
        });
        local_parent.resize(count);
        local_rank.assign(count, 0);
        rep_head.resize(count);
        rep_next.assign(count, UINT32_MAX);
        std::iota(local_parent.begin(), local_parent.end(), 0);
        std::iota(rep_head.begin(), rep_head.end(), 0);
        auto local_root = [&](uint32_t vertex) {
            uint32_t result = vertex;
            while (local_parent[result] != result) result = local_parent[result];
            while (local_parent[vertex] != vertex) {
                const uint32_t next = local_parent[vertex];
                local_parent[vertex] = result;
                vertex = next;
            }
            return result;
        };
        const auto better = [&](uint32_t a, uint32_t b) {
            const Item& ia = items[begin + a];
            const Item& ib = items[begin + b];
            return support[ia.vertex] > support[ib.vertex] ||
                   (support[ia.vertex] == support[ib.vertex] && ia.feature < ib.feature);
        };
        const auto compatible = [&](uint32_t a, uint32_t b) {
            uint32_t i = rep_head[a], j = rep_head[b];
            while (i != UINT32_MAX && j != UINT32_MAX) {
                const Item& li = items[begin + i], ri = items[begin + j];
                if (li.image < ri.image) { i = rep_next[i]; continue; }
                if (ri.image < li.image) { j = rep_next[j]; continue; }
                const Keypoint& x = features[li.image].keypoints[li.feature];
                const Keypoint& y = features[ri.image].keypoints[ri.feature];
                const double dx = x.x - y.x, dy = x.y - y.y;
                if (dx * dx + dy * dy > 100.0) return false;
                i = rep_next[i];
                j = rep_next[j];
            }
            return true;
        };
        const auto merge = [&](uint32_t a, uint32_t b) {
            uint32_t i = rep_head[a], j = rep_head[b];
            uint32_t head = UINT32_MAX, tail = UINT32_MAX;
            auto append = [&](uint32_t node) {
                if (head == UINT32_MAX) head = node;
                else rep_next[tail] = node;
                tail = node;
            };
            while (i != UINT32_MAX || j != UINT32_MAX) {
                if (j == UINT32_MAX ||
                    (i != UINT32_MAX && items[begin + i].image < items[begin + j].image)) {
                    const uint32_t ni = rep_next[i];
                    append(i);
                    i = ni;
                } else if (i == UINT32_MAX || items[begin + j].image < items[begin + i].image) {
                    const uint32_t nj = rep_next[j];
                    append(j);
                    j = nj;
                } else {
                    const uint32_t ni = rep_next[i], nj = rep_next[j];
                    append(better(i, j) ? i : j);
                    i = ni;
                    j = nj;
                }
            }
            if (tail != UINT32_MAX) rep_next[tail] = UINT32_MAX;
            rep_head[a] = head;
            rep_head[b] = UINT32_MAX;
        };
        bool split = false;
        for (const WeightedLink& link : local_links) {
            uint32_t a = local_root(link.a), b = local_root(link.b);
            if (a == b) continue;
            if (!compatible(a, b)) { split = true; continue; }
            if (local_rank[a] < local_rank[b]) std::swap(a, b);
            merge(a, b);
            local_parent[b] = a;
            if (local_rank[a] == local_rank[b]) local_rank[a]++;
        }
        if (split) out.conflicting++;
        for (uint32_t i = 0; i < count; i++) {
            if (local_root(i) != i) continue;
            size_t len = 0;
            for (uint32_t u = rep_head[i]; u != UINT32_MAX; u = rep_next[u]) len++;
            if (len < min_len) {
                out.too_short++;
                continue;
            }
            for (uint32_t u = rep_head[i]; u != UINT32_MAX; u = rep_next[u]) {
                const Item& item = items[begin + u];
                out.observations.push_back({item.image, item.feature});
            }
            out.offsets.push_back(out.observations.size());
        }
    }
    emit_clean(conflicts.back().end, items.size());
    return out;
}

}  // namespace sfm
