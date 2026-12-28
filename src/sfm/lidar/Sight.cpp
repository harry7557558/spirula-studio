#include "sfm/lidar/Sight.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "sfm/ba/CpuParallel.h"

namespace sfm::lidar {

namespace {

float quantile(std::vector<float>& v, double share) {
    if (v.empty()) return 0;
    const size_t k = std::min(v.size() - 1, (size_t)((double)v.size() * share));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)k, v.end());
    return v[k];
}

}  // namespace

bool castRay(const OdometryMap& map, const Spacing& spacing, const Vec3& o, const Vec3& dir, double reach,
             Vec3& X, float n[3], float& d) {
    if (map.size() < 5) return false;
    // Nearer than this is the rig itself; further than `bound` from any point is open space.
    const double nearest = 0.3;
    const float bound = 6.0f;
    double t = nearest;
    for (int step = 0; step < 96 && t < reach; step++) {
        const Vec3 q = o + dir * t;
        const float qf[3] = {(float)q.x, (float)q.y, (float)q.z};
        const float thr = std::max(0.15f, 0.6f * spacing.at((float)t));
        Nearest one(1, bound * bound);
        map.forest.nearest(qf, one);
        const double dist = one.count ? std::sqrt((double)one.d2[0]) : (double)bound;
        // No point within `thr` of the ray lies nearer along it than this step.
        if (dist > thr) {
            t += std::max(0.5 * (double)thr, dist - thr);
            continue;
        }
        float near2 = 0;
        if (mapPlane(map, qf, 4.0f * thr, nullptr, n, d, near2)) {
            const Vec3 nn{n[0], n[1], n[2]};
            const double facing = nn.dot(dir);
            // A surface met edge-on is not placed: its depth would be anyone's guess.
            const double at = std::fabs(facing) > 0.15 ? -(nn.dot(o) + d) / facing : -1.0;
            if (at > nearest && std::fabs(at - t) < 2.0 * thr) {
                X = o + dir * at;
                return true;
            }
        }
        t += 0.5 * thr;
    }
    return false;
}

Sight::Sight(std::vector<Eye> eyes, const SightOptions& opt) : eyes_(std::move(eyes)), opt_(opt) {
    state_.resize(eyes_.size());
    for (Eye& e : eyes_) {
        const size_t px = (size_t)e.lens.cam.width * (size_t)e.lens.cam.height;
        if (e.lens.mask.size() != px) e.lens.mask.assign(px, 1);
    }
}

void Sight::push(int eye, int64_t index, double stamp, const uint8_t* grey) {
    if (eye < 0 || eye >= (int)eyes_.size() || !grey) return;
    const Camera& cam = eyes_[(size_t)eye].lens.cam;
    Frame f;
    f.eye = eye;
    f.index = index;
    f.t = stamp + eyes_[(size_t)eye].lag;
    f.pyramid.build(grey, cam.width, cam.height, 4);
    auto at = std::upper_bound(pending_.begin(), pending_.end(), f.t,
                               [](double t, const Frame& x) { return t < x.t; });
    pending_.insert(at, std::move(f));
}

