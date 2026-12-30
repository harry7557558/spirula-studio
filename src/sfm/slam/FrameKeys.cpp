// FrameKeys.cpp -- see FrameKeys.h.

#include "sfm/slam/FrameKeys.h"

#include <cmath>

#include "sfm/ba/CpuParallel.h"
#include "sfm/core/Pose.h"
#include "sfm/geometry/AbsolutePose.h"
#include "sfm/slam/LocalBundle.h"

namespace sfm::slam {

namespace {

constexpr int kAlike2 = 250 * 250;      // the most a match's descriptors are apart
constexpr double kRatio2 = 0.8 * 0.8;   // ... and against the next best place's

double angleOf(const Vec3& a, const Vec3& b) { return std::atan2(a.cross(b).norm(), a.dot(b)); }

bool onMask(const TrackLens& l, Pt p) {
    const int x = (int)std::lround(p.x), y = (int)std::lround(p.y);
    if (x < 0 || y < 0 || x >= l.cam.width || y >= l.cam.height) return false;
    return l.mask.empty() || l.mask[(size_t)y * l.cam.width + x];
}

// The one keypoint each point is best seen at, one point a keypoint.
void onePerKey(const std::vector<FrameKeys>& keys, std::vector<KeyHit>& hits, const std::vector<int>& dist) {
    std::vector<size_t> order(hits.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return dist[a] != dist[b] ? dist[a] < dist[b] : a < b;
    });
    std::vector<std::vector<uint8_t>> used(keys.size());
    for (size_t l = 0; l < keys.size(); l++) used[l].assign((size_t)keys[l].size(), 0);
    std::vector<KeyHit> out;
    for (size_t i : order) {
        uint8_t& u = used[(size_t)hits[i].lens][(size_t)hits[i].key];
        if (u) continue;
        u = 1;
        out.push_back(hits[i]);
    }
    hits.swap(out);
}

// Which part of the view a rig direction is in, of 6 x 4 about the first axis.
int sector(const Vec3& d) {
    const double az = std::atan2(d.x, d.z) / (2 * M_PI) + 0.5;
    const double el = std::asin(std::max(-1.0, std::min(1.0, d.y / d.norm()))) / M_PI + 0.5;
    return std::min(3, (int)(el * 4)) * 6 + std::min(5, (int)(az * 6));
}

}  // namespace

int keyDistance2(const uint8_t* a, const uint8_t* b) {
    int s = 0;
    for (int k = 0; k < kKeyDim; k++) {
        const int e = (int)a[k] - (int)b[k];
        s += e * e;
    }
    return s;
}

void FrameKeys::bin() {
    cols_ = std::max(1, width / kCell + 1);
    rows_ = std::max(1, height / kCell + 1);
    head_.assign((size_t)cols_ * rows_, -1);
    next_.assign(at.size(), -1);
    for (int i = size(); i-- > 0;) {
        const int x = std::min(cols_ - 1, std::max(0, (int)(at[(size_t)i].x / kCell)));
        const int y = std::min(rows_ - 1, std::max(0, (int)(at[(size_t)i].y / kCell)));
        int& h = head_[(size_t)y * cols_ + x];
        next_[(size_t)i] = h;
        h = i;
    }
}

int FrameKeys::nearest(Pt p, float r) const {
    int out = -1;
    float d = 1e30f;
    around(p, r, [&](int i, float d2) {
        if (d2 < d || (d2 == d && i < out)) d = d2, out = i;
    });
    return out;
}

int FrameKeys::best(Pt p, float r, const uint8_t* d, int& dist2) const {
    int first = -1, d1 = kAlike2 + 1;
    around(p, r, [&](int i, float) {
        const int e = keyDistance2(d, key(i));
        if (e < d1 || (e == d1 && i < first)) d1 = e, first = i;
    });
    if (first < 0) return -1;
    bool alone = true;
    const Pt a = at[(size_t)first];
    around(p, r, [&](int i, float) {
        if (!alone || i == first) return;
        const float dx = at[(size_t)i].x - a.x, dy = at[(size_t)i].y - a.y;
        if (dx * dx + dy * dy > 4.0f && d1 > kRatio2 * keyDistance2(d, key(i))) alone = false;
    });
    dist2 = d1;
    return alone ? first : -1;
}

