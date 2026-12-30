// TrackLoops.cpp -- see TrackLoops.h.

#include "sfm/slam/TrackLoops.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <map>

#include "sfm/ba/CpuParallel.h"
#include "sfm/core/Pose.h"
#include "sfm/map/PoseChain.h"
#include "sfm/slam/ChunkJoin.h"

namespace sfm::slam {

namespace {

constexpr double kDeg = M_PI / 180.0;

double median(std::vector<double> v) {
    if (v.empty()) return 0;
    const size_t h = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)h, v.end());
    return v[h];
}

// ---- words: descriptors sorted into kinds, learnt from the track's own ------

class Words {
public:
    static constexpr int kTop = 64, kLeaf = 32, kNear = 3;

    void learn(const std::vector<const uint8_t*>& sample) {
        std::vector<const uint8_t*> all = sample;
        top_ = split(all, kTop);
        std::vector<std::vector<const uint8_t*>> in((size_t)kTop);
        std::vector<int> of(all.size());
        bacpu::Pool::get().run((int)(all.size() + 255) / 256, [&](int t, int) {
            for (size_t i = (size_t)t * 256; i < std::min(all.size(), (size_t)(t + 1) * 256); i++)
                of[i] = closest(top_, all[i]);
        });
        for (size_t i = 0; i < all.size(); i++) in[(size_t)of[i]].push_back(all[i]);
        leaf_.assign((size_t)kTop, {});
        bacpu::Pool::get().run(kTop, [&](int t, int) { leaf_[(size_t)t] = split(in[(size_t)t], kLeaf); });
    }
    int count() const { return kTop * kLeaf; }
    // The few kinds nearest a descriptor, and its word in each.
    void read(const uint8_t* d, int* near_by, int* word) const {
        int dist[kNear];
        for (int k = 0; k < kNear; k++) dist[k] = INT32_MAX, near_by[k] = 0;
        const int n = (int)top_.size() / kKeyDim;
        for (int c = 0; c < n; c++) {
            int e = keyDistance2(d, &top_[(size_t)c * kKeyDim]), who = c;
            for (int k = 0; k < kNear; k++)
                if (e < dist[k]) {
                    std::swap(e, dist[k]);
                    std::swap(who, near_by[k]);
                }
        }
        for (int k = 0; k < kNear; k++) {
            const std::vector<uint8_t>& l = leaf_[(size_t)near_by[k]];
            word[k] = near_by[k] * kLeaf + (l.empty() ? 0 : closest(l, d));
        }
    }

private:
    static int closest(const std::vector<uint8_t>& centres, const uint8_t* d) {
        int best = 0, dist = INT32_MAX;
        for (int c = 0; c < (int)centres.size() / kKeyDim; c++) {
            const int e = keyDistance2(d, &centres[(size_t)c * kKeyDim]);
            if (e < dist) dist = e, best = c;
        }
        return best;
    }
    // Lloyd's, from samples evenly apart: the same answer every time.
    static std::vector<uint8_t> split(const std::vector<const uint8_t*>& s, int k) {
        k = std::min(k, (int)s.size());
        std::vector<uint8_t> c((size_t)k * kKeyDim);
        for (int i = 0; i < k; i++)
            std::copy_n(s[(size_t)i * s.size() / (size_t)k], kKeyDim, &c[(size_t)i * kKeyDim]);
        std::vector<int> of(s.size());
        for (int round = 0; round < 6 && k > 1; round++) {
            for (size_t i = 0; i < s.size(); i++) of[i] = closest(c, s[i]);
            std::vector<int64_t> sum((size_t)k * kKeyDim, 0), n((size_t)k, 0);
            for (size_t i = 0; i < s.size(); i++) {
                n[(size_t)of[i]]++;
                for (int d = 0; d < kKeyDim; d++) sum[(size_t)of[i] * kKeyDim + d] += s[i][d];
            }
            for (int j = 0; j < k; j++)
                for (int d = 0; d < kKeyDim && n[(size_t)j] > 0; d++)
                    c[(size_t)j * kKeyDim + d] = (uint8_t)((sum[(size_t)j * kKeyDim + d] + n[(size_t)j] / 2) / n[(size_t)j]);
        }
        return c;
    }
    std::vector<uint8_t> top_;
    std::vector<std::vector<uint8_t>> leaf_;
};

// ---- the closing --------------------------------------------------------

// An old place `p` seen from the later place `q`.
struct Sighting {
    int q = 0, p = 0;
    Mat3 R_qp = mat3Identity();    // q's rig <- p's rig
    Vec3 step{0, 0, 0};            // q's centre in p's rig frame, p's unit
    int hits = 0, own = 0;         // points that agree, and those of them that stand nowhere else
    double support = 0, coverage = 0;
    double scale = 0;              // p's unit in q's, by the depths both have; 0 not known
};

// Sightings running that say the same of how two stretches lie.
struct Run {
    std::vector<int> seen;         // into the sightings
    int places = 0, weight = 0;
    double coverage = 0;
};

class Closing {
public:
    Closing(Trajectory& tr, const TrackRig& rig, const std::vector<TrackPlace>& places,
            const TrackLoopOptions& opt)
        : tr_(tr), rig_(rig), places_(places), opt_(opt), n_((int)places.size()) {}

    TrackLoopStats run(std::vector<std::vector<Vec3>>& points, std::vector<std::vector<uint32_t>>& slots,
                       std::vector<std::vector<uint32_t>>& ids) {
        const auto t0 = std::chrono::steady_clock::now();
        st_.places = n_;
        if (n_ < 6) return st_;
        load();
        landmarks();
        look();
        makeRuns();
        std::vector<int> chunks;
        for (int i = 0; i < n_; i++)
            if (chunks.empty() || chunks.back() != chunk_[(size_t)i]) chunks.push_back(chunk_[(size_t)i]);
        for (int c : chunks) closeWithin(c);
        join(points, slots, ids);
        for (int c : chunks) settle(c);
        for (int r = 0; r < (int)runs_.size(); r++) {
            if (state_[(size_t)r] != Open) continue;
            const Sighting& s = seen_[(size_t)runs_[(size_t)r].seen.front()];
            const bool one = chunk_[(size_t)s.p] == chunk_[(size_t)s.q], far_off = one && ask_[(size_t)r] > 1;
            say(r, !one ? "between chunks not joined" : far_off ? "too far" : "another place fits as well", ask_[(size_t)r]);
            (far_off ? st_.too_far : st_.rivalled)++;
        }
        rewrite(points, slots);
        st_.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return st_;
    }

private:
    struct Mark {
        KnownPoint at;
        int lens = 0, key = 0;     // its keypoint in the place
        int near_by[Words::kNear] = {0}, word = 0;
        double blur = 0;           // how far along its ray it may be out
    };