void Sight::see(Frame& f, const Mat3& R, const Vec3& p) {
    State& e = state_[(size_t)f.eye];
    const slam::TrackLens& L = eyes_[(size_t)f.eye].lens;
    const int w = L.cam.width, h = L.cam.height;
    const Mat3 Rt = transpose(R);
    const Mat3 Rc = mul(R, L.R);
    const Vec3 oc = p + mul(R, L.t);
    Glance g;
    g.eye = f.eye;
    g.index = f.index;
    g.t = f.t;
    if (e.any && !e.corners.empty()) {
        const size_t n = e.corners.size();
        std::vector<slam::Pt> from(n), to(n);
        std::vector<uint8_t> ok;
        // A placed corner is looked for where its place projects; another
        // where the turn since the last frame alone would put it.
        const Mat3 turn = mul(L.R, mul(transpose(Rc), e.R_last));
        for (size_t i = 0; i < n; i++) {
            const Corner& c = e.corners[i];
            from[i] = c.at;
            const Vec3 dir = c.placed ? mul(Rt, c.X - p) - L.t
                                      : mul(turn, L.cam.bearing({(double)c.at.x, (double)c.at.y}));
            slam::Pt guess;
            to[i] = L.project(dir, guess) ? guess : c.at;
        }
        slam::trackPoints(e.last, f.pyramid, from, to, ok, slam::KltOptions());
        std::vector<float> flow;
        size_t kept = 0;
        for (size_t i = 0; i < n; i++) {
            const int x = (int)std::lround(to[i].x), y = (int)std::lround(to[i].y);
            if (!ok[i] || x < 0 || y < 0 || x >= w || y >= h || !L.mask[(size_t)y * w + x]) continue;
            flow.push_back(std::hypot(to[i].x - from[i].x, to[i].y - from[i].y));
            Corner c = e.corners[i];
            c.at = to[i];
            e.corners[kept++] = c;
        }
        e.corners.resize(kept);
        g.followed = (int)kept;
        if (!flow.empty()) g.flow = quantile(flow, 0.5);
    }
    std::vector<float> depth;
    for (const Corner& c : e.corners)
        if (c.placed) depth.push_back((float)(c.X - oc).norm());
    g.placed = (int)depth.size();
    if (!depth.empty()) {
        g.depth = quantile(depth, 0.5);
        g.near_depth = quantile(depth, 0.25);
    }
    const int room = opt_.corners - (int)e.corners.size();
    if (room > 0) {
        std::vector<slam::Pt> taken(e.corners.size()), fresh;
        for (size_t i = 0; i < taken.size(); i++) taken[i] = e.corners[i].at;
        slam::detectCorners(f.pyramid, L.mask.data(), taken, opt_.cell, room, fresh);
        for (const slam::Pt& at : fresh) {
            Corner c;
            c.at = at;
            c.id = next_id_++;
            e.corners.push_back(c);
        }
    }
    e.last = std::move(f.pyramid);
    e.any = e.fresh = true;
    e.R_last = Rc;
    e.t_last = f.t;
    if (opt_.log && e.frames++ % std::max(1, opt_.log_every) == 0)
        for (const Corner& c : e.corners) sightings_.push_back({c.id, f.eye, f.t, c.at.x, c.at.y});
    glances_.push_back(g);
}

void Sight::place(int eye, const Mat3& R, const Vec3& p, const OdometryMap& map, const Spacing& spacing) {
    State& e = state_[(size_t)eye];
    const slam::TrackLens& L = eyes_[(size_t)eye].lens;
    const Vec3 oc = p + mul(R, L.t);
    const int n = (int)e.corners.size();
    struct Met {
        bool hit = false;
        float n[3] = {0, 0, 0}, d = 0;
    };
    std::vector<Met> met((size_t)n);
    const int grain = 8;
    bacpu::Pool::get().run((n + grain - 1) / grain, [&](int task, int) {
        const int lo = task * grain, hi = std::min(n, lo + grain);
        for (int i = lo; i < hi; i++) {
            Corner& c = e.corners[(size_t)i];
            if (c.placed) continue;
            const Vec3 dir = mul(R, L.bearing(c.at)).normalized();
            Met& m = met[(size_t)i];
            m.hit = castRay(map, spacing, oc, dir, opt_.reach, c.X, m.n, m.d);
        }
    });
    size_t kept = 0;
    for (int i = 0; i < n; i++) {
        Corner c = e.corners[(size_t)i];
        if (!c.placed) {
            if (met[(size_t)i].hit) {
                c.placed = true;
                if (opt_.log) {
                    Placement pl{c.id, eye, e.t_last, c.at.x, c.at.y, {0, 0, 0}, met[(size_t)i].d};
                    for (int a = 0; a < 3; a++) pl.n[a] = met[(size_t)i].n[a];
                    placements_.push_back(pl);
                }
            } else if (++c.waited > opt_.patience) {
                continue;
            }
        }
        e.corners[kept++] = c;
    }
    e.corners.resize(kept);
}