void FrameKeys::spaced(const std::vector<Pt>& taken, int spacing, int max_count, std::vector<Pt>& out) const {
    const int nx = width / spacing + 1, ny = height / spacing + 1;
    std::vector<uint8_t> full((size_t)nx * ny, 0);
    auto cell = [&](Pt p) -> uint8_t& {
        const int x = std::min(nx - 1, std::max(0, (int)(p.x / spacing)));
        return full[(size_t)std::min(ny - 1, std::max(0, (int)(p.y / spacing))) * nx + x];
    };
    for (const Pt& p : taken) cell(p) = 1;
    std::vector<int> order((size_t)size());
    for (int i = 0; i < size(); i++) order[(size_t)i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return scale[(size_t)a] != scale[(size_t)b] ? scale[(size_t)a] < scale[(size_t)b] : a < b;
    });
    for (int i : order) {
        if ((int)out.size() >= max_count) return;
        if (scale[(size_t)i] < 1.6f || cell(at[(size_t)i])) continue;
        cell(at[(size_t)i]) = 1;
        out.push_back(at[(size_t)i]);
    }
}

FrameKeys FrameKeys::thinned(int count) const {
    if (size() <= count) return *this;
    // Cells that hold about two each; the largest of every cell, then the next.
    const double side = std::sqrt((double)width * height * 2.0 / std::max(1, count));
    const int nx = std::max(1, (int)(width / side)), ny = std::max(1, (int)(height / side));
    std::vector<std::vector<int>> cell((size_t)nx * ny);
    for (int i = 0; i < size(); i++) {
        const int x = std::min(nx - 1, std::max(0, (int)(at[(size_t)i].x * nx / width)));
        const int y = std::min(ny - 1, std::max(0, (int)(at[(size_t)i].y * ny / height)));
        cell[(size_t)y * nx + x].push_back(i);
    }
    std::vector<int> take;
    for (auto& c : cell)
        std::sort(c.begin(), c.end(), [&](int a, int b) {
            return scale[(size_t)a] != scale[(size_t)b] ? scale[(size_t)a] > scale[(size_t)b] : a < b;
        });
    for (size_t rank = 0; (int)take.size() < count; rank++)
        for (const auto& c : cell)
            if (rank < c.size() && (int)take.size() < count) take.push_back(c[rank]);
    std::sort(take.begin(), take.end());
    FrameKeys out;
    out.width = width;
    out.height = height;
    for (int i : take) {
        out.at.push_back(at[(size_t)i]);
        out.scale.push_back(scale[(size_t)i]);
        out.desc.insert(out.desc.end(), key(i), key(i) + kKeyDim);
    }
    out.bin();
    return out;
}

std::vector<KeyShift> matchFrames(const TrackLens& lens, const FrameKeys& a, const FrameKeys& b,
                                  const Mat3& turn, float reach) {
    std::vector<int> to((size_t)a.size(), -1), dist((size_t)a.size(), 0);
    bacpu::Pool::get().run((a.size() + 63) / 64, [&](int t, int) {
        for (int i = t * 64; i < std::min(a.size(), (t + 1) * 64); i++) {
            Pt at;
            if (!lens.project(mul(turn, lens.bearing(a.at[(size_t)i])), at)) continue;
            to[(size_t)i] = b.best(at, reach, a.key(i), dist[(size_t)i]);
        }
    });
    // One of `a` for each of `b`: its best.
    std::vector<int> back((size_t)b.size(), -1);
    for (int i = 0; i < a.size(); i++) {
        if (to[(size_t)i] < 0) continue;
        int& m = back[(size_t)to[(size_t)i]];
        if (m < 0 || dist[(size_t)i] < dist[(size_t)m]) m = i;
    }
    std::vector<KeyShift> out;
    for (int j = 0; j < b.size(); j++) {
        if (back[(size_t)j] < 0) continue;
        const Pt p = a.at[(size_t)back[(size_t)j]], q = b.at[(size_t)j];
        out.push_back({p, {q.x - p.x, q.y - p.y}});
    }
    return out;
}

