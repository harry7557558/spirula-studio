#pragma once

// Depth of field: a lens as the cameras across its aperture, whose pictures
// FrameRenderer averages into one, and the autofocus that says how far away
// it is focused all along a move. docs/notes/render-video.md.

#include "app/gui/render/Trajectory.h"

#include <vector>

namespace gui::render {

// Whether `l` can blur: a map projection or a parallel one has no aperture.
bool lens_has_aperture(const Lens& l);
// The aperture's radius, world units: half the 35 mm-equivalent focal length
// over the f-number.
double aperture_radius(const DepthOfField& d, const Lens& l);

// `n` cameras across an aperture of `radius` whose pictures agree `focus`
// away: over a whole plane for a perspective lens, around the axis for a
// wider one. Any first few already cover the aperture. Empty without one.
std::vector<CameraState> lens_views(const CameraState& c, double radius, double focus, int n);

// The focus that makes `p` sharp from `c`: its depth for a perspective lens,
// its distance for a wider one.
double focus_distance(const CameraState& c, const double p[3]);
// How far from the focus, in dioptres (1 / world units), still looks sharp:
// where the blur is 1/1500 of the width across.
double sharp_dioptres(const DepthOfField& d, const Lens& l);

// A ray into what FrameRenderer's `source` shows, world frame, `dir` unit.
struct FocusRay {
    int source = -1;
    double pos[3] = {0, 0, 0}, dir[3] = {0, 0, -1};
    bool operator==(const FocusRay& o) const;
};
// How far away a small depth picture along a ray says things are: its median,
// 0 with less than an eighth of it hit. `gaps`: a cloud, whose far side shows
// between its points, so the nearest surface that fills an eighth.
double surface_depth(std::vector<float> picture, bool gaps);
// Straight ahead of the camera at `t`, into the layer of `rt` (frame_spec)
// shown then.
FocusRay ray_ahead(const RenderProject& p, const Trajectory& tr, const std::vector<int>& rt,
                   double t);

// How far away whatever the camera points at is, all along a move. It plans
// the rays and smooths the answers; the owner measures (measure_focus).
class FocusTrack {
public:
    // Ten moments a second of `p`. Only those whose ray changed are measured
    // again, and keep their old answer until they are.
    void plan(const RenderProject& p, const Trajectory& tr, const std::vector<int>& rt);
    void reset() { *this = FocusTrack(); }
    // The models changed under the same rays: all measured again, the old
    // answers standing until then.
    void remeasure();
    // The next ray to measure, coarse to fine over the move; false when none
    // is left. answer() is for the last one handed out, 0 when it hit nothing.
    bool next(FocusRay& r);
    void answer(double depth);
    double asked_time() const { return _t0 + _asked * _step; }
    bool done() const { return _left == 0; }
    // The focus at `t`: blips shorter than half of `smooth` seconds dropped,
    // the rest eased over it. 0 while nothing is known.
    double at(double t, double smooth);

private:
    struct Moment {
        FocusRay ray;
        double depth = 0.0;             // 0: nothing hit, or not known yet
        bool known = false;
    };
    std::vector<Moment> _moments;
    double _t0 = 0.0, _step = 0.1;
    int _left = 0, _asked = -1;
    // The answers smoothed, in dioptres, for the `smooth` they were made with.
    std::vector<double> _dioptres;
    double _smooth = -1.0;
};

// Whether `p` needs a FocusTrack.
inline bool autofocus(const RenderProject& p) {
    return p.dof.on && p.dof.mode == FocusMode::Auto && !p.keys.empty();
}
// How far away the lens of `c`, the camera at `t`, is focused; 0 unknown.
double focus_at(const RenderProject& p, const CameraState& c, double t, FocusTrack& track);

}  // namespace gui::render