    const TrackedFrame& frameOf(int i) const { return tr_.frames[places_[(size_t)i].slot]; }
    bool firm(int chunk) const {
        const TrackedChunk& c = tr_.chunks[(size_t)chunk];
        return c.metric && c.upright;
    }
    const TrackDrift& drift(int chunk) const { return firm(chunk) ? opt_.firm : opt_.loose; }

    void load() {
        chunk_.resize((size_t)n_);
        start_.resize((size_t)n_);
        for (int i = 0; i < n_; i++) {
            const TrackedFrame& f = frameOf(i);
            chunk_[(size_t)i] = f.chunk;
            start_[(size_t)i].Q = transpose(f.R);
            start_[(size_t)i].p = f.c;
        }
        node_ = start_;
        joint_.assign((size_t)n_, 0);
        begins_.assign((size_t)n_, 0);
    }

    // Each place's keypoints put in space by the places next to it.
    void landmarks() {
        std::vector<const uint8_t*> sample;
        size_t total = 0;
        for (const TrackPlace& p : places_)
            for (const FrameKeys& k : p.keys) total += (size_t)k.size();
        const size_t every = std::max<size_t>(1, total / 60000);
        size_t at = 0;
        for (const TrackPlace& p : places_)
            for (const FrameKeys& k : p.keys)
                for (int i = 0; i < k.size(); i++)
                    if (at++ % every == 0) sample.push_back(k.key(i));
        words_.learn(sample);
        marks_.resize((size_t)n_);
        word_.resize((size_t)n_);
        kind_.resize((size_t)n_);
        bacpu::Pool::get().run(n_, [&](int i, int) {
            const std::vector<FrameKeys>& keys = places_[(size_t)i].keys;
            const TrackedFrame& f = frameOf(i);
            for (size_t l = 0; l < keys.size(); l++)
                for (int k = 0; k < keys[l].size(); k++) {
                    std::array<int, Words::kNear> nb, w;
                    words_.read(keys[l].key(k), nb.data(), w.data());
                    word_[(size_t)i].push_back(w);
                    kind_[(size_t)i].push_back(nb[0]);
                }
            KeyMatchOptions mo;
            mo.sigma = opt_.sigma;
            const KeyView a{&keys, f.R, f.c, f.depth};
            std::map<std::pair<int, int>, Landmark> best;
            for (int j : {i + 1, i - 1, i + 2, i - 2}) {
                if (j < 0 || j >= n_) continue;
                const TrackedFrame& g = frameOf(j);
                if (g.chunk != f.chunk || g.piece != f.piece) continue;
                for (const Landmark& m : matchViews(rig_, a, {&places_[(size_t)j].keys, g.R, g.c, g.depth}, mo)) {
                    auto it = best.find({m.lens, m.key});
                    if (it == best.end()) best.emplace(std::make_pair(m.lens, m.key), m);
                    else if (m.parallax > it->second.parallax) it->second = m;
                }
            }
            for (const auto& kv : best) {
                Mark m;
                m.lens = kv.first.first;
                m.key = kv.first.second;
                m.at.X = kv.second.X;
                m.at.key = keys[(size_t)kv.first.first].key(kv.first.second);
                const Vec3 off = f.c - m.at.X;
                m.at.range = off.norm();
                m.at.from = off.normalized();
                m.blur = m.at.range * 2 * opt_.sigma / std::max(1e-6, kv.second.parallax);
                int w[Words::kNear];
                words_.read(m.at.key, m.near_by, w);
                m.word = w[0];
                marks_[(size_t)i].push_back(m);
            }
        });
        in_word_.assign((size_t)words_.count(), {});
        for (int i = 0; i < n_; i++)
            for (size_t m = 0; m < marks_[(size_t)i].size(); m++)
                in_word_[(size_t)marks_[(size_t)i][m].word].push_back({i, (int)m});
    }

    // Whether a keypoint of q, `d2` from p's mark `m`, looks plainly less like
    // anything the track has seen standing elsewhere. A logo on every gate and
    // a door on every floor do not say which gate or floor this is.
    bool stands_alone(int q, const uint8_t* key, const std::array<int, Words::kNear>& words, int d2, int p,
                      const Mark& m) const {
        const TrackedFrame &f = frameOf(p), &at = frameOf(q);
        const bool sure = firm(f.chunk);
        for (int w : words)
            for (const auto& o : in_word_[(size_t)w]) {
                const TrackedFrame& g = frameOf(o.first);
                if (g.chunk != f.chunk || (g.piece != f.piece && !sure)) continue;
                // What was seen from about here is this place itself, drifted.
                if (g.chunk == at.chunk && std::fabs(g.path - at.path) < opt_.apart_views * at.depth) continue;
                const Mark& like = marks_[(size_t)o.first][(size_t)o.second];
                const double off = (like.at.X - m.at.X).norm();
                if (off < 0.15 * m.at.range + 2 * (m.blur + like.blur) + (sure ? 0.01 : 0.25) * std::fabs(f.path - g.path)) continue;
                if (0.64 * keyDistance2(like.at.key, key) < d2) return false;
            }
        return true;
    }

    // Whether q lies far enough along from p that p counts as an old place.
    bool old(int p, int q) const {
        const TrackedFrame &a = frameOf(p), &b = frameOf(q);
        if (b.t - a.t < opt_.apart_seconds) return false;
        return a.chunk != b.chunk || b.path - a.path >= opt_.apart_views * std::max(a.depth, b.depth);
    }