bool shiftAt(const std::vector<KeyShift>& shifts, Pt p, Pt& by, bool& exact) {
    constexpr int kFew = 5;
    std::pair<float, int> few[kFew];
    int n = 0;
    for (size_t i = 0; i < shifts.size(); i++) {
        const float dx = shifts[i].from.x - p.x, dy = shifts[i].from.y - p.y, d = dx * dx + dy * dy;
        if (d > 60 * 60 || (n == kFew && d >= few[n - 1].first)) continue;
        int k = n < kFew ? n++ : n - 1;
        for (; k > 0 && few[k - 1].first > d; k--) few[k] = few[k - 1];
        few[k] = {d, (int)i};
    }
    if (n < 3) return false;
    // Insertion, not std::sort: GCC 14 flags its large-range branch on a 5-array.
    float x[kFew], y[kFew];
    for (int k = 0; k < n; k++) {
        const Pt s = shifts[(size_t)few[k].second].by;
        int i = k, j = k;
        for (; i > 0 && x[i - 1] > s.x; i--) x[i] = x[i - 1];
        for (; j > 0 && y[j - 1] > s.y; j--) y[j] = y[j - 1];
        x[i] = s.x, y[j] = s.y;
    }
    by = {x[n / 2], y[n / 2]};
    const Pt own = shifts[(size_t)few[0].second].by;
    exact = few[0].first <= 1.5f * 1.5f && std::hypot(own.x - by.x, own.y - by.y) < 12;
    if (exact) by = own;
    return true;
}

std::vector<Landmark> matchViews(const TrackRig& rig, const KeyView& a, const KeyView& b,
                                 const KeyMatchOptions& opt) {
    std::vector<Landmark> out;
    if (!a.keys || !b.keys) return out;
    const Mat3 R_ba = mul(b.R, transpose(a.R));
    const Vec3 base = mul(b.R, a.c - b.c);   // a's centre as b has it
    const double len = base.norm(), depth = std::max(a.depth, b.depth);
    if (!(len > 0) || !(depth > 0)) return out;
    const double tol = opt.error_px * opt.sigma;
    std::vector<KeyHit> hits;
    std::vector<int> dist;
    std::vector<Landmark> made;
    for (size_t la = 0; la < a.keys->size(); la++) {
        const FrameKeys& ka = (*a.keys)[la];
        for (int i = 0; i < ka.size(); i++) {
            const Vec3 ba = rig.lens[la].bearing(ka.at[(size_t)i]);
            const Vec3 far_off = mul(R_ba, ba);
            // From infinity to a quarter of the usual depth, the way it may lie.
            const Vec3 mid = base + far_off * (0.6 * depth), close = base + far_off * (0.25 * depth);
            for (size_t lb = 0; lb < b.keys->size(); lb++) {
                const TrackLens& l = rig.lens[lb];
                Pt p0, p1;
                if (!l.project(mid, p1) || !l.project(far_off, p0)) continue;
                Pt pc = p1;
                l.project(close, pc);
                const Pt at{0.5f * (p0.x + pc.x), 0.5f * (p0.y + pc.y)};
                const float r = std::min(90.0f, 0.5f * std::hypot(p0.x - pc.x, p0.y - pc.y) + 4.0f);
                int d2 = 0;
                const int j = (*b.keys)[lb].best(at, r, ka.key(i), d2);
                if (j < 0) continue;
                const Vec3 bb = l.bearing((*b.keys)[lb].at[(size_t)j]);
                const double par = angleOf(far_off, bb);
                if (par < opt.min_parallax) continue;
                // The nearest approach of the two rays, in b's frame.
                const double c = far_off.dot(bb), den = 1.0 - c * c;
                const double s = (c * bb.dot(base) - far_off.dot(base)) / den;
                const double u = (bb.dot(base) - c * far_off.dot(base)) / den;
                if (!(s > 0) || !(u > 0)) continue;
                const Vec3 X = ((base + far_off * s) + bb * u) * 0.5;
                if (angleOf(X, bb) > tol || angleOf(X - base, far_off) > tol) continue;
                Landmark m;
                m.X = mul(transpose(b.R), X) + b.c;
                m.lens = (int)la;
                m.key = i;
                m.lens2 = (int)lb;
                m.key2 = j;
                m.parallax = par;
                hits.push_back({(int)made.size(), (int)lb, j});
                dist.push_back(d2);
                made.push_back(m);
                break;
            }
        }
    }
    onePerKey(*b.keys, hits, dist);
    std::sort(hits.begin(), hits.end(), [](const KeyHit& x, const KeyHit& y) { return x.point < y.point; });
    for (const KeyHit& h : hits) out.push_back(made[(size_t)h.point]);
    return out;
}

