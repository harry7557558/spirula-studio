// ThinLens.cpp -- see ThinLens.h.

#include "app/gui/render/ThinLens.h"

#include <algorithm>
#include <cmath>

namespace gui::render {

namespace {

constexpr double kGoldenAngle = 2.399963229728653;
constexpr double kMomentsPerSecond = 10.0;
constexpr int kMaxMoments = 3000;

bool same3(const double a[3], const double b[3]) {
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

}  // namespace

bool lens_has_aperture(const Lens& l) {
    return l.projection != Projection::Equirect && l.projection != Projection::Orthographic;
}

double aperture_radius(const DepthOfField& d, const Lens& l) {
    return 0.5e-3 * lens_mm(l) / std::max(d.fstop, 1e-3);
}

std::vector<CameraState> lens_views(const CameraState& c, double radius, double focus, int n) {
    std::vector<CameraState> views;
    if (!lens_has_aperture(c.lens) || !(radius > 0.0) || !(focus > 0.0) || n < 1) return views;
    // A golden-angle spiral fills the disc evenly. Each next view is the one
    // farthest from those before it, which spreads any first few as well.
    struct Spot { double a, b, gap; };
    std::vector<Spot> disc;
    for (int i = 0; i < n; i++) {
        const double r = radius * std::sqrt((i + 0.5) / n);
        disc.push_back({r * std::cos(i * kGoldenAngle), r * std::sin(i * kGoldenAngle), 1e300});
    }
    double R[9];
    quat_to_matrix3(c.rot, R);
    views.reserve((size_t)n);
    for (int next = n / 2; (int)views.size() < n;) {
        const double a = disc[(size_t)next].a, b = disc[(size_t)next].b;
        for (Spot& s : disc) s.gap = std::min(s.gap, std::hypot(s.a - a, s.b - b));
        next = (int)(std::max_element(disc.begin(), disc.end(), [](const Spot& x, const Spot& y) {
                         return x.gap < y.gap;
                     }) - disc.begin());
        CameraState v = c;
        for (int k = 0; k < 3; k++) v.pos[k] += a * R[k*3] + b * R[k*3 + 1];
        if (c.lens.projection == Projection::Perspective) {
            v.shift[0] += c.lens.focal * a / focus;
            v.shift[1] -= c.lens.focal * b / focus;
        } else {
            // From straight ahead to (-a, -b, -focus), in the camera's axes.
            const double len = std::sqrt(a*a + b*b + focus*focus);
            double q[4] = {1.0 + focus / len, -b / len, a / len, 0.0};
            const double qn = std::sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2]);
            for (double& x : q) x /= qn;
            quat_mul(c.rot, q, v.rot);
        }
        views.push_back(v);
    }
    return views;
}

double focus_distance(const CameraState& c, const double p[3]) {
    const double v[3] = {p[0] - c.pos[0], p[1] - c.pos[1], p[2] - c.pos[2]};
    const double dist = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    if (c.lens.projection != Projection::Perspective) return dist;
    double R[9];
    quat_to_matrix3(c.rot, R);
    // A point beside or behind the camera has no depth to focus on.
    return std::max(-(R[2]*v[0] + R[5]*v[1] + R[8]*v[2]), 0.1 * dist);
}

double sharp_dioptres(const DepthOfField& d, const Lens& l) {
    // The blur of a point z away spans 2 r focal |1/z - 1/focus| of the width.
    return 1.0 / 1500.0 / std::max(2.0 * aperture_radius(d, l) * l.focal, 1e-12);
}

// ===========================================================================
// Autofocus
// ===========================================================================

bool FocusRay::operator==(const FocusRay& o) const {
    return source == o.source && same3(pos, o.pos) && same3(dir, o.dir);
}

double surface_depth(std::vector<float> picture, bool gaps) {
    const size_t eighth = picture.size() / 8;
    picture.erase(std::remove_if(picture.begin(), picture.end(), [](float d) { return !(d > 0.0f); }),
                  picture.end());
    if (picture.empty() || (!gaps && picture.size() < eighth)) return 0.0;
    std::sort(picture.begin(), picture.end());
    size_t end = picture.size();
    if (gaps) {
        // The middle of what starts there, or a slanted surface reads near.
        const float front = picture[std::min(eighth, end / 2)];
        end = (size_t)(std::upper_bound(picture.begin(), picture.end(), 1.2f * front) - picture.begin());
    }
    return picture[end / 2];
}