    // `all`: by every point, not only those that stand nowhere else.
    Sighting sight(int q, int p, bool all) const {
        Sighting out;
        out.q = q;
        out.p = p;
        const std::vector<Mark>& marks = marks_[(size_t)p];
        const std::vector<FrameKeys>& keys = places_[(size_t)q].keys;
        if ((int)marks.size() < opt_.min_hits) return out;
        std::vector<KnownPoint> pts;
        for (const Mark& m : marks) pts.push_back(m.at);
        // q's keypoints by their first kind; a point is held against its nearest few.
        std::vector<std::vector<std::pair<int, int>>> kind((size_t)Words::kTop);
        std::vector<size_t> base;   // per lens, where its keypoints begin in kind_ and word_
        size_t at = 0;
        for (size_t l = 0; l < keys.size(); l++) {
            base.push_back(at);
            for (int k = 0; k < keys[l].size(); k++) kind[(size_t)kind_[(size_t)q][at++]].push_back({(int)l, k});
        }
        std::vector<KeyHit> hits;
        std::vector<uint8_t> own(marks.size(), 0);
        for (size_t m = 0; m < marks.size(); m++) {
            int d1 = 250 * 250 + 1, d2 = INT32_MAX, lens = -1, key = -1;
            for (int nb : marks[m].near_by)
                for (const auto& lk : kind[(size_t)nb]) {
                    const int e = keyDistance2(marks[m].at.key, keys[(size_t)lk.first].key(lk.second));
                    if (e < d1) d2 = key >= 0 ? d1 : d2, d1 = e, lens = lk.first, key = lk.second;
                    else if (e < d2) d2 = e;
                }
            if (key < 0 || (d2 != INT32_MAX && d1 > 0.64 * d2)) continue;
            if (!all && !stands_alone(q, keys[(size_t)lens].key(key), word_[(size_t)q][base[(size_t)lens] + (size_t)key], d1, p, marks[m])) continue;
            hits.push_back({(int)m, lens, key});
            own[m] = 1;
        }
        KeyPoseOptions po;
        po.sigma = opt_.sigma;
        po.min_hits = opt_.min_hits;
        po.seed = (unsigned)(q * 7919 + p);
        const KeyPose kp = poseOnMatches(rig_, pts, keys, hits, po);
        if (!kp.ok) return out;
        const TrackedFrame& f = frameOf(p);
        out.R_qp = mul(kp.R, transpose(f.R));
        out.step = mul(f.R, kp.c - f.c);
        out.hits = (int)kp.hits.size();
        for (const KeyHit& h : kp.hits) out.own += own[(size_t)h.point];
        out.support = kp.support();
        out.coverage = kp.coverage;
        // q has some of these points at depths of its own.
        std::map<std::pair<int, int>, const Mark*> mine;
        for (const Mark& m : marks_[(size_t)q]) mine[{m.lens, m.key}] = &m;
        std::vector<double> ratio;
        for (const KeyHit& h : kp.hits) {
            const auto it = mine.find({h.lens, h.key});
            if (it == mine.end() || it->second->blur > 0.2 * it->second->at.range) continue;
            if (marks[(size_t)h.point].blur > 0.2 * marks[(size_t)h.point].at.range) continue;
            ratio.push_back((marks[(size_t)h.point].at.X - kp.c).norm() / it->second->at.range);
        }
        if (ratio.size() >= 8) out.scale = median(ratio);
        return out;
    }

    // Every place against the few old ones that look most like it, and those
    // the track has nearest.
    void look() {
        const int W = words_.count();
        std::vector<double> idf((size_t)W, 0);
        std::vector<std::vector<std::pair<int, float>>> bag((size_t)n_);
        for (int i = 0; i < n_; i++) {
            std::vector<int> w;
            for (const auto& k : word_[(size_t)i]) w.push_back(k[0]);
            std::sort(w.begin(), w.end());
            for (size_t a = 0; a < w.size();) {
                size_t b = a;
                while (b < w.size() && w[b] == w[a]) b++;
                bag[(size_t)i].push_back({w[a], (float)(b - a)});
                idf[(size_t)w[a]] += 1;
                a = b;
            }
        }
        for (double& v : idf) v = v > 0 ? std::log(n_ / v) : 0;
        std::vector<std::vector<std::pair<int, float>>> has((size_t)W);
        for (int i = 0; i < n_; i++) {
            double s = 0;
            for (auto& b : bag[(size_t)i]) {
                b.second = (float)(b.second * idf[(size_t)b.first]);
                s += b.second * b.second;
            }
            for (auto& b : bag[(size_t)i]) {
                b.second = (float)(b.second / std::max(1e-9, std::sqrt(s)));
                has[(size_t)b.first].push_back({i, b.second});
            }
        }
        std::vector<std::vector<Sighting>> found((size_t)n_);
        std::vector<int> tried((size_t)n_, 0);
        bacpu::Pool::get().run(n_, [&](int q, int) {
            std::vector<double> like((size_t)q, 0.0);
            for (const auto& b : bag[(size_t)q])
                for (const auto& h : has[(size_t)b.first]) {
                    if (h.first >= q) break;
                    like[(size_t)h.first] += (double)h.second * b.second;
                }
            std::vector<std::pair<double, int>> order;
            for (int p = 0; p < q; p++)
                if (like[(size_t)p] > 0 && old(p, q)) order.push_back({-like[(size_t)p], p});
            std::sort(order.begin(), order.end());
            std::vector<int> cand;
            auto fresh = [&](int p, int within) {
                return std::none_of(cand.begin(), cand.end(), [&](int c) { return std::abs(c - p) <= within; });
            };
            for (const auto& o : order) {
                if ((int)cand.size() >= opt_.by_look) break;
                if (fresh(o.second, 2)) cand.push_back(o.second);
            }
            const TrackedFrame& f = frameOf(q);
            std::vector<std::pair<double, int>> close_by;
            for (int p = 0; p < q; p++) {
                if (chunk_[(size_t)p] != f.chunk || !old(p, q)) continue;
                const TrackedFrame& g = frameOf(p);
                const double off = (g.c - f.c).norm(), depth = std::max(f.depth, g.depth);
                if (off > depth + drift(f.chunk).rate * (f.path - g.path)) continue;
                // The way each faces counts where turning loses the view.
                const double turn = rig_.full_sphere ? 0 : so3Log(mul(f.R, transpose(g.R))).norm();
                if (turn > 50 * kDeg) continue;
                close_by.push_back({off / std::max(1e-9, depth) + turn, p});
            }
            std::sort(close_by.begin(), close_by.end());
            const size_t looked = cand.size();
            for (const auto& o : close_by) {
                if ((int)(cand.size() - looked) >= opt_.by_place) break;
                if (fresh(o.second, 1)) cand.push_back(o.second);
            }
            for (int p : cand) {
                tried[(size_t)q]++;
                Sighting s = sight(q, p, false);
                if (opt_.verbose >= 3 && s.hits > 0) {
                    Mat3 Q;
                    Vec3 c;
                    placed(s, Q, c);
                    std::fprintf(stderr, "[loop] frame %lld at %lld: %d points, %d its own, %.0f %% of those due, over "
                                 "%.0f %% of the view; %.2f depths and %.0f deg off after %.1f\n",
                                 (long long)f.index, (long long)frameOf(p).index, s.hits, s.own, 100 * s.support,
                                 100 * s.coverage, (c - f.c).norm() / f.depth,
                                 so3Log(mul(Q, f.R)).norm() / kDeg, (f.path - frameOf(p).path) / f.depth);
                }
                if (s.own < opt_.min_hits || s.support < opt_.min_support || s.coverage < opt_.min_coverage) continue;
                found[(size_t)q].push_back(s);
            }
        });
        for (int q = 0; q < n_; q++) {
            st_.tried += tried[(size_t)q];
            for (const Sighting& s : found[(size_t)q]) seen_.push_back(s);
        }
        st_.found = (int)seen_.size();
    }