namespace {

// Known points looked for within `reach` pixels of where a pose puts them.
void look(const TrackRig& rig, const std::vector<KnownPoint>& points, const std::vector<FrameKeys>& keys,
          const Mat3& R, const Vec3& c, float reach, std::vector<KeyHit>& hits) {
    hits.clear();
    std::vector<int> dist;
    for (size_t p = 0; p < points.size(); p++) {
        const Vec3 d = mul(R, points[p].X - c);
        for (size_t l = 0; l < keys.size(); l++) {
            Pt at;
            if (!rig.lens[l].project(d, at)) continue;
            int d2 = 0;
            const int j = keys[l].best(at, reach, points[p].key, d2);
            if (j < 0) continue;
            hits.push_back({(int)p, (int)l, j});
            dist.push_back(d2);
            break;
        }
    }
    onePerKey(keys, hits, dist);
}

// Keeps what agrees with the pose, and says what else it ought to have seen.
void judge(const TrackRig& rig, const std::vector<KnownPoint>& points, const std::vector<FrameKeys>& keys,
           const KeyPoseOptions& opt, KeyPose& out) {
    const double tol = opt.error_px * opt.sigma;
    int due[24] = {0}, seen[24] = {0};
    std::vector<uint8_t> agrees(points.size(), 0);
    std::vector<KeyHit> kept;
    for (const KeyHit& h : out.hits) {
        const Vec3 d = mul(out.R, points[(size_t)h.point].X - out.c);
        const Vec3 b = rig.lens[(size_t)h.lens].bearing(keys[(size_t)h.lens].at[(size_t)h.key]);
        if (d.dot(b) <= 0 || angleOf(d, b) > tol) continue;
        agrees[(size_t)h.point] = 1;
        kept.push_back(h);
    }
    out.hits.swap(kept);
    out.due = 0;
    for (size_t p = 0; p < points.size(); p++) {
        const KnownPoint& k = points[p];
        const Vec3 off = out.c - k.X;
        const double range = off.norm();
        // Seen from nearly the same side and as far away, or it may look otherwise.
        if (!agrees[p] && (k.from.dot(off) < 0.87 * range || range > 1.6 * k.range || k.range > 1.6 * range)) continue;
        const Vec3 d = mul(out.R, k.X - out.c);
        bool in = agrees[p] != 0;
        for (size_t l = 0; l < rig.lens.size() && !in; l++) {
            Pt at;
            in = rig.lens[l].project(d, at) && onMask(rig.lens[l], at);
        }
        if (!in) continue;
        out.due++;
        due[sector(d)]++;
        seen[sector(d)] += agrees[p];
    }
    int parts = 0, filled = 0;
    const double usual = out.support();
    for (int s = 0; s < 24; s++) {
        if (due[s] < 8) continue;
        parts++;
        filled += seen[s] >= 2 && seen[s] >= 0.35 * usual * due[s] ? 1 : 0;
    }
    out.coverage = parts > 0 ? (double)filled / parts : 0;
}

bool settle(const TrackRig& rig, const std::vector<KnownPoint>& points, const std::vector<FrameKeys>& keys,
            const KeyPoseOptions& opt, KeyPose& out) {
    for (float reach : {8.0f, 4.0f}) {
        look(rig, points, keys, out.R, out.c, reach, out.hits);
        if ((int)out.hits.size() < opt.min_hits) return false;
        std::vector<Vec3> X;
        std::vector<BundleObs> obs;
        for (const KeyHit& h : out.hits) {
            BundleObs o;
            o.point = (int)X.size();
            o.b = rig.lens[(size_t)h.lens].bearing(keys[(size_t)h.lens].at[(size_t)h.key]);
            o.sigma = (float)opt.sigma;
            X.push_back(points[(size_t)h.point].X);
            obs.push_back(o);
        }
        BundleFrame f;
        f.R = out.R;
        f.c = out.c;
        refineFramePose(f, X, obs, f.R, 0.0, 1.0, 10);
        out.R = f.R;
        out.c = f.c;
    }
    judge(rig, points, keys, opt, out);
    return (int)out.hits.size() >= opt.min_hits;
}

}  // namespace