FocusRay ray_ahead(const RenderProject& p, const Trajectory& tr, const std::vector<int>& rt,
                   double t) {
    FocusRay r;
    int source = 0;
    if (!p.shots.empty()) {
        const ShotMix m = shot_mix(p.shots, t, p.duration());
        source = p.shots[(size_t)std::max(m.in >= 0 ? m.in : m.out, 0)].source;
    }
    r.source = source >= 0 && source < (int)rt.size() ? rt[(size_t)source] : -1;
    const CameraState c = tr.at(t);
    double R[9];
    quat_to_matrix3(c.rot, R);
    for (int k = 0; k < 3; k++) {
        r.pos[k] = c.pos[k];
        r.dir[k] = -R[k*3 + 2];
    }
    return r;
}

double focus_at(const RenderProject& p, const CameraState& c, double t, FocusTrack& track) {
    return p.dof.mode == FocusMode::Point ? focus_distance(c, p.dof.point)
                                          : track.at(t, p.dof.smooth);
}

void FocusTrack::plan(const RenderProject& p, const Trajectory& tr, const std::vector<int>& rt) {
    _t0 = p.keys.empty() ? 0.0 : p.keys.front().time;
    const double span = std::max(0.0, p.duration() - _t0);
    const int n = std::clamp((int)std::ceil(span * kMomentsPerSecond) + 1, 1, kMaxMoments);
    _step = n > 1 ? span / (n - 1) : 1.0;
    if ((int)_moments.size() != n) _dioptres.clear();
    _moments.resize((size_t)n);
    _left = 0;
    for (int i = 0; i < n; i++) {
        const FocusRay r = ray_ahead(p, tr, rt, _t0 + i * _step);
        Moment& m = _moments[(size_t)i];
        if (!(m.ray == r)) {
            m.ray = r;
            m.known = false;
            if (_asked == i) _asked = -1;
        }
        _left += m.known ? 0 : 1;
    }
    if (_asked >= n) _asked = -1;
}

void FocusTrack::remeasure() {
    for (Moment& m : _moments) m.known = false;
    _left = (int)_moments.size();
    _asked = -1;
}

bool FocusTrack::next(FocusRay& r) {
    const int n = (int)_moments.size();
    for (int stride = 32; _left > 0 && stride > 0; stride /= 2)
        for (int i = 0; i < n; i += stride)
            if (!_moments[(size_t)i].known) {
                _asked = i;
                r = _moments[(size_t)i].ray;
                return true;
            }
    return false;
}

void FocusTrack::answer(double depth) {
    if (_asked < 0) return;
    Moment& m = _moments[(size_t)_asked];
    m.depth = std::max(depth, 0.0);
    m.known = true;
    _left--;
    _asked = -1;
    _dioptres.clear();
}

double FocusTrack::at(double t, double smooth) {
    const int n = (int)_moments.size();
    if (_dioptres.empty() || smooth != _smooth) {
        _smooth = smooth;
        // A miss takes the nearest hit's.
        std::vector<double> raw((size_t)n, 0.0);
        int last = -1;
        for (int i = 0; i < n; i++) {
            if (_moments[(size_t)i].depth <= 0.0) continue;
            raw[(size_t)i] = 1.0 / _moments[(size_t)i].depth;
            for (int j = last + 1; j < i; j++)
                raw[(size_t)j] = raw[(size_t)(last < 0 || i - j <= j - last ? i : last)];
            last = i;
        }
        if (last < 0) return 0.0;
        for (int j = last + 1; j < n; j++) raw[(size_t)j] = raw[(size_t)last];

        const int half = std::min((int)std::lround(0.5 * smooth / _step), n);
        std::vector<double> steady = raw, window;
        for (int i = 0; half > 0 && i < n; i++) {
            window.assign(raw.begin() + std::max(0, i - half),
                          raw.begin() + std::min(n, i + half + 1));
            auto mid = window.begin() + (ptrdiff_t)(window.size() / 2);
            std::nth_element(window.begin(), mid, window.end());
            steady[(size_t)i] = *mid;
        }
        // A Gaussian `smooth` seconds wide at half its height.
        const double sigma = smooth / 2.3548 / _step;
        const int reach = std::min((int)std::ceil(3.0 * sigma), n);
        _dioptres = steady;
        for (int i = 0; half > 0 && i < n; i++) {
            double sw = 0.0, sv = 0.0;
            for (int j = std::max(0, i - reach); j <= std::min(n - 1, i + reach); j++) {
                const double w = std::exp(-0.5 * (j - i) * (j - i) / (sigma * sigma));
                sw += w;
                sv += w * steady[(size_t)j];
            }
            _dioptres[(size_t)i] = sv / sw;
        }
    }
    const double x = std::clamp((t - _t0) / _step, 0.0, (double)(n - 1));
    const int i = std::min((int)x, n - 1), j = std::min(i + 1, n - 1);
    return 1.0 / (_dioptres[(size_t)i] + (x - i) * (_dioptres[(size_t)j] - _dioptres[(size_t)i]));
}

}  // namespace gui::render