    // Where a sighting puts q, by where p stands now.
    void placed(const Sighting& s, Mat3& Q, Vec3& c) const {
        const ChainNode& a = node_[(size_t)s.p];
        Q = mul(a.Q, transpose(s.R_qp));
        c = a.p + mul(a.Q, s.step) * a.scale;
    }

    // Whether two sightings from places close together on the track, of old
    // places close together on it, say the same.
    bool agree(const Sighting& a, const Sighting& b) const {
        if (chunk_[(size_t)a.p] != chunk_[(size_t)b.p] || chunk_[(size_t)a.q] != chunk_[(size_t)b.q]) return false;
        const TrackedFrame &pa = frameOf(a.p), &pb = frameOf(b.p), &qa = frameOf(a.q), &qb = frameOf(b.q);
        const bool sure = firm(qa.chunk) && firm(pa.chunk);
        const double depth = std::max(pa.depth, pb.depth);
        // Old places a long way apart are held to one another by drift alone.
        if (std::fabs(pa.path - pb.path) > 6 * depth) return false;
        const Mat3 Ra = mul(a.R_qp, pa.R), Rb = mul(b.R_qp, pb.R);
        const Vec3 ca = pa.c + mul(transpose(pa.R), a.step), cb = pb.c + mul(transpose(pb.R), b.step);
        const Mat3 turn = mul(mul(Rb, transpose(Ra)), mul(qa.R, transpose(qb.R)));
        if (so3Log(turn).norm() > (sure ? 2.0 : 4.0) * kDeg) return false;
        const Vec3 was = mul(transpose(Ra), mul(qa.R, qb.c - qa.c)), is = cb - ca;
        double scale = 1;
        if (!sure && was.norm() > 0.2 * qa.depth) scale = std::min(3.0, std::max(0.33, is.norm() / was.norm()));
        return (is - was * scale).norm() <= 0.08 * depth + 0.1 * is.norm();
    }