void Sight::observe(const Track& track, int k) {
    rows_.clear();
    const SweepState& s = track.sweeps[(size_t)k];
    const Mat3 R1t = transpose(s.R);
    size_t taken = 0;
    for (; taken < pending_.size() && pending_[taken].t <= s.t1 + 1e-9; taken++) {
        Frame& f = pending_[taken];
        Mat3 R;
        Vec3 p;
        track.predicted(k, f.t, R, p);
        see(f, R, p);
        // The frame's pose hangs off the sweep's end by the motion predicted between.
        const slam::TrackLens& L = eyes_[(size_t)f.eye].lens;
        const Mat3 dR = mul(R1t, R);
        Row r;
        r.eye = f.eye;
        r.M = mul(transpose(L.R), transpose(dR));
        r.c = mul(R1t, p - s.p) + mul(dR, L.t);
        r.focal = L.cam.focal();
        for (const Corner& c : state_[(size_t)f.eye].corners) {
            if (!c.placed) continue;
            r.corner = c.id;
            r.X = c.X;
            r.b = L.cam.bearing({(double)c.at.x, (double)c.at.y}).normalized();
            const Vec3 side = std::fabs(r.b.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
            r.e1 = r.b.cross(side).normalized();
            r.e2 = r.b.cross(r.e1);
            rows_.push_back(r);
        }
    }
    pending_.erase(pending_.begin(), pending_.begin() + (std::ptrdiff_t)taken);
}

// A row's residual: where its place is seen from the pose, on the plane across
// the bearing it was seen along, in radians. False when it is not in view.
bool Sight::residual(const Row& r, const Mat3& R, const Vec3& p, double out[2], double& sigma, Vec3* u_out,
                     double* s_out) const {
    const Vec3 u = mul(transpose(R), r.X - p);
    const Vec3 q = mul(r.M, u - r.c);
    const double s = r.b.dot(q), z = q.norm();
    if (z < 0.2 || !(s > 0.1 * z)) return false;
    out[0] = r.e1.dot(q) / s;
    out[1] = r.e2.dot(q) / s;
    const double a = opt_.pixel_sigma / r.focal, b = opt_.surface_sigma / z;
    sigma = std::sqrt(a * a + b * b);
    if (u_out) *u_out = u;
    if (s_out) *s_out = s;
    return true;
}

int Sight::rows(const Mat3& R, const Vec3& p, double* H, double* g) {
    const Mat3 Rt = transpose(R);
    int used = 0;
    for (const Row& r : rows_) {
        double e[2], sigma = 0, s = 0;
        Vec3 u;
        if (!residual(r, R, p, e, sigma, &u, &s)) continue;
        const double size = std::hypot(e[0], e[1]);
        if (size > 10.0 * sigma) continue;
        const double w = (size > 2.5 * sigma ? 2.5 * sigma / size : 1.0) / (sigma * sigma);
        // The place in the camera's frame moves by M [u]x with the turn and by -M R' with the place.
        const Mat3 Jt = mul(r.M, crossMatrix(u));
        const Mat3 Jp = mul(r.M, Rt);
        for (int a = 0; a < 2; a++) {
            const Vec3 dq = ((a == 0 ? r.e1 : r.e2) - r.b * e[a]) * (1.0 / s);
            double J[6];
            for (int c = 0; c < 3; c++) {
                J[c] = dq.x * Jt[(size_t)c] + dq.y * Jt[(size_t)(3 + c)] + dq.z * Jt[(size_t)(6 + c)];
                J[3 + c] = -(dq.x * Jp[(size_t)c] + dq.y * Jp[(size_t)(3 + c)] + dq.z * Jp[(size_t)(6 + c)]);
            }
            for (int i = 0; i < 6; i++) {
                g[i] += w * J[i] * e[a];
                for (int j = 0; j < 6; j++) H[i * 6 + j] += w * J[i] * J[j];
            }
        }
        used++;
    }
    return used;
}

void Sight::settle(const Track& track, int k, const OdometryMap& map, const Spacing& spacing) {
    const SweepState& s = track.sweeps[(size_t)k];
    // A corner the fit left standing out twice running is not where it was placed.
    if (!rows_.empty()) {
        std::vector<std::unordered_map<uint32_t, bool>> off(eyes_.size());
        for (const Row& r : rows_) {
            double e[2], sigma = 0;
            const bool out = !residual(r, s.R, s.p, e, sigma, nullptr, nullptr) ||
                             std::hypot(e[0], e[1]) > 3.5 * sigma;
            rows_used_++;
            rows_off_ += out ? 1 : 0;
            bool& flag = off[(size_t)r.eye][r.corner];
            flag = flag || out;
        }
        for (size_t i = 0; i < eyes_.size(); i++) {
            if (off[i].empty()) continue;
            std::vector<Corner>& cs = state_[i].corners;
            size_t kept = 0;
            for (Corner c : cs) {
                const auto it = off[i].find(c.id);
                if (it != off[i].end()) c.off = it->second ? c.off + 1 : 0;
                if (c.off < 2) cs[kept++] = c;
            }
            cs.resize(kept);
        }
        rows_.clear();
    }
    for (size_t i = 0; i < eyes_.size(); i++) {
        State& e = state_[i];
        if (!e.fresh) continue;
        e.fresh = false;
        Mat3 R;
        Vec3 p;
        if (track.poseAt(e.t_last, R, p)) place((int)i, R, p, map, spacing);
    }
}

void Sight::survey(const Track& track, const OdometryMap& map, const Spacing& spacing) {
    for (Frame& f : pending_) {
        Mat3 R;
        Vec3 p;
        if (!track.poseAt(f.t, R, p)) continue;
        see(f, R, p);
        place(f.eye, R, p, map, spacing);
        state_[(size_t)f.eye].fresh = false;
    }
    pending_.clear();
}

void Sight::cut() {
    for (State& e : state_) {
        e.corners.clear();
        e.any = false;
    }
}

}  // namespace sfm::lidar