KeyPose poseOnMatches(const TrackRig& rig, const std::vector<KnownPoint>& points,
                      const std::vector<FrameKeys>& keys, const std::vector<KeyHit>& matches,
                      const KeyPoseOptions& opt) {
    KeyPose out;
    out.offered = (int)matches.size();
    if (out.offered < opt.min_hits) return out;
    std::vector<Vec3> X, b;
    for (const KeyHit& h : matches) {
        X.push_back(points[(size_t)h.point].X);
        b.push_back(rig.lens[(size_t)h.lens].bearing(keys[(size_t)h.lens].at[(size_t)h.key]));
    }
    const PnPResult r = ransacPnP(X, b, 1.0 / opt.sigma, 2.0 * opt.error_px, opt.seed, 1000);
    if (!r.success || r.num_inliers < std::max(8, opt.min_hits / 2)) return out;
    out.R = r.pose.R;
    out.c = cameraCenter(r.pose);
    out.ok = settle(rig, points, keys, opt, out);
    return out;
}

KeyPose poseOnPoints(const TrackRig& rig, const std::vector<KnownPoint>& points,
                     const std::vector<FrameKeys>& keys, const KeyPoseOptions& opt) {
    std::vector<KeyHit> hits;
    if (opt.guided) {
        look(rig, points, keys, opt.R, opt.c, opt.reach > 0 ? opt.reach : 1e4f, hits);
    } else {
        // Each point against every keypoint: the best, plainly better than the next.
        std::vector<int> dist;
        for (size_t p = 0; p < points.size(); p++) {
            int d1 = kAlike2 + 1, d2 = INT32_MAX, lens = -1, key = -1;
            for (size_t l = 0; l < keys.size(); l++)
                for (int i = 0; i < keys[l].size(); i++) {
                    const int e = keyDistance2(points[p].key, keys[l].key(i));
                    if (e < d1) {
                        const bool same = key >= 0 && lens == (int)l && std::hypot(keys[l].at[(size_t)i].x - keys[l].at[(size_t)key].x,
                                                                       keys[l].at[(size_t)i].y - keys[l].at[(size_t)key].y) < 2;
                        if (!same) d2 = d1;
                        d1 = e;
                        lens = (int)l;
                        key = i;
                    } else if (e < d2 && (lens != (int)l || std::hypot(keys[l].at[(size_t)i].x - keys[l].at[(size_t)key].x,
                                                                       keys[l].at[(size_t)i].y - keys[l].at[(size_t)key].y) >= 2)) {
                        d2 = e;
                    }
                }
            if (key < 0 || d1 > kRatio2 * d2) continue;
            hits.push_back({(int)p, lens, key});
            dist.push_back(d1);
        }
        onePerKey(keys, hits, dist);
    }
    return poseOnMatches(rig, points, keys, hits, opt);
}

}  // namespace sfm::slam