    void makeRuns() {
        std::vector<int> last, open;   // per run its latest sighting; the runs that may go on
        for (int s = 0; s < (int)seen_.size(); s++) {
            const Sighting& now = seen_[(size_t)s];
            open.erase(std::remove_if(open.begin(), open.end(), [&](int r) {
                           return now.q - seen_[(size_t)last[(size_t)r]].q > 4;
                       }), open.end());
            int into = -1;
            for (size_t k = open.size(); k-- > 0 && into < 0;)
                if (agree(seen_[(size_t)last[(size_t)open[k]]], now)) into = open[k];
            if (into < 0) {
                into = (int)runs_.size();
                runs_.emplace_back();
                last.push_back(-1);
                open.push_back(into);
            }
            Run& r = runs_[(size_t)into];
            if (last[(size_t)into] < 0 || seen_[(size_t)last[(size_t)into]].q != now.q) r.places++;
            r.seen.push_back(s);
            r.weight += now.hits;
            r.coverage += now.coverage;
            last[(size_t)into] = s;
        }
        for (Run& r : runs_) r.coverage /= (double)r.seen.size();
        st_.runs = (int)runs_.size();
        std::vector<Run> kept;
        for (Run& r : runs_) {
            if (r.places >= opt_.min_run) kept.push_back(std::move(r));
            else st_.thin++;
        }
        runs_.swap(kept);
        state_.assign(runs_.size(), Open);
        ask_.assign(runs_.size(), 0);
        // Per place, the runs it is the later end of.
        std::vector<std::vector<int>> at((size_t)n_);
        for (int r = 0; r < (int)runs_.size(); r++)
            for (int s : runs_[(size_t)r].seen) at[(size_t)seen_[(size_t)s].q].push_back(r);
        rivals_.assign(runs_.size(), {});
        for (int q = 0; q < n_; q++)
            for (int a : at[(size_t)q])
                for (int b : at[(size_t)q])
                    if (a != b && elsewhere(a, b, q)) rivals_[(size_t)a].push_back(b);
        for (auto& v : rivals_) {
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end()), v.end());
        }
    }

    // Two runs that put place q at two different places of one chunk.
    bool elsewhere(int a, int b, int q) const {
        const Sighting *x = nullptr, *y = nullptr;
        for (int s : runs_[(size_t)a].seen) if (seen_[(size_t)s].q == q) x = &seen_[(size_t)s];
        for (int s : runs_[(size_t)b].seen) if (seen_[(size_t)s].q == q) y = &seen_[(size_t)s];
        if (!x || !y || chunk_[(size_t)x->p] != chunk_[(size_t)y->p]) return false;
        const TrackedFrame &px = frameOf(x->p), &py = frameOf(y->p);
        const Vec3 cx = px.c + mul(transpose(px.R), x->step), cy = py.c + mul(transpose(py.R), y->step);
        const Mat3 turn = mul(mul(x->R_qp, px.R), transpose(mul(y->R_qp, py.R)));
        const double may = drift(px.chunk).rate * std::fabs(px.path - py.path);
        return (cx - cy).norm() > std::max(px.depth, py.depth) + may || so3Log(turn).norm() > 30 * kDeg;
    }

    enum State : uint8_t { Open, Closed, Refused };

    // How far a run asks its later places to move, against what the track may
    // be out by, given the loops closed so far. Below 1 it may be so.
    double asks(const Run& r, const std::vector<int>& in) const {
        const int chunk = chunk_[(size_t)in.front()];
        const TrackDrift& d = drift(chunk);
        const Sighting& mid = seen_[(size_t)r.seen[r.seen.size() / 2]];
        std::vector<ChainNode> nodes;
        std::vector<double> step;
        std::vector<int> at((size_t)n_, -1);
        for (int i : in) {
            at[(size_t)i] = (int)nodes.size();
            if (!nodes.empty()) {
                const double len = (node_[(size_t)i].p - nodes.back().p).norm();
                step.push_back(joint_[(size_t)i] ? 0.3 * frameOf(i).depth + 0.2 * len : d.step * len);
            }
            nodes.push_back(node_[(size_t)i]);
        }
        std::vector<std::pair<uint32_t, uint32_t>> shut;
        for (size_t k = 0; k < runs_.size(); k++)
            if (state_[k] == Closed)
                for (int s : runs_[k].seen) {
                    const Sighting& e = seen_[(size_t)s];
                    if (at[(size_t)e.p] >= 0 && at[(size_t)e.q] >= 0)
                        shut.push_back({(uint32_t)at[(size_t)e.p], (uint32_t)at[(size_t)e.q]});
                }
        const double depth = std::max(frameOf(mid.p).depth, frameOf(mid.q).depth);
        const std::vector<uint32_t> from{(uint32_t)at[(size_t)mid.p]}, to{(uint32_t)at[(size_t)mid.q]};
        const double level = 0.05 * depth + chainDrift(nodes, step, shut, 0.02 * depth, d.rate, from, to)[0];
        Mat3 Q;
        Vec3 c;
        placed(mid, Q, c);
        const ChainNode& b = node_[(size_t)mid.q];
        const Vec3 off = c - b.p;
        double most = (d.up_step > 0 ? std::hypot(off.x, off.y) : off.norm()) / (opt_.sigmas * level);
        if (d.up_step > 0) {
            // The path that carried height here: by way of what is closed.
            std::vector<double> one(step.size(), 0.0);
            const double path = chainDrift(nodes, one, shut, 0.0, 1.0, from, to)[0];
            const double up = 0.03 * depth + d.up_step * std::sqrt(path) + d.up_rate * std::fabs(b.p.z - node_[(size_t)mid.p].p.z);
            most = std::max(most, std::fabs(off.z) / (opt_.sigmas * up));
        }
        const double dt = std::fabs(frameOf(mid.q).t - frameOf(mid.p).t);
        const double turn = std::min(60.0, d.turn_deg + d.turn_deg_s * dt) * kDeg;
        const Vec3 w = so3Log(mul(Q, transpose(b.Q)));
        most = std::max(most, w.norm() / turn);
        // Gravity set every frame's up: a loop does not lean.
        if (d.up_step > 0) most = std::max(most, std::hypot(w.x, w.y) / (3.0 * kDeg));
        return most;
    }

    // The chunk's places from where the track has them onto the closed runs'
    // sightings. False when a run in them does not end up held.
    bool relax(const std::vector<int>& in, std::vector<ChainNode>& out) const {
        const int chunk = chunk_[(size_t)in.front()];
        const TrackDrift& d = drift(chunk);
        std::vector<int> at((size_t)n_, -1);
        std::vector<uint8_t> joint;
        std::vector<double> len;
        out.clear();
        for (int i : in) {
            if (!out.empty()) {
                joint.push_back(joint_[(size_t)i]);
                len.push_back((start_[(size_t)i].p - out.back().p).norm());
            }
            at[(size_t)i] = (int)out.size();
            out.push_back(start_[(size_t)i]);
        }
        std::vector<ChainTie> ties;
        std::vector<int> of;
        for (int r = 0; r < (int)runs_.size(); r++) {
            if (state_[(size_t)r] != Closed) continue;
            for (int s : runs_[(size_t)r].seen) {
                const Sighting& e = seen_[(size_t)s];
                if (at[(size_t)e.p] < 0 || at[(size_t)e.q] < 0) continue;
                ChainTie t;
                t.a = (uint32_t)at[(size_t)e.p];
                t.b = (uint32_t)at[(size_t)e.q];
                t.Q_ab = transpose(e.R_qp);
                if (d.up_step > 0) {
                    const Mat3 Qa = start_[(size_t)e.p].Q, Qb = start_[(size_t)e.q].Q;
                    const Vec3 w = so3Log(mul(mul(Qa, t.Q_ab), transpose(Qb)));
                    t.Q_ab = mul(transpose(Qa), mul(so3Exp({0, 0, w.z}), Qb));
                }
                t.step = e.step;
                t.sigma_rot = 0.4 * kDeg;
                t.sigma_pos = std::max(1e-9, 0.02 * frameOf(e.p).depth);
                ties.push_back(t);
                of.push_back(r);
            }
        }
        if (ties.empty()) return true;
        ChainOptions co;
        co.step_pos_frac = d.give;
        co.step_pos_floor = std::max(1e-9, d.give * median(len));
        co.step_rot_sigma = d.step_rot;
        co.step_scale = d.scale_step;
        co.joint = &joint;
        co.joint_pos = 0.3 * frameOf(in.front()).depth;
        relaxChain(out, ties, co);
        std::map<int, std::pair<int, int>> held;   // per run: ties, and those met
        for (size_t t = 0; t < ties.size(); t++) {
            const ChainNode &a = out[ties[t].a], &b = out[ties[t].b];
            const double off = (b.p - a.p - mul(a.Q, ties[t].step) * a.scale).norm();
            std::pair<int, int>& h = held[of[t]];
            h.first++;
            h.second += off <= 4 * ties[t].sigma_pos * a.scale ? 1 : 0;
        }
        for (const auto& h : held)
            if (h.second.second * 3 < h.second.first * 2) return false;
        for (const ChainNode& c : out)
            if (!(c.scale > 0.2) || !(c.scale < 5.0)) return false;
        return true;
    }

    void say(int run, const char* what, double ask) const {
        if (!opt_.verbose) return;
        const Run& r = runs_[(size_t)run];
        const Sighting &a = seen_[(size_t)r.seen.front()], &b = seen_[(size_t)r.seen.back()];
        std::fprintf(stderr, "[loop] frames %lld..%lld at %lld..%lld: %zu places, %d points, %.0f %% of the view, "
                     "asks %.2f of what may be: %s\n", (long long)frameOf(a.q).index, (long long)frameOf(b.q).index,
                     (long long)frameOf(a.p).index, (long long)frameOf(b.p).index, (size_t)r.places, r.weight,
                     100 * r.coverage, ask, what);
    }

    // Runs inside one chunk, those that ask least first; each one closed tells
    // better how far the rest may be out.
    void closeWithin(int chunk) {
        std::vector<int> in, mine;
        for (int i = 0; i < n_; i++)
            if (chunk_[(size_t)i] == chunk) in.push_back(i);
        if ((int)in.size() < 6) return;
        for (int r = 0; r < (int)runs_.size(); r++)
            if (state_[(size_t)r] == Open && within(r, chunk)) mine.push_back(r);
        for (bool more = true; more && !mine.empty();) {
            more = false;
            bacpu::Pool::get().run((int)mine.size(), [&](int k, int) {
                ask_[(size_t)mine[(size_t)k]] = asks(runs_[(size_t)mine[(size_t)k]], in);
            });
            std::sort(mine.begin(), mine.end(), [&](int a, int b) {
                return ask_[(size_t)a] != ask_[(size_t)b] ? ask_[(size_t)a] < ask_[(size_t)b] : a < b;
            });
            for (int r : std::vector<int>(mine)) {
                if (ask_[(size_t)r] > 1 || rivalled(r)) continue;
                const double ask = more ? asks(runs_[(size_t)r], in) : ask_[(size_t)r];
                if (ask > 1) continue;
                state_[(size_t)r] = Closed;
                std::vector<ChainNode> moved;
                const bool ok = relax(in, moved);
                say(r, ok ? "closed" : "contradicts the others", ask);
                if (ok) {
                    for (size_t k = 0; k < in.size(); k++) node_[(size_t)in[k]] = moved[k];
                    st_.closed++;
                    more = true;
                } else {
                    state_[(size_t)r] = Refused;
                    st_.contradicted++;
                }
                mine.erase(std::find(mine.begin(), mine.end(), r));
            }
        }
    }

    // Once the loops hold a chunk together, places are matched again by all
    // they show: what lands about where the track now has it is no look-alike,
    // those being further off than that, and says better where it is.
    void settle(int chunk) {
        std::vector<int> in;
        for (int i = 0; i < n_; i++)
            if (chunk_[(size_t)i] == chunk) in.push_back(i);
        bool any = false;
        for (int r = 0; r < (int)runs_.size(); r++) any = any || (state_[(size_t)r] == Closed && within(r, chunk));
        if (!any || in.size() < 6) return;
        for (int round = 0; round < 2; round++) {
            std::vector<std::vector<Sighting>> found(in.size());
            bacpu::Pool::get().run((int)in.size(), [&](int k, int) {
                const int q = in[(size_t)k];
                const TrackedFrame& f = frameOf(q);
                const ChainNode& b = node_[(size_t)q];
                std::vector<std::pair<double, int>> close_by;
                for (int j = 0; j < k; j++) {
                    const int p = in[(size_t)j];
                    if (!old(p, q)) continue;
                    const double off = (node_[(size_t)p].p - b.p).norm() / std::max(1e-9, f.depth * b.scale);
                    const double turn = rig_.full_sphere ? 0 : so3Log(mul(transpose(node_[(size_t)p].Q), b.Q)).norm();
                    if (off < 0.6 && turn < 40 * kDeg) close_by.push_back({off + turn, p});
                }
                std::sort(close_by.begin(), close_by.end());
                std::vector<int> cand;
                for (const auto& o : close_by) {
                    if (cand.size() >= 4) break;
                    if (std::all_of(cand.begin(), cand.end(), [&](int c) { return std::abs(c - o.second) > 3; }))
                        cand.push_back(o.second);
                }
                for (int p : cand) {
                    const Sighting s = sight(q, p, true);
                    if (s.hits < opt_.min_hits || s.support < opt_.min_support || s.coverage < opt_.min_coverage) continue;
                    Mat3 Q;
                    Vec3 c;
                    placed(s, Q, c);
                    if ((c - b.p).norm() > opt_.settled * frameOf(p).depth * node_[(size_t)p].scale) continue;
                    if (so3Log(mul(Q, transpose(b.Q))).norm() > opt_.settled_deg * kDeg) continue;
                    found[(size_t)k].push_back(s);
                }
            });
            // The first round's runs stay; this one's stand in for the last's.
            if (settled_ >= 0 && chunk_[(size_t)seen_[(size_t)runs_[(size_t)settled_].seen.front()].q] == chunk)
                state_[(size_t)settled_] = Refused;
            Run r;
            for (const auto& v : found)
                for (const Sighting& s : v) {
                    r.seen.push_back((int)seen_.size());
                    seen_.push_back(s);
                }
            if (r.seen.empty()) return;
            const int id = (int)runs_.size();
            runs_.push_back(r);
            state_.push_back(Closed);
            ask_.push_back(0);
            rivals_.emplace_back();
            std::vector<ChainNode> moved;
            if (!relax(in, moved)) {
                state_[(size_t)id] = Refused;
                return;
            }
            for (size_t k = 0; k < in.size(); k++) node_[(size_t)in[k]] = moved[k];
            settled_ = id;
            st_.settled = (int)r.seen.size();
        }
    }

    bool within(int r, int chunk) const {
        const Sighting& s = seen_[(size_t)runs_[(size_t)r].seen.front()];
        return chunk_[(size_t)s.p] == chunk && chunk_[(size_t)s.q] == chunk;
    }

    // Another place that may be the one as well, and fits about as well:
    // neither is believed.
    bool rivalled(int r) const {
        for (int o : rivals_[(size_t)r])
            if (state_[(size_t)o] != Refused && ask_[(size_t)o] <= 1 &&
                runs_[(size_t)o].weight >= opt_.rival * runs_[(size_t)r].weight)
                return true;
        return false;
    }

    // ---- chunks laid on earlier ones ----------------------------------------

    // The camera's usual pace in a chunk, its units a second.
    double pace(int chunk) const {
        std::vector<double> v;
        for (int i = 0; i + 1 < n_; i++) {
            if (chunk_[(size_t)i] != chunk || chunk_[(size_t)i + 1] != chunk) continue;
            const double dt = frameOf(i + 1).t - frameOf(i).t;
            if (dt > 0) v.push_back((node_[(size_t)i + 1].p - node_[(size_t)i].p).norm() / dt);
        }
        return median(v);
    }

    void join(std::vector<std::vector<Vec3>>& points, std::vector<std::vector<uint32_t>>& slots,
              std::vector<std::vector<uint32_t>>& ids) {
        for (;;) {
            // Per pair of chunks, the runs across; the heaviest pair first.
            std::map<std::pair<int, int>, std::vector<int>> across;
            for (int r = 0; r < (int)runs_.size(); r++) {
                if (state_[(size_t)r] != Open) continue;
                const Sighting& s = seen_[(size_t)runs_[(size_t)r].seen.front()];
                const int a = chunk_[(size_t)s.p], b = chunk_[(size_t)s.q];
                if (a != b && firm(a) == firm(b)) across[{a, b}].push_back(r);
            }
            int best = -1;
            for (const auto& kv : across)
                for (int r : kv.second) {
                    double why = 0;
                    if (!joinable(r, kv.second, why)) continue;
                    if (best < 0 || runs_[(size_t)r].weight > runs_[(size_t)best].weight) best = r;
                }
            if (best < 0) return;
            lay(best, points, slots, ids);
        }
    }

    // Whether run `r` may lay its later chunk on its earlier one: the camera
    // went on from where it was lost, and no other run says otherwise as loudly.
    bool joinable(int r, const std::vector<int>& others, double& why) const {
        const Run& run = runs_[(size_t)r];
        const Sighting& s = seen_[(size_t)run.seen[run.seen.size() / 2]];
        const int a = chunk_[(size_t)s.p], b = chunk_[(size_t)s.q];
        Mat3 W;
        Vec3 t;
        double scale = 1;
        across(r, W, t, scale);
        if (firm(a)) {
            const Vec3 w = so3Log(W);
            why = std::max(std::hypot(w.x, w.y) / (3.0 * kDeg), std::fabs(scale - 1) / 0.1);
            if (why > 1) return false;
        }
        int end = -1, begin = -1;   // the places either side of the break
        for (int i = 0; i < n_; i++) {
            if (chunk_[(size_t)i] == a && frameOf(i).t < frameOf(s.q).t) end = i;
            if (chunk_[(size_t)i] == b && begin < 0) begin = i;
        }
        if (end < 0 || begin < 0) return false;
        const double use = firm(a) ? 1.0 : scale;
        const Vec3 from = node_[(size_t)end].p, to = mul(W, node_[(size_t)begin].p) * use + t;
        const TrackDrift& d = drift(a);
        const double gap = std::max(0.0, frameOf(begin).t - frameOf(end).t);
        const double walked = std::fabs(frameOf(end).path - frameOf(s.p).path) + use * std::fabs(frameOf(s.q).path - frameOf(begin).path);
        const double may = frameOf(end).depth + 2.5 * pace(a) * gap + opt_.sigmas * (d.rate * walked + d.step * std::sqrt(walked * frameOf(end).depth));
        why = std::max(why, (to - from).norm() / std::max(1e-9, may));
        if (why > 1) return false;
        for (int o : others) {
            if (o == r) continue;
            Mat3 Wo;
            Vec3 to2;
            double so = 1;
            across(o, Wo, to2, so);
            const Vec3 c = node_[(size_t)s.q].p;
            const bool same = ((mul(W, c) * use + t) - (mul(Wo, c) * (firm(a) ? 1.0 : so) + to2)).norm() <=
                                  2 * frameOf(s.p).depth + d.rate * walked && so3Log(mul(W, transpose(Wo))).norm() < 20 * kDeg;
            if (!same && runs_[(size_t)o].weight >= opt_.rival * run.weight) return false;
        }
        return true;
    }

    // The later chunk's world into the earlier one's, by a run between them.
    void across(int r, Mat3& W, Vec3& t, double& scale) const {
        const Run& run = runs_[(size_t)r];
        const Sighting &s = seen_[(size_t)run.seen[run.seen.size() / 2]], &x = seen_[(size_t)run.seen.front()],
                       &y = seen_[(size_t)run.seen.back()];
        Mat3 Q, Q2;
        Vec3 c, cx, cy;
        placed(s, Q, c);
        placed(x, Q2, cx);
        placed(y, Q2, cy);
        std::vector<double> said;
        for (int k : run.seen)
            if (seen_[(size_t)k].scale > 0)
                said.push_back(seen_[(size_t)k].scale * node_[(size_t)seen_[(size_t)k].p].scale / node_[(size_t)seen_[(size_t)k].q].scale);
        const double was = (node_[(size_t)y.q].p - node_[(size_t)x.q].p).norm();
        scale = !said.empty() ? median(said) : was > 0.3 * frameOf(s.q).depth ? (cy - cx).norm() / was : 1.0;
        W = mul(Q, transpose(node_[(size_t)s.q].Q));
        const double use = firm(chunk_[(size_t)s.p]) ? 1.0 : scale;
        t = c - mul(W, node_[(size_t)s.q].p) * use;
    }

    void lay(int r, std::vector<std::vector<Vec3>>& points, std::vector<std::vector<uint32_t>>& slots,
             std::vector<std::vector<uint32_t>>& ids) {
        const Sighting& s = seen_[(size_t)runs_[(size_t)r].seen.front()];
        const int a = chunk_[(size_t)s.p], b = chunk_[(size_t)s.q];
        Mat3 W;
        Vec3 t;
        double scale = 1;
        across(r, W, t, scale);
        if (firm(a)) scale = 1;
        say(r, "chunk laid on an earlier one", 0);
        // b's frames follow what its places have moved by in rewrite().
        const size_t first_slot = tr_.chunks[(size_t)b].first;
        layChunk(tr_, {points, slots, ids}, a, b, W, t, scale);
        // Sightings of b's places are stated in b's unit.
        for (Sighting& e : seen_) {
            if (chunk_[(size_t)e.p] == b) e.step = e.step * scale, e.scale *= scale;
            if (chunk_[(size_t)e.q] == b) e.scale /= scale;
        }
        bool first = true;
        for (int i = 0; i < n_; i++) {
            if (chunk_[(size_t)i] != b) continue;
            for (std::vector<ChainNode>* v : {&node_, &start_}) {
                ChainNode& n = (*v)[(size_t)i];
                n.Q = mul(W, n.Q);
                n.p = mul(W, n.p) * scale + t;
            }
            chunk_[(size_t)i] = a;
            if (first) {
                joint_[(size_t)i] = 1;
                begins_[(size_t)i] = first_slot;
            }
            first = false;
        }
        st_.joined++;
        closeWithin(a);
    }

    // ---- what the frames make of it -------------------------------------------

    void rewrite(std::vector<std::vector<Vec3>>& points, std::vector<std::vector<uint32_t>>& slots) {
        for (int i = 0; i < n_; i++)
            st_.moved = std::max(st_.moved, (node_[(size_t)i].p - start_[(size_t)i].p).norm() / std::max(1e-9f, frameOf(i).depth));
        if (st_.closed + st_.joined == 0) return;
        // A frame moves with the places either side of it, by its share of each.
        struct Between {
            int a, b;
            double u;
        };
        auto between = [&](size_t slot, int chunk) {
            Between out{-1, -1, 0};
            size_t lo = 0, hi = places_.size();
            while (lo < hi) {
                const size_t mid = (lo + hi) / 2;
                if (places_[mid].slot <= slot) lo = mid + 1;
                else hi = mid;
            }
            for (int i = (int)lo - 1; i >= 0 && out.a < 0; i--) if (chunk_[(size_t)i] == chunk) out.a = i;
            for (int i = (int)lo; i < n_ && out.b < 0; i++) if (chunk_[(size_t)i] == chunk) out.b = i;
            // Across a break a frame goes with its own side.
            if (out.a >= 0 && out.b >= 0 && joint_[(size_t)out.b])
                (slot < begins_[(size_t)out.b] ? out.b : out.a) = -1;
            if (out.a >= 0 && out.b >= 0) {
                const double t0 = (double)places_[(size_t)out.a].slot, t1 = (double)places_[(size_t)out.b].slot;
                out.u = ((double)slot - t0) / std::max(1.0, t1 - t0);
            }
            return out;
        };
        auto by = [&](int i, const Vec3& x) {
            const ChainNode &n = node_[(size_t)i], &s = start_[(size_t)i];
            return n.p + mul(n.Q, mul(transpose(s.Q), x - s.p)) * n.scale;
        };
        auto carry = [&](const Between& w, const Vec3& x) {
            if (w.a < 0) return by(w.b, x);
            if (w.b < 0) return by(w.a, x);
            return by(w.a, x) * (1 - w.u) + by(w.b, x) * w.u;
        };
        std::vector<double> path(tr_.chunks.size(), 0), was(tr_.chunks.size(), 0);
        for (size_t s = 0; s < tr_.frames.size(); s++) {
            TrackedFrame& f = tr_.frames[s];
            if (f.chunk < 0) continue;
            const Between w = between(s, f.chunk);
            if (w.a < 0 && w.b < 0) continue;
            f.c = carry(w, f.c);
            auto turn = [&](int i) { return so3Log(mul(node_[(size_t)i].Q, transpose(start_[(size_t)i].Q))); };
            const Vec3 r = w.a < 0 ? turn(w.b) : w.b < 0 ? turn(w.a) : turn(w.a) * (1 - w.u) + turn(w.b) * w.u;
            f.R = mul(f.R, transpose(so3Exp(r)));
            const double sa = w.a >= 0 ? node_[(size_t)w.a].scale : node_[(size_t)w.b].scale;
            const double sb = w.b >= 0 ? node_[(size_t)w.b].scale : sa, scale = sa * (1 - w.u) + sb * w.u;
            f.depth = (float)(f.depth * scale);
            f.near_depth = (float)(f.near_depth * scale);
            const double raw = f.path;
            path[(size_t)f.chunk] += std::max(0.0, raw - was[(size_t)f.chunk]) * scale;
            was[(size_t)f.chunk] = raw;
            f.path = path[(size_t)f.chunk];
        }
        for (size_t c = 0; c < points.size(); c++)
            for (size_t i = 0; i < points[c].size() && i < slots[c].size(); i++) {
                const Between w = between(slots[c][i], (int)c);
                if (w.a >= 0 || w.b >= 0) points[c][i] = carry(w, points[c][i]);
            }
    }

    Trajectory& tr_;
    const TrackRig& rig_;
    const std::vector<TrackPlace>& places_;
    const TrackLoopOptions& opt_;
    const int n_;
    TrackLoopStats st_;
    Words words_;
    std::vector<int> chunk_;                  // per place
    std::vector<ChainNode> start_, node_;     // per place: as tracked, and as closed so far
    std::vector<uint8_t> joint_;              // a chunk laid on an earlier one begins here,
    std::vector<size_t> begins_;              // ... with this slot
    std::vector<std::vector<Mark>> marks_;
    // Per place and keypoint, over its lenses: its kind, and its words.
    std::vector<std::vector<int>> kind_;
    std::vector<std::vector<std::array<int, Words::kNear>>> word_;
    std::vector<std::vector<std::pair<int, int>>> in_word_;   // the marks of each word: place, mark
    std::vector<Sighting> seen_;
    std::vector<Run> runs_;
    std::vector<uint8_t> state_;
    std::vector<double> ask_;                 // per run, asks() when last looked at
    std::vector<std::vector<int>> rivals_;
    int settled_ = -1;                        // the run settle() made last
};

}  // namespace

TrackLoopStats closeTrackLoops(Trajectory& tr, std::vector<std::vector<Vec3>>& points,
                               std::vector<std::vector<uint32_t>>& point_slots,
                               std::vector<std::vector<uint32_t>>& point_ids, const TrackRig& rig,
                               const std::vector<TrackPlace>& places, const TrackLoopOptions& opt) {
    ChunkClouds clouds{points, point_slots, point_ids};
    clouds.resize(tr.chunks.size());
    const TrackLoopStats st = Closing(tr, rig, places, opt).run(points, point_slots, point_ids);
    if (st.joined) dropEmptyChunks(tr, clouds);
    return st;
}

}  // namespace sfm::slam
