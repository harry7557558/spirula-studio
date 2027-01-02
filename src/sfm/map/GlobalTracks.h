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

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace sfm {

namespace global_tracks_detail {

inline uint32_t popcount64(uint64_t v) {
#if defined(_MSC_VER) && defined(_M_X64)
    return (uint32_t)__popcnt64(v);
#elif defined(_MSC_VER)
    return (uint32_t)(__popcnt((uint32_t)v) + __popcnt((uint32_t)(v >> 32)));
#else
    return (uint32_t)__builtin_popcountll(v);
#endif
}

inline unsigned ctz64(uint64_t v) {
#if defined(_MSC_VER) && defined(_M_X64)
    unsigned long idx = 0;
    _BitScanForward64(&idx, v);
    return (unsigned)idx;
#elif defined(_MSC_VER)
    unsigned long idx = 0;
    if ((uint32_t)v) {
        _BitScanForward(&idx, (uint32_t)v);
        return (unsigned)idx;
    }
    _BitScanForward(&idx, (uint32_t)(v >> 32));
    return (unsigned)(idx + 32);
#else
    return (unsigned)__builtin_ctzll(v);
#endif
}

}  // namespace global_tracks_detail

struct GlobalTracks {
    std::vector<TrackElement> observations;
    std::vector<size_t> offsets{0};
    size_t conflicting = 0;
    size_t too_short = 0;

    size_t size() const { return offsets.size() - 1; }
};

namespace global_tracks_detail {

inline GlobalTracks buildGlobalTracksBatched(const MatchesDatabase& db,
                                             const std::vector<FeatureSet>& features,
                                             const std::vector<RelativeViewEdge>& edges,
                                             size_t min_views,
                                             const std::vector<uint8_t>* accepted,
                                             size_t max_links_per_batch) {
    if (features.size() != db.images.size() || edges.size() != db.pairs.size() ||
        (accepted && accepted->size() != edges.size()))
        throw std::invalid_argument("global tracks: input counts differ");
    std::vector<size_t> offsets(features.size() + 1, 0);
    for (size_t i = 0; i < features.size(); i++) {
        offsets[i + 1] = offsets[i] + features[i].keypoints.size();
        if (offsets[i + 1] >= std::numeric_limits<uint32_t>::max())
            throw std::length_error("global tracks: too many features");
    }
    const size_t total_features = offsets.back();
    if (total_features == 0) return {};
    const size_t num_words = (total_features + 63) >> 6;
    // 1-bit feature occupancy avoids storing 2 * inliers temporary endpoints.
    std::vector<uint64_t> seen(num_words, 0);
    bool any_inlier = false;
    for (size_t p = 0; p < db.pairs.size(); p++) {
        cancel::check();
        const RelativeViewEdge& edge = edges[p];
        if (edge.status != RelativeViewStatus::Accepted || (accepted && !(*accepted)[p])) continue;
        const TwoViewMatches& pair = db.pairs[p];
        if (pair.image1 >= features.size() || pair.image2 >= features.size() ||
            pair.image1 == pair.image2)
            throw std::invalid_argument("global tracks: invalid accepted pair");
        const size_t o1 = offsets[pair.image1], o2 = offsets[pair.image2];
        const size_t n1 = features[pair.image1].keypoints.size();
        const size_t n2 = features[pair.image2].keypoints.size();
        for (size_t k = 0; k < pair.matches.size(); k++) {
            if (!edge.isInlier(k)) continue;
            const FeatureMatch& m = pair.matches[k];
            if (m.idx1 >= n1 || m.idx2 >= n2)
                throw std::invalid_argument("global tracks: invalid feature index");
            const size_t g1 = o1 + m.idx1, g2 = o2 + m.idx2;
            seen[g1 >> 6] |= uint64_t{1} << (g1 & 63);
            seen[g2 >> 6] |= uint64_t{1} << (g2 & 63);
            any_inlier = true;
        }
    }
    if (!any_inlier) return {};
    std::vector<uint32_t> word_prefix(num_words, 0);
    size_t num_vertices = 0;
    for (size_t w = 0; w < num_words; w++) {
        word_prefix[w] = (uint32_t)num_vertices;
        num_vertices += popcount64(seen[w]);
    }
    const auto index = [&](size_t global) -> uint32_t {
        const size_t w = global >> 6;
        const uint64_t mask = (uint64_t{1} << (global & 63)) - 1;
        return word_prefix[w] + popcount64(seen[w] & mask);
    };
    struct Link { uint32_t a, b, quality; };
    std::vector<uint32_t> parent(num_vertices), support(num_vertices, 0);
    std::vector<uint8_t> rank(num_vertices, 0);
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
        const size_t o1 = offsets[pair.image1], o2 = offsets[pair.image2];
        for (size_t k = 0; k < pair.matches.size(); k++) {
            if (!edge.isInlier(k)) continue;
            const FeatureMatch& m = pair.matches[k];
            uint32_t a = index(o1 + m.idx1);
            uint32_t b = index(o2 + m.idx2);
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
    items.reserve(num_vertices);
    uint32_t vertex = 0;
    for (uint32_t image = 0; image < features.size(); image++) {
        const size_t start = offsets[image], end = offsets[image + 1];
        for (size_t g = start; g < end;) {
            const size_t w = g >> 6;
            const unsigned bit = (unsigned)(g & 63);
            uint64_t word = seen[w] & (~uint64_t{0} << bit);
            const size_t w_end = std::min(end, (w + 1) << 6);
            const unsigned keep_bits = (unsigned)(w_end - (w << 6));
            if (keep_bits < 64) word &= (uint64_t{1} << keep_bits) - 1;
            while (word) {
                const unsigned tz = ctz64(word);
                items.push_back({root(vertex), image, (uint32_t)(((w << 6) + tz) - start), vertex});
                vertex++;
                word &= word - 1;
            }
            g = w_end;
        }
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
        std::vector<uint64_t>().swap(seen);
        std::vector<uint32_t>().swap(word_prefix);
        std::vector<uint32_t>().swap(parent);
        std::vector<uint32_t>().swap(support);
        emit_clean(0, items.size());
        return out;
    }

    // Count links per conflict component first so batches reserve exact storage without doubling.
    const uint32_t num_conflicts = (uint32_t)conflicts.size();
    std::vector<size_t> link_counts(num_conflicts, 0);
    for (size_t p = 0; p < db.pairs.size(); p++) {
        cancel::check();
        const RelativeViewEdge& edge = edges[p];
        if (edge.status != RelativeViewStatus::Accepted || (accepted && !(*accepted)[p])) continue;
        const TwoViewMatches& pair = db.pairs[p];
        const size_t o1 = offsets[pair.image1];
        for (size_t k = 0; k < pair.matches.size(); k++) {
            if (!edge.isInlier(k)) continue;
            const uint32_t cid = parent[index(o1 + pair.matches[k].idx1)];
            if (cid != UINT32_MAX) link_counts[cid]++;
        }
    }

    const size_t batch_cap = std::max<size_t>(1, max_links_per_batch);
    // Reusable per-component scratch with intrusive sorted representative lists.
    struct WeightedLink { uint32_t a, b, quality, weight; };
    std::vector<std::pair<uint32_t, uint32_t>> local_by_vertex;
    std::vector<WeightedLink> local_links;
    std::vector<uint32_t> local_parent, rep_head, rep_next;
    std::vector<uint8_t> local_rank;
    std::vector<Link> links;
    std::vector<size_t> batch_offsets, cursor;

    size_t prev_end = 0;
    for (uint32_t c_begin = 0; c_begin < num_conflicts;) {
        cancel::check();
        uint32_t c_end = c_begin;
        size_t batch_total = 0;
        while (c_end < num_conflicts && (c_end == c_begin || batch_total + link_counts[c_end] <= batch_cap)) {
            batch_total += link_counts[c_end];
            c_end++;
        }
        const uint32_t bn = c_end - c_begin;
        batch_offsets.assign((size_t)bn + 1, 0);
        for (uint32_t b = 0; b < bn; b++) batch_offsets[b + 1] = batch_offsets[b] + link_counts[c_begin + b];
        links.clear();
        links.reserve(batch_total);
        for (size_t p = 0; p < db.pairs.size(); p++) {
            cancel::check();
            const RelativeViewEdge& edge = edges[p];
            if (edge.status != RelativeViewStatus::Accepted || (accepted && !(*accepted)[p])) continue;
            const TwoViewMatches& pair = db.pairs[p];
            const size_t o1 = offsets[pair.image1], o2 = offsets[pair.image2];
            const uint32_t quality = std::max<uint32_t>(1, edge.inliers);
            for (size_t k = 0; k < pair.matches.size(); k++) {
                if (!edge.isInlier(k)) continue;
                const FeatureMatch& m = pair.matches[k];
                const uint32_t a = index(o1 + m.idx1);
                const uint32_t cid = parent[a];
                if (cid < c_begin || cid >= c_end) continue;
                links.push_back({a, index(o2 + m.idx2), quality});
            }
        }
        if (c_end == num_conflicts) {
            std::vector<uint64_t>().swap(seen);
            std::vector<uint32_t>().swap(word_prefix);
        }
        cursor.assign(batch_offsets.begin(), batch_offsets.end() - 1);
        for (uint32_t b = 0; b < bn; b++) {
            const size_t end = batch_offsets[b + 1];
            const uint32_t target = c_begin + b;
            while (cursor[b] < end) {
                Link& cur = links[cursor[b]];
                const uint32_t dest = parent[cur.a];
                if (dest == target) cursor[b]++;
                else std::swap(cur, links[cursor[dest - c_begin]++]);
            }
        }
        if (c_end == num_conflicts) std::vector<uint32_t>().swap(parent);

        for (uint32_t b = 0; b < bn; b++) {
            cancel::check();
            const uint32_t c = c_begin + b;
            const size_t begin = conflicts[c].begin, end = conflicts[c].end;
            emit_clean(prev_end, begin);
            prev_end = end;
            const size_t count = end - begin;
            const size_t link_begin = batch_offsets[b], link_end = batch_offsets[b + 1];
            local_by_vertex.resize(count);
            for (uint32_t i = 0; i < count; i++) local_by_vertex[i] = {items[begin + i].vertex, i};
            std::sort(local_by_vertex.begin(), local_by_vertex.end());
            const auto local = [&](uint32_t v) {
                return std::lower_bound(local_by_vertex.begin(), local_by_vertex.end(),
                                        std::make_pair(v, uint32_t{0}))->second;
            };
            local_links.resize(link_end - link_begin);
            for (size_t i = link_begin; i < link_end; i++) {
                const Link& link = links[i];
                local_links[i - link_begin] = {local(link.a), local(link.b), link.quality,
                                               std::min(support[link.a], support[link.b])};
            }
            std::sort(local_links.begin(), local_links.end(), [](const WeightedLink& x, const WeightedLink& y) {
                if (x.quality != y.quality) return x.quality > y.quality;
                if (x.weight != y.weight) return x.weight > y.weight;
                if (x.a != y.a) return x.a < y.a;
                return x.b < y.b;
            });
            local_parent.resize(count);
            local_rank.assign(count, 0);
            rep_head.resize(count);
            rep_next.assign(count, UINT32_MAX);
            std::iota(local_parent.begin(), local_parent.end(), 0);
            std::iota(rep_head.begin(), rep_head.end(), 0);
            auto local_root = [&](uint32_t v) {
                uint32_t result = v;
                while (local_parent[result] != result) result = local_parent[result];
                while (local_parent[v] != v) {
                    const uint32_t next = local_parent[v];
                    local_parent[v] = result;
                    v = next;
                }
                return result;
            };
            const auto better = [&](uint32_t x, uint32_t y) {
                const Item& ix = items[begin + x];
                const Item& iy = items[begin + y];
                return support[ix.vertex] > support[iy.vertex] ||
                       (support[ix.vertex] == support[iy.vertex] && ix.feature < iy.feature);
            };
            const auto compatible = [&](uint32_t x, uint32_t y) {
                uint32_t i = rep_head[x], j = rep_head[y];
                while (i != UINT32_MAX && j != UINT32_MAX) {
                    const Item& li = items[begin + i], ri = items[begin + j];
                    if (li.image < ri.image) { i = rep_next[i]; continue; }
                    if (ri.image < li.image) { j = rep_next[j]; continue; }
                    const Keypoint& kx = features[li.image].keypoints[li.feature];
                    const Keypoint& ky = features[ri.image].keypoints[ri.feature];
                    const double dx = kx.x - ky.x, dy = kx.y - ky.y;
                    if (dx * dx + dy * dy > 100.0) return false;
                    i = rep_next[i];
                    j = rep_next[j];
                }
                return true;
            };
            const auto merge = [&](uint32_t x, uint32_t y) {
                uint32_t i = rep_head[x], j = rep_head[y];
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
                rep_head[x] = head;
                rep_head[y] = UINT32_MAX;
            };
            bool split = false;
            for (const WeightedLink& link : local_links) {
                uint32_t x = local_root(link.a), y = local_root(link.b);
                if (x == y) continue;
                if (!compatible(x, y)) { split = true; continue; }
                if (local_rank[x] < local_rank[y]) std::swap(x, y);
                merge(x, y);
                local_parent[y] = x;
                if (local_rank[x] == local_rank[y]) local_rank[x]++;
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
        c_begin = c_end;
    }
    emit_clean(prev_end, items.size());
    return out;
}

}  // namespace global_tracks_detail

inline GlobalTracks buildGlobalTracks(const MatchesDatabase& db,
                                      const std::vector<FeatureSet>& features,
                                      const std::vector<RelativeViewEdge>& edges,
                                      size_t min_views = 2,
                                      const std::vector<uint8_t>* accepted = nullptr) {
    // Cap buffered conflict links to ~48 MiB per batch (4M * 12 B).
    return global_tracks_detail::buildGlobalTracksBatched(
        db, features, edges, min_views, accepted, size_t{4} << 20);
}

}  // namespace sfm
