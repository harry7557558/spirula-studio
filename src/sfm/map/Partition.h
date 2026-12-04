// The verified view graph as a graph to cut: one node per image, edge weight
// the inlier matches a pair kept. The cut itself is core/GraphCut.h, shared
// with the dataset partitioner; nothing here looks at geometry, so it runs
// before any reconstruction exists.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "core/GraphCut.h"
#include "sfm/core/Sequence.h"
#include "sfm/core/Matches.h"

namespace sfm {

using ViewGraph = spirula::graph::WeightedGraph;

inline ViewGraph buildViewGraph(const MatchesDatabase& db) {
    const size_t n = db.images.size();
    std::vector<spirula::graph::Edge> edges;
    edges.reserve(db.pairs.size());
    for (const TwoViewMatches& p : db.pairs) {
        if (p.matches.empty() || p.image1 >= n || p.image2 >= n) continue;
        edges.push_back({p.image1, p.image2, (double)p.matches.size()});
    }
    return spirula::graph::build_graph(n, edges);
}

inline std::vector<std::vector<uint32_t>> connectedComponents(
    const ViewGraph& g, const std::vector<uint32_t>& nodes) {
    return spirula::graph::connected_components(g, nodes);
}

struct PartitionOptions {
    size_t leaf_max_images = 160;  // split until every part is at most this big
    size_t overlap = 30;           // images each part borrows from its sibling
    size_t min_part = 20;          // a part smaller than this is not worth a model
};

inline std::vector<std::vector<uint32_t>> bisect(const ViewGraph& g,
                                                 const std::vector<uint32_t>& nodes,
                                                 const PartitionOptions& opt) {
    return spirula::graph::bisect(g, nodes, {opt.overlap, opt.min_part, nullptr});
}

inline std::vector<std::vector<uint32_t>> partitionViewGraph(const ViewGraph& g,
                                                             const PartitionOptions& opt) {
    return spirula::graph::recursive_bisect(g, {opt.leaf_max_images, opt.overlap, opt.min_part});
}

// Each sequence cut along itself, into runs of positions that share
// `overlap` images: a place passed twice falls into two atoms, where content
// put the look-alikes in one. Other images are cut by content as above.
inline std::vector<std::vector<uint32_t>> partitionAlongSequences(const MatchesDatabase& db,
                                                                  const SequenceTable& seqs,
                                                                  const PartitionOptions& opt) {
    const size_t n = db.images.size();
    std::vector<std::vector<uint32_t>> atoms;
    for (size_t s = 0; s < seqs.length.size(); s++) {
        std::vector<std::vector<uint32_t>> at(seqs.length[s]);
        size_t images = 0;
        for (uint32_t i = 0; i < n && i < seqs.seq.size(); i++)
            if (seqs.seq[i] == (int32_t)s && seqs.pos[i] >= 0 && (size_t)seqs.pos[i] < at.size()) {
                at[(size_t)seqs.pos[i]].push_back(i);
                images++;
            }
        if (!images) continue;
        // Positions an atom spans and shares, from what one holds on average.
        const double per = (double)images / (double)at.size();
        const size_t span = std::max<size_t>(2, (size_t)((double)opt.leaf_max_images / per));
        const size_t share = std::min(span - 1, std::max<size_t>(1, (size_t)((double)opt.overlap / per)));
        for (size_t lo = 0;; lo += span - share) {
            const size_t hi = std::min(at.size(), lo + span);
            std::vector<uint32_t> atom;
            for (size_t k = lo; k < hi; k++) atom.insert(atom.end(), at[k].begin(), at[k].end());
            // A short tail joins the atom before it.
            if (atom.size() < opt.min_part && !atoms.empty() && lo > 0) {
                for (uint32_t i : atom)
                    if (std::find(atoms.back().begin(), atoms.back().end(), i) == atoms.back().end())
                        atoms.back().push_back(i);
            } else if (!atom.empty()) {
                atoms.push_back(std::move(atom));
            }
            if (hi == at.size()) break;
        }
    }
    // The rest by content, over the pairs among themselves.
    MatchesDatabase rest;
    rest.images.resize(n);
    for (const TwoViewMatches& p : db.pairs) {
        if (p.matches.empty() || seqs.has(p.image1) || seqs.has(p.image2)) continue;
        TwoViewMatches q;
        q.image1 = p.image1;
        q.image2 = p.image2;
        q.matches.resize(p.matches.size());
        rest.pairs.push_back(std::move(q));
    }
    if (!rest.pairs.empty())
        for (std::vector<uint32_t>& part : partitionViewGraph(buildViewGraph(rest), opt)) {
            part.erase(std::remove_if(part.begin(), part.end(), [&](uint32_t i) { return seqs.has(i); }),
                       part.end());
            if (part.size() >= opt.min_part) atoms.push_back(std::move(part));
        }
    return atoms;
}

// Atoms about followed stretches (`blocks`): each is an atom whole; a short
// one and the images beside it ride with the stretch they match most, the
// rest is cut as ever, and an atom borrows the `overlap` that match it most.
inline std::vector<std::vector<uint32_t>> partitionAboutStretches(
    const MatchesDatabase& db, const SequenceTable* seqs,
    const std::vector<std::vector<uint32_t>>& blocks, const PartitionOptions& opt) {
    const size_t n = db.images.size();
    constexpr int kNone = -1;
    // Per image: the group it moves with. A long stretch's is an atom.
    std::vector<int> group(n, kNone);
    std::vector<std::vector<uint32_t>> groups, atoms;
    for (const std::vector<uint32_t>& b : blocks) {
        if (b.empty()) continue;
        for (uint32_t i : b)
            if (i < n) group[i] = (int)groups.size();
        if (b.size() >= opt.min_part) atoms.push_back(b);
        groups.push_back(b);
    }
    if (atoms.empty()) return atoms;
    const size_t cores = atoms.size();
    for (uint32_t i = 0; i < n; i++)
        if (group[i] == kNone) {
            group[i] = (int)groups.size();
            groups.push_back({i});
        }
    // A group rides with the atom it shares the most matched features with,
    // riders counted: the frames of a blind stretch reach a chunk through
    // each other. Until nothing more is taken.
    std::vector<int> home(n, kNone);
    for (size_t a = 0; a < cores; a++)
        for (uint32_t i : atoms[a]) home[i] = (int)a;
    std::vector<size_t> riders(cores, 0);
    std::vector<uint8_t> full(groups.size(), 0);
    for (bool took = true; took;) {
        took = false;
        std::vector<std::vector<double>> shared(groups.size());
        for (const TwoViewMatches& p : db.pairs) {
            if (p.image1 >= n || p.image2 >= n || p.matches.empty()) continue;
            for (int flip = 0; flip < 2; flip++) {
                const uint32_t i = flip ? p.image2 : p.image1, j = flip ? p.image1 : p.image2;
                if (home[i] != kNone || home[j] == kNone || (size_t)home[j] >= cores) continue;
                std::vector<double>& sh = shared[(size_t)group[i]];
                if (sh.empty()) sh.assign(cores, 0.0);
                sh[(size_t)home[j]] += (double)p.matches.size();
            }
        }
        for (size_t g = 0; g < groups.size(); g++) {
            if (shared[g].empty() || full[g] || home[groups[g].front()] != kNone) continue;
            size_t best = 0;
            for (size_t a = 1; a < cores; a++)
                if (shared[g][a] > shared[g][best]) best = a;
            if (riders[best] + groups[g].size() > opt.leaf_max_images) {
                full[g] = 1;   // a leaf's worth rides already: cut with the rest
                continue;
            }
            riders[best] += groups[g].size();
            atoms[best].insert(atoms[best].end(), groups[g].begin(), groups[g].end());
            for (uint32_t i : groups[g]) home[i] = (int)best;
            took = true;
        }
    }
    std::vector<uint8_t> left(n, 0);
    size_t n_left = 0;
    for (uint32_t i = 0; i < n; i++)
        if (home[i] == kNone) left[i] = 1, n_left++;
    if (n_left) {
        MatchesDatabase rest;
        rest.images.resize(n);
        for (const TwoViewMatches& p : db.pairs) {
            if (p.matches.empty() || p.image1 >= n || p.image2 >= n || !left[p.image1] || !left[p.image2]) continue;
            TwoViewMatches q;
            q.image1 = p.image1;
            q.image2 = p.image2;
            q.matches.resize(p.matches.size());
            rest.pairs.push_back(std::move(q));
        }
        std::vector<std::vector<uint32_t>> more = seqs && !seqs->empty()
                                                      ? partitionAlongSequences(rest, *seqs, opt)
                                                      : partitionViewGraph(buildViewGraph(rest), opt);
        for (std::vector<uint32_t>& part : more) {
            part.erase(std::remove_if(part.begin(), part.end(), [&](uint32_t i) { return !left[i]; }), part.end());
            if (part.size() < opt.min_part) continue;
            for (uint32_t i : part)
                if (home[i] == kNone) home[i] = (int)atoms.size();
            atoms.push_back(std::move(part));
        }
    }
    // The overlap: what lies outside an atom and matches it most.
    std::vector<std::vector<std::pair<uint32_t, double>>> into(atoms.size());
    for (const TwoViewMatches& p : db.pairs) {
        if (p.image1 >= n || p.image2 >= n || p.matches.empty()) continue;
        const int a = home[p.image1], b = home[p.image2];
        if (a == b) continue;
        if (a != kNone) into[(size_t)a].push_back({p.image2, (double)p.matches.size()});
        if (b != kNone) into[(size_t)b].push_back({p.image1, (double)p.matches.size()});
    }
    for (size_t a = 0; a < atoms.size(); a++) {
        std::vector<std::pair<uint32_t, double>>& in = into[a];
        std::sort(in.begin(), in.end());
        std::vector<std::pair<double, uint32_t>> total;
        for (size_t k = 0; k < in.size(); k++) {
            if (total.empty() || total.back().second != in[k].first) total.push_back({0.0, in[k].first});
            total.back().first += in[k].second;
        }
        std::sort(total.begin(), total.end(), [](const auto& x, const auto& y) {
            return x.first != y.first ? x.first > y.first : x.second < y.second;
        });
        for (size_t k = 0; k < total.size() && k < opt.overlap; k++) atoms[a].push_back(total[k].second);
    }
    return atoms;
}

}  // namespace sfm
