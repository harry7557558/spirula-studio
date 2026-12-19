// Nearest neighbours among points that keep arriving: static kd-trees over
// consecutive runs of one growing array, merged as they fill (the logarithmic
// method), so an insert costs O(log^2 n) amortised and a query visits O(log n)
// trees. No cell size to choose, so a 2 m room and a 300 m street cost alike.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace sfm::lidar {

// The k nearest so far, ascending.
struct Nearest {
    static constexpr int kMax = 16;
    int k = 1, count = 0;
    float d2[kMax];
    uint32_t id[kMax];
    float bound;   // squared: nothing further is wanted

    Nearest(int k_, float max_d2) : k(std::min(k_, (int)kMax)), bound(max_d2) {}
    void offer(float dist2, uint32_t i) {
        int at = count < k ? count++ : k - 1;
        while (at > 0 && d2[at - 1] > dist2) {
            d2[at] = d2[at - 1];
            id[at] = id[at - 1];
            at--;
        }
        d2[at] = dist2;
        id[at] = i;
        if (count == k) bound = d2[k - 1];
    }
};

class KdTree {
public:
    static constexpr uint32_t kLeaf = 12;

    // Over points `first .. first + count` of `xyz` ([n, 3]); copies them.
    void build(const float* xyz, uint32_t first, uint32_t count) {
        first_ = first;
        pts_.resize(count);
        for (uint32_t i = 0; i < count; i++) {
            std::memcpy(pts_[i].x, xyz + 3 * (size_t)(first + i), 12);
            pts_[i].id = first + i;
        }
        nodes_.clear();
        nodes_.reserve(count / (kLeaf / 2) + 2);
        if (count) split(0, count);
    }
    uint32_t first() const { return first_; }
    uint32_t size() const { return (uint32_t)pts_.size(); }

    // `keep(id)` false leaves a point out.
    template <class Keep>
    void nearest(const float q[3], Nearest& best, Keep&& keep) const {
        if (!nodes_.empty()) search(0, q, best, keep);
    }
    // Every point within sqrt(r2) of q: visit(id, d2).
    template <class Visit>
    void within(const float q[3], float r2, Visit&& visit) const {
        if (!nodes_.empty()) ball(0, q, r2, visit);
    }

private:
    struct P {
        float x[3];
        uint32_t id;
    };
    struct Node {
        float cut = 0;
        uint32_t right = 0;      // the left child is the next node
        uint32_t begin = 0, end = 0;
        uint8_t axis = 3;        // 3: a leaf
    };

    uint32_t split(uint32_t lo, uint32_t hi) {
        const uint32_t at = (uint32_t)nodes_.size();
        nodes_.emplace_back();
        nodes_[at].begin = lo;
        nodes_[at].end = hi;
        if (hi - lo <= kLeaf) return at;
        float mn[3] = {pts_[lo].x[0], pts_[lo].x[1], pts_[lo].x[2]};
        float mx[3] = {mn[0], mn[1], mn[2]};
        for (uint32_t i = lo + 1; i < hi; i++)
            for (int a = 0; a < 3; a++) {
                mn[a] = std::min(mn[a], pts_[i].x[a]);
                mx[a] = std::max(mx[a], pts_[i].x[a]);
            }
        int axis = 0;
        for (int a = 1; a < 3; a++)
            if (mx[a] - mn[a] > mx[axis] - mn[axis]) axis = a;
        if (!(mx[axis] > mn[axis])) return at;   // all one point: a leaf, however many
        const uint32_t mid = (lo + hi) / 2;
        std::nth_element(pts_.begin() + lo, pts_.begin() + mid, pts_.begin() + hi,
                         [axis](const P& a, const P& b) { return a.x[axis] < b.x[axis]; });
        nodes_[at].axis = (uint8_t)axis;
        nodes_[at].cut = pts_[mid].x[axis];
        split(lo, mid);
        const uint32_t right = split(mid, hi);
        nodes_[at].right = right;
        return at;
    }

    template <class Keep>
    void search(uint32_t at, const float q[3], Nearest& best, Keep& keep) const {
        const Node& n = nodes_[at];
        if (n.axis == 3) {
            for (uint32_t i = n.begin; i < n.end; i++) {
                const P& p = pts_[i];
                const float dx = p.x[0] - q[0], dy = p.x[1] - q[1], dz = p.x[2] - q[2];
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < best.bound && keep(p.id)) best.offer(d2, p.id);
            }
            return;
        }
        const float d = q[n.axis] - n.cut;
        const uint32_t first = d < 0 ? at + 1 : n.right, other = d < 0 ? n.right : at + 1;
        search(first, q, best, keep);
        if (d * d < best.bound) search(other, q, best, keep);
    }

    template <class Visit>
    void ball(uint32_t at, const float q[3], float r2, Visit& visit) const {
        const Node& n = nodes_[at];
        if (n.axis == 3) {
            for (uint32_t i = n.begin; i < n.end; i++) {
                const P& p = pts_[i];
                const float dx = p.x[0] - q[0], dy = p.x[1] - q[1], dz = p.x[2] - q[2];
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 <= r2) visit(p.id, d2);
            }
            return;
        }
        const float d = q[n.axis] - n.cut;
        if (d < 0 || d * d <= r2) ball(at + 1, q, r2, visit);
        if (d >= 0 || d * d <= r2) ball(n.right, q, r2, visit);
    }

    uint32_t first_ = 0;
    std::vector<P> pts_;
    std::vector<Node> nodes_;
};

class KdForest {
public:
    void clear() { trees_.clear(); }
    uint32_t size() const { return trees_.empty() ? 0 : trees_.back().first() + trees_.back().size(); }

    // Points `size() .. n` of `xyz` have been appended: index them. A tree
    // is merged into the one before it while that is under twice its size.
    void grow(const float* xyz, uint32_t n) {
        const uint32_t have = size();
        if (n <= have) return;
        trees_.emplace_back();
        trees_.back().build(xyz, have, n - have);
        while (trees_.size() >= 2) {
            KdTree& a = trees_[trees_.size() - 2];
            const KdTree& b = trees_.back();
            if (a.size() > 2 * b.size()) break;
            const uint32_t first = a.first(), count = a.size() + b.size();
            trees_.pop_back();
            trees_.back().build(xyz, first, count);
        }
    }

    template <class Keep>
    void nearest(const float q[3], Nearest& best, Keep&& keep) const {
        // Newest first: what was just seen is likeliest near.
        for (size_t i = trees_.size(); i-- > 0;) trees_[i].nearest(q, best, keep);
    }
    void nearest(const float q[3], Nearest& best) const {
        nearest(q, best, [](uint32_t) { return true; });
    }
    template <class Visit>
    void within(const float q[3], float r2, Visit&& visit) const {
        for (const KdTree& t : trees_) t.within(q, r2, visit);
    }

private:
    std::vector<KdTree> trees_;
};

}  // namespace sfm::lidar
